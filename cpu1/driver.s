| SPDX-License-Identifier: MIT
| CPU 1 <-> CPU 2 DSPI2/eDMA29 serial boot driver, EPORT4 notify IRQ, and SYN2/KEYBOARD button mapping.
| Ported from taktone-extended/internal/reference/secondary-link/main.s for Elekloader core 4.5.

        .section .run, "ax"
        .balign 4

        .globl rack_presum_hook
rack_presum_hook:
        lea     -60(%sp), %sp
        movem.l %d0-%d7/%a0-%a6, (%sp)
        move.l  %macsr, %d0
        move.l  %d0, -(%sp)
        lea     68(%sp), %a0
        move.l  %a0, -(%sp)
        jsr     rack_capture_presum
        addq.l  #4, %sp
        move.l  (%sp)+, %d0
        move.l  %d0, %macsr
        movem.l (%sp), %d0-%d7/%a0-%a6
        lea     60(%sp), %sp
        move.l  16(%sp), -(%sp)
        move.l  16(%sp), -(%sp)
        move.l  16(%sp), -(%sp)
        move.l  16(%sp), -(%sp)
        jsr     (%a3)
        lea     16(%sp), %sp
        move.l  (%sp), 32(%sp)
        lea     32(%sp), %sp
        rts

        .equ DIAG_STATUS,     0x4B584000
        .equ DIAG_BOOT_TICKS, 0x4B584004
        .equ DIAG_SEQ,        0x4B584008
        .equ DIAG_FAIL_STAGE, 0x4B584020
        .equ DIAG_HELLO,      0x4B584024
        .equ DIAG_ACK,        0x4B584028
        .equ DIAG_REQ_DTCN,   0x4B58403C
        .equ DIAG_LAST_DELTA, 0x4B584040
        .equ DIAG_MAX_DELTA,  0x4B584044
        .equ DIAG_NOTIFY_CNT, 0x4B584048
        .equ DIAG_INIT_DTMR,  0x4B58404C

        .equ S6_BUF,          0x4B585000
        .equ S7_BUF,          0x4B586000
        .equ RACK_TAG,        0x524B3232

        .equ PANEL_BASE,      0x47BE0000
        .equ PANEL_LUT_ORIG,  0x47BE01A4

        .globl  rack_poll
rack_poll:
        lea     -60(%sp), %sp
        movem.l %d0-%d7/%a0-%a6, (%sp)

        | Map Digitone SYN2 (wire 20 -> key 53) and KEYBOARD (wire 0 -> key 54)
        | once taktone-scenes has moved the LED LUT out of PANEL+420.
        move.l  #PANEL_LUT_ORIG, %d0
        cmp.l   PANEL_BASE+0x378, %d0
        beq.s   0f
        moveq   #20, %d0
        move.l  %d0, PANEL_BASE+224+4*53
        moveq   #53, %d0
        move.l  %d0, PANEL_BASE+4*20
        moveq   #0, %d0
        move.l  %d0, PANEL_BASE+224+4*54
        moveq   #54, %d0
        move.l  %d0, PANEL_BASE+4*0
0:
        move.l  DIAG_STATUS, %d0
        beq.w   rack_setup
        cmpi.l  #4, %d0
        beq.w   rack_poll_done
        cmpi.l  #5, %d0
        beq.w   rack_failed
        cmpi.l  #1, %d0
        beq.w   rack_release

        addq.l  #1, DIAG_BOOT_TICKS
        move.l  DIAG_BOOT_TICKS, %d1
        cmpi.l  #120, %d1
        bge.w   rack_fail
        cmpi.l  #2, %d0
        bne.w   rack_poll_done

        move.w  0x10000000, %d0
        cmpi.w  #0x484F, %d0
        bne.w   rack_check_ready
        move.w  0x10000002, %d0
        cmpi.w  #0x4841, %d0
        bne.w   rack_check_ready
        moveq   #1, %d0
        move.w  %d0, 0x10000002
        move.w  #0x4230, %d0
        move.w  %d0, 0x10000000

