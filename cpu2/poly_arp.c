/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Phase 3: Digitone-style 16-step Polyphonic Arpeggiator on CPU 2 (MIDI Tracks 9-16, mt = 0..7).
 *   - 8 modes: OFF, TRUE, UP, DOWN, CYC, SHUF, RND, CHRD
 *   - 8 tempo-synced rates: 1/4, 1/8, 1/8T, 1/16, 1/16T, 1/32, 1/32T, 1/64
 *   - 16-step ON/OFF mask + per-step +-24 semitone offset + A.LEN (1..16) + GATE + HOLD latch
 *   - Live arp_step playhead & arp_on_mask reported in fx_status for 30 fps 16-bar UI! */
#include <stdint.h>
#include "../common/protocol.h"

extern void poly_note_on(uint8_t trk, uint8_t note, uint8_t vel);
extern void poly_note_off(uint8_t trk, uint8_t note);

#define ARP_TRACKS    8u
#define ARP_MAX_HELD  8u
#define ARP_MAX_OUT   4u

enum arp_mode {
    ARP_OFF  = 0,
    ARP_TRUE = 1,
    ARP_UP   = 2,
    ARP_DOWN = 3,
    ARP_CYC  = 4,
    ARP_SHUF = 5,
    ARP_RND  = 6,
    ARP_CHRD = 7,
    ARP_MODE_COUNT = 8
};

struct arp_trk {
    /* Config */
    uint8_t  mode;
    uint8_t  rate;       /* 0..7 */
    uint8_t  oct;        /* 1..4 */
    uint8_t  len;        /* 1..16 */
    uint8_t  gate;       /* 1..127 */
    uint8_t  hold;       /* 0/1 */
    uint16_t step_mask;  /* bits 0..15 */
    int8_t   step_ofs[16];
    uint8_t  step_vel[16];
    /* Held chord buffer */
    uint8_t  held_notes[ARP_MAX_HELD];
    uint8_t  held_vel[ARP_MAX_HELD];
    uint8_t  held_cnt;
    uint8_t  phys_held_cnt;
    /* Runtime */
    uint8_t  cur_step;
    uint8_t  note_idx;
    uint8_t  oct_idx;
    int8_t   cyc_dir;
    uint32_t blk_cnt;
    uint32_t gate_rem;
    uint8_t  out_notes[ARP_MAX_OUT];
    uint8_t  out_cnt;
    uint32_t rng;
};

static struct arp_trk g_arp[ARP_TRACKS];
static uint8_t g_disp_trk;

static uint32_t arp_rand(struct arp_trk *a)
{
    uint32_t x = a->rng;
    if (!x) x = 0x12345678u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    a->rng = x;
    return x;
}

static void release_out_notes(uint8_t mt, struct arp_trk *a)
{
    uint8_t i;
    for (i = 0; i < a->out_cnt; i++) {
        poly_note_off(mt, a->out_notes[i]);
    }
    a->out_cnt  = 0u;
    a->gate_rem = 0u;
}

void poly_arp_init(void)
{
    uint8_t m, s;
    g_disp_trk = 0u;
    for (m = 0; m < ARP_TRACKS; m++) {
        struct arp_trk *a = &g_arp[m];
        a->mode      = ARP_OFF;
        a->rate      = 3u;     /* 1/16 */
        a->oct       = 1u;
        a->len       = 16u;
        a->gate      = 72u;
        a->hold      = 0u;
        a->step_mask = 0xFFFFu;
        for (s = 0; s < 16u; s++) { a->step_ofs[s] = 0; a->step_vel[s] = 0; }
        a->held_cnt      = 0u;
        a->phys_held_cnt = 0u;
        a->cur_step      = 0u;
        a->note_idx      = 0u;
        a->oct_idx       = 0u;
        a->cyc_dir       = 1;
        a->blk_cnt       = 0u;
        a->gate_rem      = 0u;
        a->out_cnt       = 0u;
        a->rng           = 0x9E3779B9u ^ ((uint32_t)(m + 1u) * 0x85EBCA6Bu);
    }
}

void poly_arp_set_disp_trk(uint8_t mt)
{
    if (mt < ARP_TRACKS) g_disp_trk = mt;
}

