#!/usr/bin/env python3
"""End-to-end build script for cpu2-rack v2.2 (OS 1.54 + Taktone TKDN6 CPU 2 Multi-Synth + 4-Slot Concurrent FX Rack + AMP+).

Steps:
1. Build & ColdFire-audit CPU 2 engine (12 synths + 4-Slot Concurrent FX Rack w/ permanent SDRAM banks).
2. Generate cpu1_ext/machines_ext.c, build & ColdFire-audit cpu1_ext.bin (@ 0x43500000, 0 B top-RAM!),
   and emit cpu1/ext_syms.h with exact fixed addresses.
3. Patch stock Digitone 1.43 section 7, append engine.bin, and pack cpu1/out/ext_payload.bin with
   TKDN6 slot + 0xAA framed secondary image + cpu1_ext.bin + 16-byte UIEX trailer.
4. Build custom 3-tab machine-pages + tiny resident cpu2-rack-2.2.elemod via WSL elekloader.sdk.build.
5. Link BaseStack + amp-dt-0.2-os1.54.elemod + cpu2-rack-2.2.elemod via elekloader.patch --converter taktone.
6. Convert via taktone-core/patch.py (injecting Digitone section 6 into TKDN6) into
   build/output/ and verify all invariants.
"""
import argparse
import json
import os
from pathlib import Path
import re
import struct
import subprocess
import sys

ROOT = Path(os.environ.get("CPU2_RACK_ROOT", Path(__file__).resolve().parent))
WSL_ROOT = subprocess.check_output(["wsl", "-d", "Ubuntu", "--", "wslpath", "-a", str(ROOT)], text=True).strip()
STOCK_DT154 = Path(os.environ.get("STOCK_DT154_SYX", "inputs/Digitakt_OS1.54.syx"))
STOCK_DN143 = Path(os.environ.get("STOCK_DN143_SYX", "inputs/Digitone_OS1.43.syx"))
ELEKLOADER_DIR = Path(os.environ.get("ELEKLOADER_DIR", "../elekloader"))
ELEKLOADER_PY = Path(os.environ.get("ELEKLOADER_PY", str(ELEKLOADER_DIR / ".venv" / "Scripts" / "python.exe")))
TAKTONE_CORE_DIR = Path(os.environ.get("TAKTONE_CORE_DIR", "../taktone/taktone-core"))
UV_EXE = Path(os.environ.get("UV_EXE", "uv"))
OUT_FW_DIR = Path(os.environ.get("OUT_FW_DIR", "build/output"))
FW_MODS = Path(os.environ.get("FW_MODS_DIR", "../telos_elemods/03_frameworks_and_flash_only"))
ST_MODS = Path(os.environ.get("ST_MODS_DIR", "../telos_elemods/01_telos_store_mods"))

sys.path.insert(0, str(TAKTONE_CORE_DIR / "internal"))
sys.path.insert(0, str(TAKTONE_CORE_DIR / "internal" / "tooling" / "elekloader-upstream"))
from audit_added_code import audit
from elekloader import syx


def run(cmd, cwd=None):
    print("+", " ".join(str(c) for c in cmd), flush=True)
    r = subprocess.run(cmd, cwd=cwd)
    if r.returncode != 0:
        raise SystemExit(f"Command failed with exit {r.returncode}: {cmd}")


def load_nm(elf_wsl_path):
    nm = subprocess.check_output(
        ["wsl", "-d", "Ubuntu", "--", "m68k-linux-gnu-nm", elf_wsl_path],
        text=True,
    )
    return {row.split()[2]: int(row.split()[0], 16) for row in nm.splitlines() if len(row.split()) == 3}