rack_check_ready:
        move.l  0x10000000, %d0
        move.l  %d0, DIAG_HELLO
        move.l  0x10000004, %d0
        move.l  %d0, DIAG_ACK
        move.l  0x10000008, %d0
        cmpi.l  #RACK_TAG, %d0
        bne.w   rack_poll_done
        moveq   #4, %d0
        move.l  %d0, DIAG_STATUS
        clr.l   DIAG_BOOT_TICKS
        moveq   #29, %d0
        move.b  %d0, 0xFC04401A
        bra.w   rack_poll_done

rack_setup:
        lea     rack_notify_irq, %a0
        move.l  %a0, 0x40000110
        moveq   #0, %d0
        move.w  0xFC090000, %d0
        ori.l   #0x300, %d0
        move.w  %d0, 0xFC090000
        moveq   #6, %d0
        move.b  %d0, 0xFC048044
        moveq   #4, %d0
        move.b  %d0, 0xFC04801D
        moveq   #0, %d0
        move.b  0xFC090003, %d0
        ori.l   #0x10, %d0
        move.b  %d0, 0xFC090003
        moveq   #0, %d0
        move.w  0xFC070000, %d0
        move.l  %d0, DIAG_INIT_DTMR
        moveq   #-65, %d0
        move.b  %d0, 0xEC094025         | PB6 low (hold CPU2 reset)
        moveq   #0, %d0
        move.b  0xEC09400D, %d0
        ori.l   #0x40, %d0
        move.b  %d0, 0xEC09400D         | PB6 output (RMW preserves PB0)
        moveq   #-17, %d0
        move.b  %d0, 0xEC094024         | PA4 low
        moveq   #0, %d0
        move.b  0xEC09400C, %d0
        ori.l   #0x10, %d0
        move.b  %d0, 0xEC09400C         | PA4 output
        moveq   #0, %d0
        move.b  0xEC09404A, %d0
        andi.l  #0x3E, %d0
        ori.l   #1, %d0
        move.b  %d0, 0xEC09404A
        moveq   #0, %d0
        move.b  %d0, 0xEC094049
        moveq   #-4, %d0
        move.b  %d0, 0xEC094048
        moveq   #0, %d0
        move.w  0xEC09000E, %d0
        ori.l   #0x800, %d0
        move.w  %d0, 0xEC09000E
        | FlexBus CS0 (0x10000000) & CS1
        move.l  #0x10000000, %d0
        move.l  %d0, 0xFC008000
        move.l  #0x780, %d0
        move.l  %d0, 0xFC008008
        move.l  #0x10001, %d0
        move.l  %d0, 0xFC008004
        clr.l   0xFC00800C
        move.l  #0xFD80, %d0
        move.l  %d0, 0xFC008014
        move.l  #0x10001, %d0
        move.l  %d0, 0xFC008010
        moveq   #2, %d0
        move.b  %d0, 0xEC094064
        move.b  %d0, 0xEC094065
        move.b  %d0, 0xEC094066
        move.b  %d0, 0xFC04002D
        moveq   #5, %d0
        move.b  %d0, 0xEC094067
        | Clear stale shared words (dual-port SRAM survives main reboot)
        clr.l   0x10000008
        clr.l   0x10000100
        clr.l   0x10000104
        moveq   #0, %d0
        move.b  0xEC09404C, %d0
        ori.l   #0x0C, %d0
        move.b  %d0, 0xEC09404C
        lea     rack_upload_irq, %a0
        move.l  %a0, 0x40000254
        moveq   #21, %d0
        move.b  %d0, 0xFC04C01D
        moveq   #1, %d0
        move.b  %d0, 0xFC04C055
        moveq   #85, %d0
        move.b  %d0, 0xEC094053
        moveq   #14, %d0
        move.b  %d0, 0xFC04002F
        move.l  #0x38000000, %d0
        move.l  %d0, 0xEC03800C
        move.l  #0x03000000, %d0
        move.l  %d0, 0xEC038030
        move.l  #0x10C00, %d0
        move.l  %d0, 0xEC038000
        moveq   #1, %d0
        move.l  %d0, DIAG_STATUS
        move.l  #S6_BUF, %d0
        move.l  %d0, 0xFC0453A0
        clr.w   %d0
        move.w  %d0, 0xFC0453A4
        move.w  %d0, 0xFC0453B6
        moveq   #1, %d0
        move.w  %d0, 0xFC0453A6
        move.l  %d0, 0xFC0453A8
        move.l  #-1504, %d0
        move.l  %d0, 0xFC0453AC
        move.l  #0xEC038037, %d0
        move.l  %d0, 0xFC0453B0
        clr.l   0xFC0453B8
        move.w  #1504, %d0
        move.w  %d0, 0xFC0453B4
        move.w  %d0, 0xFC0453BC
        moveq   #10, %d0
        move.w  %d0, 0xFC0453BE
        moveq   #29, %d0
        move.b  %d0, 0xFC04401C
        move.b  %d0, 0xFC044018
        bra.w   rack_poll_done

