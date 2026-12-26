"""Replay stock OS 1.54 MenuItem dispatch through the linked Rack callbacks."""
import argparse
import json
from pathlib import Path
import struct

from elekloader.devices.digitakt_mk1 import DEVICE
from elekloader import formats
from unicorn import Uc, UC_ARCH_M68K, UC_MODE_BIG_ENDIAN, UC_HOOK_CODE
from unicorn.m68k_const import (
    UC_CPU_M68K_CFV4E, UC_M68K_REG_PC, UC_M68K_REG_A0, UC_M68K_REG_A7,
    UC_M68K_REG_D0,
)


def words(*v):
    return struct.pack(">" + "I" * len(v), *v)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("linked_syx", type=Path)
    args = ap.parse_args()
    syx = args.linked_syx
    syms = {k: int(v, 16) for k, v in json.loads(
        syx.with_suffix(".syx.map.json").read_text()).items()}
    image = formats.main_image(formats.parse(syx, DEVICE), DEVICE)
    load = DEVICE.main_load
    lo = syms["__run_load"] - load
    n = syms["__run_words"] * 4
    ram = syms["__run_start"]
    u = Uc(UC_ARCH_M68K, UC_MODE_BIG_ENDIAN)
    u.ctl_set_cpu_model(UC_CPU_M68K_CFV4E)
    u.mem_map(0x40000000, 0x310000)
    u.mem_write(load, image)
    u.mem_map(ram, 0x20000)
    u.mem_write(ram, image[lo:lo + n])
    u.mem_map(0x41100000, 0x10000)
    stop, sp = 0x41100010, 0x4110FF00
    item, bmp, out, menu = 0x41101000, 0x41102000, 0x41103000, 0x41104000
    table = struct.unpack(">4I", u.mem_read(syms["g_lb_row"], 16))
    for off, callback in zip((12, 28, 44, 60), table):
        u.mem_write(item + off, words(menu, 0, 1, callback))

    def call(pc, *params):
        u.reg_write(UC_M68K_REG_A7, sp)
        u.reg_write(UC_M68K_REG_A0, out)
        u.mem_write(sp, words(stop, *params))
        u.emu_start(pc, stop, count=5000)
        assert u.reg_read(UC_M68K_REG_PC) == stop, hex(pc)
        assert u.reg_read(UC_M68K_REG_A7) == sp + 4, hex(pc)

    labels, draws, invalidations = [], [], []

    def stub(addr, num_args, record):
        def capture(uc, pc, size, data):
            s = u.reg_read(UC_M68K_REG_A7)
            record(*struct.unpack(">" + "I" * num_args, u.mem_read(s + 4, 4*num_args)))
        u.mem_write(addr, b"\x4e\x75")  # Sample the boundary without a real heap or framebuffer.
        u.hook_add(UC_HOOK_CODE, capture, begin=addr, end=addr)

    def label(dst, text, alloc):
        assert dst == out, f"label output received {dst:#x}, expected {out:#x}"
        assert sp - 256 <= alloc < sp, f"expected local allocator at {alloc:#x}"
        labels.append((dst, bytes(u.mem_read(text, 14)), bytes(u.mem_read(alloc, 1))))

    stub(0x4017AF20, 3, label)
    stub(syms["fw_textf"], 7, lambda dst, font, x, y, width, fmt, txt: draws.append(
        (dst, font, x, y, width, bytes(u.mem_read(fmt, 3)),
         bytes(u.mem_read(txt, 4)).split(b"\0", 1)[0])))
    stub(syms["fw_invalidate"], 1, invalidations.append)

    call(table[0], menu, item)
    assert u.reg_read(UC_M68K_REG_D0) == out, "label did not return its string object"
    for _ in range(24):
        call(0x400C41EA, item)
        call(0x400C4228, item, bmp, 120, 21)
        assert labels[-1] == (out, b"MIDI LOOPBACK\0", b"\0")
        assert draws[-1] == (bmp, syms["fw_font5"], 102, 23, 20, b"%s\0", b"ON")
    for wrapper, params, expected in (
        (0x400C426A, (0xFFFFFFFF,), b"OFF"),
        (0x400C426A, (1,), b"ON"),
        (0x400C4250, (), b"OFF"),
        (0x400C4250, (), b"ON"),
    ):
        call(wrapper, item, *params)
        call(0x400C4228, item, bmp, 120, 21)
        assert draws[-1][-1] == expected
    assert invalidations == [menu + 0x38] * 4
    print("PASS: 24 stock label/draw replays, both change directions, select and redraw.")


if __name__ == "__main__":
    main()
