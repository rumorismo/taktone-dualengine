/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Unified MIDI Loopback + CPU 2 Virtual Channel Router (replaces midi-loopback-1.6-os1.54.elemod).
 * Intercepts OS 1.54 MIDI out at 0x400e0dac (CC/PB/AT/PC) and 0x400e1002 (Notes):
 *   1. If msg channel matches an opt-in CPU 2 Poly Track (Tracks 9-16, g_poly_ch_to_mt[ch] < 8),
 *      routes directly into CPU 2's Control Delta Queue (D_OP_NOTE / D_OP_POLY_PARAM) and consumes!
 *   2. Otherwise, if MIDI Loopback is enabled, mirrors midi-loopback 1.6 (AUTO_CH / FX_CH / TRACK_CH[0..7])
 *      into DIN_QUEUE / USB_QUEUE and flushes on ev_render_out! */
#pragma GCC optimize("Os", "no-tree-loop-distribute-patterns")
#include <stdint.h>
#include "digitakt-mk1/core3.h"
#include "../common/protocol.h"
#include "../common/keyscale.h"

extern void rack_push_delta(uint8_t op, uint8_t p1, uint8_t p2, uint8_t p3);
extern void core_additem(void *menu, const void *row);

/* Verified OS 1.54 MIDI loopback addresses */
#define FW_AUTO_CH      (*(volatile uint32_t *)0x4197c6fcu)
#define FW_TRACK_CH     ((volatile uint32_t  *)0x4197c700u)
#define FW_FX_CH        (*(volatile uint32_t *)0x4197c740u)
#define FW_IN_PORTS     (*(volatile uint32_t *)0x4197c754u)
#define FW_MIDI_SEM     ((void *)0x421a9d34u)
#define FW_USB_QUEUE    ((void *)0x421a9d5cu)
#define FW_DIN_QUEUE    ((void *)0x421a9d7cu)
#define FW_QUEUE_SEND(q, m) (((void (*)(void *, void *))0x40001b7au)((q), (m)))
#define FW_SEM_POST(s)      (((void (*)(void *))0x40001840u)((s)))

/* Shared with cpu1/audio.c and cpu1_ext/poly_ui.c (0xFF = stock external MIDI) */
volatile uint8_t g_poly_ch_to_mt[16] = {
    0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,
    0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF
};
volatile uint8_t g_poly_enabled_mask = 0u;
static volatile uint8_t g_loopback_on = 1u;
static struct keyscale_cfg g_keyscale;
static uint8_t g_keyscale_mt;
static int8_t g_keyscale_shift;
static uint8_t g_keyscale_note_map[8][128];
volatile uint8_t g_ks_t18_targets = 0u;
volatile int8_t  g_ks_t18_tr[8];
uint8_t g_step_chords[8][64][4]; /* 0=empty/untouched, 1..128=MIDI note 0..127 */

uint8_t ks_t18_apply_note(uint8_t t, uint8_t note)
{
    int shift;
    if (!g_keyscale.enabled || t >= 8u || !(g_ks_t18_targets & (1u << t)))
        return note;
    shift = (int)g_keyscale_shift + (int)g_ks_t18_tr[t];
    return keyscale_note(note, shift, g_keyscale.root, g_keyscale.scale_mask);
}

/* seq-events hook: T1-T8 KeyScale transpose + T9-T16 custom Step-Chord overlay. */
void ks_fire_notes(int32_t track, int32_t step, int8_t notes[4])
{
    if (track >= 8 && track < 16 && step >= 0 && step < 64) {
        const uint8_t *c = g_step_chords[track - 8][step];
        if (c[0]) {
            int base = (int)c[0] - 1;
            notes[0] = (int8_t)base;
            notes[1] = c[1] ? (int8_t)(((int)c[1] - 1) - base) : 0;
            notes[2] = c[2] ? (int8_t)(((int)c[2] - 1) - base) : 0;
            notes[3] = c[3] ? (int8_t)(((int)c[3] - 1) - base) : 0;
        }
        return;
    }
    if (!g_keyscale.enabled || track < 0 || track >= 8) return;
    if (!(g_ks_t18_targets & (1u << track)) || notes[0] < 0) return;
    notes[0] = (int8_t)ks_t18_apply_note((uint8_t)track, (uint8_t)notes[0]);
}

