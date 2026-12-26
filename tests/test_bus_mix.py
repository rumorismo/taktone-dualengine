#!/usr/bin/env python3
"""QA gate runner: build tests/test_bus_mix.c + cpu2/kernel.c (-DHOST_TEST) as a
freestanding ColdFire ELF via WSL, then execute it under Unicorn (CFv4e, big-endian).
Prints the on-target test log and exits non-zero on any failure."""
import re
import subprocess
import sys
import os
from pathlib import Path

from unicorn import Uc, UC_ARCH_M68K, UC_MODE_BIG_ENDIAN, UC_HOOK_MEM_WRITE
from unicorn.m68k_const import UC_CPU_M68K_CFV4E, UC_M68K_REG_A7, UC_M68K_REG_PC

ROOT = Path(os.environ.get("CPU2_RACK_ROOT", Path(__file__).resolve().parents[1]))
OUT = ROOT / "build_bus"
BASE, SIZE, STACK_TOP = 0x42000000, 0x00800000, 0x427F0000

CFLAGS = ("-mcpu=54418 -msoft-float -Os -ffreestanding -fno-builtin -fno-common "
          "-fno-pic -fno-pie -fomit-frame-pointer -fwrapv -fno-jump-tables "
          "-fno-fold-mem-offsets -fno-late-combine-instructions "
          "-fno-tree-loop-distribute-patterns")


def wsl(cmd):
    r = subprocess.run(["wsl", "-d", "Ubuntu", "--", "bash", "-c", cmd],
                       capture_output=True, text=True)
    if r.returncode != 0:
        print(r.stdout)
        print(r.stderr, file=sys.stderr)
        raise SystemExit(f"wsl step failed ({r.returncode}): {cmd}")
    return r.stdout


def main():
    OUT.mkdir(exist_ok=True)
    R = subprocess.check_output(["wsl", "-d", "Ubuntu", "--", "wslpath", "-a", str(ROOT)], text=True).strip()
    wsl(f"mkdir -p {R}/build_bus && cd {R} && "
        f"m68k-linux-gnu-gcc {CFLAGS} -DHOST_TEST -Icommon -c cpu2/kernel.c -o build_bus/kernel.o && "
        f"m68k-linux-gnu-gcc {CFLAGS} -DHOST_TEST -Icommon -c tests/test_bus_mix.c -o build_bus/bus_test.o")

    # Auto-stub every still-undefined symbol (synth/FX engine entry points that the
    # all-tracks-off test path never calls). libgcc builtins stay for -lgcc.
    nm_all = wsl(f"cd {R} && m68k-linux-gnu-nm build_bus/kernel.o build_bus/bus_test.o")
    defined, undef = set(), set()
    for line in nm_all.splitlines():
        parts = line.split()
        if len(parts) == 3 and re.fullmatch(r"[0-9a-f]+", parts[0]):
            if parts[1] not in ("U", "u", "w"):
                defined.add(parts[2])
        elif len(parts) == 2 and parts[0] == "U":
            undef.add(parts[1])
    names = sorted(n for n in undef if n not in defined and not n.startswith("__"))
    stub_c = "\n".join(f"void {n}(void) {{}}" for n in names) + "\n"
    (OUT / "auto_stubs.c").write_text(stub_c)
    print(f"auto-stubbed {len(names)} unreferenced engine symbols")

    wsl(f"cd {R} && m68k-linux-gnu-gcc {CFLAGS} -DHOST_TEST -Icommon -c build_bus/auto_stubs.c "
        f"-o build_bus/auto_stubs.o && "
        f"m68k-linux-gnu-gcc -nostdlib -Wl,-Ttext={BASE:#x} -Wl,-e,_start_entry "
        f"build_bus/kernel.o build_bus/bus_test.o build_bus/auto_stubs.o -lgcc "
        f"-o build_bus/bus_mix.elf && "
        f"m68k-linux-gnu-objcopy -O binary --remove-section '.note*' "
        f"build_bus/bus_mix.elf build_bus/bus_mix.bin")

    nmout = wsl(f"cd {R} && m68k-linux-gnu-nm -n build_bus/bus_mix.elf")
    sym = {name: int(a, 16) for a, _, name in
           (l.split() for l in nmout.splitlines() if len(l.split()) == 3)}

    u = Uc(UC_ARCH_M68K, UC_MODE_BIG_ENDIAN)
    u.ctl_set_cpu_model(UC_CPU_M68K_CFV4E)
    u.mem_map(BASE, SIZE)
    blob = (OUT / "bus_mix.bin").read_bytes()
    assert BASE + len(blob) < STACK_TOP, f"image too big: {len(blob)}"
    u.mem_write(BASE, blob)

    halted = [False]

    def on_halt(uc, access, address, size, value, _):
        if value == 1:
            halted[0] = True
            uc.emu_stop()

    u.hook_add(UC_HOOK_MEM_WRITE, on_halt, None,
               begin=sym["qa_halt"], end=sym["qa_halt"])
    u.reg_write(UC_M68K_REG_A7, STACK_TOP)
    u.emu_start(sym["_start_entry"], 0, count=50_000_000)

    log = bytes(u.mem_read(sym["qa_log"], 4096)).split(b"\x00")[0].decode(errors="replace")
    fails = int.from_bytes(bytes(u.mem_read(sym["qa_fails"], 4)), "big", signed=True)
    print(log, end="" if log.endswith("\n") else "\n")
    print(f"halted={halted[0]} pc=0x{u.reg_read(UC_M68K_REG_PC):08x} fails={fails}")
    raise SystemExit(0 if halted[0] and fails == 0 else 1)


if __name__ == "__main__":
    main()
