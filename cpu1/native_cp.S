/* SPDX-License-Identifier: MIT */
/* TrackSelectionView's native MIDI-settings clipboard operations. */
        .section .run, "ax"
        .balign 4
        .include "ext_native_cp.inc"

        .equ NATIVE_COPY,       0x4000eb1c
        .equ NATIVE_CLEAR,      0x4000e930
        .equ NATIVE_PASTE,      0x4000ebd2
        .equ NATIVE_UNDO,       0x4000ea24

/* Preserve the exact native result and all registers around the extension callback. */
        .macro CP_POST action, record
        lea     -60(%sp), %sp
        movem.l %d0-%d7/%a0-%a6, (%sp)
        .if \record < 0
        move.l  68(%sp), %d0          /* original recordUndo argument */
        .else
        move.l  #\record, %d0
        .endif
        move.l  %d0, -(%sp)
        move.l  68(%sp), -(%sp)       /* original first stack arg (ref) */
        move.l  #\action, -(%sp)
        jsr     EXT_FN_NATIVE_CP
        lea     12(%sp), %sp
        movem.l (%sp), %d0-%d7/%a0-%a6
        lea     60(%sp), %sp
        .endm

        .macro CP_CALL1 name, native, action
        .globl  \name
\name:
        move.l  4(%sp), %a0
        move.l  %a0, -(%sp)
        jsr     \native
        addq.l  #4, %sp
        tst.b   %d0
        beq.s   1f
        CP_POST \action, 0
1:      rts
        .endm

        .macro CP_CALL2 name, native, action
        .globl  \name
\name:
        | Stage extension preimage before the native mutation when it records undo.
        lea     -60(%sp), %sp
        movem.l %d0-%d7/%a0-%a6, (%sp)
        move.l  68(%sp), %d0          /* recordUndo */
        move.l  64(%sp), %d1          /* ref */
        move.l  %d0, -(%sp)
        move.l  %d1, -(%sp)
        move.l  #\action+7, -(%sp)    /* clear=8, paste=9, undo actions unused */
        jsr     EXT_FN_NATIVE_CP
        lea     12(%sp), %sp
        movem.l (%sp), %d0-%d7/%a0-%a6
        lea     60(%sp), %sp
        move.l  4(%sp), %a0
        move.l  8(%sp), %d1
        move.l  %d1, -(%sp)
        move.l  %a0, -(%sp)
        jsr     \native
        lea     8(%sp), %sp
        tst.b   %d0
        beq.s   1f
        CP_POST \action, -1
1:      rts
        .endm

        CP_CALL1 rack_midi_cp_copy, NATIVE_COPY, 0
        CP_CALL2 rack_midi_cp_clear, NATIVE_CLEAR, 1
        CP_CALL2 rack_midi_cp_paste, NATIVE_PASTE, 2
        CP_CALL2 rack_midi_cp_undo_clear, NATIVE_UNDO, 3
        CP_CALL2 rack_midi_cp_undo_paste, NATIVE_UNDO, 4

/* Intercept the native shared_ptr setter to invalidate primary snapshots on
 * every primary replacement/clear, including same-address allocator reuse. */
        .globl  rack_midi_cp_setter
rack_midi_cp_setter:
        lea     -60(%sp), %sp
        movem.l %d0-%d7/%a0-%a6, (%sp)
        move.l  72(%sp), -(%sp)       /* undoFlag */
        clr.l   -(%sp)                /* no MIDI ref */
        move.l  #5, -(%sp)
        jsr     EXT_FN_NATIVE_CP
        lea     12(%sp), %sp
        movem.l (%sp), %d0-%d7/%a0-%a6
        lea     60(%sp), %sp
        move.l  %a3, -(%sp)           /* relocated native prologue */
        move.l  %a2, -(%sp)
        movea.l 12(%sp), %a2
        jmp     0x400bec9e

