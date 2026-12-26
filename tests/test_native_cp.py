"""Unicorn regression for native MIDI-settings wrappers and sidecar synchronization."""
import json
import subprocess
from pathlib import Path
import sys

from unicorn import Uc, UC_ARCH_M68K, UC_MODE_BIG_ENDIAN
from unicorn.m68k_const import (
    UC_CPU_M68K_CFV4E, UC_M68K_REG_A7, UC_M68K_REG_PC,
)

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build"
FW = Path(os.environ.get("TAKTONE_FW_SYX", "DT154_CPU2_Rack.syx"))
BASE, STACK, STOP = 0x43700000, 0x4110FF00, 0x41100100
ACTIVE_TRACK = 0x4197C6B4
CLIP = 0x421FAB30
CLIP_OBJ, MIDI_OBJ = 0x42200000, 0x42201000
VTABLE, RTTI = 0x4017E9A0, 0x4017E930

if os.environ.get("ELEKLOADER_ROOT"): sys.path.insert(0, os.environ["ELEKLOADER_ROOT"])
from elekloader import formats
from elekloader.devices.digitakt_mk1 import DEVICE


def nm_symbols():
    rows = subprocess.check_output(
        ["wsl", "-d", "Ubuntu", "--", "m68k-linux-gnu-nm", "cpu1_ext.elf"],
        cwd=BUILD, text=True,
    )
    return {row.split()[2]: int(row.split()[0], 16)
            for row in rows.splitlines() if len(row.split()) == 3}


def call(u, pc, args):
    sp = STACK
    u.reg_write(UC_M68K_REG_A7, sp)
    u.mem_write(sp, STOP.to_bytes(4, "big") +
                b"".join(int(x).to_bytes(4, "big") for x in args))
    u.emu_start(pc, STOP, count=20000)
    assert u.reg_read(UC_M68K_REG_PC) == STOP
    assert u.reg_read(UC_M68K_REG_A7) == sp + 4


def main():
    syms = nm_symbols()
    fw_syms = {k: int(v, 16) for k, v in json.loads(
        FW.with_suffix(".syx.map.json").read_text()).items()}
    image = formats.main_image(formats.parse(FW, DEVICE), DEVICE)
    u = Uc(UC_ARCH_M68K, UC_MODE_BIG_ENDIAN)
    u.ctl_set_cpu_model(UC_CPU_M68K_CFV4E)
    u.mem_map(BASE, 0x80000)
    u.mem_map(0x40000000, 0x310000)
    u.mem_map(0x41100000, 0x10000)
    u.mem_map(0x41900000, 0x100000)
    u.mem_map(0x42100000, 0x200000)
    run = fw_syms["__run_start"]
    lo = fw_syms["__run_load"] - DEVICE.main_load
    n = fw_syms["__run_words"] * 4
    u.mem_map(run, 0x20000)
    u.mem_write(DEVICE.main_load, image)
    u.mem_write(run, image[lo:lo + n])
    u.mem_write(BASE, (BUILD / "cpu1_ext.bin").read_bytes())
    u.mem_write(ACTIVE_TRACK, (8).to_bytes(4, "big"))
    u.mem_write(CLIP, CLIP_OBJ.to_bytes(4, "big"))
    u.mem_write(CLIP_OBJ + 4, MIDI_OBJ.to_bytes(4, "big"))
    u.mem_write(MIDI_OBJ, VTABLE.to_bytes(4, "big"))
    u.mem_write(VTABLE - 4, RTTI.to_bytes(4, "big"))
    for addr in (0x4000EB1C, 0x4000E930, 0x4000EBD2, 0x4000EA24, 0x4001A484, 0x40017FB8, 0x40017DE4):
        u.mem_write(addr, bytes.fromhex("70014e75"))  # native success=true; rts
    u.mem_write(0x400BEC9E, bytes.fromhex("4fef00084e75"))  # setter tail epilogue stub
    hooks = {name: fw_syms[name] for name in (
        "rack_midi_cp_copy", "rack_midi_cp_clear", "rack_midi_cp_paste",
        "rack_midi_cp_undo_clear", "rack_midi_cp_undo_paste",
        "rack_midi_cp_setter",
        "rack_pat_cp_copy", "rack_pat_cp_paste", "rack_pat_cp_undo_paste",
    )}

    def put_pattern(seed):
        for i, name, size in (
            (0, "g_px", 15), (1, "g_px_eng", 1), (2, "g_pf", 4),
            (3, "g_pa_over", 1), (4, "g_plfo", 16),
        ):
            u.mem_write(syms[name], bytes((seed + j) & 0x7F for j in range(size)))
        nm = f"T{seed % 9}".encode("ascii").ljust(6, b"\x00")
        u.mem_write(syms["g_trk_names"] + 8 * 6, nm)

    def state():
        return b"".join(bytes(u.mem_read(syms[name], n)) for name, n in (
            ("g_px", 15), ("g_px_eng", 1), ("g_pf", 4),
            ("g_pa_over", 1), ("g_plfo", 16),
        )) + bytes(u.mem_read(syms["g_trk_names"] + 8 * 6, 6))

    put_pattern(11)
    copied = state()
    call(u, hooks["rack_midi_cp_copy"], (0x42202000,))
    put_pattern(41)
    before_paste = state()
    call(u, hooks["rack_midi_cp_paste"], (0x42202000, 1))
    assert state() == copied, "paste did not restore the primary sidecar (incl. track name)"
    call(u, hooks["rack_midi_cp_undo_paste"], (0x42202000, 2))
    assert state() == before_paste, "paste undo did not restore its preimage"

    put_pattern(67)
    before_clear = state()
    call(u, hooks["rack_midi_cp_clear"], (0x42202000, 1))
    assert state() != before_clear, "clear did not clear sidecar state"
    call(u, hooks["rack_midi_cp_undo_clear"], (0x42202000, 1))
    assert state() == before_clear, "clear undo did not restore its preimage"

    call(u, hooks["rack_midi_cp_setter"], (CLIP_OBJ, MIDI_OBJ, 0))
    put_pattern(91)
    after_setter = state()
    call(u, hooks["rack_midi_cp_paste"], (0x42202000, 0))
    assert state() == after_setter, "stale sidecar survived primary setter invalidation"
    print("PASS: typed primary copy/paste (incl. track name), clear/paste undo preimages, setter invalidation.")


if __name__ == "__main__":
    main()
