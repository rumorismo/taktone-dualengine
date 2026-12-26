/* SPDX-License-Identifier: MIT */
/* CPU 1 audio bridge (ZERO CPU 1 audio DSP — Mailbox Split fast plane + 64-entry Control Delta Queue). */
#pragma GCC optimize("Os", "no-tree-loop-distribute-patterns")
#include <stdint.h>
#include "digitakt-mk1/core3.h"
#include "../common/protocol.h"

struct rack_fx_hdr g_ui_fx_hdr;
struct fx_status   g_ui_fx_status;
volatile uint8_t   g_ui_fx_global_bypass = 0;
volatile uint8_t   g_ui_bus_send[4] = { 127, 127, 127, 0 };
extern volatile uint8_t g_poly_enabled_mask;
extern uint8_t ks_t18_apply_note(uint8_t t, uint8_t note);

/* 64-entry SPSC ring buffer (UI task produces, audio IRQ drains up to 16/block into mailbox) */
#define DELTA_RING_N    64u
#define DELTA_RING_MASK (DELTA_RING_N - 1u)
static struct ctrl_delta g_delta_ring[DELTA_RING_N];
static volatile uint32_t g_delta_wr;
static volatile uint32_t g_delta_rd;

static struct rack_req  g_req;
static int32_t          g_dry_fx_in[64];
static int32_t          g_pending_fx_out[64];
static int32_t          g_presum_fx_in[64];
static uint8_t          g_block_send[4] = {127, 127, 127, 0};
static uint8_t          g_dry_aux, g_inflight_aux, g_pending_aux;
static uint8_t          g_dry_mashup;
static uint8_t          g_dry_fx_valid;
static uint8_t          g_pending_fx_valid;
static uint8_t          g_inflight_fx;
static uint8_t          g_last_eng[RACK_TRACKS];

static int32_t scale_send(int32_t v, unsigned s)
{
    int32_t hi, lo, prod;
    if (s == 0u) return 0;
    if (s >= 127u) return v;
    /* Division-free fixed-point scaling (~1/127 = 1/128 + 1/16384), exact at 0 and 127. */
    hi = v >> 7;
    lo = v & 127;
    prod = hi * (int32_t)s;
    return prod + (prod >> 7) + ((lo * (int32_t)s) >> 7);
}

void rack_capture_presum(const uint32_t *args)
{
    typedef void (*mix_fn)(int32_t *, const int32_t *, int32_t *, const int32_t *);
    mix_fn mix = (mix_fn)0x4007197eu;
    const int32_t *inc = (const int32_t *)(uintptr_t)args[3];
    const int32_t *src = (const int32_t *)(uintptr_t)args[1];
    const int32_t *coeff = (const int32_t *)(uintptr_t)args[2];
    int32_t tmp_coeff[10], tmp_inc[10];
    unsigned ch, i;
    for (i = 0; i < 4u; i++) g_block_send[i] = g_ui_bus_send[i];
    g_dry_mashup = g_ui_fx_hdr.flags & RK_F_MASHUP;
    if (g_dry_mashup || (g_block_send[0] == 127u && g_block_send[1] == 127u && g_block_send[2] == 127u))
        return;
    if ((g_block_send[0] | g_block_send[2]) == 0u)
        return;
    for (ch = 0; ch < 2; ch++) {
        for (i = 0; i < 10; i++) {
            unsigned s = g_block_send[i < 8 ? 0 : 2];
            tmp_coeff[i] = scale_send(coeff[ch * 10 + i], s);
            tmp_inc[i] = scale_send(inc[ch * 10 + i], s);
        }
        mix(g_presum_fx_in + ch, src, tmp_coeff, tmp_inc);
    }
}

static int32_t sat_add32(int32_t a, int32_t b)
{
    int32_t s = (int32_t)((uint32_t)a + (uint32_t)b);
    if (((a ^ s) & (b ^ s)) < 0) return a < 0 ? (int32_t)0x80000000u : 0x7fffffff;
    return s;
}

