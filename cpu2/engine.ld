SECTIONS
{
    . = 0x40020000;
    .text : {
        *(.text.entry)
        *(.text*)
    } =0x4e714e71
    ENGINE_TEXT_END = .;
    . = ALIGN(4);
    .rodata : {
        *(.rodata*)
    }
    . = ALIGN(4);
    .data : {
        *(.data*)
    }
    ENGINE_IMG_END = .;

    . = 0x400C0000;
    __bss_start = .;
    .bss (NOLOAD) : {
        *(.bss*)
        *(COMMON)
    }
    . = ALIGN(4);
    __bss_end = .;

    /DISCARD/ : { *(.comment) *(.eh_frame*) *(.note*) *(.gnu.attributes) }

    ASSERT(ENGINE_IMG_END <= 0x400BC000, "CPU2 engine image exceeds 624 KiB budget")
    ASSERT(__bss_end <= 0x400FC000, "CPU2 BSS overlaps PD_BULK at 0x40100000")
}
