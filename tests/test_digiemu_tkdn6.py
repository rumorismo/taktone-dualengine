#!/usr/bin/env python3
"""Dual-CPU DigiEmu smoke test for TKDN6 ext_payload builds (OS 1.54 + CPU 2 Rack)."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import sys
from tempfile import TemporaryDirectory

UPLOAD_STATUS = 0x4B584000
SECTION6_BUFFER = 0x4B585000
SECTION7_BUFFER = 0x4B586000
DMA_SOURCE = 0xFC0453A0
DMA_LENGTH = 0xFC0453B4
UPLOAD_VECTOR = 149
RACK_TAG = 0x524B3232


def install_transport(main_image, report):
    from emu import dsplink, symbols
    from emu.pit import PENDING_STEP, interrupt_level
    from unicorn.m68k_const import UC_M68K_REG_SR

    inj = report.get("dn_serial6_injected")
    if not inj:
        raise RuntimeError("conversion-report.json has no dn_serial6_injected entry")
    pos = inj["offset"]
    sec_size = inj["secondary_bytes"]

    loader = main_image[pos:pos + 1504]
    framed_image = main_image[pos + 0x1000:pos + 0x1000 + sec_size]
    if loader[:8] != b"\xff" * 8 or framed_image[:1] != b"\xaa" or len(framed_image) != sec_size:
        raise RuntimeError(f"TKDN6 payload mismatch at offset 0x{pos:x} (len={len(framed_image)}, want={sec_size})")

    # Exclude the injected secondary CPU payload from CPU 1 symbol scanning so
    # its embedded LZ depacker does not collide with stock OS 1.54 depack_copy.
    real_sha = hashlib.sha256(main_image).hexdigest()
    masked = bytearray(main_image)
    end = min(len(masked), pos + 0x1000 + sec_size)
    masked[pos:end] = b"\x00" * (end - pos)
    masked_bytes = bytes(masked)
    orig_resolve = symbols.resolve

    def resolve_without_tkdn6(image, load_addr=symbols.LOAD_ADDR):
        h = hashlib.sha256(image).hexdigest()
        if h == real_sha:
            if h in symbols._cache:
                return symbols._cache[h]
            prof = orig_resolve(masked_bytes, load_addr=load_addr)
            prof.image_sha256 = real_sha
            symbols._cache[real_sha] = prof
            return prof
        return orig_resolve(image, load_addr=load_addr)

    symbols.resolve = resolve_without_tkdn6

    class TaktoneTkdn6Dsp(dsplink.DspCpu):
        def __init__(self, machine):
            super().__init__(machine, framed_image[1:])
            self.upload_phase = 0
            self.upload_verified = False

        def reset_asserted(self):
            super().reset_asserted()
            self.upload_phase = 0
            self.upload_verified = False

        def reset_released(self):
            if self.dsp is None:
                self.upload_phase = 6

        def checkpoint_state(self):
            state = super().checkpoint_state()
            state.update(upload_phase=self.upload_phase, upload_verified=self.upload_verified)
            return state

        def restore_checkpoint_state(self, state):
            super().restore_checkpoint_state(state)
            self.upload_phase = state["upload_phase"]
            self.upload_verified = state["upload_verified"]

        def step(self, done, remaining=None):
            if self.upload_phase:
                return PENDING_STEP if remaining is None else min(PENDING_STEP, remaining)
            return super().step(done, remaining)

        def check_transfer(self, source, length, expected):
            got_src = int.from_bytes(self.m.peek(DMA_SOURCE, 4), "big")
            got_len = int.from_bytes(self.m.peek(DMA_LENGTH, 2), "big")
            got_buf = bytes(self.m.peek(source, len(expected)))
            if got_src != source or got_len != length or got_buf != expected:
                raise RuntimeError(
                    f"Section {self.upload_phase} upload mismatch: "
                    f"src=0x{got_src:x} (want 0x{source:x}), len=0x{got_len:x} (want 0x{length:x}), "
                    f"buf_eq={got_buf == expected}"
                )

        def service(self, done):
            if self.upload_phase:
                status = int.from_bytes(self.m.peek(UPLOAD_STATUS, 4), "big")
                if self.upload_phase == 6 and status == 6:
                    self.check_transfer(SECTION6_BUFFER, len(loader), loader)
                    level = interrupt_level(self.m, UPLOAD_VECTOR)
                    mask = (self.m.uc.reg_read(UC_M68K_REG_SR) >> 8) & 7
                    if level is not None and mask < level:
                        if self.m.raise_vector(UPLOAD_VECTOR, level=level):
                            self.upload_phase = 7
                            self.fired["upload_irq"] += 1
                elif self.upload_phase == 7 and status == 2:
                    self.check_transfer(SECTION7_BUFFER, 0x6000, framed_image)
                    self.upload_phase = 0
                    self.upload_verified = True
                    super().reset_released()
            return super().service(done)

    def install(machine, events, profile, sections_dir=None, real=True):
        link = TaktoneTkdn6Dsp(machine)
        events.update(dspcpu=link, dsplink=link)
        return link

    dsplink.install = install


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--digiemu", required=True, type=Path)
    ap.add_argument("--report", required=True, type=Path)
    ap.add_argument("install_syx", type=Path)
    args = ap.parse_args()

    sys.path.insert(0, str(args.digiemu.resolve()))
    import os
    os.chdir(args.digiemu.resolve())

    from emu import bootstrap, fwcheck

    report = json.loads(args.report.read_text(encoding="utf-8"))
    links = []
    last_machine = [None]

    def progress(event):
        if event.kind == "note" and event.text.strip():
            print(event.text.strip().splitlines()[0], flush=True)

    def observe_machine(machine, events, step):
        last_machine[0] = machine
        if events and events.get("dspcpu") is not None:
            links.append(events["dspcpu"])

    with TemporaryDirectory(prefix="tkdn6-digiemu-") as ws:
        paths, device = fwcheck.prepare(str(args.install_syx.resolve()), ws)
        print("Extracting install firmware...", flush=True)
        bootstrap.extract_sections(paths, progress=progress)
        install_transport(Path(paths.main_img).read_bytes(), report)
        handoff = str(Path(paths.root) / "bootrom-handoff.bin")
        stage = fwcheck.Stage("bootloader")
        print("Running recovery bootstrap...", flush=True)
        fwcheck.check_bootloader(paths, device, stage, handoff)
        if not stage.passed:
            raise RuntimeError("; ".join(stage.errors))
        snapshot = bootstrap.first_run(
            paths, progress=progress,
            options={
                "ddr": device.ddr_bytes or fwcheck.DEFAULT_DDR,
                "start_from": handoff,
                "on_machine": observe_machine,
            },
        )
        if not snapshot or not Path(snapshot).is_file():
            raise RuntimeError("DigiEmu did not reach a settled UI")
        if not any(link.upload_verified and link.booted for link in links):
            raise RuntimeError("Secondary CPU upload/boot did not complete")

        m = last_machine[0]
        if m is not None:
            tag = int.from_bytes(m.peek(0x10000008, 4), "big")
            status = int.from_bytes(m.peek(UPLOAD_STATUS, 4), "big")
            completed = int.from_bytes(m.peek(UPLOAD_STATUS + 0x10, 4), "big")
            fail_stage = int.from_bytes(m.peek(UPLOAD_STATUS + 0x20, 4), "big")
            print(f"CPU2 diagnostics: tag=0x{tag:08x} status={status} completed={completed} fail_stage={fail_stage}")
            if tag != RACK_TAG:
                raise RuntimeError(f"Unexpected ready tag: 0x{tag:08x} (want 0x{RACK_TAG:08x})")
            if status != 4 or fail_stage != 0:
                raise RuntimeError(f"Unexpected CPU2 status={status}, fail_stage={fail_stage}")

    print("PASS: Taktone OS 1.54 + TKDN6 CPU2 Rack reached settled UI and booted CPU 2 cleanly!")


if __name__ == "__main__":
    main()
