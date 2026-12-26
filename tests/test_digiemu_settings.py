"""Extend the TKDN6 boot check with a live DigiEmu PR42 Settings panel tour."""
import argparse
from contextlib import nullcontext
import hashlib
import json
from pathlib import Path
import struct
import sys

import test_digiemu_tkdn6 as boot


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--digiemu", required=True, type=Path)
    ap.add_argument("--report", required=True, type=Path)
    ap.add_argument("--evidence", required=True, type=Path)
    ap.add_argument("--resume-work", type=Path,
                    help="Reuse a settled emulator workspace for harness adjustments")
    ap.add_argument("install_syx", type=Path)
    args = ap.parse_args()
    args.evidence.mkdir(exist_ok=True, parents=True)
    sys.path.insert(0, str(args.digiemu.resolve()))
    from emu import bootstrap, device, panel, session
    from unicorn.m68k_const import UC_M68K_REG_A7
    syms = {k: int(v, 16) for k, v in json.loads(
        (args.install_syx.parent / "DT154_CPU2_Rack.syx.map.json").read_text()).items()}
    snapshots = []
    original = bootstrap.first_run

    def remember(paths, *a, **kw):
        snapshot = original(paths, *a, **kw)
        snapshots.append((paths, snapshot, kw["options"]["ddr"]))
        return snapshot

    # Keep the emulated +Drive and settled snapshot isolated beside the frames.
    bootstrap.first_run = remember
    boot.TemporaryDirectory = lambda **kw: nullcontext(str(args.evidence))
    sys.argv = [sys.argv[0], "--digiemu", str(args.digiemu),
                "--report", str(args.report), str(args.install_syx)]
    if args.resume_work:
        paths = bootstrap.FirmwarePaths(str(args.resume_work), args.install_syx.name,
                                        str(args.resume_work / "devices"))
        import os
        os.environ.update(paths.env())
        dev, _ = device.identify(paths.syx, paths.devices_dir)
        ddr = dev.ddr_bytes
        snapshot = paths.gui
        boot.install_transport(Path(paths.main_img).read_bytes(),
                               json.loads(args.report.read_text()))
    else:
        boot.main()
        paths, snapshot, ddr = snapshots[-1]
    s = session.Session(snapshot, syx=paths.syx, audio=False, ddr=ddr)
    draws = [0]
    labels = [0]

    def counter(count):
        def hook(*_):
            count[0] += 1
        return hook

    def trace_draw(uc, *_):
        if not draws[0]:
            sp = uc.reg_read(UC_M68K_REG_A7)
            ctx, row, bmp, x, y = struct.unpack(">IIIii", uc.mem_read(sp + 4, 20))
            print(f"Loopback actual draw ctx={ctx:#x} row={row:#x} "
                  f"bmp={bmp:#x} x={x} y={y}", flush=True)
        draws[0] += 1

    s.at(syms["lb_row_draw"], trace_draw)
    s.at(syms["lb_row_label"], counter(labels))

    def snap(name):
        assert not s.halted, s.halted
        frame = panel.read(s.m, s.profile.fb_back)
        assert frame and any(frame), name
        panel.write_png(frame, str(args.evidence / (name + ".png")), scale=4)
        print(f"{s.ms:.0f} ms {name} sha={hashlib.sha256(frame).hexdigest()[:12]} "
              f"labels={labels[0]} draws={draws[0]}", flush=True)
        return frame

    def tap(key, settle=100):
        s.tap(s.code(key), hold_ms=60, after_ms=settle)

    try:
        start = snap("00-main")
        for i in range(2):
            tap("GLOBAL", 200)
            settings = snap(f"{i+1}0-settings")
            assert settings != start, "GLOBAL did not open a different panel"
            if i:
                # The stock Settings menu restores its last highlighted row.
                for j in range(12):
                    tap("UP")
                settings = snap(f"{i+1}0-reset-top")
            frames = {settings}
            before = draws[0]
            for j in range(12):
                tap("DOWN")
                frames.add(snap(f"{i+1}1-down-{j+1:02d}"))
            assert draws[0] > before, "the loopback row did not draw while scrolling"
            assert len(frames) >= 5, "not enough distinct Settings selections"
            on = snap(f"{i+1}2-before-toggle")
            value = bytes(s.m.peek(syms["g_loopback_on"], 1))
            tap("YES", 180)
            off = snap(f"{i+1}2-after-toggle")
            assert bytes(s.m.peek(syms["g_loopback_on"], 1)) != value, "YES did not toggle Loopback"
            assert off != on, "Loopback toggle did not change the displayed value"
            tap("YES", 180)
            assert snap(f"{i+1}2-toggle-restored") == on
            for j in range(3):
                tap("UP")
            assert snap(f"{i+1}2-up") != settings, "could not move back up"
            tap("NO", 180)
            assert snap(f"{i+1}3-exit") == start, "Settings did not return to main UI"
        assert labels[0] > 0
        print("PASS: twice opened Settings, scrolled into the MIDI Loopback row, "
              "moved back up and exited to the main UI.")
    finally:
        s.close()


if __name__ == "__main__":
    main()