rack_release:
        moveq   #6, %d0
        move.l  %d0, DIAG_STATUS
        moveq   #64, %d0
        move.b  %d0, 0xEC094019         | PB6 high (release CPU2 reset)
        bra.w   rack_poll_done

rack_fail:
        move.l  DIAG_STATUS, %d0
        move.l  %d0, DIAG_FAIL_STAGE
        moveq   #5, %d0
        move.l  %d0, DIAG_STATUS

rack_failed:
        moveq   #29, %d0
        move.b  %d0, 0xFC04401A
        moveq   #-65, %d0
        move.b  %d0, 0xEC094025

rack_poll_done:
        movem.l (%sp), %d0-%d7/%a0-%a6
        lea     60(%sp), %sp
        rts

        .balign 4
rack_upload_irq:
        lea     -12(%sp), %sp
        movem.l %d0-%d1/%a0, (%sp)
        moveq   #29, %d0
        move.b  %d0, 0xFC04401C
        move.l  DIAG_STATUS, %d0
        cmpi.l  #6, %d0
        bne.s   1f
        move.l  0xEC038000, %d0
        ori.l   #0x400, %d0
        move.l  %d0, 0xEC038000
        move.l  #S7_BUF, %d0
        move.l  %d0, 0xFC0453A0
        clr.l   0xFC0453B8
        clr.l   0xFC0453AC
        move.w  #0x6000, %d0
        move.w  %d0, 0xFC0453B4
        move.w  %d0, 0xFC0453BC
        clr.w   %d0
        move.w  %d0, 0xFC0453BE
        moveq   #2, %d0
        move.l  %d0, DIAG_STATUS
        moveq   #29, %d0
        move.b  %d0, 0xFC044018
1:      movem.l (%sp), %d0-%d1/%a0
        lea     12(%sp), %sp
        rte

        .balign 4
rack_notify_irq:
        lea     -8(%sp), %sp
        movem.l %d0-%d1, (%sp)
        moveq   #16, %d0
        move.b  %d0, 0xFC090006
        addq.l  #1, DIAG_NOTIFY_CNT
        move.l  DIAG_STATUS, %d0
        cmpi.l  #4, %d0
        bne.s   2f
        move.l  DIAG_SEQ, %d0
        beq.s   2f
        cmp.l   0x10000104, %d0
        bne.s   2f
        move.l  0xFC07000C, %d0
        sub.l   DIAG_REQ_DTCN, %d0
        move.l  %d0, DIAG_LAST_DELTA
        cmp.l   DIAG_MAX_DELTA, %d0
        bls.s   2f
        move.l  %d0, DIAG_MAX_DELTA
2:      movem.l (%sp), %d0-%d1
        lea     8(%sp), %sp
        rte
