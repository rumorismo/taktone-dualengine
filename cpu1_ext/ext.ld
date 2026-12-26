/* SPDX-License-Identifier: MIT */
/* Linker script for permanently reserved CPU 1 UI & asset block (0x43500000..0x43580000).
 * Protected by the OS 1.54 buddy-heap 16 MiB -> 8 MiB cap at 0x4020bed4. */
MEMORY
{
    EXTDDR (rwx) : ORIGIN = 0x43700000, LENGTH = 512K
}

/* Verified stock Digitakt OS 1.54 symbols (matching core 4.5 ports.1.54.defsym) */
PROVIDE(fw_bitmap_vt  = 0x401b7734);
PROVIDE(fw_fillrect   = 0x400c1bce);
PROVIDE(fw_framerect  = 0x400c19b2);
PROVIDE(fw_textf      = 0x400c27a4);
PROVIDE(fw_font5      = 0x40200ebc);
PROVIDE(fw_blit       = 0x400c2b88);
PROVIDE(fw_invalidate = 0x400c9a3a);
PROVIDE(fw_fs_open    = 0x400cf3a0);
PROVIDE(fw_fs_read    = 0x400cf0e6);
PROVIDE(fw_fs_write   = 0x400cf146);
PROVIDE(fw_fs_close   = 0x400cf35e);
PROVIDE(fw_fs_mkdir   = 0x400ce034);

SECTIONS
{
    .text 0x43700000 : {
        *(.text*)
        . = ALIGN(4);
        EXT_TEXT_END = .;
    } > EXTDDR =0x4e714e71

    .rodata : ALIGN(4) {
        *(.rodata*)
        . = ALIGN(4);
    } > EXTDDR

    .data : ALIGN(4) {
        *(.data*)
        . = ALIGN(4);
        EXT_IMG_END = .;
    } > EXTDDR

    .bss (NOLOAD) : ALIGN(4) {
        __ext_bss_start = .;
        *(.bss*)
        *(COMMON)
        . = ALIGN(4);
        __ext_bss_end = .;
    } > EXTDDR

    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
