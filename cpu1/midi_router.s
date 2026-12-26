| SPDX-License-Identifier: GPL-2.0-or-later
| Unified MIDI Loopback + CPU 2 Virtual Channel Router trampolines (Digitakt OS 1.54).
| Replaces midi-loopback-1.6-os1.54.elemod at:
|   0x400e0dac: stock `mvzb 0x421b6a21, %d1` (CC / PB / AT / PC out)
|   0x400e1002: stock `mvzb 0x421b6620, %d1` (Note On / Off out)
|
| On entry from jsr: 8(%sp) = len, 12(%sp) = msg pointer.
| Return 1 (consumed by CPU 2 poly track or loopback) -> drop jsr return addr and rts to caller.
| Return 0 (external DIN/USB pass-through) -> run displaced mvzb and rts to +6.

        .section .run, "ax"
        | MenuItem label invoker: A0 is the hidden std::string destination;
        | the two stack args are the functor payload and MenuItem, not output.
        .balign 4
        .globl  lb_row_label
lb_row_label:
        move.l  %d2, -(%sp)
        clr.l   -(%sp)                  | local std::allocator<char> storage
        pea     (%sp)                   | allocator reference (stock third arg)
        pea     lb_label_text
        move.l  %a0, %d2
        move.l  %d2, -(%sp)
        jsr     0x4017af20              | OS 1.54 std::string constructor
        lea     16(%sp), %sp
        move.l  %d2, %d0                | label callbacks return the string object
        move.l  (%sp)+, %d2
        rts

        .section .rodata
lb_label_text:
        .asciz  "MIDI LOOPBACK"

        .section .run, "ax"
        .balign 4

        .globl  router_out_cc
router_out_cc:
        lea     -16(%sp), %sp
        movem.l %d0-%d1/%a0-%a1, (%sp)
        clr.l   -(%sp)                  | is_note = 0
        move.l  32(%sp), -(%sp)         | msg (12 + 16 + 4)
        move.l  32(%sp), -(%sp)         | len (8 + 16 + 8)
        jsr     midi_route_intercept
        lea     12(%sp), %sp
        tst.l   %d0
        bne.s   1f
        movem.l (%sp), %d0-%d1/%a0-%a1
        lea     16(%sp), %sp
        mvzb    0x421b6a21, %d1         | displaced OS 1.54 instruction
        rts
1:      movem.l (%sp), %d0-%d1/%a0-%a1
        lea     20(%sp), %sp            | pop saved regs + jsr return addr
        rts

        .balign 4
        .globl  router_out_note
router_out_note:
        lea     -16(%sp), %sp
        movem.l %d0-%d1/%a0-%a1, (%sp)
        pea     1.w                     | is_note = 1
        move.l  32(%sp), -(%sp)         | msg
        move.l  32(%sp), -(%sp)         | len
        jsr     midi_route_intercept
        lea     12(%sp), %sp
        tst.l   %d0
        bne.s   2f
        movem.l (%sp), %d0-%d1/%a0-%a1
        lea     16(%sp), %sp
        mvzb    0x421b6620, %d1         | displaced OS 1.54 instruction
        rts
2:      movem.l (%sp), %d0-%d1/%a0-%a1
        lea     20(%sp), %sp            | pop saved regs + jsr return addr
        rts
