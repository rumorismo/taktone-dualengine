#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"

COMMON_SRCS=(
  cpu2/kernel.c
  cpu2/fx_chain.c
  cpu2/poly_synth.c
  cpu2/poly_arp.c
  cpu2/extra_synths.c
  third_party/sophie/sophie.c
  third_party/digimono/mono.c
  third_party/digimono/sine.c
  third_party/ob1/dsp.c
  third_party/ob1/voice.c
  third_party/digimacro/macro.c
  third_party/digi101/sh101.c
  third_party/digistring/karplus.c
  third_party/dtfm/sophie.c
  third_party/tonefx/ring.c
  third_party/tonefx/eq.c
  third_party/tonefx/crush.c
  third_party/tonefx/fold.c
  third_party/tonefx/wave.c
  third_party/tonefx/meter.c
)

echo "=== ColdFire CPU 2 build (19 synths + 4-slot FX rack + MASHUP) ==="
CFLAGS=(
  -mcpu=54418 -msoft-float -O2 -ffreestanding -fno-builtin -fno-common
  -fno-pic -fno-pie -fomit-frame-pointer -fwrapv -fno-jump-tables
  -fno-fold-mem-offsets -fno-late-combine-instructions -fno-tree-loop-distribute-patterns
  -Icommon -Ithird_party/sophie -Ithird_party/digimono -Ithird_party/ob1
  -Ithird_party/digimacro -Ithird_party/digi101 -Ithird_party/digihalo -Ithird_party/tonefx
)

OBJS=()
m68k-linux-gnu-as -mcpu=54418 -o build/secondary.o cpu2/secondary.s
OBJS+=(build/secondary.o)
m68k-linux-gnu-as -mcpu=54418 -o build/sh101_vcf.o third_party/digi101/vcf.s
OBJS+=(build/sh101_vcf.o)

# Size reclaim (update.syx must stay under 2 MiB): cold/control + FX routing/waveshaper
# files compile at -Os. HOT synth voice engines (poly_synth.c, digimono, ob1, macro,
# sh101, dtfm, sophie, karplus) and digihoard/dsp.c stay at -O2 (perf + F5: they GROW
# under -Os). Raw image-section savings measured 2026-12-26 per file in brackets.
OS_SRCS=(
  cpu2/kernel.c              # [-3,200] scheduler/control
  cpu2/fx_chain.c            # [ -952] FX routing/dispatch
  cpu2/poly_arp.c            # [-1,222] per-note arp logic
  cpu2/extra_synths.c        # [-5,970] extra synths (keeps update.syx < 2 MiB)
  third_party/tonefx/ring.c  # [ -156] FX waveshaper
  third_party/tonefx/eq.c    # [ -266] FX EQ
  third_party/tonefx/crush.c # [ -118] FX crusher
  third_party/tonefx/fold.c  #  [ -86] FX wavefolder
  third_party/tonefx/wave.c  # [-1,360] FX waveshaper
)
is_os_src() {
  local f
  for f in "${OS_SRCS[@]}"; do [[ "$f" == "$1" ]] && return 0; done
  return 1
}

for s in "${COMMON_SRCS[@]}"; do
  base=$(echo "$s" | tr "/" "_" | sed 's/\.c$/.o/')
  opt=-O2; is_os_src "$s" && opt=-Os
  m68k-linux-gnu-gcc "${CFLAGS[@]}" "$opt" -DPD_BULK=0x40100000u -c "$s" -o "build/$base"
  OBJS+=("build/$base")
done

m68k-linux-gnu-gcc "${CFLAGS[@]}" -Os -c cpu2/native_fx.c -o build/cpu2_native_fx.o
OBJS+=(build/cpu2_native_fx.o)

# Permanent non-overlapping SDRAM banks for all 7 concurrent Digitone pedals (64 MiB out of 127 MiB):
m68k-linux-gnu-gcc "${CFLAGS[@]}" -Os -DPD_BULK=0x40100000u -c third_party/digihalo/dsp.c  -o build/third_party_digihalo_dsp.o
# Rack pedal DSPs below are FX (only hot when loaded in a slot) -> -Os size reclaim [-16,070 raw].
m68k-linux-gnu-gcc "${CFLAGS[@]}" -Os -DDH_BULK=0x40400000u -c third_party/digiprism/dsp.c -o build/third_party_digiprism_dsp.o  # [-12,426]
m68k-linux-gnu-gcc "${CFLAGS[@]}" -Os -DDH_BULK=0x40400000u -c cpu2/wrap_prism.c           -o build/cpu2_wrap_prism.o             # [   -24]
m68k-linux-gnu-gcc "${CFLAGS[@]}" -Os -DDC_BULK=0x40C00000u -c third_party/digiswarm/dsp.c -o build/third_party_digiswarm_dsp.o
m68k-linux-gnu-gcc "${CFLAGS[@]}" -Os -DDC_BULK=0x40C00000u -c cpu2/wrap_swarm.c           -o build/cpu2_wrap_swarm.o             # [   -22]
m68k-linux-gnu-gcc "${CFLAGS[@]}" -Os -DPD_BULK=0x42800000u -c third_party/digitide/dsp.c  -o build/third_party_digitide_dsp.o    # [ -4,158]
m68k-linux-gnu-gcc "${CFLAGS[@]}" -Os -DPD_BULK=0x42C00000u -c third_party/digitriad/dsp.c -o build/third_party_digitriad_dsp.o
m68k-linux-gnu-gcc "${CFLAGS[@]}" -Os -DPD_BULK=0x42D00000u -c third_party/digireel/dsp.c  -o build/third_party_digireel_dsp.o    # [ -3,464]
m68k-linux-gnu-gcc "${CFLAGS[@]}" -DPD_BULK=0x43000000u -c third_party/digihoard/dsp.c -o build/third_party_digihoard_dsp.o

OBJS+=(
  build/third_party_digihalo_dsp.o
  build/third_party_digiprism_dsp.o build/cpu2_wrap_prism.o
  build/third_party_digiswarm_dsp.o build/cpu2_wrap_swarm.o
  build/third_party_digitide_dsp.o
  build/third_party_digitriad_dsp.o
  build/third_party_digireel_dsp.o
  build/third_party_digihoard_dsp.o
)

m68k-linux-gnu-ld -T cpu2/engine.ld -e secondary_init -o build/engine.elf "${OBJS[@]}"
m68k-linux-gnu-objcopy -O binary build/engine.elf build/engine.bin
m68k-linux-gnu-nm build/engine.elf | grep -E " (secondary_init|secondary_irq|ENGINE_TEXT_END|ENGINE_IMG_END|__bss_start|__bss_end)$"
ls -la build/engine.bin
