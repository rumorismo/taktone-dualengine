/* SPDX-License-Identifier: MIT */
#include <stdint.h>

extern uint8_t g_px[8][15];
extern uint8_t g_px_eng[8];
extern uint8_t g_pf[8][4];
extern uint8_t g_pa_over[8];
extern uint8_t g_plfo[8][2][8];
extern char g_trk_names[16][6];
extern void ext_pat_cp(uint32_t action, int32_t pat_idx);

#define ACTIVE_TRACK (*(volatile int32_t *)0x4197c6b4u)
#define CLIPBOARD    (*(volatile uint32_t *)0x421fab30u)
#define MIDI_VTABLE  0x4017e9a0u
#define MIDI_RTTI    0x4017e930u

static uint8_t primary[43], pending[43], undo_image[43];
static uint8_t primary_valid, pending_valid, undo_valid, undo_track, undo_op;
static uint32_t primary_object;

static int track_index(void)
{
    int32_t t = ACTIVE_TRACK;
    return (t >= 8 && t < 16) ? t - 8 : -1;
}

static void pack(uint8_t *p, uint8_t t)
{
    unsigned i, n = 0;
    for (i = 0; i < 15; ++i) p[n++] = g_px[t][i];
    p[n++] = g_px_eng[t];
    for (i = 0; i < 4; ++i) p[n++] = g_pf[t][i];
    p[n++] = g_pa_over[t];
    for (i = 0; i < 2; ++i)
        for (unsigned j = 0; j < 8; ++j) p[n++] = g_plfo[t][i][j];
    for (i = 0; i < 6; ++i) p[n++] = (uint8_t)g_trk_names[8u + t][i];
}

static void unpack(const uint8_t *p, uint8_t t)
{
    unsigned i, n = 0;
    for (i = 0; i < 15; ++i) g_px[t][i] = p[n++];
    g_px_eng[t] = p[n++];
    for (i = 0; i < 4; ++i) g_pf[t][i] = p[n++];
    g_pa_over[t] = p[n++];
    for (i = 0; i < 2; ++i)
        for (unsigned j = 0; j < 8; ++j) g_plfo[t][i][j] = p[n++];
    for (i = 0; i < 6; ++i) g_trk_names[8u + t][i] = (char)p[n++];
    g_trk_names[8u + t][5] = 0;
}

static uint32_t midi_primary(void)
{
    uint32_t obj = *(volatile uint32_t *)(CLIPBOARD + 4u);
    uint32_t vt;
    if (!obj) return 0;
    vt = *(volatile uint32_t *)obj;
    if (vt != MIDI_VTABLE) return 0;
    if (*(volatile uint32_t *)(vt - 4u) != MIDI_RTTI) return 0;
    return obj;
}

/* action 8/9 stages preimage; 0 copy, 1 clear, 2 paste, 3/4 native undo, 10..13 pattern cp. */
void ext_native_cp(uint32_t action, uint32_t ref, uint32_t record_undo)
{
    int t = track_index();
    uint32_t obj;
    if (action >= 10u) {
        ext_pat_cp(action, (int32_t)ref);
        return;
    }
    (void)ref; /* These callsites are TrackSelectionView's MIDI-settings dispatch. */
    if (action == 5u) {
        if (!record_undo) primary_valid = 0;
        return;
    }
    if (action == 8u || action == 9u) {
        pending_valid = 0;
        if (t >= 0 && record_undo) {
            pack(pending, (uint8_t)t);
            pending_valid = 1;
        }
        return;
    }
    if (t < 0) return;
    if (action == 0u) {
        obj = midi_primary();
        if (!obj) { primary_valid = 0; return; }
        pack(primary, (uint8_t)t);
        primary_object = obj;
        primary_valid = 1;
    } else if (action == 1u || action == 2u) {
        if (record_undo && pending_valid) {
            for (unsigned i = 0; i < 43; ++i) undo_image[i] = pending[i];
            undo_track = (uint8_t)t;
            undo_op = (uint8_t)action;
            undo_valid = 1;
        } else {
            undo_valid = 0;
        }
        pending_valid = 0;
        if (action == 2u) {
            obj = midi_primary();
            if (primary_valid && obj && obj == primary_object) unpack(primary, (uint8_t)t);
        } else {
            /* Native clear removes the bank/program selection; avoid stale engine parameters. */
            for (unsigned i = 0; i < 15; ++i) g_px[t][i] = 0;
            g_px_eng[t] = 0;
            g_pf[t][0] = 0; g_pf[t][1] = 40; g_pf[t][2] = 0; g_pf[t][3] = 32;
            g_pa_over[t] = 0;
            for (unsigned l = 0; l < 2; ++l) {
                g_plfo[t][l][0] = 80; g_plfo[t][l][1] = 3;
                g_plfo[t][l][2] = 64; g_plfo[t][l][3] = 0;
                g_plfo[t][l][4] = 0;  g_plfo[t][l][5] = 0;
                g_plfo[t][l][6] = 0;  g_plfo[t][l][7] = 64;
            }
            for (unsigned i = 0; i < 6; ++i) g_trk_names[8u + t][i] = 0;
        }
    } else if ((action == 3u || action == 4u) && undo_valid &&
               undo_track == (uint8_t)t &&
               undo_op == (action == 3u ? 1u : 2u)) {
        unpack(undo_image, (uint8_t)t);
        undo_valid = 0;
    }
}