def build_cpu1_ext():
    print("\n=== Step 1a: Generate & Build CPU 1 Extended UI/Assets (@ 0x43500000) ===")
    src = (ROOT / "cpu1" / "machines.c").read_text(encoding="utf-8")
    inc = '#include "digitakt-mk1/core3.h"'
    src = src.replace("cm_src_shown(", "ext_cm_src_shown(")
    src = src.replace(
        inc,
        inc + '\n#include "../common/ext_api.h"\nextern int32_t ext_cm_src_shown(int32_t idx);',
        1,
    )
    src = src.replace(
        "#define DEF_ICON(nm, px) static const struct rack_bmp nm =",
        "#define DEF_ICON(nm, px) const struct rack_bmp nm =",
    )
    src = re.sub(r"^static const struct cm_ui(32)? (ui_\w+)", r"struct cm_ui\1 \2", src, flags=re.M)
    src = src.replace(".abi = cm_ui_v32,", ".abi = 0,")
    src = src.replace(".abi = cm_ui_v3,", ".abi = 0,")
    src = re.sub(r"^const struct cm_machine mach_\w+.*$", "", src, flags=re.M)
    (ROOT / "cpu1_ext" / "machines_ext.c").write_text(src, encoding="utf-8")

    run(["wsl", "-d", "Ubuntu", "--", "bash", f"{WSL_ROOT}/cpu1_ext/build_cpu1_ext.sh"])

    syms = load_nm(f"{WSL_ROOT}/build/cpu1_ext.elf")
    ext_bin = (ROOT / "build" / "cpu1_ext.bin").read_bytes()
    text_len = syms["EXT_TEXT_END"] - 0x43700000
    count, errors = audit(ext_bin[:text_len], 0x43700000)
    print(f"CPU 1 ext_ui ColdFire audit: {text_len} B ({count} insns), img={len(ext_bin)} B, errors={len(errors)}")
    if errors:
        for e in errors[:10]:
            print("  EXT AUDIT ERR:", e)
        raise SystemExit("cpu1_ext ColdFire ISA audit failed")
    assert syms["__ext_bss_end"] <= 0x43780000, f"cpu1_ext exceeds 512 KiB window: 0x{syms['__ext_bss_end']:08x}"

    # Auto-generate cpu1/ext_syms.h
    wanted = {
        "EXT_FN_UI_INIT":    "ext_ui_init",
        "EXT_FN_UI_TICK":    "ext_ui_tick",
        "EXT_FN_UI_KEY":     "ext_ui_key",
        "EXT_FN_UI_ENC":     "ext_ui_enc",
        "EXT_FN_UI_DRAW":    "ext_ui_draw",
        "EXT_FN_FS_READY":   "ext_fs_ready",
        "EXT_FN_PROJ_SAVED": "ext_proj_saved",
        "EXT_FN_PROJ_LOADED":"ext_proj_loaded",
        "EXT_FN_QM_LEDS":    "ext_qm_update_leds",
        "EXT_FN_KB_LEDS":    "ext_kb_update_leds",
        "EXT_FN_PG_LEDS":    "ext_pg_update_leds",
        "EXT_IC_SOPHIE": "ic_sophie", "EXT_UI_SOPHIE": "ui_sophie",
        "EXT_IC_SIN":    "ic_sin",    "EXT_UI_MSIN":   "ui_msin",
        "EXT_IC_NOIS":   "ic_nois",   "EXT_UI_MNOI":   "ui_mnoi",
        "EXT_IC_SAW":    "ic_saw",    "EXT_UI_MSAW":   "ui_msaw",
        "EXT_IC_PULS":   "ic_puls",   "EXT_UI_MPLS":   "ui_mpls",
        "EXT_IC_ENS":    "ic_ens",    "EXT_UI_MENS":   "ui_mens",
        "EXT_IC_VO":     "ic_vo",     "EXT_UI_MVO":    "ui_mvo",
        "EXT_IC_PSIN":   "ic_psin",   "EXT_UI_PSIN":   "ui_psin",
        "EXT_IC_MACR":   "ic_macr",   "EXT_UI_MACRO":  "ui_macro",
        "EXT_IC_CHRD":   "ic_chrd",   "EXT_UI_CHRD":   "ui_chrd",
        "EXT_IC_101":    "ic_101",    "EXT_UI_101":    "ui_101",
        "EXT_IC_OB1":    "ic_ob1",    "EXT_UI_OB1":    "ui_ob1",
        "EXT_IC_STRING": "ic_string", "EXT_UI_STRING": "ui_string",
        "EXT_IC_DTFM":   "ic_dtfm",   "EXT_UI_DTFM":   "ui_dtfm",
        "EXT_IC_DWAV":   "ic_dwav",   "EXT_UI_DWAV":   "ui_dwav",
        "EXT_IC_ZIBN":   "ic_zibn",   "EXT_UI_ZIBN":   "ui_zibn",
        "EXT_IC_UNDR":   "ic_undr",   "EXT_UI_UNDR":   "ui_undr",
        "EXT_IC_VLNS":   "ic_vlns",   "EXT_UI_VLNS":   "ui_vlns",
        "EXT_IC_LYRA":   "ic_lyra",   "EXT_UI_LYRA":   "ui_lyra",
    }
    lines = ["/* Auto-generated by build.py from build/cpu1_ext.elf — DO NOT EDIT */",
             "#ifndef CPU1_EXT_SYMS_H", "#define CPU1_EXT_SYMS_H"]
    for macro, sym in wanted.items():
        if sym not in syms:
            raise SystemExit(f"Missing symbol in cpu1_ext.elf: {sym}")
        lines.append(f"#define {macro:20s} 0x{syms[sym]:08X}u")
    lines.append("#endif\n")
    (ROOT / "cpu1" / "ext_syms.h").write_text("\n".join(lines), encoding="utf-8")
    print(f"Generated cpu1/ext_syms.h ({len(wanted)} symbols)")
    return ext_bin


