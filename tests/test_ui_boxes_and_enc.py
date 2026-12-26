"""Verify compiled ColdFire cpu1_ext.bin box text fit/centering (using real OS 1.54 fw_font5 widths),
cap-2x turn-velocity encoder acceleration, direction reversal, ARP non-double-division, push-to-turn,
the FX rack dashboard row-2 bus-send knobs E:1-8 / F:9-16 / G:IN + H:OUT backed by fx_bus_send[0..2],
full-frame pixel audit of the restyled FX rack views (sidebar/divider/readout pills) and the
KEYSCALE-green + MASHUP-purple LED claim hooks."""
from pathlib import Path
import re
import struct
import subprocess
import sys
import os

from unicorn import Uc, UC_ARCH_M68K, UC_MODE_BIG_ENDIAN, UC_HOOK_CODE
from unicorn.m68k_const import (
    UC_CPU_M68K_CFV4E,
    UC_M68K_REG_A7,
    UC_M68K_REG_D0,
    UC_M68K_REG_PC,
)

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build"
STOCK_DT154 = Path(os.environ.get("STOCK_DT154_SYX", "inputs/Digitakt_OS1.54.syx"))

sys.path.insert(0, os.environ.get("ELEKLOADER_DIR", "../elekloader"))
from elekloader import syx

BASE = 0x43700000
STACK = 0x4110FF00
STOP = 0x41100100
API = 0x41101000
HDR = 0x41101100
STATUS = 0x41101140
BYP = 0x41101180
CH_MAP = 0x411011A0
POLY_MASK = 0x411011B0
EVENT = 0x41101200
CTRL = 0x41101300
BUS = 0x41101400
STR_BASE = 0x41102000
BMP = 0x41104000
FAKE_PROJ = 0x41105000
FAKE_SET = 0x41105100
TRK_LVL_BASE = 0x41105200

FONT5_ADDR = 0x40200EBC
SEC3_BASE = 0x40000400
LIVE_MIDI_PARAMS = 0x421C9188
LIVE_MIDI_EN = 0x421C9564
FW_ACTIVE_TRK = 0x4197C6B4


def words(*v):
    return struct.pack(">" + "I" * len(v), *(x & 0xFFFFFFFF for x in v))


def read_cstr(u, addr, maxlen=64):
    raw = bytes(u.mem_read(addr, maxlen))
    return raw.split(b"\0", 1)[0].decode("ascii", errors="replace")


FMT_RE = re.compile(r"%(-?)(\d*)([sdcux%])")


def render_fmt(u, fmt, args):
    """Mini printf for the fw_textf audit: %s %d %c %u %x %% with optional -/width flags."""
    out, ai, i = [], 0, 0
    while i < len(fmt):
        if fmt[i] != "%":
            out.append(fmt[i])
            i += 1
            continue
        m = FMT_RE.match(fmt, i)
        if not m:
            out.append(fmt[i])
            i += 1
            continue
        flag, width, conv = m.groups()
        i = m.end()
        if conv == "%":
            out.append("%")
            continue
        a = args[ai] if ai < len(args) else 0
        ai += 1
        if conv == "s":
            s = read_cstr(u, a)
        elif conv == "c":
            s = chr(a & 0x7F) if a & 0xFF else ""
        elif conv == "x":
            s = format(a & 0xFFFFFFFF, "x")
        elif conv == "u":
            s = str(a & 0xFFFFFFFF)
        else:
            s = str(a - (1 << 32) if a >= (1 << 31) else a)
        if width:
            s = s.ljust(int(width)) if flag else s.rjust(int(width))
        out.append(s)
    return "".join(out)


