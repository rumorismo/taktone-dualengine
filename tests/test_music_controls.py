"""Exercise the actual ColdFire UI binary. Replace only hardware/OS callbacks in emulator RAM."""
from pathlib import Path
import struct
import subprocess
from unicorn import Uc, UC_ARCH_M68K, UC_MODE_BIG_ENDIAN, UC_HOOK_CODE
from unicorn.m68k_const import (UC_CPU_M68K_CFV4E, UC_M68K_REG_A7, UC_M68K_REG_D0, UC_M68K_REG_PC)

BUILD = Path(__file__).resolve().parents[1] / "build"
BASE, STACK, STOP = 0x43700000, 0x4110FF00, 0x41100100
API, HDR, EVENT, BYP, BUS = 0x41101000, 0x41101100, 0x41101200, 0x41101300, 0x41101400

KEY_TRK, KEY_SAMPLE, KEY_NO, KEY_STOP = 2, 7, 13, 11
KEY_TRIG1, KEY_PUSH_H = 24, 47
RK_F_MASHUP = 0x20          # protocol.h rack_fx_hdr.flags bit 5
MASH_KEYS_OFF = 6           # rack_fx_hdr.mash_keys (uint16, bit 0 = TRIG 1)
FW_IS_KEY_DOWN = 0x400D399C


def words(*v):
    return struct.pack(">" + "I" * len(v), *v)