void rack_push_delta(uint8_t op, uint8_t p1, uint8_t p2, uint8_t p3)
{
    uint32_t wr = g_delta_wr;
    if ((wr - g_delta_rd) >= DELTA_RING_N) return;
    g_delta_ring[wr & DELTA_RING_MASK].op = op;
    g_delta_ring[wr & DELTA_RING_MASK].p1 = p1;
    g_delta_ring[wr & DELTA_RING_MASK].p2 = p2;
    g_delta_ring[wr & DELTA_RING_MASK].p3 = p3;
    __asm__ volatile ("" ::: "memory");
    g_delta_wr = wr + 1u;
}

static uint8_t machine_to_engine(uint8_t mid)
{
    if (mid == 7u)  return ENG_SOPHIE;
    if (mid == 8u)  return ENG_STRING;
    if (mid == 9u)  return ENG_DTFM;
    if (mid >= 20u && mid <= 26u) return (uint8_t)(ENG_MONO_SIN + (mid - 20u));
    if (mid == 27u) return ENG_MACRO;
    if (mid == 28u) return ENG_MONO_CHORD;
    if (mid == 29u) return ENG_SH101;
    if (mid == 33u) return ENG_DIGIWAVE;
    if (mid == 34u) return ENG_ZIBENS;
    if (mid == 35u) return ENG_UNDERTONE;
    if (mid == 36u) return ENG_VILNIS;
    if (mid == 69u) return ENG_OB1;
    if (mid == 90u) return ENG_LYRA;
    return ENG_OFF;
}

static inline uint8_t src_u7(int t, int k)
{
    int32_t v = cm_src_value(t, k) >> 8;
    return (uint8_t)(v < 0 ? 0 : (v > 127 ? 127 : v));
}

static uint32_t pitch_q7(int32_t pitch_16_16)
{
    int32_t q = pitch_16_16 >> 9;
    return q < 0 ? 0u : (uint32_t)q;
}

static int32_t k_clamp(int32_t value, int32_t max)
{
    int32_t v = value >> 8;
    return v < 0 ? 0 : v > max ? max : v;
}
static int32_t k_zone(int32_t value, int32_t n)
{
    int32_t v = value >> 8;
    return (v < 0 ? 0 : v > 127 ? 127 : v) * n >> 7;
}
static int32_t k_fine(int32_t value)
{
    int32_t v = (value < 0 ? 0 : value > 0x7f00 ? 0x7f00 : value) - 0x4000;
    return v <= 0 ? v * 2 : v * 128 / 63;
}

static int fx_needed(void)
{
    unsigned i;
    if (g_ui_fx_hdr.flags & RK_F_MASHUP) return 1;
    if (g_poly_enabled_mask != 0u || g_ui_fx_status.poly_active_mask != 0u) return 1;
    if (g_ui_fx_global_bypass) return 0;
    if (g_ui_fx_status.slot_active_mask != 0u) return 1;
    for (i = 0; i < RACK_FX_SLOTS; i++) {
        if (g_ui_fx_hdr.slot_fx[i] != FX_OFF && (g_ui_fx_hdr.slot_flags[i] & SL_F_EN)) return 1;
    }
    return 0;
}

