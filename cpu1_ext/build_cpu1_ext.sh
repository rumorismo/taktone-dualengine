#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."

echo "=== ColdFire CPU 1 Extended UI & Assets build (@ 0x43700000, 0 B top-RAM!) ==="
CFLAGS=(
  -mcpu=54418 -msoft-float -Os -ffreestanding -fno-builtin -fno-common
  -fno-pic -fno-pie -fomit-frame-pointer -fwrapv -fno-jump-tables
  -fno-fold-mem-offsets -fno-late-combine-instructions
  -fno-tree-loop-distribute-patterns
  -Icommon -Icpu1_ext
  -I"${ELEKLOADER_SDK_INCLUDE:?Set ELEKLOADER_SDK_INCLUDE to the local elekloader SDK include path}"
)

m68k-linux-gnu-gcc "${CFLAGS[@]}" -c cpu1_ext/ui_gfx.c       -o build/cpu1_ext_ui_gfx.o
m68k-linux-gnu-gcc "${CFLAGS[@]}" -c cpu1_ext/machines_ext.c -o build/cpu1_ext_machines.o
m68k-linux-gnu-gcc "${CFLAGS[@]}" -c cpu1_ext/mute_groups.c  -o build/cpu1_ext_mute_groups.o
m68k-linux-gnu-gcc "${CFLAGS[@]}" -c cpu1_ext/poly_ui.c      -o build/cpu1_ext_poly_ui.o
m68k-linux-gnu-gcc "${CFLAGS[@]}" -c cpu1_ext/arp_ui.c       -o build/cpu1_ext_arp_ui.o
m68k-linux-gnu-gcc "${CFLAGS[@]}" -c cpu1_ext/fx_ui_ext.c    -o build/cpu1_ext_fx_ui.o build/cpu1_ext_native_cp.o
m68k-linux-gnu-gcc "${CFLAGS[@]}" -c cpu1_ext/native_cp.c   -o build/cpu1_ext_native_cp.o

m68k-linux-gnu-ld -T cpu1_ext/ext.ld -o build/cpu1_ext.elf \
  build/cpu1_ext_ui_gfx.o build/cpu1_ext_machines.o build/cpu1_ext_mute_groups.o build/cpu1_ext_poly_ui.o build/cpu1_ext_arp_ui.o build/cpu1_ext_fx_ui.o build/cpu1_ext_native_cp.o

m68k-linux-gnu-objcopy -O binary build/cpu1_ext.elf build/cpu1_ext.bin
m68k-linux-gnu-nm build/cpu1_ext.elf | grep -E " (EXT_TEXT_END|EXT_IMG_END|__ext_bss_start|__ext_bss_end|ext_ui_init|ext_ui_tick|ext_ui_key|ext_ui_enc|ext_ui_draw|ext_fs_ready|ext_proj_saved|ext_proj_loaded|ext_qm_update_leds)$"
ls -la build/cpu1_ext.bin