def main():
    # Load real OS 1.54 fw_font5 header + width table
    fw = syx.Syx.load(STOCK_DT154)
    sec3 = fw.section(3)
    font_off = FONT5_ADDR - SEC3_BASE
    wtab_addr = struct.unpack(">I", sec3[font_off + 8 : font_off + 12])[0]
    wtab_off = wtab_addr - SEC3_BASE
    wtab = bytes(sec3[wtab_off : wtab_off + 256])

    def char_w(ch):
        v = struct.unpack(">b", bytes([wtab[ord(ch)]]))[0]
        return v if v >= 0 else 3

    def meas_w(s):
        return sum(char_w(c) for c in s) + len(s) - 1 if s else 0

    nm = subprocess.check_output(
        ["wsl", "-d", "Ubuntu", "--", "m68k-linux-gnu-nm", "-n", "cpu1_ext.elf"],
        cwd=BUILD,
        text=True,
    )
    sym = {name: int(a, 16) for a, _, name in (l.split() for l in nm.splitlines() if len(l.split()) == 3)}

    u = Uc(UC_ARCH_M68K, UC_MODE_BIG_ENDIAN)
    u.ctl_set_cpu_model(UC_CPU_M68K_CFV4E)
    u.mem_map(BASE, 0x80000)
    u.mem_map(0x40000000, 0x220000)
    u.mem_map(0x41100000, 0x10000)
    u.mem_map(0x41970000, 0x40000)
    u.mem_map(0x421C0000, 0x40000)
    u.mem_map(0x431B0000, 0x20000)
    u.mem_map(0x47BE0000, 0x10000)
    u.mem_map(0x4B580000, 0x10000)

    u.mem_write(BASE, (BUILD / "cpu1_ext.bin").read_bytes())
    # Copy real fw_font5 struct + width table
    u.mem_write(FONT5_ADDR, bytes(sec3[font_off : font_off + 24]))
    u.mem_write(wtab_addr, wtab)

    # Stub OS routines to rts / return 0
    for addr in (
        0x4005FFD4, 0x400609CE, 0x4006003C, 0x400603E0, 0x400608AC,
        0x40060392, 0x40060740, 0x4003197E, 0x40031EF6, 0x4009700A,
        0x40060932, 0x40060AD2, 0x40032200,          # PAN_ALT, VSLIDE, bandpass box
        0x400C1BCE, 0x400C19B2, 0x400C27A4, 0x400C2B88, 0x40028E1A,
        0x40001884, 0x400019B6, 0x400024C0, 0x400E6460,
        0x400084FE, 0x41100200,  # push_delta stub
        0x400C9B1C, 0x4001D8A8, 0x40014E70, 0x400EB542,
        0x40020DA6, 0x40015786, 0x40012B12, 0x4001289C,
        0x40020008, 0x400130C4, 0x40020DE2,
    ):
        u.mem_write(addr, bytes.fromhex("70004e75"))  # moveq #0,d0; rts
    for addr in (0x4001FDEE, 0x4001FD74, 0x40138882, 0x40014D86, 0x400D399C, 0x4001D5F2):
        u.mem_write(addr, bytes.fromhex("4e75"))      # rts (return value set in hook)

    # Capture draw calls for pixel audit
    frames = []
    fills = []
    texts = []
    trk_lvls = [64] * 8

    def hook_framerect(uc, pc, size, _):
        sp = uc.reg_read(UC_M68K_REG_A7)
        _, x0, y0, x1, y1, col = struct.unpack(">6i", uc.mem_read(sp + 4, 24))
        frames.append((x0, y0, x1, y1, col))

    def hook_fillrect(uc, pc, size, _):
        sp = uc.reg_read(UC_M68K_REG_A7)
        _, x0, y0, x1, y1, col = struct.unpack(">6i", uc.mem_read(sp + 4, 24))
        fills.append((x0, y0, x1, y1, col))

    def hook_textf(uc, pc, size, _):
        sp = uc.reg_read(UC_M68K_REG_A7)
        _, _, x, y, maxlen, fmt_ptr = struct.unpack(">iiiiii", uc.mem_read(sp + 4, 24))
        fmt = read_cstr(uc, fmt_ptr)
        args = list(struct.unpack(">6I", uc.mem_read(sp + 28, 24)))
        s = render_fmt(uc, fmt, args)
        if maxlen >= 0:
            s = s[:maxlen]
        texts.append((x, y, s, meas_w(s), maxlen))

    def hook_get_proj(uc, pc, size, _):
        uc.reg_write(UC_M68K_REG_D0, FAKE_PROJ)

    def hook_get_set(uc, pc, size, _):
        uc.reg_write(UC_M68K_REG_D0, FAKE_SET)

    def hook_get_lvl(uc, pc, size, _):
        sp = uc.reg_read(UC_M68K_REG_A7)
        t = struct.unpack(">i", uc.mem_read(sp + 8, 4))[0]
        uc.reg_write(UC_M68K_REG_D0, trk_lvls[t & 7] << 8)

    def hook_set_lvl(uc, pc, size, _):
        sp = uc.reg_read(UC_M68K_REG_A7)
        t, v88 = struct.unpack(">ii", uc.mem_read(sp + 8, 8))
        trk_lvls[t & 7] = v88 >> 8

    key_down_set = set()
    def hook_kd(uc, pc, size, _):
        sp = uc.reg_read(UC_M68K_REG_A7)
        k = struct.unpack(">i", uc.mem_read(sp + 4, 4))[0]
        uc.reg_write(UC_M68K_REG_D0, 1 if k in key_down_set else 0)

    uart_pkts = []
    def hook_uart(uc, pc, size, _):
        sp = uc.reg_read(UC_M68K_REG_A7)
        n, ptr = struct.unpack(">II", uc.mem_read(sp + 4, 8))
        if 0 < n <= 16:
            uart_pkts.append(bytes(uc.mem_read(ptr, n)))

    u.hook_add(UC_HOOK_CODE, hook_kd, None, begin=0x400D399C, end=0x400D399C)
    u.hook_add(UC_HOOK_CODE, hook_uart, None, begin=0x400024C0, end=0x400024C0)
    u.hook_add(UC_HOOK_CODE, hook_fillrect, None, begin=0x400C1BCE, end=0x400C1BCE)
    u.hook_add(UC_HOOK_CODE, hook_framerect, None, begin=0x400C19B2, end=0x400C19B2)
    u.hook_add(UC_HOOK_CODE, hook_textf, None, begin=0x400C27A4, end=0x400C27A4)
    u.hook_add(UC_HOOK_CODE, hook_get_proj, None, begin=0x40138882, end=0x40138882)
    u.hook_add(UC_HOOK_CODE, hook_get_set, None, begin=0x40014D86, end=0x40014D86)
    u.hook_add(UC_HOOK_CODE, hook_get_lvl, None, begin=0x4001FD74, end=0x4001FD74)
    u.hook_add(UC_HOOK_CODE, hook_set_lvl, None, begin=0x4001FDEE, end=0x4001FDEE)

    # Set up host API (C2R8 order: fx_bus_send inserted at slot 3; keep code-stub
    # addresses out of data slots — poly_ui_tick writes the enabled-mask byte).
    u.mem_write(BUS, bytes([127, 127, 127, 0]))
    u.mem_write(
        API,
        words(
            HDR, STATUS, BYP, BUS, 0x41100200, 0x41100200,
            0, 0, 0, CH_MAP, POLY_MASK, 0x41100200,
        ),
    )

    def call(name, *args):
        u.mem_write(STACK, words(STOP, *args))
        u.reg_write(UC_M68K_REG_A7, STACK)
        u.emu_start(sym[name], STOP, count=500000)
        assert u.reg_read(UC_M68K_REG_PC) == STOP, name
        return u.reg_read(UC_M68K_REG_D0)

    def put_str(s, slot=0):
        addr = STR_BASE + slot * 64
        u.mem_write(addr, s.encode("ascii") + b"\0")
        return addr

    def key(kid, flags=1):
        u.mem_write(EVENT, words(0, 0, 0, kid, flags))
        return call("ext_ui_key", 0, EVENT)

    def enc(knob, raw, pushed=0):
        u.mem_write(EVENT, words(0, 0, 0, knob, raw & 0xFFFFFFFF) + bytes([pushed, 0, 0, 0]))
        return call("ext_ui_enc", 0, EVENT)

    def tick(n=1):
        for _ in range(n):
            call("ext_ui_tick", CTRL)

    call("ext_ui_init", API)

    # =========================================================================
    # 1. BOX TEXT PIXEL AUDIT (real OS 1.54 fw_font5 width table)
    # =========================================================================
    dest_pairs = [
        ("MODL", "FUSE"), ("MODL", "BOOM"), ("MODL", "PIPE"), ("MODL", "SHARD"),
        ("UNIX", "1 SAW"), ("UNIX", "2 SAWS"), ("UNIX", "3 SAWS"),
        ("VOC1", "AW"), ("VOC2", "EE"), ("CONS", "SH"),
        ("TYPE", "MAJ"), ("TYPE", "MIN"), ("TYPE", "SUS2"), ("TYPE", "SUS4"),
        ("TYPE", "DIM"), ("TYPE", "AUG"), ("TYPE", "MAJ6"), ("TYPE", "MIN6"),
        ("TYPE", "MAJ7"), ("TYPE", "MIN7"), ("TYPE", "DOM7"), ("TYPE", "MMAJ7"),
        ("TYPE", "M7B5"), ("TYPE", "DIM7"), ("TYPE", "7SUS4"), ("TYPE", "ADD9"),
        ("TYPE", "MADD9"), ("TYPE", "MAJ9"), ("TYPE", "MIN9"), ("TYPE", "DOM9"),
        ("TYPE", "QUART"), ("TYPE", "FIFTH"), ("TYPE", "OCT"), ("TYPE", "UNI"),
        ("INV", "ROOT"), ("INV", "1ST"), ("INV", "2ND"), ("INV", "3RD"),
        ("SPRD", "CLOSE"), ("SPRD", "OPEN"), ("SPRD", "WIDE"), ("SPRD", "XWIDE"),
        ("ENGN", "WSHP"), ("ENGN", "2OPFM"), ("ENGN", "NOISE"), ("ENGN", "PRTCL"),
        ("ENGN", "BDRUM"), ("ENGN", "SNARE"), ("ENGN", "HIHAT"), ("ENGN", "GRAIN"),
        ("RNGE", "16'"), ("RNGE", "8'"), ("RNGE", "4'"), ("RNGE", "2'"),
        ("EXC", "BOW"), ("EXC", "HIT"), ("EXC", "NOIS"), ("EXC", "PLCK"),
        ("TONE", "0"), ("ALGO", "ALG1"), ("ALGO", "ALG8"),
        ("TABL", "RSAW"), ("TBL2", "SAME"), ("TABL", "CHIM"), ("TABL", "JMX4"),
        ("VOIC", "KICK"), ("VOIC", "SNAR"), ("VOIC", "HATS"), ("ALGO", "ALG3"),
        ("QNT", "FREE"), ("QNT", "ET"), ("QNT", "JI"),
        ("RATI", "1/4"), ("RATI", "7/4"), ("MODE", "BOTH"), ("GATE", "VCA"),
        ("SRC", "SELF"), ("SRC", "PAIR"), ("SRC", "HLFO"), ("INTV", "4th"),
        ("INTV", "5th"), ("LOGC", "S&H"),
        ("---", "OFF"), ("TRK", "PTCH"), ("FLT", "FREQ"), ("FLT", "RESO"),
        ("FLT", "FENV"), ("AMP", "OVER"), ("SYN", "CHRW"), ("SYN", "MORP"),
        ("SYN", "RT A"),
    ]
    for grp, val in dest_pairs:
        for col in (0, 3):
            frames.clear()
            texts.clear()
            call("ui_draw_oem_dest_box", BMP, col, put_str(grp, 0), put_str(val, 1), 0)
            assert len(frames) == 1
            x0, y0, x1, y1, _ = frames[0]
            if col == 0:
                assert x0 >= 23, f"col 0 box collides with sidebar: x0={x0}"
            assert x1 <= 127
            assert len(texts) == 2
            for tx, ty, s, w, _ in texts:
                tr = tx + w - 1
                assert tx >= x0 + 2, f"dest {grp}/{val} col={col}: '{s}' left margin <1px (tx={tx}, x0={x0})"
                assert tr <= x1 - 2, f"dest {grp}/{val} col={col}: '{s}' right margin <1px (tr={tr}, x1={x1})"
                left_pad = tx - (x0 + 1)
                right_pad = (x1 - 1) - tr
                assert abs(left_pad - right_pad) <= 1, (
                    f"dest {grp}/{val} col={col}: '{s}' off-center pad=({left_pad},{right_pad})"
                )
    print(f"PASS: ui_draw_oem_dest_box ({len(dest_pairs)} pairs x 2 cols) fit >=1px margin & centered <=1px")

    # Sidebar tags (all 21 engines + page tags)
    sidebar_tags = [
        "MIDI", "SOPH", "MSIN", "MNOI", "MSAW", "MPLS", "MENS", "MVO",
        "PSIN", "CHRD", "OB-1", "MACR", "101", "STRG", "DTFM", "DWAV",
        "ZIBN", "UNDR", "VLNS", "LYRA", "KSCL", "FLTR", "AMP", "LFO1",
        "LFO2", "1-8", "9-16",
    ]
    for trk_lbl in ("T9", "T10", "T16", "MIX"):
        for tag in sidebar_tags:
            texts.clear()
            call("ui_stock_sidebar", BMP, put_str(trk_lbl, 0), put_str(tag, 1), 1, 2, 100, 0)
            for tx, ty, s, w, _ in texts:
                tr = tx + w - 1
                assert tx >= 1 and tr < 21, f"sidebar {trk_lbl}/{tag}: '{s}' [{tx}..{tr}] bleeds past divider x=21"
                if s == trk_lbl:
                    assert abs((tx - 1) - (19 - tr)) <= 1, f"sidebar badge '{s}' off-center"
    print(f"PASS: ui_stock_sidebar ({len(sidebar_tags)} tags x 4 labels) strictly inside x<21")

    # ui_knob_cell mode boxes
    fx_modes = [
        "ON", "OFF", "BYP", "ROOM", "HALL", "PLAT", "SPRG", "SWEL", "SWRL",
        "NEBU", "VOWL", "SHIM", "TAPE", "NLIN", "REFL", "DRIV", "WARM",
        "FUZZ", "WAIL", "DUBL", "VIBR", "PHAS", "TREM", "PTCH", "SHRD",
        "SEQ", "GLID", "MIST", "DRON", "RAKE", "CHOP", "STUT", "ARP",
        "PATN", "WARP", "REV", "DLY", "GRAB", "ENV", "STRC", "PFB",
        "SERI", "DULX", "DUAL", "MAJ", "MIN", "MEL", "HARM", "DBL",
        "LYD", "MPNT", "FWD", "ALT", "BNKA", "BNKB", "WOB", "SHF",
        "FLN", "PAN", "WID", "23",
    ]
    for m in fx_modes:
        for col in (0, 3):
            frames.clear()
            texts.clear()
            call("ui_knob_cell", BMP, col, put_str("TYPE", 0), put_str(m, 1), 0, -1, 1, 1)
            x0, y0, x1, y1, _ = frames[0]
            # Mode value text is inside the box (y == y0 + 4)
            box_txt = [t for t in texts if t[1] == y0 + 4]
            assert len(box_txt) == 1
            tx, ty, s, w, _ = box_txt[0]
            tr = tx + w - 1
            assert tx >= x0 + 2 and tr <= x1 - 2, f"ui_knob_cell '{m}' [{tx}..{tr}] vs [{x0}..{x1}]"
            assert abs((tx - (x0 + 1)) - ((x1 - 1) - tr)) <= 1, f"ui_knob_cell '{m}' off-center"
    print(f"PASS: ui_knob_cell ({len(fx_modes)} mode boxes) fit >=1px margin & centered <=1px")

    # ui_chain_node normal & overload
    chain_names = ["1TONE", "2HALO", "3PRSM", "4SWRM", "4TIDE", "4TRID", "4REEL", "4HORD", "4DJF", "4G-EQ", "4SMAX", "1-"]
    for nm_s in chain_names:
        for ovl in (0, 1):
            frames.clear()
            texts.clear()
            call("ui_chain_node", BMP, 0, 28, 43, 52, put_str(nm_s, 0), 1, 0, 0, 0, ovl)
            x0, y0, x1, y1, _ = frames[0]
            main_t = texts[0]
            tx, ty, s, w, _ = main_t
            tr = tx + w - 1
            right_lim = (x1 - 6) if ovl else (x1 - 2)
            assert tx >= x0 + 2 and tr <= right_lim, f"chain '{nm_s}' ovl={ovl}: '{s}' [{tx}..{tr}] lim={right_lim}"
    print(f"PASS: ui_chain_node ({len(chain_names)} labels, normal & ovl) fit cleanly")

    # ui_stock_knob & ui_stock_label long strings
    for s_val in ("LFO 59", "ENV 59", "-2P 127", "+100.0", "-100.0", "+36st", "100%", "123ms", "SWEEP"):
        texts.clear()
        call("ui_stock_label", BMP, 0, put_str("LBL", 0), put_str(s_val, 1), 1, 0)
        tx, ty, s, w, _ = texts[0]
        assert tx >= 22 and (tx + w - 1) <= 44, f"stock label col0 '{s_val}' -> '{s}' [{tx}..{tx+w-1}]"
    print("PASS: ui_stock_label col0 clips/compacts strictly to [22..44] (never crosses x=21)")

    # =========================================================================
    # 2. ENCODER TURN SPEED, DIRECTION REVERSAL, ARP, AND PUSH-TO-TURN
    # =========================================================================
    g_view = sym["g_view"]
    g_sel_slot = sym["g_sel_slot"]
    g_plg_params = sym["g_plg_params"]
    g_arp_ui = sym["g_arp_ui"]
    FX_PARAMS_N = 22
    FX_HALO = 2
    FX_TONEFX = 1

    def reset_enc_state():
        # Zero all encoder states cleanly (struct ui_enc_state = 6 B -> 8 * 6 = 48 B)
        for name in ("g_enc_st", "g_arp_enc", "g_lvl_st", "g_fx_push_mask", "g_fx_push_turned"):
            size = 48 if name in ("g_enc_st", "g_arp_enc") else (6 if name == "g_lvl_st" else 1)
            u.mem_write(sym[name], bytes(size))

    # Helper: simulate turning `knob` by `detents` (4 raw counts = 1 detent, raw = +-1 per msg)
    def spin_fx(knob, detents, ticks_per_detent, direction=1):
        for _ in range(detents):
            for _ in range(4):
                enc(knob, direction)
            if ticks_per_detent > 0:
                tick(ticks_per_detent)

    def spin_fx_fast(knob, detents, det_per_tick=2, direction=1):
        sent = 0
        while sent < detents:
            burst = min(det_per_tick, detents - sent)
            for _ in range(burst * 4):
                enc(knob, direction)
            sent += burst
            tick(1)

    # 2a. SYN2 Slot A (FX_HALO in slot 1: UI knob A=PRE -> p[1] kdef=20, knob B=DECY -> p[0] kdef=50)
    u.mem_write(g_view, b"\x02")
    u.mem_write(g_sel_slot, b"\x01")  # slot 1 = FX_HALO
    halo_p0 = g_plg_params + FX_HALO * FX_PARAMS_N + 1  # PRE = p[1] on knob 1 (A)
    halo_decy = g_plg_params + FX_HALO * FX_PARAMS_N + 0  # DECY = p[0] on knob 2 (B)

    # Slow 1-detent clicks (200 ms = 6 ticks apart) -> EXACT +1 per detent!
    reset_enc_state()
    u.mem_write(halo_p0, bytes([20]))
    for i in range(6):
        spin_fx(1, 1, 6, +1)
        got = u.mem_read(halo_p0, 1)[0]
        assert got == 21 + i, f"slow detent {i+1}: expected {21+i}, got {got}"
    slow_delta = u.mem_read(halo_p0, 1)[0] - 20

    # Moderate 12 det/s turn (2 ticks between detents) -> still STRICT 1:1, +24 total
    reset_enc_state()
    u.mem_write(halo_p0, bytes([0]))
    spin_fx(1, 24, 2, +1)
    mod_val = u.mem_read(halo_p0, 1)[0]
    assert mod_val == 24, f"moderate 12det/s turn must stay 1:1, got {mod_val}/24"

    # Fast 24-detent burst (~60 det/s = 2 det/tick) -> cap-2x accel curve gives ~+43 (never > +48)
    reset_enc_state()
    u.mem_write(halo_p0, bytes([0]))
    spin_fx_fast(1, 24, det_per_tick=2, direction=+1)
    fast_val = u.mem_read(halo_p0, 1)[0]
    assert 24 < fast_val <= 48, f"fast spin must beat 1:1 (24) but never exceed cap-2x (48), got {fast_val}"
    assert 40 <= fast_val <= 46, f"expected ~43 for a 60det/s burst on the cap-2x curve, got {fast_val}"

    # Immediate direction reversal after fast spin -> zero overshoot, velocity resets
    spin_fx(1, 1, 0, -1)
    rev_val = u.mem_read(halo_p0, 1)[0]
    assert rev_val == fast_val - 1, f"reversal expected {fast_val - 1}, got {rev_val}"

    # Push-and-turn on Slot A (must step +8 per detent and NOT reset to kdef[1]=20!)
    reset_enc_state()
    u.mem_write(halo_p0, bytes([10]))
    assert key(40, 1) == 1  # KEY_PUSH_A down
    spin_fx(1, 2, 0, +1)
    assert u.mem_read(halo_p0, 1)[0] == 26, f"push+turn 2 detents expected 26, got {u.mem_read(halo_p0, 1)[0]}"
    assert key(40, 0) == 1  # KEY_PUSH_A up
    assert u.mem_read(halo_p0, 1)[0] == 26, "push+turn release wrongly reset param to default!"

    # Pure push-click without turning DOES reset PRE to kdef[1]=20; knob B click resets DECY to kdef[0]=50
    assert key(40, 1) == 1
    assert key(40, 0) == 1
    assert u.mem_read(halo_p0, 1)[0] == 20, f"pure push click A expected PRE kdef=20, got {u.mem_read(halo_p0, 1)[0]}"
    u.mem_write(halo_decy, bytes([12]))
    assert key(41, 1) == 1
    assert key(41, 0) == 1
    assert u.mem_read(halo_decy, 1)[0] == 50, f"pure push click B expected DECY kdef=50, got {u.mem_read(halo_decy, 1)[0]}"
    print(f"PASS: SYN2 HALO Slot A PRE/DECY slow=+{slow_delta}/6det, moderate24={mod_val} (1:1), fast24={fast_val} (cap-2x), rev={rev_val}, push+turn=26, click=20/50")

    # 2b. SYN2 Slot A FX_TONEFX CMD (knob 8, discrete 3-mode)
    u.mem_write(g_view, b"\x02")
    u.mem_write(g_sel_slot, b"\x00")  # slot 0 = FX_TONEFX
    tfx_cmd = g_plg_params + FX_TONEFX * FX_PARAMS_N + 10
    reset_enc_state()
    u.mem_write(tfx_cmd, bytes([21]))  # mode 0
    spin_fx(8, 2, 1, +1)
    assert (u.mem_read(tfx_cmd, 1)[0] * 3) >> 7 == 1
    spin_fx(8, 2, 1, +1)
    assert (u.mem_read(tfx_cmd, 1)[0] * 3) >> 7 == 2
    spin_fx(8, 2, 1, +1)
    assert (u.mem_read(tfx_cmd, 1)[0] * 3) >> 7 == 2
    print("PASS: SYN2 Tone-FX CMD discrete 3-mode stepping")

    # 2c. SYN2 Slot B (FX_HALO): TYPE (knob 1, discrete) & BOST (knob 2, continuous accel)
    u.mem_write(g_view, b"\x03")
    u.mem_write(g_sel_slot, b"\x01")
    halo_type = g_plg_params + FX_HALO * FX_PARAMS_N + 16
    halo_bost = g_plg_params + FX_HALO * FX_PARAMS_N + 11
    reset_enc_state()
    u.mem_write(halo_type, bytes([0]))
    u.mem_write(halo_bost, bytes([0]))
    spin_fx(1, 2, 1, +1)
    assert u.mem_read(halo_type, 1)[0] == 1
    spin_fx_fast(2, 24, det_per_tick=2, direction=+1)
    bost_fast = u.mem_read(halo_bost, 1)[0]
    assert 24 < bost_fast <= 48 and 40 <= bost_fast <= 46, f"Slot B BOST fast spin expected ~43 (cap-2x), got {bost_fast}"
    print(f"PASS: SYN2 HALO Slot B discrete TYPE=1, continuous BOST fast24={bost_fast}")

    # 2d. SYN2 FX Rack overview (g_view = 1): A:FX discrete, B:MIX continuous accel
    u.mem_write(g_view, b"\x01")
    u.mem_write(g_sel_slot, b"\x01")
    u.mem_write(HDR + 16 + 1, bytes([0]))  # slot_mix[1] = 0
    reset_enc_state()
    spin_fx_fast(2, 24, det_per_tick=2, direction=+1)
    mix_fast = u.mem_read(HDR + 16 + 1, 1)[0]
    assert 24 < mix_fast <= 48 and 40 <= mix_fast <= 46, f"Rack B:MIX fast spin expected ~43 (cap-2x), got {mix_fast}"
    print(f"PASS: SYN2 Rack overview B:MIX fast24={mix_fast}")

    # 2d2. FX Rack dashboard Row 2 bus sends E:1-8 / F:9-16 / G:IN backed by fx_bus_send[0..2]
    # (continuous accel like MIX/WET, clamped 0..127; H:OUT boost stays ±dB + clamps too)
    u.mem_write(BUS, bytes([64, 64, 64, 0]))

    # Slow single-detent clicks -> EXACT +1 per detent on all three bus knobs (not discs)
    for k, idx in ((5, 0), (6, 1), (7, 2)):
        u.mem_write(BUS + idx, bytes([40]))
        reset_enc_state()
        for i in range(6):
            spin_fx(k, 1, 6, +1)
            got = u.mem_read(BUS + idx, 1)[0]
            assert got == 41 + i, f"bus knob {k} slow detent {i+1}: expected {41+i}, got {got}"

    # Fast 24-detent burst (~60 det/s) -> cap-2x accel ~+43 on each bus knob (never > +48)
    fast_vals = []
    for k, idx in ((5, 0), (6, 1), (7, 2)):
        u.mem_write(BUS + idx, bytes([0]))
        reset_enc_state()
        spin_fx_fast(k, 24, det_per_tick=2, direction=+1)
        v = u.mem_read(BUS + idx, 1)[0]
        assert 24 < v <= 48 and 40 <= v <= 46, f"bus knob {k} fast spin expected ~43 (cap-2x), got {v}"
        fast_vals.append(v)

    # Immediate direction reversal after a fast spin -> exactly -1, zero overshoot
    for k, idx in ((5, 0), (6, 1), (7, 2)):
        v = u.mem_read(BUS + idx, 1)[0]
        spin_fx(k, 1, 0, -1)
        assert u.mem_read(BUS + idx, 1)[0] == v - 1, f"bus knob {k} reversal must step exactly -1"

    # Bounds: pinned at 0 and 127, never wraps; row-2 knobs must NOT touch slot order (moved to FUNC+ARP)
    u.mem_write(HDR + 20, bytes([0, 1, 2, 3]))
    for k, idx in ((5, 0), (6, 1), (7, 2)):
        u.mem_write(BUS + idx, bytes([0]))
        reset_enc_state()
        spin_fx(k, 4, 3, -1)
        assert u.mem_read(BUS + idx, 1)[0] == 0, f"bus knob {k} underflow below 0!"
        u.mem_write(BUS + idx, bytes([110]))
        reset_enc_state()
        spin_fx_fast(k, 24, det_per_tick=2, direction=+1)
        assert u.mem_read(BUS + idx, 1)[0] == 127, f"bus knob {k} fast-up must clamp at 127, got {u.mem_read(BUS+idx,1)[0]}"
        spin_fx(k, 4, 3, +1)
        assert u.mem_read(BUS + idx, 1)[0] == 127, f"bus knob {k} must stay pinned at 127"
    assert bytes(u.mem_read(HDR + 20, 4)) == bytes([0, 1, 2, 3]), "row-2 bus knobs leaked into slot order!"

    # H:OUT boost still ±dB continuous and clamped (64 = unity)
    u.mem_write(HDR + 2, bytes([64]))
    reset_enc_state()
    spin_fx(8, 5, 5, -1)
    assert u.mem_read(HDR + 2, 1)[0] == 59, f"H:OUT slow down expected 59, got {u.mem_read(HDR+2,1)[0]}"
    u.mem_write(HDR + 2, bytes([20]))
    reset_enc_state()
    spin_fx_fast(8, 24, det_per_tick=2, direction=-1)
    assert u.mem_read(HDR + 2, 1)[0] == 0, "H:OUT must clamp at 0"

    # Live top-ribbon readout follows the last-touched bus knob
    frames.clear()
    fills.clear()
    texts.clear()
    spin_fx(6, 1, 4, +1)  # touch F:9-16
    call("ext_ui_draw", BMP, CTRL)
    rib = [t for t in texts if t[1] == 57]
    assert rib and rib[0][2].startswith("9-16:"), f"ribbon did not follow F bus knob: {rib}"
    print(f"PASS: Rack row2 bus sends E/F/G slow=+1:1, fast cap-2x={fast_vals}, bounds pinned, "
          f"H:OUT intact, ribbon follows bus knob")

    # 2e. Mixer 1-8 (g_view = 5): continuous accel via FW_SET_TRK_LVL
    u.mem_write(g_view, b"\x05")
    trk_lvls[0] = 0
    reset_enc_state()
    spin_fx_fast(1, 24, det_per_tick=2, direction=+1)
    assert 24 < trk_lvls[0] <= 48 and 40 <= trk_lvls[0] <= 46, f"Mixer 1-8 fast spin expected ~43 (cap-2x), got {trk_lvls[0]}"
    print(f"PASS: Mixer 1-8 fast24={trk_lvls[0]}")

    # 2f. ARP (g_view = 4): NO double-division! Slow GATE click = +1, MODE discrete every 2 detents
    u.mem_write(g_view, b"\x04")
    reset_enc_state()
    u.mem_write(g_arp_ui, bytes([0, 3, 1, 16, 40, 0]))  # mode=0, gate=40
    spin_fx(5, 1, 6, +1)
    assert u.mem_read(g_arp_ui + 4, 1)[0] == 41, f"ARP GATE slow click expected 41, got {u.mem_read(g_arp_ui + 4, 1)[0]}"
    spin_fx(1, 2, 1, +1)
    assert u.mem_read(g_arp_ui, 1)[0] == 1, f"ARP MODE 2 detents expected 1, got {u.mem_read(g_arp_ui, 1)[0]}"
    u.mem_write(g_arp_ui + 4, bytes([0]))
    spin_fx_fast(5, 24, det_per_tick=2, direction=+1)
    gate_fast = u.mem_read(g_arp_ui + 4, 1)[0]
    assert 24 < gate_fast <= 48 and 40 <= gate_fast <= 46, f"ARP GATE fast spin expected ~43 (cap-2x), got {gate_fast}"
    print(f"PASS: ARP GATE slow=+1, MODE 2det=+1, GATE fast24={gate_fast}")

    # 2g. Tracks 9-16 (g_view = 0, poly_ui_enc): FLTR FREQ (knob 5) accelerates smoothly
    # No scene held during Tracks 9-16 FLTR test
    u.mem_write(0x431B8008, words(-1))
    u.mem_write(g_view, b"\x00")
    u.mem_write(FW_ACTIVE_TRK, words(8))  # track 9 (mt=0)
    u.mem_write(sym["g_cur_page"], b"\x11")  # page 17 = FLTR
    # Set bank=127, prog=1 (SOPHIE) in LIVE_MIDI_PARAMS(0)
    lp0 = LIVE_MIDI_PARAMS
    u.mem_write(lp0 + 18 * 2, struct.pack(">h", 127 << 8))
    u.mem_write(lp0 + 19 * 2, struct.pack(">h", 1 << 8))
    u.mem_write(lp0 + (25 + 5) * 2, struct.pack(">h", 0))  # VAL6 = FREQ = 0
    reset_enc_state()
    spin_fx_fast(5, 24, det_per_tick=2, direction=+1)
    freq_fast = struct.unpack(">h", u.mem_read(lp0 + (25 + 5) * 2, 2))[0] >> 8
    assert 24 < freq_fast <= 48 and 40 <= freq_fast <= 46, f"Poly FLTR FREQ fast spin expected ~43 (cap-2x), got {freq_fast}"
    print(f"PASS: Tracks 9-16 FLTR FREQ fast24={freq_fast}")

    # =========================================================================
    # 3. KEYSCALE PICKER MODAL PRIORITY & ENGINE SWITCHING REGRESSION
    # =========================================================================
    g_picker_open = sym["g_picker_open"]
    g_picker_tab = sym["g_picker_tab"]
    g_picker_row = sym["g_picker_row"]
    g_keyscale = sym["g_keyscale"]
    g_ks_cursor = sym["g_ks_cursor"]
    g_pf = sym["g_pf"]
    g_pa_over = sym["g_pa_over"]
    lp1 = LIVE_MIDI_PARAMS + 106

    u.mem_write(g_view, b"\x00")
    u.mem_write(FW_ACTIVE_TRK, words(8))  # track 9 (mt=0)
    u.mem_write(lp0 + 18 * 2, struct.pack(">h", 127 << 8))
    u.mem_write(lp0 + 19 * 2, struct.pack(">h", 20 << 8))  # KEYSCALE
    u.mem_write(lp1 + 18 * 2, struct.pack(">h", 127 << 8))
    u.mem_write(lp1 + 19 * 2, struct.pack(">h", 1 << 8))   # valid synth target (mt=1)
    u.mem_write(g_picker_open, b"\x01")
    u.mem_write(g_picker_tab, b"\x00")
    u.mem_write(g_picker_row, b"\x01")
    u.mem_write(g_ks_cursor, b"\x08")
    u.mem_write(g_keyscale + 0, b"\x01")  # enabled = 1
    u.mem_write(g_keyscale + 2, b"\x00")  # targets = 0

    assert key(14, 1) == 1  # KEY_UP
    assert u.mem_read(g_picker_row, 1)[0] == 0, "picker UP did not move g_picker_row to 0"
    assert u.mem_read(g_ks_cursor, 1)[0] == 8, "picker UP leaked to g_ks_cursor"

    assert key(15, 1) == 1  # KEY_DOWN
    assert u.mem_read(g_picker_row, 1)[0] == 1, "picker DOWN did not move g_picker_row to 1"
    assert u.mem_read(g_ks_cursor, 1)[0] == 8, "picker DOWN leaked to g_ks_cursor"

    assert key(24, 3) == 1  # FUNC + TRIG1 while picker open
    assert u.mem_read(g_keyscale + 2, 1)[0] == 0, "FUNC+TRIG1 leaked behind open picker"
    assert key(25, 3) == 1  # FUNC + TRIG2 (valid synth target) while picker open
    assert u.mem_read(g_keyscale + 2, 1)[0] == 0, "FUNC+TRIG2 leaked behind open picker"

    assert key(13, 1) == 1  # KEY_NO closes picker
    assert u.mem_read(g_picker_open, 1)[0] == 0
    assert key(17, 1) == 1  # KEY_RIGHT on KEYSCALE page advances target selection (cursor 8->9)
    assert u.mem_read(g_ks_cursor, 1)[0] == 9, "KEYSCALE page RIGHT did not advance g_ks_cursor"
    assert key(12, 1) == 1  # KEY_YES enables selected T10 (mt=1) target
    assert u.mem_read(g_keyscale + 2, 1)[0] == 0x02, "KEYSCALE YES did not enable T10"
    assert key(13, 1) == 1  # KEY_NO disables selected T10 target
    assert u.mem_read(g_keyscale + 2, 1)[0] == 0x00, "KEYSCALE NO did not disable T10"
    assert key(14, 1) == 1  # KEY_UP jumps to T1-T8 row (cursor 9->1 = T2)
    assert u.mem_read(g_ks_cursor, 1)[0] == 1, "KEYSCALE UP did not jump to T1-T8 row"

    # Switching directly from KEYSCALE (20) to synth (tab 1, row 0 = OB-1 = 10) initializes defaults
    u.mem_write(lp0 + (25 + 5) * 2, struct.pack(">h", 18 << 8))
    u.mem_write(g_pf + 1, bytes([99]))
    u.mem_write(g_pa_over + 0, bytes([77]))
    u.mem_write(g_picker_open, b"\x01")
    u.mem_write(g_picker_tab, b"\x01")
    u.mem_write(g_picker_row, b"\x00")
    assert key(12, 1) == 1  # KEY_YES
    assert u.mem_read(g_picker_open, 1)[0] == 0
    assert (struct.unpack(">h", u.mem_read(lp0 + 19 * 2, 2))[0] >> 8) == 10
    assert (struct.unpack(">h", u.mem_read(lp0 + (25 + 5) * 2, 2))[0] >> 8) == 112, "KEYSCALE->synth did not load def_val"
    assert u.mem_read(g_pf + 1, 1)[0] == 40, "KEYSCALE->synth did not reset g_pf[0][1]"
    assert u.mem_read(g_pa_over + 0, 1)[0] == 0, "KEYSCALE->synth did not reset g_pa_over[0]"

    # Switching KEYSCALE (20) -> MIDI OUT (0) clears g_keyscale[0].enabled immediately
    u.mem_write(g_picker_open, b"\x01")
    u.mem_write(g_picker_tab, b"\x00")
    u.mem_write(g_picker_row, b"\x01")  # KEYSCALE
    assert key(12, 1) == 1  # KEY_YES
    assert (struct.unpack(">h", u.mem_read(lp0 + 19 * 2, 2))[0] >> 8) == 20
    assert u.mem_read(g_keyscale + 0, 1)[0] == 1
    u.mem_write(g_picker_open, b"\x01")
    u.mem_write(g_picker_tab, b"\x00")
    u.mem_write(g_picker_row, b"\x00")  # MIDI OUT
    assert key(12, 1) == 1  # KEY_YES
    assert (struct.unpack(">h", u.mem_read(lp0 + 18 * 2, 2))[0] >> 8) == 0
    assert (struct.unpack(">h", u.mem_read(lp0 + 19 * 2, 2))[0] >> 8) == 0
    assert u.mem_read(g_keyscale + 0, 1)[0] == 0, "KEYSCALE->MIDI OUT did not clear g_keyscale[0].enabled"
    print("PASS: KEYSCALE picker modal priority & engine switching regression")

    # =========================================================================
    # 4. FULL-FRAME PIXEL AUDIT OF THE RESTYLED FX RACK VIEWS (views 1-3 + MASHUP 7)
    #    - every rect/text inside 0..127 / 0..63
    #    - slot edit views (2/3): sidebar divider x=21 never straddled by content
    #      (black background clears col=0 may span; colored/inverted elements may not)
    # =========================================================================
    def audit_frame(view_id, slot_view=False):
        for tag, prims in (("fill", fills), ("frame", frames)):
            for x0, y0, x1, y1, col in prims:
                assert 0 <= x0 <= x1 <= 127 and 0 <= y0 <= y1 <= 63, \
                    f"view{view_id}: {tag} [{x0}..{x1}]x[{y0}..{y1}] outside screen"
                if slot_view and col != 0:
                    assert not (x0 < 21 and x1 > 21), \
                        f"view{view_id}: {tag} col={col} [{x0}..{x1}] straddles sidebar divider x=21"
        for tx, ty, s, w, _ in texts:
            tr = tx + w - 1
            assert tx >= 0 and tr <= 127 and 0 <= ty <= 63, \
                f"view{view_id}: text '{s}' [{tx}..{tr}]@y={ty} outside screen"
            if slot_view:
                assert not (tx < 21 and tr > 21), \
                    f"view{view_id}: text '{s}' [{tx}..{tr}] straddles sidebar divider x=21"

    def draw_and_audit(view, label):
        frames.clear()
        fills.clear()
        texts.clear()
        call("ext_ui_draw", BMP, CTRL)
        audit_frame(view, slot_view=view in (2, 3))
        if view != 7:
            assert len(texts) >= 3, f"{label} drew no readout text"

    u.mem_write(HDR, bytes(24))
    u.mem_write(HDR + 20, bytes([0, 1, 2, 3]))  # order = identity permutation
    u.mem_write(sym["g_sel_slot"], b"\x00")

    # View 1: rack overview with every plugin (and pairs) loaded -> chain labels + value pills
    u.mem_write(g_view, b"\x01")
    for pid in range(12):
        u.mem_write(HDR + 8, bytes([pid, (pid + 1) % 12, 0, 0]))
        u.mem_write(HDR + 12, bytes([0x01, 0x01, 0x00, 0x00]))  # slots 0+1 enabled
        draw_and_audit(1, f"rack pid={pid}")

    # View 1 dashboard row 2: E:"1-8" F:"9-16" G:"IN" H:"OUT" labels + % / dB values inside their columns
    for bus_vals, want_pct in ((b"\x00\x00\x00\x00", ("0%", "0%", "0%")),
                               (b"\x40\x60\x7f\x00", ("50%", "75%", "100%")),
                               (b"\x7f\x7f\x7f\x02", ("100%", "100%", "100%"))):
        u.mem_write(BUS, bus_vals)
        draw_and_audit(1, f"rack bus={bus_vals.hex()}")
        labels = sorted([t for t in texts if t[1] == 8], key=lambda t: t[0])
        values = sorted([t for t in texts if t[1] == 2], key=lambda t: t[0])
        assert [t[2] for t in labels] == ["1-8", "9-16", "IN", "OUT"], \
            f"bus={bus_vals.hex()} row2 labels wrong: {[t[2] for t in labels]}"
        assert len(values) == 4, f"bus={bus_vals.hex()} row2 values wrong: {[t[2] for t in values]}"
        for col, (tx, ty, s, w, _) in enumerate(values):
            tr = tx + w - 1
            assert tx >= col * 32 + 1 and tr <= col * 32 + 29, \
                f"bus={bus_vals.hex()} row2 value '{s}' col{col} [{tx}..{tr}] bleeds column"
        assert tuple(v[2] for v in values[:3]) == want_pct, \
            f"bus={bus_vals.hex()} percentages wrong: {[v[2] for v in values[:3]]}"
        assert values[3][2].endswith("dB"), f"H:OUT value not dB-formatted: {values[3][2]}"
    u.mem_write(BUS, bytes([127, 127, 127, 0]))

    # Views 2/3: slot edit pages for all 12 plugins at min/mid/max param values
    for pid in range(12):
        u.mem_write(HDR + 8, bytes([pid, 0, 0, 0]))
        u.mem_write(HDR + 12, bytes([0x01, 0, 0, 0]))
        plg = g_plg_params + pid * FX_PARAMS_N
        for pattern in (b"\x00" * FX_PARAMS_N, b"\x40" * FX_PARAMS_N, b"\x7f" * FX_PARAMS_N):
            u.mem_write(plg, pattern)
            for view in (2, 3):
                u.mem_write(g_view, bytes([view]))
                draw_and_audit(view, f"slot edit pid={pid} v={view}")

    # HALO walks 12 modes on page A (TIME/FDBK relabel + per-mode labels) - audit each
    u.mem_write(g_view, b"\x02")
    halo_plg = g_plg_params + FX_HALO * FX_PARAMS_N
    for mode in range(12):
        u.mem_write(halo_plg + 16, bytes([mode]))
        draw_and_audit(2, f"halo mode {mode}")

    # View 7: MASHUP overlay with held-key grid patterns
    u.mem_write(g_view, b"\x07")
    for keys in (0x0000, 0xFFFF, 0x5A3C):
        u.mem_write(HDR + 6, struct.pack(">H", keys))
        draw_and_audit(7, f"mashup keys={keys:#06x}")
    u.mem_write(HDR, bytes(24))
    u.mem_write(g_view, b"\x00")
    print("PASS: FX rack views 1-3 (all 12 plugins x 3 value patterns) + HALO 12 modes + MASHUP view 7: "
          "every rect/text on-screen, sidebar divider x=21 never straddled")

    # =========================================================================
    # 5. LED CLAIM HOOKS: MASHUP purple (KB/PG) + KEYSCALE green wash/trig highlight
    # =========================================================================
    FAKE_MGR = 0x4110FEED
    led_claims = []

    def hook_led_set(uc, pc, size, _):
        sp = uc.reg_read(UC_M68K_REG_A7)
        mgr, lid, mode, col = struct.unpack(">IIII", uc.mem_read(sp + 4, 16))
        led_claims.append((mgr, lid, mode, col))

    u.mem_write(0x40138E1C, bytes.fromhex("203c") + struct.pack(">I", FAKE_MGR) + bytes.fromhex("4e75"))
    u.mem_write(0x400084B6, bytes.fromhex("202f0004") + bytes.fromhex("4e75"))  # move.l 4(%sp),d0; rts (identity)
    u.mem_write(0x400083A0, bytes.fromhex("4e75"))                               # FW_LED_SET capture
    u.hook_add(UC_HOOK_CODE, hook_led_set, None, begin=0x400083A0, end=0x400083A0)
    for addr in (0x40036078, 0x4002949C, 0x40035734):  # stock QM/KB/PG updateLEDs -> rts
        u.mem_write(addr, bytes.fromhex("4e75"))

    pg_obj = 0x41106000
    u.mem_write(pg_obj + 0x74, words(0x41107000))  # patslot obj pointer
    u.mem_write(pg_obj + 0x80, words(0x41107100))  # controller obj pointer
    pg_state = {"trk": 8, "page": 0}
    trig_steps = set()

    def hook_pg_trk(uc, pc, size, _):
        uc.reg_write(UC_M68K_REG_D0, pg_state["trk"])

    def hook_pg_page(uc, pc, size, _):
        uc.reg_write(UC_M68K_REG_D0, pg_state["page"])

    def hook_patslot(uc, pc, size, _):
        uc.reg_write(UC_M68K_REG_D0, 0x41107000)

    def hook_trk_obj(uc, pc, size, _):
        uc.reg_write(UC_M68K_REG_D0, 0x41107200)

    def hook_step_trig(uc, pc, size, _):
        sp = uc.reg_read(UC_M68K_REG_A7)
        step = struct.unpack(">i", uc.mem_read(sp + 8, 4))[0]
        uc.reg_write(UC_M68K_REG_D0, 1 if step in trig_steps else 0)

    for addr, fn in ((0x4001D24E, hook_pg_trk), (0x4001D422, hook_pg_page), (0x40015786, hook_patslot),
                     (0x40012A02, hook_trk_obj), (0x400240EA, hook_step_trig)):
        u.mem_write(addr, bytes.fromhex("4e75"))
        u.hook_add(UC_HOOK_CODE, fn, None, begin=addr, end=addr)

    def expect_purple(held):
        return [(FAKE_MGR, t, 2, 26 if (held >> t) & 1 else 28) for t in range(16)]

    # MASHUP via shared hdr (ext_ui_init -> poly_ui_init -> rack_leds_set_hdr wiring):
    u.mem_write(HDR + 0, b"\x20")                       # RK_F_MASHUP
    u.mem_write(HDR + 6, struct.pack(">H", 0x0F0F))
    led_claims.clear()
    call("ext_kb_update_leds", 0, 0, 0)
    assert led_claims == expect_purple(0x0F0F), f"KB MASHUP purple claims wrong: {led_claims}"
    led_claims.clear()
    call("ext_pg_update_leds", pg_obj, 0, 0)
    assert led_claims == expect_purple(0x0F0F), f"PG MASHUP purple claims wrong: {led_claims}"

    # rack_leds_mashup() helper override drives the same renderer without hdr flag:
    u.mem_write(HDR + 0, bytes(1))
    u.mem_write(HDR + 6, bytes(2))
    call("rack_leds_mashup", 1, 0x00F0)
    led_claims.clear()
    call("ext_kb_update_leds", 0, 0, 0)
    assert led_claims == expect_purple(0x00F0), f"helper-driven MASHUP purple wrong: {led_claims}"
    call("rack_leds_mashup", 0, 0)

    # KEYSCALE yellow wash on KeyboardView while active track is an armed source MT:
    u.mem_write(FW_ACTIVE_TRK, words(8))       # track 9
    u.mem_write(g_keyscale + 0, b"\x01")       # mt0 enabled
    led_claims.clear()
    call("ext_kb_update_leds", 0, 0, 0)
    assert led_claims == [(FAKE_MGR, t, 2, 24) for t in range(16)], f"KB KEYSCALE yellow wash wrong: {led_claims}"

    # MASHUP outranks KEYSCALE when both are on:
    u.mem_write(HDR + 0, b"\x20")
    led_claims.clear()
    call("ext_kb_update_leds", 0, 0, 0)
    assert led_claims == expect_purple(0), f"MASHUP must outrank KEYSCALE on KB: {led_claims}"
    u.mem_write(HDR + 0, bytes(1))

    # PatternGridView: bright yellow on active trigs ONLY (empty steps left clear for Grid Rec):
    pg_state["page"] = 1
    trig_steps.clear()
    trig_steps.update((16, 19))
    led_claims.clear()
    call("ext_pg_update_leds", pg_obj, 0, 0)
    assert led_claims == [(FAKE_MGR, t, 2, 23) for t in (0, 3)], \
        f"PG KEYSCALE trig highlight wrong: {led_claims}"

    # Unarmed keyscale or audio track => no green claims; cleared mashup => no purple claims:
    u.mem_write(g_keyscale + 0, b"\x00")
    led_claims.clear()
    call("ext_pg_update_leds", pg_obj, 0, 0)
    call("ext_kb_update_leds", 0, 0, 0)
    assert not led_claims, f"unarmed track must claim no LEDs: {led_claims}"
    pg_state["trk"] = 3                        # audio track with stale enabled bit
    u.mem_write(g_keyscale + 0, b"\x01")
    led_claims.clear()
    call("ext_pg_update_leds", pg_obj, 0, 0)
    assert not led_claims, f"audio track must claim no LEDs: {led_claims}"
    u.mem_write(g_keyscale + 0, b"\x00")
    print("PASS: MASHUP purple (hdr + helper paths, KB+PG, precedence) & KEYSCALE green wash/trig highlight")

    # =========================================================================
    # 6. WAVE 8: Mixer real M badge + machine tags, MIDI+SONG rename, switch flash
    # =========================================================================
    muted_trks = {2}  # track 3 muted in Global Mute
    def hook_gmute(uc, pc, size, _):
        sp = uc.reg_read(UC_M68K_REG_A7)
        t = struct.unpack(">i", uc.mem_read(sp + 8, 4))[0]
        uc.reg_write(UC_M68K_REG_D0, 1 if t in muted_trks else 0)
    u.hook_add(UC_HOOK_CODE, hook_gmute, None, begin=0x4001D5F2, end=0x4001D5F2)
    frames.clear(); fills.clear(); texts.clear()
    u.mem_write(g_view, b"\x05")
    call("ext_ui_draw", BMP, CTRL)
    assert any(s == "M" and y in (3, 31) for _, y, s, _, _ in texts), f"muted strip missing M badge: {texts}"
    assert any("1SH" in s for _, _, s, _, _ in texts), f"mixer missing 3-char machine tag: {texts}"

    # MIDI + SONG opens g_view == 8 (rename), arrows pick preset, TRIG types, YES saves
    u.mem_write(g_view, b"\x00")
    u.mem_write(FW_ACTIVE_TRK, words(2))  # track 3
    key_down_set.add(2)
    try:
        assert key(5, 1) == 1, "MIDI+SONG must open rename"
        assert u.mem_read(g_view, 1) == b"\x08"
        assert key(5, 0x10) == 1, "MIDI+SONG release must be swallowed"
    finally:
        key_down_set.discard(2)
    # RIGHT moves pool 0 ("KICK") -> 1 ("SNAR")
    key(17, 1)  # AUTO(0) -> KICK(1)
    key(17, 1)  # KICK(1) -> SNAR(2)
    assert u.mem_read(sym["g_trk_names"] + 2 * 6, 6)[:1] == b"\x00", "unsaved rename must not persist"
    key(12, 1)  # YES saves "SNAR" to track 3
    assert u.mem_read(g_view, 1) == b"\x00"
    assert u.mem_read(sym["g_trk_names"] + 2 * 6, 6) == b"SNAR\x00\x00"
    assert u.mem_read(sym["g_flash_ttl"], 1)[0] > 0, "saving name should trigger flash"
    # Switch track -> 0, then back to 2 -> flash shows "SNAR" banner
    u.mem_write(FW_ACTIVE_TRK, words(0)); tick(2)
    u.mem_write(FW_ACTIVE_TRK, words(2)); tick(1)
    assert u.mem_read(sym["g_flash_ttl"], 1)[0] > 0, "switching to named track must flash"
    frames.clear(); fills.clear(); texts.clear()
    call("ext_ui_draw", BMP, CTRL)
    assert any("TRACK 3" in s for _, _, s, _, _ in texts), f"flash missing TRACK 3 header: {texts}"
    # Expire flash
    tick(16)
    assert u.mem_read(sym["g_flash_ttl"], 1)[0] == 0, "flash must expire"
    # Mixer top ribbon shows custom track name while turning knob C (track 3)
    u.mem_write(g_view, b"\x05")
    enc(3, 4)
    frames.clear(); fills.clear(); texts.clear()
    call("ext_ui_draw", BMP, CTRL)
    assert any("TRACK 3 SNAR:" in s for _, _, s, _, _ in texts), f"mixer ribbon missing custom name: {texts}"
    # FUNC + TRIG 3 inside Mixer toggles mute (swallows release)
    u.mem_write(sym["g_func_held"], b"\x01")
    assert key(24 + 2, 1) == 1
    assert key(24 + 2, 0x10) == 1
    u.mem_write(sym["g_func_held"], b"\x00")
    u.mem_write(g_view, b"\x00")
    # Also verify LEVEL knob works in Mixer AND adjusts slot_mix on SYN2 pages 2/3
    u.mem_write(g_view, b"\x05")
    assert enc(0, -4) == 1, "LEVEL knob must be handled in Mixer"
    u.mem_write(g_view, b"\x02")
    u.mem_write(sym["g_sel_slot"], b"\x01")
    u.mem_write(HDR + 16 + 1, b"\x40")
    assert enc(0, 4) == 1
    assert u.mem_read(HDR + 16 + 1, 1)[0] == 0x41, "LEVEL knob on SYN2 page 2 must adjust slot_mix"
    # Verify SYN2 open sets TRIG/SYN1/FLTR/AMP/LFO selector slots (19,20,22,23,24) to dim (1)
    u.mem_write(0x47BE01E2, b"\x01")
    u.mem_write(sym["g_was_syn2_open"], b"\x00")
    for grp in (4, 5, 6):
        u.mem_write(0x47BE01D0 + grp, b"\x00")
    tick(1)
    for led in (19, 20, 22, 23, 24):
        sel_v = (u.mem_read(0x47BE01D0 + (led >> 2), 1)[0] >> ((led & 3) * 2)) & 3
        assert sel_v == 1, f"SYN2 open LED {led} selector expected dim=1, got {sel_v}"
    u.mem_write(g_view, b"\x00")
    tick(1)
    # Also verify Rack Dashboard Knob D relabels dynamically (TONE->LIM, HALO->FRZ)
    u.mem_write(HDR + 8, bytes([1, 2, 3, 0]))
    u.mem_write(sym["g_sel_slot"], b"\x00")
    frames.clear(); fills.clear(); texts.clear()
    u.mem_write(g_view, b"\x01")
    call("ext_ui_draw", BMP, CTRL)
    assert any(s == "LIM" for _, _, s, _, _ in texts), f"TONE dashboard D should be LIM: {texts}"
    u.mem_write(sym["g_sel_slot"], b"\x01")
    frames.clear(); fills.clear(); texts.clear()
    call("ext_ui_draw", BMP, CTRL)
    assert any(s == "FRZ" for _, _, s, _, _ in texts), f"HALO dashboard D should be FRZ: {texts}"
    u.mem_write(g_view, b"\x00")
    print("PASS: Wave 8+10 mixer M badge + FUNC+TRIG mute + LEVEL + Rack D + rename + switch flash + yellow KSCL")

    # =========================================================================
    # 7. WAVE 11: Step-Chord editor (hold TRIG + ADD NOTE/ARP on T9-T16)
    # =========================================================================
    CHORD_BUF = 0x4110A000
    u.mem_write(CHORD_BUF, bytes(8 * 64 * 4))
    u.mem_write(API + 14 * 4, words(CHORD_BUF))  # step_chords slot in ext_host_api
    u.mem_write(FW_ACTIVE_TRK, words(8))         # Track 9 (mt=0)
    u.mem_write(g_view, b"\x00")
    key_down_set.add(24 + 0)                     # hold TRIG 1
    try:
        assert key(54, 1) == 1, "hold TRIG + ADD NOTE/ARP must open Step-Chord"
        assert u.mem_read(g_view, 1) == b"\x09"
        assert key(54, 0x10) == 1, "KEY_ARP release must be swallowed"
    finally:
        key_down_set.discard(24 + 0)
    # Note: pg_state["page"] == 1 from Section 5 -> hold TRIG 1 edits step 16 (page 2, step 1)!
    step_off = 16 * 4
    key(24 + 0, 1); key(24 + 0, 0x10)
    key(24 + 4, 1); key(24 + 4, 0x10)
    key(24 + 7, 1); key(24 + 7, 0x10)
    assert list(u.mem_read(CHORD_BUF + step_off, 4)) == [49, 53, 56, 0], f"bad triad: {list(u.mem_read(CHORD_BUF + step_off, 4))}"
    frames.clear(); fills.clear(); texts.clear()
    call("ext_ui_draw", BMP, CTRL)
    assert any("C3" in s for _, _, s, _, _ in texts) and any("3/4" in s for _, _, s, _, _ in texts), texts
    # Toggle E3 off, then NO restores original empty chord -> verify undo
    key(24 + 4, 1); key(24 + 4, 0x10)
    assert list(u.mem_read(CHORD_BUF + step_off, 4)) == [49, 56, 0, 0]
    key(13, 1)  # NO restores pre-edit empty chord & closes
    assert u.mem_read(g_view, 1) == b"\x00"
    assert list(u.mem_read(CHORD_BUF + step_off, 4)) == [0, 0, 0, 0]
    print("PASS: Wave 11 Step-Chord editor (page-aware entry, triad sort, draw, toggle, NO undo)")

    # =========================================================================
    # 8. WAVE 12: MIDI+SAVE PROJ Mixer, MIDI+T1..T4 retrigger, MASHUP 1/2 & 2/2
    # =========================================================================
    u.mem_write(g_view, b"\x00")
    u.mem_write(HDR, bytes(24))
    key_down_set.add(2)  # hold MIDI (KEY_TRK)
    try:
        # Verify mg_tick emits purple PAL_PRP_MD (28) to T1..T4 (LEDs 46..49) outside any mode
        u.mem_write(0x47BE01E2, b"\x01")
        uart_pkts.clear()
        tick(1)
        prp_t = {p[1] for p in uart_pkts if len(p) == 6 and p[0] == 0xB4 and p[2] == 28 and 46 <= p[1] <= 49}
        assert prp_t == {46, 47, 48, 49}, f"MIDI held must light T1-T4 purple (28), got {prp_t}"
        assert key(6, 1) == 1 and u.mem_read(g_view, 1) == b"\x05", "MIDI+SAVE PROJ must open Mixer"
        assert key(6, 0x10) == 1, "SAVE PROJ release must be swallowed"
        u.mem_write(g_view, b"\x00")
        assert key(49, 1) == 1, "MIDI+T1 must trigger mashup retrigger"
        assert u.mem_read(HDR, 1)[0] & 0x20, "RK_F_MASHUP must be set"
        assert struct.unpack(">H", u.mem_read(HDR + 6, 2))[0] == (1 << 9), "T1 default = 1/4 (bit 9)"
        assert key(49, 0x10) == 1, "T1 release must be swallowed"
        assert not (u.mem_read(HDR, 1)[0] & 0x20), "RK_F_MASHUP must clear on release"
    finally:
        key_down_set.discard(2)
    # Audit MASHUP 1/2 and 2/2 screens
    u.mem_write(g_view, b"\x07")
    u.mem_write(sym["g_mash_page"], b"\x00")
    frames.clear(); fills.clear(); texts.clear()
    call("ext_ui_draw", BMP, CTRL)
    assert any("MASHUP 1/2" in s for _, _, s, _, _ in texts), texts
    key(17, 1)  # RIGHT flips to 2/2
    assert u.mem_read(sym["g_mash_page"], 1) == b"\x01"
    frames.clear(); fills.clear(); texts.clear()
    call("ext_ui_draw", BMP, CTRL)
    assert any("MASHUP 2/2" in s for _, _, s, _, _ in texts), texts
    u.mem_write(g_view, b"\x00")
    u.mem_write(sym["g_mash_page"], b"\x00")
    # Verify FUNC+SYN1 picker draws distinct per-tab hero art for tabs 0..3
    u.mem_write(FW_ACTIVE_TRK, words(8))
    u.mem_write(g_picker_open, b"\x01")
    u.mem_write(g_picker_row, b"\x00")
    tab_sigs = set()
    for tab in range(4):
        u.mem_write(g_picker_tab, bytes([tab]))
        frames.clear(); fills.clear(); texts.clear()
        call("poly_ui_draw", BMP, CTRL)
        assert any(s in ("MIDI", "SYNT", "MNM", "PERC") for _, _, s, _, _ in texts), f"tab {tab}: {texts}"
        mid_sig = (
            tuple((x0, y0, x1, y1, c) for x0, y0, x1, y1, c in fills if x0 >= 23 and x1 <= 55 and y0 >= 24 and y1 <= 52),
            tuple((x0, y0, x1, y1, c) for x0, y0, x1, y1, c in frames if x0 >= 23 and x1 <= 55 and y0 >= 24 and y1 <= 52),
        )
        tab_sigs.add((tab, len(mid_sig[0]), len(mid_sig[1])))
    u.mem_write(g_picker_open, b"\x00")
    assert len({(nf, nr) for _, nf, nr in tab_sigs}) == 4, f"picker tab art not distinct: {tab_sigs}"
    print("PASS: Wave 12 MIDI+SAVE PROJ Mixer + MIDI+T1 retrigger + MASHUP 1/2 & 2/2 + 4-tab picker hero art")

    print("ALL BOX TEXT, ENCODER, FX VIEW PIXEL AUDIT & LED CLAIM TESTS PASSED!")


if __name__ == "__main__":
    main()