static void build_track_ctrl(int t, uint8_t eng, struct track_ctrl *c, uint32_t pending_trigs)
{
    int32_t phase = fw_amp_level[2 * t];
    int32_t level = fw_amp_level[2 * t + 1];
    int32_t abs_l = level < 0 ? (level == (int32_t)0x80000000 ? 0x7fffffff : -level) : level;
    uint8_t flags = 0;
    unsigned i;

    c->engine = eng;
    if (eng == ENG_OFF) {
        c->flags = 0;
        for (i = 0; i < 14; i++) c->p[i] = 0;
        c->inc1 = 0;
        c->u.inc2 = 0;
        g_last_eng[t] = ENG_OFF;
        return;
    }

    if (pending_trigs & (1u << t)) flags |= TRK_F_TRIG;
    if (phase != 0 || abs_l > (1 << 19)) flags |= TRK_F_AMP_AWAKE;
    if (phase != 0 || level != 0) flags |= TRK_F_AMP_NONZERO;
    if (eng != g_last_eng[t]) { flags |= TRK_F_RESET; g_last_eng[t] = eng; }
    c->flags = flags;

    if (eng == ENG_OB1) {
        int32_t note = fw_voice_note[t];
        int32_t nm = note >> 16;
        if (nm >= 0 && nm <= 127) {
            uint8_t kn = ks_t18_apply_note((uint8_t)t, (uint8_t)nm);
            note += ((int32_t)kn - nm) << 16;
        }
        int32_t frq1 = k_clamp(cm_src_value(t, 0), 63) - 32;
        int32_t frq2 = k_clamp(cm_src_value(t, 4), 63) - 32;
        int32_t p1 = note + frq1 * 65536 + k_fine(cm_src_value(t, 1));
        int32_t p2 = note + frq2 * 65536 + k_fine(cm_src_value(t, 5));
        int32_t typ1 = cm_src_value(t, 2), typ2 = cm_src_value(t, 6);
        c->inc1   = pitch_q7(p1);
        c->u.inc2 = pitch_q7(p2);
        c->p[0] = (uint8_t)(((typ1 >= 0x80) ? 64 : 0) + k_clamp(cm_src_value(t, 3), 63));
        c->p[1] = (uint8_t)(((typ2 >= 0x80) ? 64 : 0) + k_clamp(cm_src_value(t, 7), 63));
        c->p[2] = (uint8_t)(k_zone(cm_src_value(t, 8), 3) * 3 + k_zone(cm_src_value(t, 9), 3));
        c->p[3] = (uint8_t)(k_zone(cm_src_value(t, 11), 3) * 3 + k_zone(cm_src_value(t, 12), 3));
        c->p[4] = (uint8_t)(k_zone(cm_src_value(t, 13), 2) | (k_zone(cm_src_value(t, 10), 2) << 1));
        c->p[5] = (uint8_t)k_zone(cm_src_value(t, 14), 3);
        return;
    }

    {
        int32_t raw_note = fw_voice_note[t];
        int32_t nm = raw_note >> 16;
        if (nm >= 0 && nm <= 127) {
            uint8_t kn = ks_t18_apply_note((uint8_t)t, (uint8_t)nm);
            raw_note += ((int32_t)kn - nm) << 16;
        }
        int32_t tune_16_16 = ((int32_t)cm_src_value(t, 0) - 0x4000) << 8;
        int32_t note_16_16 = raw_note + tune_16_16;

        if (eng == ENG_SOPHIE) {
            int32_t p = note_16_16 + 0x30000;
            uint32_t inc;
            if (p < 0) p = 0;
            if (p > 0x570000) p = 0x570000;
            inc = fw_pitch_tab[(uint32_t)p / 384u] >> 23;
            c->inc1 = inc < 8u ? 8u : inc;
            c->p[0] = (uint8_t)((src_u7(t, 1) >> 3) & 3u);
            c->p[1] = src_u7(t, 2);
            c->p[2] = src_u7(t, 4);
            c->p[3] = src_u7(t, 5);
            c->p[4] = src_u7(t, 6);
            c->p[5] = src_u7(t, 7);
            c->u.ext[0] = (uint8_t)((fw_voice_vel[t] >> 8) & 127);
            c->u.ext[1] = c->u.ext[2] = c->u.ext[3] = 0;
        } else if (eng == ENG_MACRO) {
            c->inc1 = pitch_q7(note_16_16);
            c->p[0] = src_u7(t, 1); c->p[1] = src_u7(t, 2);
            c->p[2] = src_u7(t, 3); c->p[3] = src_u7(t, 4);
            c->p[4] = c->p[5] = c->p[6] = 0;
            c->u.inc2 = 0;
        } else if (eng == ENG_SH101) {
            uint16_t envq = (uint16_t)(abs_l >> 16);
            c->inc1 = pitch_q7(note_16_16);
            c->p[0] = src_u7(t, 1); c->p[1] = src_u7(t, 2);
            c->p[2] = src_u7(t, 4); c->p[3] = src_u7(t, 5);
            c->p[4] = src_u7(t, 6); c->p[5] = src_u7(t, 7);
            c->p[6] = src_u7(t, 3);
            for (i = 0; i < 7; i++) c->p[7 + i] = src_u7(t, 8 + (int)i);
            c->u.ext[0] = (uint8_t)(envq >> 8);
            c->u.ext[1] = (uint8_t)(envq & 0xFFu);
            c->u.ext[2] = c->u.ext[3] = 0;
        } else if (eng == ENG_STRING) {
            c->inc1 = pitch_q7(note_16_16);
            c->p[0] = (uint8_t)k_zone(cm_src_value(t, 1), 4);
            c->p[1] = src_u7(t, 4);
            c->p[2] = src_u7(t, 5);
            c->p[3] = src_u7(t, 2);
            c->p[4] = (uint8_t)k_zone(cm_src_value(t, 6), 5);
            c->p[5] = src_u7(t, 7);
            c->u.ext[0] = (uint8_t)((fw_voice_vel[t] >> 8) & 127);
            c->u.ext[1] = c->u.ext[2] = c->u.ext[3] = 0;
        } else if (eng == ENG_DTFM) {
            c->inc1 = pitch_q7(note_16_16);
            c->p[0] = src_u7(t, 1);
            c->p[1] = src_u7(t, 7);
            c->p[2] = src_u7(t, 2);  c->p[3] = src_u7(t, 4);  c->p[4] = src_u7(t, 8);  c->p[5] = src_u7(t, 11);
            c->p[6] = src_u7(t, 5);  c->p[7] = src_u7(t, 9);  c->p[8] = src_u7(t, 12);
            c->p[9] = src_u7(t, 3);  c->p[10] = src_u7(t, 6); c->p[11] = src_u7(t, 10); c->p[12] = src_u7(t, 13);
            c->p[13] = src_u7(t, 14);
            c->u.ext[0] = (uint8_t)((fw_voice_vel[t] >> 8) & 127);
            c->u.ext[1] = c->u.ext[2] = c->u.ext[3] = 0;
        } else if (eng == ENG_DIGIWAVE || eng == ENG_ZIBENS || eng == ENG_UNDERTONE) {
            c->inc1 = pitch_q7(note_16_16);
            for (i = 0; i < 6; i++) {
                c->p[i]     = src_u7(t, 1 + (int)i);
                c->p[6 + i] = src_u7(t, 8 + (int)i);
            }
            c->u.ext[0] = (uint8_t)((fw_voice_vel[t] >> 8) & 127);
            c->u.ext[1] = c->u.ext[2] = c->u.ext[3] = 0;
        } else if (eng == ENG_VILNIS || eng == ENG_LYRA) {
            c->inc1 = pitch_q7(note_16_16);
            for (i = 0; i < 6; i++) c->p[i] = src_u7(t, 1 + (int)i);
            for (i = 0; i < 7; i++) c->p[6 + i] = src_u7(t, 8 + (int)i);
            c->u.ext[0] = (uint8_t)((fw_voice_vel[t] >> 8) & 127);
            c->u.ext[1] = c->u.ext[2] = c->u.ext[3] = 0;
        } else if (eng >= ENG_MONO_SIN && eng <= ENG_MONO_CHORD) {
            uint8_t b = src_u7(t, 1), cv = src_u7(t, 2), d = src_u7(t, 3);
            uint8_t e = src_u7(t, 4), f  = src_u7(t, 5), g = src_u7(t, 6), h = src_u7(t, 7);
            c->inc1 = pitch_q7(note_16_16);
            if (eng == ENG_MONO_PULS || eng == ENG_MONO_VO) {
                c->p[0] = b; c->p[1] = cv; c->p[2] = e; c->p[3] = d;
                c->p[4] = f; c->p[5] = g;  c->p[6] = h;
            } else if (eng == ENG_MONO_ENS || eng == ENG_MONO_CHORD) {
                c->p[0] = b; c->p[1] = cv; c->p[2] = e; c->p[3] = f;
                c->p[4] = (uint8_t)(64u + (d >> 1));
                c->p[5] = g; c->p[6] = h;
            } else if (eng == ENG_MONO_SAW) {
                c->p[0] = b; c->p[1] = cv; c->p[2] = e; c->p[3] = 0;
                c->p[4] = f; c->p[5] = g;  c->p[6] = h;
            } else if (eng == ENG_MONO_NOIS) {
                c->p[0] = b; c->p[1] = cv; c->p[2] = e; c->p[3] = 0;
                c->p[4] = 0; c->p[5] = 0;  c->p[6] = 0;
            } else if (eng == ENG_MONO_PSIN) {
                c->p[0] = b; c->p[1] = cv; c->p[2] = d; c->p[3] = e;
                c->p[4] = f; c->p[5] = 0;  c->p[6] = 0;
            } else {
                for (i = 0; i < 7; i++) c->p[i] = 0;
            }
            c->u.inc2 = 0;
        }
    }
}

