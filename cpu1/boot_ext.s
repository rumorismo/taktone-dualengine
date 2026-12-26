| SPDX-License-Identifier: MIT
| OS 1.54 boot-time ext_payload + cpu1_ext staging & split BSS clear.
| Hooks stock Digitakt OS 1.54 BSS clear at 0x400004B2 (len 8, stock: 4feffff0 48d700f0).
| Runs before caches are enabled (0x4000055A) and after core .boot has copied .run to 0x47BCxxxx.
|
| Memory map inside permanently reserved 8 MiB buddy-heap window (0x4319e6b0..0x4399e6b0):
|   0x43500000..0x43580000 : cpu1_ext.bin (UI code + 11x7 icons + pedal/synth tables + .bss)
|   0x4B584000..0x4B585000 : 4 KiB uncached driver/diag state page
|   0x4B585000..+len       : TKDN6 + 0xAA Section 7 + CPU 2 engine upload buffer + UIEX trailer

        .section .run, "ax"
        .balign 4
        .globl  tkdn6_bss_boot
tkdn6_bss_boot:
        lea     -28(%sp), %sp
        movem.l %d0-%d3/%a0-%a2, (%sp)

        | 1. Copy ext_payload (__ext_payload_src, __ext_payload_len) -> 0x4B585000 (uncached DDR)
        move.l  #__ext_payload_src, %a0
        move.l  #0x4B585000, %a1
        move.l  #__ext_payload_len, %d0
        move.l  %d0, %d1
        lsr.l   #2, %d1
        beq.s   1f
0:      move.l  (%a0)+, (%a1)+
        subq.l  #1, %d1
        bne.s   0b
1:      andi.l  #3, %d0
        beq.s   2f
11:     move.b  (%a0)+, (%a1)+
        subq.l  #1, %d0
        bne.s   11b

        | 2. Check 16-byte UIEX trailer at end of ext_payload -> copy cpu1_ext.bin to 0x43500000
2:      move.l  #0x4B585000, %a2
        add.l   #__ext_payload_len, %a2
        lea     -16(%a2), %a2
        move.l  (%a2), %d0
        cmpi.l  #0x55494558, %d0        | "UIEX"
        bne.s   29f
        move.l  4(%a2), %d1             | ui_off
        move.l  8(%a2), %d2             | ui_len (4-byte aligned)
        move.l  #0x4B585000, %a0
        add.l   %d1, %a0
        move.l  #0x43700000, %a1
        move.l  %d2, %d0
        lsr.l   #2, %d0
        beq.s   25f
22:     move.l  (%a0)+, (%a1)+
        subq.l  #1, %d0
        bne.s   22b
25:     | Zero remaining cpu1_ext .bss [0x43700000 + ui_len .. 0x43780000)
        move.l  #0x43780000, %a0
        moveq   #0, %d0
26:     cmpa.l  %a0, %a1
        bcc.s   29f
        move.l  %d0, (%a1)+
        bra.s   26b

        | 3. Zero 4 KiB driver/diag state page at 0x4B584000..0x4B585000
29:     move.l  #0x4B584000, %a0
        move.l  #1024, %d0
3:      clr.l   (%a0)+
        subq.l  #1, %d0
        bne.s   3b

        | 4. Split stock OS 1.54 BSS clear: [0x40253000 .. 0x43580000)
        move.l  #0x40253000, %a0
        move.l  #0x43580000, %a1
        moveq   #0, %d0
4:      move.l  %d0, (%a0)+
        move.l  %d0, (%a0)+
        move.l  %d0, (%a0)+
        move.l  %d0, (%a0)+
        cmpa.l  %a1, %a0
        bcs.s   4b

        | 5. Clear gap between ext_payload end and cpu1_ext: [align16(0x43585000+len) .. 0x43700000)
        move.l  #0x43585000, %d1
        add.l   #__ext_payload_len, %d1
        add.l   #15, %d1
        andi.l  #0xFFFFFFF0, %d1
        movea.l %d1, %a0
        move.l  #0x43700000, %a1
        cmpa.l  %a1, %a0
        bcc.s   55f
5:      move.l  %d0, (%a0)+
        move.l  %d0, (%a0)+
        move.l  %d0, (%a0)+
        move.l  %d0, (%a0)+
        cmpa.l  %a1, %a0
        bcs.s   5b

        | 6. Clear upper BSS after cpu1_ext: [0x43780000 .. 0x439D1000)
55:     move.l  #0x43780000, %a0
        move.l  #0x439D1000, %a1
56:     move.l  %d0, (%a0)+
        move.l  %d0, (%a0)+
        move.l  %d0, (%a0)+
        move.l  %d0, (%a0)+
        cmpa.l  %a1, %a0
        bcs.s   56b

6:      movem.l (%sp), %d0-%d3/%a0-%a2
        lea     28(%sp), %sp
        rts