void keyscale_t18_resident_set(uint8_t targets, const int8_t tr[8])
{
    uint32_t i;
    g_ks_t18_targets = targets;
    if (!tr) return;
    for (i = 0; i < 8u; i++) {
        int8_t v = tr[i];
        if (v < -48) v = -48;
        if (v >  48) v =  48;
        g_ks_t18_tr[i] = v;
    }
}

/* Called across the resident/ext image boundary; never retain an ext pointer. */
void keyscale_resident_set(uint8_t source_mt, const struct keyscale_cfg *cfg)
{
    uint32_t i, n;
    const uint8_t *a, *b;
    int same = 1;
    if (source_mt >= 8u || !cfg) return;
    a = (const uint8_t *)&g_keyscale;
    b = (const uint8_t *)cfg;
    if (g_keyscale_mt != source_mt) same = 0;
    for (i = 0; i < sizeof(g_keyscale); i++) if (a[i] != b[i]) same = 0;
    if (same) return;
    if (!cfg->enabled && (!g_keyscale.enabled || g_keyscale_mt != source_mt)) return;
    if (g_keyscale.enabled &&
        ((!cfg->enabled && g_keyscale_mt == source_mt) ||
         (cfg->enabled && (g_keyscale_mt != source_mt ||
                           g_keyscale.source_ch != (cfg->source_ch & 15u))))) {
        for (i = 0; i < 8u; i++) for (n = 0; n < 128u; n++) {
            uint8_t mapped = g_keyscale_note_map[i][n];
            if (mapped) {
                rack_push_delta((uint8_t)(D_OP_NOTE | i), (uint8_t)(mapped - 1u), 0u, 0u);
                g_keyscale_note_map[i][n] = 0u;
            }
        }
    }
    if (!cfg->enabled) {
        if (g_keyscale.enabled && g_keyscale_mt == source_mt) {
            g_keyscale.enabled = 0u;
            g_keyscale.targets = 0u;
        }
        return;
    }
    if (!g_keyscale.enabled || g_keyscale_mt != source_mt ||
        g_keyscale.source_ch != (cfg->source_ch & 15u))
        g_keyscale_shift = 0;
    g_keyscale_mt = source_mt;
    /* Avoid compiler-emitted memcpy in the resident image. */
    g_keyscale.enabled = cfg->enabled;
    g_keyscale.source_ch = cfg->source_ch;
    g_keyscale.targets = cfg->targets;
    g_keyscale.root = cfg->root;
    g_keyscale.scale_mask = cfg->scale_mask;
    for (i = 0; i < 8u; i++) g_keyscale.transpose[i] = cfg->transpose[i];
    g_keyscale.reserved[0] = cfg->reserved[0];
    g_keyscale.reserved[1] = cfg->reserved[1];
    g_keyscale.enabled = cfg->enabled ? 1u : 0u;
    g_keyscale.source_ch &= 15u;
    g_keyscale.root %= 12u;
    g_keyscale.scale_mask &= 0x0FFFu;
    for (i = 0; i < 8u; i++) {
        if (g_keyscale.transpose[i] < -48) g_keyscale.transpose[i] = -48;
        if (g_keyscale.transpose[i] >  48) g_keyscale.transpose[i] =  48;
    }
}

/* 64-entry loopback queue flushed on ev_render_out */
#define LB_RING_N    64u
#define LB_RING_MASK (LB_RING_N - 1u)
struct lb_msg {
    uint32_t len;
    uint8_t *data_ptr;
    void    *queue;
    uint8_t  bytes[4];
};
static struct lb_msg     g_lb_ring[LB_RING_N];
static volatile uint32_t g_lb_wr;
static volatile uint32_t g_lb_rd;