void poly_arp_set_cfg(uint8_t mt, uint8_t param, uint8_t val)
{
    struct arp_trk *a;
    if (mt >= ARP_TRACKS) return;
    a = &g_arp[mt];
    switch (param) {
    case 0:
        val %= ARP_MODE_COUNT;
        if (val != a->mode) {
            release_out_notes(mt, a);
            a->mode = val;
            if (val == ARP_OFF) {
                a->held_cnt = 0u;
                a->phys_held_cnt = 0u;
            }
        }
        break;
    case 1: a->rate = (uint8_t)(val & 7u); break;
    case 2: a->oct  = (uint8_t)(val < 1u ? 1u : (val > 4u ? 4u : val)); break;
    case 3:
        a->len = (uint8_t)(val < 1u ? 1u : (val > 16u ? 16u : val));
        if (a->cur_step >= a->len) a->cur_step = 0u;
        break;
    case 4: a->gate = (uint8_t)(val < 1u ? 1u : (val > 127u ? 127u : val)); break;
    case 5:
        a->hold = val ? 1u : 0u;
        if (!a->hold && a->phys_held_cnt == 0u) {
            release_out_notes(mt, a);
            a->held_cnt = 0u;
        }
        break;
    default: break;
    }
}

void poly_arp_set_step(uint8_t mt, uint8_t step, int8_t ofs, uint8_t flags)
{
    struct arp_trk *a;
    if (mt >= ARP_TRACKS || step >= 16u) return;
    a = &g_arp[mt];
    if (ofs < -24) ofs = -24;
    if (ofs > 24)  ofs = 24;
    a->step_ofs[step] = ofs;
    if (flags & 1u) a->step_mask |= (uint16_t)(1u << step);
    else    a->step_mask &= (uint16_t)~(1u << step);
    a->step_vel[step] = (uint8_t)((flags >> 1) & 3u);
}

static void insert_sorted(struct arp_trk *a, uint8_t note, uint8_t vel)
{
    uint8_t i;
    for (i = 0; i < a->held_cnt; i++) {
        if (a->held_notes[i] == note) { a->held_vel[i] = vel; return; }
    }
    if (a->held_cnt >= ARP_MAX_HELD) return;
    a->held_notes[a->held_cnt] = note;
    a->held_vel[a->held_cnt]   = vel;
    a->held_cnt++;
}

static void remove_note(struct arp_trk *a, uint8_t note)
{
    uint8_t i, j;
    for (i = 0; i < a->held_cnt; i++) {
        if (a->held_notes[i] == note) {
            for (j = i; j + 1u < a->held_cnt; j++) {
                a->held_notes[j] = a->held_notes[j + 1u];
                a->held_vel[j]   = a->held_vel[j + 1u];
            }
            a->held_cnt--;
            return;
        }
    }
}

static uint8_t pick_sorted_idx(const struct arp_trk *a, uint8_t ord_idx)
{
    uint8_t sorted[ARP_MAX_HELD];
    uint8_t i, j, n = a->held_cnt;
    for (i = 0; i < n; i++) sorted[i] = i;
    for (i = 0; i < n; i++) {
        for (j = i + 1u; j < n; j++) {
            if (a->held_notes[sorted[j]] < a->held_notes[sorted[i]]) {
                uint8_t t = sorted[i]; sorted[i] = sorted[j]; sorted[j] = t;
            }
        }
    }
    return sorted[ord_idx % n];
}

int poly_arp_feed_note(uint8_t mt, uint8_t note, uint8_t vel, int is_on)
{
    struct arp_trk *a;
    if (mt >= ARP_TRACKS) return 0;
    a = &g_arp[mt];
    if (a->mode == ARP_OFF) return 0;

    if (note == 0xFFu) {
        release_out_notes(mt, a);
        a->held_cnt = 0u;
        a->phys_held_cnt = 0u;
        return 1;
    }

    if (is_on && vel > 0u) {
        if (a->hold && a->phys_held_cnt == 0u) {
            /* New latched chord replaces the previous one */
            a->held_cnt = 0u;
        }
        a->phys_held_cnt++;
        if (a->held_cnt == 0u) {
            a->cur_step = 0u;
            a->note_idx = 0u;
            a->oct_idx  = 0u;
            a->cyc_dir  = 1;
            a->blk_cnt  = 0u; /* fire step 0 immediately */
        }
        insert_sorted(a, note & 127u, vel & 127u);
    } else {
        if (a->phys_held_cnt > 0u) a->phys_held_cnt--;
        if (!a->hold) {
            remove_note(a, note & 127u);
            if (a->held_cnt == 0u) release_out_notes(mt, a);
        }
    }
    return 1;
}

static uint32_t clamp_note(int32_t n)
{
    if (n < 0) return 0u;
    if (n > 127) return 127u;
    return (uint32_t)n;
}