def main():
    nm = subprocess.check_output(
        ["wsl", "-d", "Ubuntu", "--", "m68k-linux-gnu-nm", "-n", "cpu1_ext.elf"],
        cwd=BUILD, text=True)
    symbols = [line.split() for line in nm.splitlines() if len(line.split()) == 3]
    sym = {name: int(a, 16) for a, _, name in symbols}
    u = Uc(UC_ARCH_M68K, UC_MODE_BIG_ENDIAN)
    u.ctl_set_cpu_model(UC_CPU_M68K_CFV4E)
    u.mem_map(BASE, 0x80000)
    u.mem_map(0x41100000, 0x10000)
    u.mem_map(0x40000000, 0x100000)
    u.mem_write(BASE, (BUILD / "cpu1_ext.bin").read_bytes())
    u.mem_write(API, words(HDR, EVENT + 64, BYP, BUS))
    u.mem_write(BUS, bytes([127, 127, 127, 0]))
    for a, _, name in symbols:
        if name == "g_host":
            u.mem_write(int(a, 16), words(API))
    for name in ("update_leds", "poly_ui_resync", "arp_ui_resync_start"):
        u.mem_write(sym[name], bytes.fromhex("70004e75"))  # return 0

    # mg_in_mute via stateful hook (never re-patch executed code pages: Unicorn keeps stale TBs).
    mute_mode = [0]

    def hook_mg_in_mute(uc, address, size, _):
        uc.reg_write(UC_M68K_REG_D0, mute_mode[0])

    u.mem_write(sym["mg_in_mute"], bytes.fromhex("4e75"))
    u.hook_add(UC_HOOK_CODE, hook_mg_in_mute, None, begin=sym["mg_in_mute"], end=sym["mg_in_mute"])

    # FW_IS_KEY_DOWN panel query: report exactly the Python-side held-key register.
    held_keys = set()

    def hook_is_key_down(uc, address, size, _):
        sp = uc.reg_read(UC_M68K_REG_A7)
        kid = struct.unpack(">i", uc.mem_read(sp + 4, 4))[0]
        uc.reg_write(UC_M68K_REG_D0, 1 if kid in held_keys else 0)

    u.mem_write(FW_IS_KEY_DOWN, bytes.fromhex("70004e75"))  # moveq #0,d0; rts
    u.hook_add(UC_HOOK_CODE, hook_is_key_down, None, begin=FW_IS_KEY_DOWN + 2, end=FW_IS_KEY_DOWN + 2)

    def call(name, *args):
        u.mem_write(STACK, words(STOP, *args))
        u.reg_write(UC_M68K_REG_A7, STACK)
        u.emu_start(sym[name], STOP, count=500000)
        assert u.reg_read(UC_M68K_REG_PC) == STOP, name
        return u.reg_read(UC_M68K_REG_D0)

    def key(kid, flags=1):
        u.mem_write(EVENT, words(0, 0, 0, kid, flags))
        return call("ext_ui_key", 0, EVENT)

    view = sym["g_view"]
    for page in (1, 2, 3):
        u.mem_write(view, bytes([page]))
        for key_id in range(24, 40):
            for f in (1, 9, 0, 3, 2):
                assert key(key_id, f) == 0
        for transport in (9, 10, 11):
            assert key(transport) == 0
        assert not any(u.mem_read(HDR, 24)) and u.mem_read(BYP, 1)[0] == 0
    # ---- MASHUP entry moved from FUNC+PUSH_H to MIDI+VOICE (KEY_TRK + KEY_SAMPLE) ----
    u.mem_write(view, b"\x01")
    assert key(KEY_PUSH_H, 3) == 0 and u.mem_read(view, 1)[0] == 1  # old FUNC+PUSH_H combo inert
    u.mem_write(view, b"\x02")
    assert key(KEY_PUSH_H, 3) == 0 and u.mem_read(view, 1)[0] == 2

    # VOICE alone (MIDI not held) passes through: auto-closes rack, release is NOT swallowed.
    u.mem_write(view, b"\x01")
    assert key(KEY_SAMPLE, 1) == 0 and u.mem_read(view, 1)[0] == 0
    u.mem_write(view, b"\x02")  # re-arm a rack view without routing the release through stock handlers
    assert key(KEY_SAMPLE, 0) == 0

    # MIDI held + VOICE press enters MASHUP (checked before g_view==0 handlers).
    held_keys.add(KEY_TRK)
    u.mem_write(view, b"\x01")
    assert key(KEY_SAMPLE, 1) == 1
    assert u.mem_read(view, 1)[0] == 7 and u.mem_read(HDR, 1)[0] & RK_F_MASHUP
    assert struct.unpack(">H", u.mem_read(HDR + MASH_KEYS_OFF, 2))[0] == 0

    # Auto-repeat never re-triggers entry; while live with MIDI held extra presses are consumed;
    # the key-up of the entry press is swallowed symmetrically (exactly once).
    assert key(KEY_SAMPLE, 9) == 0                       # KF_REPEAT passes through
    assert key(KEY_SAMPLE, 1) == 1                       # already live + TRK held -> consumed
    assert key(KEY_SAMPLE, 0) == 1                       # swallow the entry release
    assert key(KEY_SAMPLE, 0) == 0                       # swallow is one-shot

    held_keys.discard(KEY_TRK)
    assert key(KEY_SAMPLE, 1) == 0                       # VOICE alone while live -> pass through
    held_keys.add(KEY_TRK)

    # Trig keys drive mash_keys while live; releases are consumed.
    for kid in range(KEY_TRIG1, KEY_TRIG1 + 16):
        assert key(kid) == 1
        assert u.mem_read(HDR + MASH_KEYS_OFF, 2) == struct.pack(">H", 1 << (kid - KEY_TRIG1))
        assert key(kid, 0) == 1
    assert struct.unpack(">H", u.mem_read(HDR + MASH_KEYS_OFF, 2))[0] == 0

    # NO exits MASHUP; a trig still held afterwards is swallowed symmetrically.
    assert key(KEY_TRIG1 + 8) == 1                       # TRIG 9 held across exit
    assert key(KEY_NO, 1) == 1
    assert u.mem_read(view, 1)[0] == 0 and not any(u.mem_read(HDR, 24))
    assert key(KEY_TRIG1 + 8, 0) == 1                    # held-key release still consumed
    assert not any(u.mem_read(HDR, 24))

    # STOP exits MASHUP and passes through to the sequencer (return 0).
    u.mem_write(view, b"\x01")
    assert key(KEY_SAMPLE, 1) == 1 and u.mem_read(view, 1)[0] == 7
    assert key(KEY_TRIG1 + 2) == 1                       # TRIG 3 held across STOP
    assert key(KEY_STOP, 1) == 0                         # exit + passthrough
    assert u.mem_read(view, 1)[0] == 0 and not any(u.mem_read(HDR, 24))
    assert key(KEY_TRIG1 + 2, 0) == 1                    # post-exit release swallowed
    assert key(KEY_SAMPLE, 0) == 1                       # entry-press release still swallowed once after STOP

    # Guards: chromatic keyboard open or mute mode => MIDI+VOICE must NOT enter MASHUP.
    u.mem_write(sym["g_kb_open"], b"\x01")
    u.mem_write(view, b"\x02")
    assert key(KEY_SAMPLE, 1) == 0 and u.mem_read(view, 1)[0] == 0
    assert not (u.mem_read(HDR, 1)[0] & RK_F_MASHUP)
    u.mem_write(sym["g_kb_open"], b"\x00")
    u.mem_write(view, b"\x02")
    mute_mode[0] = 1                                        # mute mode active -> block entry
    assert key(KEY_SAMPLE, 1) == 0 and not (u.mem_read(HDR, 1)[0] & RK_F_MASHUP)
    mute_mode[0] = 0
    u.mem_write(view, b"\x02")
    assert key(KEY_SAMPLE, 0) == 0                       # failed presses never arm the swallow
    held_keys.discard(KEY_TRK)

    print("PASS: Rack trig/transport passthrough; MIDI+VOICE MASHUP entry, symmetric key-up, "
          "NO/STOP exit, kb/mute guards, FUNC+PUSH_H inert")

    files = {}
    current = [""]

    def fs(uc, pc, size, operation):
        sp = uc.reg_read(UC_M68K_REG_A7)
        a, b = struct.unpack(">II", uc.mem_read(sp + 4, 8))
        result = 0
        if operation == "open":
            current[0] = bytes(uc.mem_read(a, 32)).split(b"\0")[0]
            if uc.mem_read(b, 1) == b"r" and current[0] not in files:
                result = 1
        elif operation == "write":
            files[current[0]] = bytes(uc.mem_read(a, b))
            result = b
        elif operation == "read":
            data = files[current[0]][:b]
            uc.mem_write(a, data)
            result = len(data)
        uc.reg_write(UC_M68K_REG_D0, result)

    for op in ("open", "read", "write", "close"):
        addr = sym["fw_fs_" + op]
        u.mem_write(addr, b"\x4e\x75")
        u.hook_add(UC_HOOK_CODE, fs, op, begin=addr, end=addr)
    u.mem_write(sym["g_fs_mounted"], b"\x01")
    u.mem_write(HDR + 8, bytes([9, 10, 11, 0]))
    u.mem_write(HDR, b"\x20")
    u.mem_write(HDR + 6, b"\xff\xff")
    params = sym["g_plg_params"]
    plfo = sym["g_plfo"]
    u.mem_write(params + 9 * 22, b"\x25")
    u.mem_write(plfo + 3, bytes([2, 1, 16, 1, 100]))  # LFO1 DEST=FREQ, WAVE=SIN, SPH=16, MODE=TRIG, DEP=+36
    call("ext_proj_saved", 0, 4, 1)
    saved = files[b"/mods/c2r6_004.bin"]
    assert saved[:4] == b"C2R8" and len(saved) == 890 and not saved[8] & 32 and saved[14:16] == b"\0\0", (saved[:16], len(saved))
    u.mem_write(BUS, bytes([13, 27, 41, 3]))
    call("ext_proj_saved", 0, 4, 1)
    saved = files[b"/mods/c2r6_004.bin"]
    assert saved[886:890] == bytes([13, 27, 41, 3])
    u.mem_write(BUS, bytes([127, 127, 127, 0]))
    call("ext_proj_loaded", 5, 0)
    assert u.mem_read(params + 9 * 22, 1)[0] == 64
    assert u.mem_read(plfo + 3, 1)[0] == 0
    call("ext_proj_loaded", 4, 0)
    assert u.mem_read(HDR + 8, 4) == bytes([9, 10, 11, 0])
    assert u.mem_read(params + 9 * 22, 1)[0] == 37, u.mem_read(params + 9 * 22, 1)
    assert list(u.mem_read(plfo + 3, 5)) == [2, 1, 16, 1, 100]
    assert u.mem_read(BUS, 4) == bytes([13, 27, 41, 3])
    # C2R7 exact prefix import (C2R8 tail absent; bus defaults).
    v7 = bytearray(saved[:886])
    v7[:4] = b"C2R7"
    crc = 2166136261
    for byte in v7[8:]:
        crc = ((crc ^ byte) * 16777619) & 0xFFFFFFFF
    v7[4:8] = words(crc)
    files[b"/mods/c2r6_008.bin"] = bytes(v7)
    call("ext_proj_loaded", 8, 0)
    assert u.mem_read(BUS, 4) == bytes([127, 127, 127, 0])
    files[b"/mods/c2r6_004.bin"] = saved[:-1]
    call("ext_proj_loaded", 4, 0)
    assert u.mem_read(params + 9 * 22, 1)[0] == 64
    assert u.mem_read(plfo + 3, 1)[0] == 0

    # C2R6 import (128 bytes shorter than C2R7, missing plfo[8][2][8])
    v6 = bytearray(saved[:758])
    v6[:4] = b"C2R6"
    crc = 2166136261
    for byte in v6[8:]:
        crc = ((crc ^ byte) * 16777619) & 0xFFFFFFFF
    v6[4:8] = words(crc)
    files[b"/mods/c2r6_007.bin"] = bytes(v6)
    call("ext_proj_loaded", 7, 0)
    assert u.mem_read(params + 9 * 22, 1)[0] == 37
    assert u.mem_read(BUS, 4) == bytes([127, 127, 127, 0])

    # C2R5 prefix: KeyScale + 3x8 FX + 128 B plfo = 284 bytes
    legacy = bytearray(saved[:602])
    legacy[:4] = b"C2R5"
    legacy[16:20] = bytes([4, 2, 1, 0])
    crc = 2166136261
    for byte in legacy[8:]:
        crc = ((crc ^ byte) * 16777619) & 0xFFFFFFFF
    legacy[4:8] = words(crc)
    files[b"/mods/c2rk_006.bin"] = bytes(legacy)
    call("ext_proj_loaded", 6, 0)
    assert u.mem_read(HDR + 8, 4) == bytes([4, 2, 1, 0])
    assert u.mem_read(params + 9 * 22, 1)[0] == 64
    assert u.mem_read(plfo + 3, 1)[0] == 0
    assert u.mem_read(BUS, 4) == bytes([127, 127, 127, 0])
    print("PASS: C2R8 round trip; C2R7/C2R6/C2R5 import with default bus sends, truncation defaults")


if __name__ == "__main__":
    main()
