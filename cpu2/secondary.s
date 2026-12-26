| SPDX-License-Identifier: MIT
| CPU 2 (secondary MCF54418) init and DTIM0 capture IRQ wrapper.
| Linked at 0x40020000+ alongside the C engine; stock section 7 jumps here
| from 0x40000B7A (secondary_init) and 0x400008FA (secondary_irq).

        .section .text.entry, "ax", @progbits
        .balign 4
        .globl  secondary_init
secondary_init:
        lea     -60(%sp), %sp
        movem.l %d0-%d7/%a0-%a6, (%sp)
        jsr     init_c
        lea     secondary_irq, %a0
        move.l  %a0, 0x40000180
        move.l  #0x524B3232, %d0        | RACK_TAG "RK22"
        move.l  %d0, 0x00000008
        movem.l (%sp), %d0-%d7/%a0-%a6
        lea     60(%sp), %sp
        rts
        nop

        .balign 4
        .globl  secondary_irq
secondary_irq:
        lea     -60(%sp), %sp
        movem.l %d0-%d7/%a0-%a6, (%sp)
        moveq   #1, %d0
        move.b  %d0, 0xFC070003         | ack DTIM0 capture event
        jsr     render_c
        movem.l (%sp), %d0-%d7/%a0-%a6
        lea     60(%sp), %sp
        rte