def build_cpu2_and_pack_payload(cpu1_ext_bin):
    print("\n=== Step 1b: Build & Audit CPU 2 binary ===")
    run(["wsl", "-d", "Ubuntu", "--", "bash", f"{WSL_ROOT}/build_cpu2.sh"])

    syms = load_nm(f"{WSL_ROOT}/build/engine.elf")
    sec_init = syms["secondary_init"]
    sec_irq = syms["secondary_irq"]
    text_end = syms["ENGINE_TEXT_END"]
    img_end = syms["ENGINE_IMG_END"]
    engine = (ROOT / "build" / "engine.bin").read_bytes()

    text_len = text_end - 0x40020000
    count, errors = audit(engine[:text_len], 0x40020000)
    print(f"CPU 2 ColdFire audit: {text_len} B ({count} insns), errors={len(errors)}")
    if errors:
        for e in errors[:10]:
            print("  AUDIT ERR:", e)
        raise SystemExit("CPU 2 ColdFire ISA audit failed")

    # Patch stock Digitone 1.43 section 7 (loaded at 0x40000400)
    dn = syx.Syx.load(STOCK_DN143)
    s7 = bytearray(dn.section(7))
    SEC7_BASE = 0x40000400

    def patch_s7(addr, expected_hex, new_bytes):
        off = addr - SEC7_BASE
        exp = bytes.fromhex(expected_hex)
        got = bytes(s7[off:off + len(exp)])
        assert got == exp, f"Section 7 mismatch at 0x{addr:08x}: got {got.hex()}, want {exp.hex()}"
        assert len(new_bytes) == len(exp)
        s7[off:off + len(exp)] = new_bytes

    patch_s7(0x40000B7A, "4eb940000bfc", b"\x4e\xb9" + struct.pack(">I", sec_init))
    patch_s7(0x40000B80, "4eb940003890", b"\x4e\x71\x4e\x71\x4e\x71")
    off_8fa = 0x400008FA - SEC7_BASE
    s7[off_8fa:off_8fa + 6] = b"\x4e\xf9" + struct.pack(">I", sec_irq)

    target_off = 0x40020000 - SEC7_BASE
    assert len(s7) <= target_off, f"Stock section 7 ({len(s7)}) overlaps 0x40020000"
    s7.extend(bytes(target_off - len(s7)))
    s7.extend(engine)
    while len(s7) % 4:
        s7.append(0)

    framed_s7 = b"\xaa" + bytes(s7)
    sec_size = len(framed_s7)
    print(f"Patched Section 7 + CPU2 engine: {len(s7)} B (framed: {sec_size} B, img_end=0x{img_end:08x})")

    # Build ext_payload.bin:
    # +0x0000..+0x05DF (1504 B): TKDN6 placeholder
    # +0x05E0..+0x0FFF: zero padding to 0x1000
    # +0x1000..: 0xAA + patched s7 + 16 trailing zeros + pad16
    # +ui_off..: cpu1_ext.bin (4-byte aligned)
    # last 16 B: ["UIEX", ui_off, ui_len, 0]
    tkdn6 = b"TKDN6" + bytes(3) + struct.pack(">I", sec_size) + bytes(1504 - 12)
    head = bytearray(tkdn6 + bytes(0x1000 - len(tkdn6)) + framed_s7 + bytes(16))
    while len(head) % 16:
        head.append(0)
    ui_off = len(head)
    ui_data = bytearray(cpu1_ext_bin)
    while len(ui_data) % 4:
        ui_data.append(0)
    ui_len = len(ui_data)
    trailer = struct.pack(">4I", 0x55494558, ui_off, ui_len, 0)
    ext_payload = bytes(head) + bytes(ui_data) + trailer

    out_ep = ROOT / "cpu1" / "out" / "ext_payload.bin"
    out_ep.parent.mkdir(parents=True, exist_ok=True)
    out_ep.write_bytes(ext_payload)
    print(f"Wrote {out_ep} ({len(ext_payload)} B; cpu1_ext @ +0x{ui_off:x}, {ui_len} B)")
    return sec_size