static int is_valid_fx_cc(uint8_t cc)
{
    if (cc >= 24u  && cc <= 31u)  return 1;
    if (cc >= 85u  && cc <= 92u)  return 1;
    if (cc >= 102u && cc <= 109u) return 1;
    if (cc >= 111u && cc <= 119u) return 1;
    return 0;
}

static void lb_enqueue(uint32_t len, const uint8_t *msg)
{
    uint32_t ports = FW_IN_PORTS;
    void *q = 0;
    uint32_t wr, i;
    struct lb_msg *m;

    if (ports & 1u)      q = FW_DIN_QUEUE;
    else if (ports & 2u) q = FW_USB_QUEUE;
    if (!q || len > 4u)  return;

    wr = g_lb_wr;
    if ((wr - g_lb_rd) >= LB_RING_N) return;
    m = &g_lb_ring[wr & LB_RING_MASK];
    m->len      = len;
    m->queue    = q;
    m->data_ptr = m->bytes;
    for (i = 0; i < len; i++) m->bytes[i] = msg[i];
    __asm__ volatile ("" ::: "memory");
    g_lb_wr = wr + 1u;
}

int32_t midi_route_intercept(uint32_t len, const uint8_t *msg, int32_t is_note)
{
    uint8_t st, ch, mt;
    (void)is_note;
    if (!msg || len < 2u || len > 5u) return 0;

    st = msg[0] & 0xF0u;
    if (st < 0x80u || st >= 0xF0u) return 0;
    ch = msg[0] & 0x0Fu;

    /* A KeyScale source sequence sets the live transpose; it is not audible. */
    if (g_keyscale.enabled && ch == g_keyscale.source_ch &&
        (st == 0x90u || st == 0x80u)) {
        if (st == 0x90u && len >= 3u && (msg[2] & 127u))
            g_keyscale_shift = (int8_t)((int)(msg[1] & 127u) - 60);
        return 1;
    }

    /* 1. Opt-in CPU 2 Polyphonic Track Routing (Tracks 9-16) */
    mt = g_poly_ch_to_mt[ch];
    if (mt < 8u) {
        if (g_keyscale.enabled) {
            uint8_t in_note = msg[1] & 127u;
            uint8_t mapped = g_keyscale_note_map[mt][in_note];
            /* An active mapped note owns its note-off, even after opt-out. */
            if ((st == 0x80u || (st == 0x90u && len >= 3u && !(msg[2] & 127u))) &&
                len >= 2u && mapped) {
                g_keyscale_note_map[mt][in_note] = 0u;
                rack_push_delta((uint8_t)(D_OP_NOTE | mt), (uint8_t)(mapped - 1u), 0u, 0u);
                return 1;
            }
            if ((g_keyscale.targets & (1u << mt)) &&
                st == 0x90u && len >= 3u && (msg[2] & 127u)) {
                int shift = (int)g_keyscale_shift + (int)g_keyscale.transpose[mt];
                uint8_t out_note = keyscale_note(in_note, shift, g_keyscale.root,
                                                 g_keyscale.scale_mask);
                /* Retriggers first terminate the old mapped pitch. */
                if (mapped)
                    rack_push_delta((uint8_t)(D_OP_NOTE | mt), (uint8_t)(mapped - 1u), 0u, 0u);
                g_keyscale_note_map[mt][in_note] = (uint8_t)(out_note + 1u);
                rack_push_delta((uint8_t)(D_OP_NOTE | mt), out_note, msg[2] & 127u, 1u);
                return 1;
            }
        }
        if (st == 0x90u && len >= 3u) {
            uint8_t vel = msg[2] & 127u;
            rack_push_delta((uint8_t)(D_OP_NOTE | mt), msg[1] & 127u, vel, vel ? 1u : 0u);
            return 1;
        }
        if (st == 0x80u && len >= 2u) {
            rack_push_delta((uint8_t)(D_OP_NOTE | mt), msg[1] & 127u, 0u, 0u);
            return 1;
        }
        if (st == 0xE0u && len >= 3u) {
            rack_push_delta((uint8_t)(D_OP_POLY_PARAM | mt), 17u, msg[2] & 127u, 0u);
            return 1;
        }
        if (st == 0xD0u && len >= 2u) {
            rack_push_delta((uint8_t)(D_OP_POLY_PARAM | mt), 39u, msg[1] & 127u, 0u);
            return 1;
        }
        if (st == 0xB0u && len >= 3u) {
            uint8_t cc = msg[1] & 127u;
            if (cc == 1u) {
                rack_push_delta((uint8_t)(D_OP_POLY_PARAM | mt), 18u, msg[2] & 127u, 0u);
                return 1;
            }
            if (cc == 123u) {
                rack_push_delta((uint8_t)(D_OP_NOTE | mt), 0xFFu, 0u, 0u);
                if (g_keyscale.enabled && (g_keyscale.targets & (1u << mt))) {
                    uint32_t n;
                    for (n = 0; n < 128u; n++) g_keyscale_note_map[mt][n] = 0u;
                }
                return 1;
            }
        }
        /* Consume other messages on CPU 2 virtual channels so they don't hit DIN/USB */
        return 1;
    }

    /* 2. Full MIDI Loopback Parity (audio tracks 0..7, AUTO_CH, FX_CH) */
    if (!g_loopback_on) return 0;
    if (ch == (FW_AUTO_CH & 0x0Fu)) {
        lb_enqueue(len, msg);
        return 1;
    }
    if (ch == (FW_FX_CH & 0x0Fu)) {
        if (st == 0xB0u && len >= 2u && !is_valid_fx_cc(msg[1] & 127u)) return 0;
        lb_enqueue(len, msg);
        return 1;
    }
    {
        uint32_t t;
        for (t = 0; t < 8u; t++) {
            if (ch == (FW_TRACK_CH[t] & 0x0Fu)) {
                lb_enqueue(len, msg);
                return 1;
            }
        }
    }
    return 0;
}