void poly_arp_tick(uint16_t tempo_bpm120, struct fx_status *st)
{
    static const uint8_t rate_div[8] = { 1, 2, 3, 4, 6, 8, 12, 16 };
    uint32_t tempo = (tempo_bpm120 >= 2400u && tempo_bpm120 <= 48000u) ? tempo_bpm120 : 14400u;
    uint8_t mt, on_mask = 0u;

    for (mt = 0; mt < ARP_TRACKS; mt++) {
        struct arp_trk *a = &g_arp[mt];
        uint32_t step_blocks;
        if (a->mode == ARP_OFF) continue;
        on_mask |= (uint8_t)(1u << mt);

        if (a->held_cnt == 0u) continue;

        if (a->gate_rem > 0u) {
            a->gate_rem--;
            if (a->gate_rem == 0u) release_out_notes(mt, a);
        }

        if (a->blk_cnt > 0u) {
            a->blk_cnt--;
            continue;
        }

        step_blocks = (10800000u / (uint32_t)rate_div[a->rate & 7u]) / tempo;
        if (step_blocks < 2u) step_blocks = 2u;

        release_out_notes(mt, a);

        if (a->step_mask & (uint16_t)(1u << a->cur_step)) {
            int32_t ofs = (int32_t)a->step_ofs[a->cur_step] + (int32_t)a->oct_idx * 12;
            if (a->mode == ARP_CHRD) {
                uint8_t k, cnt = a->held_cnt > ARP_MAX_OUT ? ARP_MAX_OUT : a->held_cnt;
                for (k = 0; k < cnt; k++) {
                    uint8_t n = (uint8_t)clamp_note((int32_t)a->held_notes[k] + ofs);
                    uint8_t tier = a->step_vel[a->cur_step];
                    uint8_t vel = tier == 1u ? (uint8_t)(a->held_vel[k] >> 1) :
                                  tier == 2u ? (uint8_t)((a->held_vel[k] * 3u) >> 2) :
                                  tier == 3u ? 127u : a->held_vel[k];
                    poly_note_on(mt, n, vel);
                    a->out_notes[k] = n;
                }
                a->out_cnt = cnt;
            } else {
                uint8_t idx = 0u, n;
                uint8_t hc = a->held_cnt;
                if (a->mode == ARP_TRUE) {
                    idx = (uint8_t)(a->note_idx % hc);
                } else if (a->mode == ARP_UP || a->mode == ARP_CYC) {
                    idx = pick_sorted_idx(a, a->note_idx);
                } else if (a->mode == ARP_DOWN) {
                    idx = pick_sorted_idx(a, (uint8_t)(hc - 1u - (a->note_idx % hc)));
                } else {
                    idx = (uint8_t)(arp_rand(a) % hc);
                }
                n = (uint8_t)clamp_note((int32_t)a->held_notes[idx] + ofs);
                {
                    uint8_t tier = a->step_vel[a->cur_step];
                    uint8_t vel = tier == 1u ? (uint8_t)(a->held_vel[idx] >> 1) :
                                  tier == 2u ? (uint8_t)((a->held_vel[idx] * 3u) >> 2) :
                                  tier == 3u ? 127u : a->held_vel[idx];
                    poly_note_on(mt, n, vel);
                }
                a->out_notes[0] = n;
                a->out_cnt = 1u;
            }
            a->gate_rem = (step_blocks * (uint32_t)a->gate) >> 7;
            if (a->gate_rem == 0u) a->gate_rem = 1u;
        }

        /* Advance note/octave/step counters */
        if (a->mode == ARP_CYC && a->held_cnt > 1u) {
            int32_t ni = (int32_t)a->note_idx + a->cyc_dir;
            if (ni >= (int32_t)a->held_cnt - 1) {
                a->note_idx = (uint8_t)(a->held_cnt - 1u);
                a->cyc_dir  = -1;
            } else if (ni <= 0) {
                a->note_idx = 0u;
                a->cyc_dir  = 1;
                a->oct_idx  = (uint8_t)((a->oct_idx + 1u) % a->oct);
            } else {
                a->note_idx = (uint8_t)ni;
            }
        } else {
            a->note_idx++;
            if (a->note_idx >= a->held_cnt) {
                a->note_idx = 0u;
                a->oct_idx  = (uint8_t)((a->oct_idx + 1u) % a->oct);
            }
        }

        a->cur_step = (uint8_t)((a->cur_step + 1u) % a->len);
        a->blk_cnt  = step_blocks - 1u;
    }

    st->arp_on_mask  = on_mask;
    st->arp_disp_trk = g_disp_trk;
    st->arp_step     = g_arp[g_disp_trk].cur_step;
    st->arp_flags    = (g_arp[g_disp_trk].mode != ARP_OFF && g_arp[g_disp_trk].held_cnt > 0u) ? 1u : 0u;
}