def build_cpu1_elemod():
    print("\n=== Step 2a: Build custom 3-tab machine-pages-1.12-os1.54.elemod ===")
    run([
        "wsl", "-d", "Ubuntu", "--", "bash", "-c",
        f"PYTHONPATH={os.environ.get('ELEKLOADER_WSL_DIR', '')} python3 -m elekloader.sdk.build "
        f"{WSL_ROOT}/mp_custom --stock {os.environ.get('STOCK_DT154_WSL', '')} "
        f"--out {WSL_ROOT}/build"
    ])
    print("\n=== Step 2b: Build cpu2-rack-2.4.elemod via WSL elekloader.sdk.build ===")
    run([
        "wsl", "-d", "Ubuntu", "--", "bash", "-c",
        f"PYTHONPATH={os.environ.get('ELEKLOADER_WSL_DIR', '')} python3 -m elekloader.sdk.build "
        f"{WSL_ROOT}/cpu1 --stock {os.environ.get('STOCK_DT154_WSL', '')} "
        f"--out {WSL_ROOT}/build"
    ])
    elemod_path = ROOT / "build" / "cpu2-rack-2.4.elemod"
    assert elemod_path.is_file(), f"Missing built elemod: {elemod_path}"
    return elemod_path


def link_and_convert(elemod_path, expected_sec_size, *, splash=None, extra=None, no_direct_jump=False):
    print("\n=== Step 3: Link BaseStack + AMP+ + cpu2-rack 2.4 via elekloader.patch --converter taktone ===")
    suffix = ("_" + extra if extra else "") + ("_Splash" if splash else "")
    if no_direct_jump:
        suffix += "_NoDirectJump"
    out_dir = OUT_FW_DIR.with_name(OUT_FW_DIR.name + suffix)
    out_dir.mkdir(parents=True, exist_ok=True)
    combined = out_dir / "DT154_CPU2_Rack.syx"
    mods = [
        FW_MODS / "core-4.5-os1.54.elemod",
        ROOT / "build" / "machine-pages-1.12-os1.54.elemod",
        FW_MODS / "seq-events-dt-0.2-os1.54.elemod",
        FW_MODS / "taktone-scenes-1.0.1-os1.54.elemod",
        ST_MODS / "slide-trigs-1.0.0-digitakt-mk1-os1.54.elemod",
        ST_MODS / "amp-dt-0.2-os1.54.elemod",
        FW_MODS / "projlink-0.1-os1.54.elemod",
        ST_MODS / "dice-0.1.elemod",
        elemod_path,
    ]
    if not no_direct_jump:
        mods.insert(5, ST_MODS / "directjump-dt-1.0-os1.54.elemod")
    if splash:
        mods.append(splash)
    if extra == "FREQSEQ":
        mods.append(ST_MODS / "freqseq-0.6.elemod")
    elif extra == "DIGISLICER":
        mods.append(ROOT.parent / "telos_elemods/02_machine_pages_mods/digislicer-2.5-os1.54.elemod")
    cmd = [str(ELEKLOADER_PY), "-m", "elekloader.patch", "--stock", str(STOCK_DT154), "--converter", "taktone"]
    for m in mods:
        cmd += ["--mod", str(m)]
    cmd += ["--version", "RK54", "--out", str(combined)]
    run(cmd, cwd=ELEKLOADER_DIR)

    symbols = json.loads(combined.with_suffix(".syx.map.json").read_text(encoding="utf-8"))
    if int(symbols["sdk_alpha_machines_n"], 0) > 1:
        raise SystemExit("SDK alpha registry exceeds the custom machine-pages capacity")

    # Print CPU 1 top-RAM headroom!
    meta = json.loads((out_dir / "DT154_CPU2_Rack.syx.json").read_text(encoding="utf-8"))
    lay = meta["link"]["layout"]
    print(f"CPU 1 Top-RAM: used={lay['bss'][1]-lay['ddr'][0]} / {lay['ddr_size']} B, SPARE={lay['ddr_spare']} B!")

    print("\n=== Step 4: Convert via taktone-core (TKDN6 injection) ===")
    run([
        str(UV_EXE), "run", "--python", "3.12", "python", "patch.py",
        str(combined),
        "--digitakt", str(STOCK_DT154),
        "--digitone", str(STOCK_DN143),
        "--out", str(out_dir),
    ], cwd=TAKTONE_CORE_DIR)

    rep_path = out_dir / "conversion-report.json"
    rep = json.loads(rep_path.read_text(encoding="utf-8"))
    upd_syx = out_dir / "taktone-DT154_CPU2_Rack-update.syx"
    print("\n=== Conversion Report Verification ===")
    print(json.dumps({
        "status": rep.get("status"),
        "base_version": rep.get("base_version"),
        "conflicts": len(rep.get("conflicts", [])),
        "audit_errors": len(rep.get("instruction_audit", {}).get("errors", [])),
        "core_ram": rep.get("core_ram"),
        "dn_serial6_injected": rep.get("dn_serial6_injected"),
        "update_syx_bytes": upd_syx.stat().st_size,
        "headroom_below_2MiB": (2 * 1024 * 1024) - upd_syx.stat().st_size,
    }, indent=2))
    assert not rep.get("conflicts"), f"Taktone conflicts: {rep['conflicts']}"
    assert not rep.get("instruction_audit", {}).get("errors"), "Taktone audit errors!"
    inj = rep.get("dn_serial6_injected")
    assert inj and inj["secondary_bytes"] == expected_sec_size, f"TKDN6 mismatch: {inj} vs {expected_sec_size}"
    assert rep["core_ram"]["start"] == 0x47BE0000, f"core_ram moved from 0x47BE0000: {rep['core_ram']}"
    assert upd_syx.stat().st_size <= 2 * 1024 * 1024, "Update exceeds 2 MiB!"
    print("ALL BUILD, AMP+ COEXISTENCE, AND TKDN6 INVARIANTS PASSED!")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description="Build the RK54 firmware.")
    parser.add_argument("--extra", choices=("FREQSEQ", "DIGISLICER"), help="One extra module per Music build")
    parser.add_argument("--splash-elemod", type=Path, help="DT 1.54 boot splash mod; outputs in a separate _Splash folder")
    parser.add_argument("--no-direct-jump", action="store_true", help="Isolate freezes near the Direct Jump settings")
    args = parser.parse_args()
    splash = args.splash_elemod.resolve() if args.splash_elemod else None
    if splash and not splash.is_file():
        parser.error(f"Splash mod not found: {splash}")
    ext_bin = build_cpu1_ext()
    sec_size = build_cpu2_and_pack_payload(ext_bin)
    elemod = build_cpu1_elemod()
    link_and_convert(elemod, sec_size, splash=splash, extra=args.extra, no_direct_jump=args.no_direct_jump)