void router_flush(void)
{
    int did = 0;
    while (g_lb_rd != g_lb_wr) {
        uint32_t rd = g_lb_rd;
        struct lb_msg *m = &g_lb_ring[rd & LB_RING_MASK];
        FW_QUEUE_SEND(m->queue, m);
        g_lb_rd = rd + 1u;
        did = 1;
    }
    if (did) FW_SEM_POST(FW_MIDI_SEM);
}

/* ---- SETTINGS > "MIDI LOOPBACK" row via core_additem ------------------- */
/* Stock label dispatch at 0x400c41ea returns a string via A0. */
extern void lb_row_label(void);
static void lb_row_invalidate(void **storage)
{
    if (storage && *storage)
        fw_invalidate((char *)*storage + 0x38);  /* the menu's View subobject */
}
static void lb_row_select(void **functor, void *arg)
{
    (void)arg;
    g_loopback_on ^= 1u;
    lb_row_invalidate(functor);
}
/* OS 1.54 passes the MenuItem between the payload and the draw/change args. */
static void lb_row_draw(void *ctx, void *row, void *bmp, int32_t x, int32_t y)
{
    (void)ctx;
    (void)row;
    fw_textf(bmp, fw_font5, x - 18, y + 2, 20, "%s", g_loopback_on ? "ON" : "OFF");
}
static void lb_row_change(void **functor, void *row, int32_t dir)
{
    (void)row;
    g_loopback_on = (uint8_t)(dir > 0 ? 1u : 0u);
    lb_row_invalidate(functor);
}

static const void *const g_lb_row[4] = {
    (const void *)lb_row_label,
    (const void *)lb_row_select,
    (const void *)lb_row_draw,
    (const void *)lb_row_change
};

void router_settings(void *menu)
{
    core_additem(menu, g_lb_row);
}