void rack_render_voices(int32_t *blocks)
{
    struct rack_diag *diag = RACK_DIAG;
    uint32_t mask = 0;
    uint32_t seq  = diag->seq;
    int ready     = (diag->status == 4u);
    int complete  = ready && seq && (RACK_REG32(RACK_SHARED_MAIN + SH_OFF_DONE_SEQ) == seq);
    int want_fx;
    uint32_t dcnt = 0u;
    unsigned t, i;

    for (t = 0; t < RACK_TRACKS; t++) {
        if (machine_to_engine(core_track_machine[t]) != ENG_OFF) mask |= (1u << t);
    }
    diag->selected  = mask;
    diag->trig_word = fw_voice_start;
    diag->pending   = (diag->pending | fw_voice_start) & mask;

    /* 1. Consume completed CPU 2 synth PCM + FX output + telemetry */
    if (complete) {
        uint32_t *st_dst = (uint32_t *)&g_ui_fx_status;
        for (i = 0; i < RACK_STATUS_WORDS; i++)
            st_dst[i] = RACK_REG32(RACK_SHARED_MAIN + SH_OFF_STATUS + 4u * i);
        if (g_inflight_fx) {
            uint32_t *fx_dst = (uint32_t *)g_pending_fx_out;
            for (i = 0; i < RACK_FX_OUT_WORDS; i++)
                fx_dst[i] = RACK_REG32(RACK_SHARED_MAIN + SH_OFF_FX_OUT + 4u * i);
            g_pending_fx_valid = 1u;
            g_pending_aux = g_inflight_aux;
        } else {
            g_pending_fx_valid = 0u;
        }
        diag->completed++;
        diag->miss_run = 0;
    }

    for (t = 0; t < RACK_TRACKS; t++) {
        if (mask & (1u << t)) {
            int32_t *dst = blocks + 32u * t;
            if (complete && (diag->submitted & (1u << t))) {
                for (i = 0; i < 16u; i++) {
                    uint32_t w = RACK_REG32(RACK_SHARED_MAIN + SH_OFF_VOICE_OUT + 64u * t + 4u * i);
                    dst[2u * i]      = ((int32_t)(int16_t)(w >> 16)) << 16;
                    dst[2u * i + 1u] = ((int32_t)(int16_t)(w & 0xFFFFu)) << 16;
                }
            } else {
                for (i = 0; i < 32u; i++) dst[i] = 0;
            }
        }
    }

    if (!ready) return;

    if (seq && !complete) {
        diag->misses++;
        diag->miss_run++;
        g_pending_fx_valid = 0u;
        return;
    }

    /* 2. Stage fast-plane tracks + dry master mix + fx_hdr + up to 16 control deltas */
    for (t = 0; t < RACK_TRACKS; t++) {
        build_track_ctrl((int)t, machine_to_engine(core_track_machine[t]), &g_req.tracks[t], diag->pending);
    }

    want_fx = fx_needed() && g_dry_fx_valid;
    if (want_fx) {
        for (i = 0; i < 64u; i++) g_req.fx_in[i] = g_dry_fx_in[i];
    } else {
        g_pending_fx_valid = 0u;
    }

    {
        uint32_t *dst = (uint32_t *)&g_req.fx_hdr;
        const uint32_t *src = (const uint32_t *)&g_ui_fx_hdr;
        for (i = 0; i < REQ_W_FXHDR_N; i++) dst[i] = src[i];
    }
    if (g_ui_fx_global_bypass) g_req.fx_hdr.flags |= RK_F_GLOBAL_BYP;
    else                       g_req.fx_hdr.flags &= (uint8_t)~RK_F_GLOBAL_BYP;
    g_req.fx_hdr.flags = (uint8_t)((g_req.fx_hdr.flags & (uint8_t)~RK_F_MASHUP) | g_dry_mashup);
    if (want_fx)               g_req.fx_hdr.flags |= RK_F_FX_ACTIVE;
    else                       g_req.fx_hdr.flags &= (uint8_t)~RK_F_FX_ACTIVE;

    /* Drain up to RACK_DELTA_MAX events from Control Delta ring */
    while (dcnt < RACK_DELTA_MAX && g_delta_rd != g_delta_wr) {
        uint32_t rd = g_delta_rd;
        g_req.deltas[dcnt] = g_delta_ring[rd & DELTA_RING_MASK];
        g_delta_rd = rd + 1u;
        dcnt++;
    }
    g_req.fx_hdr.delta_cnt = (uint8_t)dcnt;

    diag->pending = 0;
    if (!++seq) seq = 1u;

    {
        const uint32_t *words = (const uint32_t *)&g_req;
        uint32_t sum = seq;
        for (i = 0; i < REQ_W_TRACKS_N; i++) {
            uint32_t v = words[i];
            RACK_REG32(RACK_SHARED_MAIN + SH_OFF_REQ_DATA + 4u * i) = v;
            sum ^= v;
        }
        if (want_fx) {
            for (i = REQ_W_FXIN; i < REQ_W_FXIN + REQ_W_FXIN_N; i++) {
                RACK_REG32(RACK_SHARED_MAIN + SH_OFF_REQ_DATA + 4u * i) = words[i];
            }
        }
        for (i = REQ_W_FXHDR; i < REQ_W_FXHDR + REQ_W_FXHDR_N; i++) {
            uint32_t v = words[i];
            RACK_REG32(RACK_SHARED_MAIN + SH_OFF_REQ_DATA + 4u * i) = v;
            sum ^= v;
        }
        for (i = 0; i < dcnt; i++) {
            uint32_t widx = REQ_W_DELTAS + i;
            uint32_t v = words[widx];
            RACK_REG32(RACK_SHARED_MAIN + SH_OFF_REQ_DATA + 4u * widx) = v;
            sum ^= v;
        }
        RACK_REG32(RACK_SHARED_MAIN + SH_OFF_REQ_SUM) = sum;
        RACK_REG32(RACK_SHARED_MAIN + SH_OFF_BUS_SEND) =
            ((uint32_t)g_block_send[0] << 24) | ((uint32_t)g_block_send[1] << 16) |
            ((uint32_t)g_block_send[2] << 8) | g_block_send[3];
    }

    g_inflight_fx   = (uint8_t)want_fx;
    g_inflight_aux  = g_dry_aux;
    diag->submitted = diag->selected;
    diag->seq       = seq;
    RACK_REG32(RACK_SHARED_MAIN + SH_OFF_REQ_SEQ) = seq;
    (void)RACK_REG32(RACK_SHARED_MAIN + SH_OFF_REQ_SEQ);
    diag->req_dtcn = RACK_REG32(0xFC07000Cu);

    diag->pa4 ^= 1u;
    RACK_REG8(diag->pa4 ? 0xEC094018u : 0xEC094024u) = diag->pa4 ? 16u : 239u;
}

void rack_render_master(int32_t *pair)
{
    unsigned i;
    g_dry_aux = (uint8_t)(!g_dry_mashup &&
        (g_block_send[0] != 127u || g_block_send[1] != 127u || g_block_send[2] != 127u));
    for (i = 0; i < 64u; i++) g_dry_fx_in[i] = g_dry_aux ? g_presum_fx_in[i] : pair[i];
    g_dry_fx_valid = 1u;
    if (g_pending_fx_valid && RACK_DIAG->status == 4u && fx_needed()) {
        for (i = 0; i < 64u; i++)
            pair[i] = g_pending_aux ? sat_add32(pair[i], g_pending_fx_out[i]) : g_pending_fx_out[i];
    }
}
