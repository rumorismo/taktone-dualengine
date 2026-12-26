/* SPDX-License-Identifier: MIT */
/* CPU 2 main DSP kernel: 8-track multi-synth (SOPHIE, 8 MNM, OB-1, MACRO, DH-101)
 * + Mailbox Split Control Delta Plane (16 events/block) + 4-Slot Concurrent Stereo FX Rack. */
#include <stdint.h>
#include "../common/protocol.h"
#include "../third_party/sophie/sophie.h"
#include "../third_party/digimono/mono.h"
#include "../third_party/ob1/voice.h"
#include "../third_party/digimacro/macro.h"
#include "../third_party/digi101/sh101.h"
#include "../third_party/digistring/karplus.h"
#include "../third_party/dtfm/sophie.h"
#include "extra_synths.h"

#define MASHUP_BASE 0x44300000u
_Static_assert(MASHUP_BASE >= EX_LY_LINE_BASE + 16u * 7520u, "MASHUP overlaps synth pool");
_Static_assert(MASHUP_BASE + 0x100000u <= 0x47F00000u, "MASHUP outside CPU2 SDRAM");
#ifdef HOST_TEST
static int16_t host_mashup[524288];
#define MASHUP_BUFFER host_mashup
#else
#define MASHUP_BUFFER ((int16_t *)(uintptr_t)MASHUP_BASE)
#endif
#include "mashup.h"

extern void fx_chain_init(void);
extern void fx_chain_apply_delta(const struct ctrl_delta *d);
extern void fx_chain_process(int32_t *buf, const struct rack_fx_hdr *hdr, struct fx_status *st,
                             uint32_t block_t0, uint32_t block_per);
extern void poly_init(void);
extern void poly_note_on(uint8_t trk, uint8_t note, uint8_t vel);
extern void poly_note_off(uint8_t trk, uint8_t note);
extern void poly_set_param(uint8_t trk, uint8_t pid, uint8_t val);
extern uint16_t poly_render_stereo(int32_t *fx_bus, int32_t *dry_bus, uint16_t tempo_bpm120);
extern void poly_arp_init(void);
extern void poly_arp_set_cfg(uint8_t mt, uint8_t param, uint8_t val);
extern void poly_arp_set_step(uint8_t mt, uint8_t step, int8_t ofs, uint8_t on);
extern void poly_arp_set_disp_trk(uint8_t mt);
extern int  poly_arp_feed_note(uint8_t mt, uint8_t note, uint8_t vel, int is_on);
extern void poly_arp_tick(uint16_t tempo_bpm120, struct fx_status *st);

#ifdef HOST_TEST
uint32_t host_shared_sram[512];
#define SH_REG32(off) (*(volatile uint32_t *)((uint8_t *)host_shared_sram + (off)))
#define NOTIFY_CPU1() ((void)0)
#define CPU2_TIMER()  (0u)
#else
extern uint32_t __bss_start[], __bss_end[];
#define SH_REG32(off) (*(volatile uint32_t *)(uintptr_t)(off))
#define NOTIFY_CPU1() (((void (*)(void))0x400008d4u)())
#define CPU2_TIMER()  (*(volatile uint32_t *)0xFC07000Cu)
#endif

union voice_union {
    struct ds_voice    sophie;
    struct mono_voice  mono;
    struct ob1_voice   ob1;
    struct macro_voice macro;
    struct sh101_voice sh101;
    struct ks_voice    ks;
    struct dtfm_voice  dtfm;
    struct dw_voice    dw;
    struct zb_voice    zb;
    struct ut_voice    ut;
    struct vl_voice    vl;
    struct ly_voice    ly;
};

struct track_slot {
    union voice_union v;
    uint8_t active_engine;
    uint8_t quiet_blocks;
    uint8_t pad[2];
};

static struct track_slot g_slots[RACK_TRACKS];
static struct rack_req   g_req;
static int16_t           g_voice_out[RACK_TRACKS][32];
static int32_t           g_fx_out[64];
static struct fx_status  g_status;
static uint32_t          g_last_seq;
static uint32_t          g_blocks;
static uint32_t          g_prev_t0;
static uint32_t          g_last_per;

static int32_t bus_add(int32_t a, int32_t b)
{
    int32_t s = (int32_t)((uint32_t)a + (uint32_t)b);
    if (((a ^ s) & (b ^ s)) < 0) return a < 0 ? (int32_t)0x80000000u : 0x7fffffff;
    return s;
}

static int32_t bus_sub(int32_t a, int32_t b)
{
    int32_t s = (int32_t)((uint32_t)a - (uint32_t)b);
    if (((a ^ b) & (a ^ s)) < 0) return a < 0 ? (int32_t)0x80000000u : 0x7fffffff;
    return s;
}

static int32_t bus_scale(int32_t v, unsigned s)
{
    if (s >= 127u) return v;
    return (v / 127) * (int32_t)s + ((v % 127) * (int32_t)s) / 127;
}

#ifndef HOST_TEST
void *memcpy(void *dst, const void *src, unsigned long n)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    while (n--) *d++ = *s++;
    return dst;
}
void *memset(void *dst, int v, unsigned long n)
{
    uint8_t *d = (uint8_t *)dst;
    while (n--) *d++ = (uint8_t)v;
    return dst;
}
#endif

static void init_slot_engine(unsigned t, uint8_t eng)
{
    struct track_slot *s = &g_slots[t];
    s->active_engine = eng;
    s->quiet_blocks = 0;

    if (eng == ENG_SOPHIE) {
        ds_voice_init(&s->v.sophie);
    } else if (eng >= ENG_MONO_SIN && eng <= ENG_MONO_CHORD) {
        mono_init(&s->v.mono);
        s->v.mono.rng ^= (uint32_t)(t + 1u) * 0x9E3779B9u;
        if (!s->v.mono.rng) s->v.mono.rng = 1u;
    } else if (eng == ENG_OB1) {
        ob1_voice_init(&s->v.ob1, (uint32_t)(t + 1u));
    } else if (eng == ENG_MACRO) {
        macro_init(&s->v.macro);
    } else if (eng == ENG_SH101) {
        sh101_init(&s->v.sh101);
        s->v.sh101.rng ^= (uint32_t)(t + 1u) * 0x9E3779B9u;
        if (!s->v.sh101.rng) s->v.sh101.rng = 1u;
    } else if (eng == ENG_STRING) {
        s->v.ks.line = EX_KS_LINE(t);
        digistring_voice_init(&s->v.ks);
    } else if (eng == ENG_DTFM) {
        dtfm_voice_init(&s->v.dtfm);
    } else if (eng == ENG_DIGIWAVE) {
        dw_voice_init(&s->v.dw);
    } else if (eng == ENG_ZIBENS) {
        zb_voice_init(&s->v.zb, EX_ZB_DLY(t), (uint32_t)(t + 1u));
    } else if (eng == ENG_UNDERTONE) {
        ut_voice_init(&s->v.ut, (uint32_t)(t + 1u));
    } else if (eng == ENG_VILNIS) {
        vl_voice_init(&s->v.vl, (uint32_t)(t + 1u));
    } else if (eng == ENG_LYRA) {
        ly_voice_init(&s->v.ly, EX_LY_LINE(t), (uint32_t)(t + 1u));
    }
}

static uint8_t g_lyra_awake_mask;

void init_c(void)
{
    unsigned t;
#ifndef HOST_TEST
    uint32_t *p = __bss_start;
    while (p < __bss_end) *p++ = 0;
#endif
    for (t = 0; t < RACK_TRACKS; t++) {
        g_slots[t].active_engine = ENG_OFF;
        g_slots[t].quiet_blocks  = 0;
    }
    g_last_seq = 0;
    g_blocks   = 0;
    g_prev_t0  = 0;
    g_last_per = 100000u;
    g_lyra_awake_mask = 0u;
    SH_REG32(SH_OFF_DONE_SEQ) = 0;
    extra_synths_init();
    poly_init();
    poly_arp_init();
    fx_chain_init();
}

static void render_track(unsigned t, const struct track_ctrl *c, int16_t *out16)
{
    struct track_slot *s = &g_slots[t];
    int32_t tmp32[32];
    unsigned i;
    uint8_t eng = c->engine;

    if (eng == ENG_OFF) {
        s->active_engine = ENG_OFF;
        for (i = 0; i < 32; i++) out16[i] = 0;
        return;
    }

    if (eng != s->active_engine || (c->flags & TRK_F_RESET)) {
        init_slot_engine(t, eng);
    }

    if (eng == ENG_SOPHIE) {
        struct ds_params dp;
        int awake = (c->flags & TRK_F_AMP_AWAKE) ? 1 : 0;
        int trig  = (c->flags & TRK_F_TRIG) ? 1 : 0;
        ds_voice_gate(&s->v.sophie, awake ? (1 << 20) : 0, awake);
        if (!trig && (!s->v.sophie.active || s->v.sophie.sleeping)) {
            for (i = 0; i < 32; i++) out16[i] = 0;
            return;
        }
        dp.phase_inc = (uint16_t)(c->inc1 < 8u ? 8u : (c->inc1 > 24576u ? 24576u : c->inc1));
        dp.model     = c->p[0] & 3u;
        dp.fold      = c->p[1] & 127u;
        dp.sweep     = (int8_t)((int)c->p[2] - 64);
        dp.metal     = c->p[3] & 127u;
        dp.feedback  = c->p[4] & 127u;
        dp.color     = c->p[5] & 127u;
        dp.velocity  = c->u.ext[0] & 127u;
        ds_voice_render(&s->v.sophie, &dp, trig, tmp32, 32);
        ds_fold_block(tmp32, 32, dp.fold);
        for (i = 0; i < 32; i++) out16[i] = (int16_t)(tmp32[i] >> 16);
    } else if (eng >= ENG_MONO_SIN && eng <= ENG_MONO_CHORD) {
        int m = (eng == ENG_MONO_CHORD) ? MONO_CHORD : (int)(eng - ENG_MONO_SIN);
        int awake = (c->flags & TRK_F_AMP_AWAKE) ? 1 : 0;
        int trig  = (c->flags & TRK_F_TRIG) ? 1 : 0;
        uint8_t mp[MONO_PARAMS];
        digimono_eco = (c->flags & TRK_F_ECO) ? 1u : 0u;
        if (trig) {
            s->quiet_blocks = 0;
            mono_trig(&s->v.mono, m);
        } else if (awake) {
            s->quiet_blocks = 0;
        } else if (s->quiet_blocks < 32u) {
            s->quiet_blocks++;
        } else {
            for (i = 0; i < 32; i++) out16[i] = 0;
            return;
        }
        for (i = 0; i < MONO_PARAMS; i++) mp[i] = c->p[i] & 127u;
        mono_render(&s->v.mono, m, mp, mono_pitch_inc((int32_t)c->inc1), out16, 32);
    } else if (eng == ENG_MACRO) {
        int awake = (c->flags & TRK_F_AMP_AWAKE) ? 1 : 0;
        int trig  = (c->flags & TRK_F_TRIG) ? 1 : 0;
        uint8_t mp[MACRO_PARAMS];
        digimono_eco = (c->flags & TRK_F_ECO) ? 1u : 0u;
        if (trig) {
            s->quiet_blocks = 0;
            macro_trig(&s->v.macro);
        } else if (awake) {
            s->quiet_blocks = 0;
        } else if (s->quiet_blocks < 32u) {
            s->quiet_blocks++;
        } else {
            for (i = 0; i < 32; i++) out16[i] = 0;
            return;
        }
        for (i = 0; i < MACRO_PARAMS; i++) mp[i] = c->p[i] & 127u;
        macro_render(&s->v.macro, mp, mono_pitch_inc((int32_t)c->inc1), out16, 32);
    } else if (eng == ENG_SH101) {
        struct sh101_voice *v = &s->v.sh101;
        uint32_t inc = mono_pitch_inc((int32_t)c->inc1);
        int awake = (c->flags & TRK_F_AMP_AWAKE) ? 1 : 0;
        int trig  = (c->flags & TRK_F_TRIG) ? 1 : 0;
        uint8_t sp[SH_PARAMS];
        for (i = 0; i < SH_PARAMS; i++) sp[i] = c->p[i] & 127u;
        v->port   = c->p[7] & 127u;
        v->f_cut  = c->p[8] & 127u;
        v->f_res  = c->p[9] & 127u;
        v->f_env  = c->p[10] & 127u;
        v->f_mod  = 0;
        v->f_kyb  = c->p[11] & 127u;
        v->f_vib  = c->p[12] & 127u;
        v->f_rate = c->p[13] & 127u;
        v->envq   = (uint16_t)(((uint32_t)c->u.ext[0] << 8) | c->u.ext[1]);
        sh101_eco = (c->flags & TRK_F_ECO) ? 1u : 0u;
        if (trig) {
            uint32_t ph = v->ph;
            uint8_t wraps = v->wraps;
            int sounding = (v->envq > 8u);
            s->quiet_blocks = 0;
            sh101_trig(v);
            if (sounding) { v->ph = ph; v->wraps = wraps; }
            v->fresh = 8u;
        } else if (awake) {
            s->quiet_blocks = 0;
        } else if (s->quiet_blocks < 32u) {
            s->quiet_blocks++;
        } else {
            sh101_rest(v, sp, inc, out16, 32);
            for (i = 0; i < 32; i++) out16[i] = 0;
            return;
        }
        if (v->fresh) {
            v->fresh--;
        } else if (v->envq <= 8u && !awake) {
            sh101_rest(v, sp, inc, out16, 32);
            for (i = 0; i < 32; i++) out16[i] = 0;
            return;
        }
        sh101_render(v, sp, inc, out16, 32);
    } else if (eng == ENG_OB1) {
        struct ob1_knobs ok;
        int live = (c->flags & (TRK_F_TRIG | TRK_F_AMP_NONZERO)) != 0;
        if (!live) {
            for (i = 0; i < 32; i++) out16[i] = 0;
            return;
        }
        ok.wav1 = c->p[0] & 127u;
        ok.wav2 = c->p[1] & 127u;
        ok.mix1 = c->p[2] > 8u ? 8u : c->p[2];
        ok.mix2 = c->p[3] > 8u ? 8u : c->p[3];
        ok.mod  = c->p[4] & 3u;
        ok.nois = c->p[5] > 2u ? 2u : c->p[5];
        ob1_voice_render(&s->v.ob1, &ok, mono_pitch_inc((int32_t)c->inc1),
                         mono_pitch_inc((int32_t)c->u.inc2), tmp32);
        for (i = 0; i < 32; i++) out16[i] = (int16_t)(tmp32[i] >> 16);
    } else if (eng == ENG_STRING) {
        struct ks_params kp;
        int awake = (c->flags & TRK_F_AMP_AWAKE) ? 1 : 0;
        int trig  = (c->flags & TRK_F_TRIG) ? 1 : 0;
        uint32_t pos = (uint32_t)c->p[1] * 2u;
        uint32_t soft = c->p[2];
        s->v.ks.line = EX_KS_LINE(t);
        digistring_voice_gate(&s->v.ks, awake ? (1 << 20) : 0, awake);
        if (!trig && (!s->v.ks.active || s->v.ks.sleeping)) {
            for (i = 0; i < 32; i++) out16[i] = 0;
            return;
        }
        kp.period_q8 = ks_period_from_pitch_q7((int32_t)c->inc1);
        kp.exciter   = c->p[0] & 3u; /* 0=BOW, 1=MALLET, 2=NOISE, 3=PLUCK */
        kp.stiff     = c->p[3];
        kp.pos       = (uint8_t)(pos > 127u ? 127u : pos);
        kp.bright    = (uint8_t)(127u - (soft * 2u + (soft >= 63u)));
        kp.tone      = c->p[4] > 4u ? 4u : c->p[4];
        kp.decay     = c->p[5];
        kp.velocity  = c->u.ext[0] & 127u;
        digistring_voice_render(&s->v.ks, &kp, trig, tmp32, 32);
        for (i = 0; i < 32; i++) out16[i] = (int16_t)(tmp32[i] >> 16);
    } else if (eng == ENG_DTFM) {
        struct dtfm_params dp;
        int awake = (c->flags & TRK_F_AMP_AWAKE) ? 1 : 0;
        int trig  = (c->flags & TRK_F_TRIG) ? 1 : 0;
        dtfm_voice_gate(&s->v.dtfm, awake ? (1 << 20) : 0, awake);
        if (!trig && (!s->v.dtfm.active || s->v.dtfm.sleeping)) {
            for (i = 0; i < 32; i++) out16[i] = 0;
            return;
        }
        dp.phase_inc = (uint16_t)(mono_pitch_inc((int32_t)c->inc1) >> 16);
        if (dp.phase_inc < 8u) dp.phase_inc = 8u;
        dp.algo     = (c->p[0] >> 4) & 7u;
        dp.feedback = dp.tone = c->p[1] & 127u;
        dp.velocity = c->u.ext[0] & 127u;
        dp.op[0].ratio = c->p[2] & 127u; dp.op[0].level = 127u;          dp.op[0].attack = c->p[13] & 127u; dp.op[0].decay = c->p[9] & 127u;
        dp.op[1].ratio = c->p[3] & 127u; dp.op[1].level = c->p[6] & 127u; dp.op[1].attack = c->p[13] & 127u; dp.op[1].decay = c->p[10] & 127u;
        dp.op[2].ratio = c->p[4] & 127u; dp.op[2].level = c->p[7] & 127u; dp.op[2].attack = c->p[13] & 127u; dp.op[2].decay = c->p[11] & 127u;
        dp.op[3].ratio = c->p[5] & 127u; dp.op[3].level = c->p[8] & 127u; dp.op[3].attack = c->p[13] & 127u; dp.op[3].decay = c->p[12] & 127u;
        dtfm_voice_render(&s->v.dtfm, &dp, trig, tmp32, 32);
        for (i = 0; i < 32; i++) out16[i] = (int16_t)(tmp32[i] >> 16);
    } else if (eng == ENG_DIGIWAVE) {
        int trig = (c->flags & TRK_F_TRIG) ? 1 : 0;
        if (!trig && !(c->flags & TRK_F_AMP_NONZERO)) { for (i = 0; i < 32; i++) out16[i] = 0; return; }
        dw_voice_render(&s->v.dw, c->p, (int32_t)c->inc1, trig, out16);
    } else if (eng == ENG_ZIBENS) {
        int trig = (c->flags & TRK_F_TRIG) ? 1 : 0;
        if (!trig && !(c->flags & TRK_F_AMP_NONZERO) && s->v.zb.amp < 256u && s->v.zb.dlive == 0) {
            for (i = 0; i < 32; i++) out16[i] = 0; return;
        }
        zb_voice_render(&s->v.zb, EX_ZB_DLY(t), c->p, (int32_t)c->inc1, trig, c->u.ext[0] & 127u, out16);
    } else if (eng == ENG_UNDERTONE) {
        int trig = (c->flags & TRK_F_TRIG) ? 1 : 0;
        if (!trig && !(c->flags & TRK_F_AMP_NONZERO)) { for (i = 0; i < 32; i++) out16[i] = 0; return; }
        ut_voice_render(&s->v.ut, c->p, (int32_t)c->inc1, trig, out16);
    } else if (eng == ENG_VILNIS) {
        int trig = (c->flags & TRK_F_TRIG) ? 1 : 0;
        if (!trig && !(c->flags & TRK_F_AMP_NONZERO)) { for (i = 0; i < 32; i++) out16[i] = 0; return; }
        vl_voice_render(&s->v.vl, c->p, (int32_t)c->inc1, trig, c->u.ext[0] & 127u, out16);
    } else if (eng == ENG_LYRA) {
        if (!(c->flags & TRK_F_TRIG) && !(c->flags & TRK_F_AMP_NONZERO)) {
            g_lyra_awake_mask &= (uint8_t)~(1u << t);
            for (i = 0; i < 32; i++) out16[i] = 0;
            return;
        }
        g_lyra_awake_mask |= (uint8_t)(1u << t);
        ly_voice_render(&s->v.ly, EX_LY_LINE(t), c->p, (int32_t)c->inc1, (uint8_t)t, g_lyra_awake_mask, out16);
    } else {
        for (i = 0; i < 32; i++) out16[i] = 0;
    }
}

void render_c(void)
{
    uint32_t seq = SH_REG32(SH_OFF_REQ_SEQ);
    uint32_t sum, i, t0, t1, per, dcnt;
    uint32_t *req_w = (uint32_t *)&g_req;
    const uint32_t *v_w;
    const uint32_t *fx_w;
    const uint32_t *st_w;
    int with_fx;
    uint32_t sends;
    unsigned s1, s9, sin, aux;

    if (!seq || seq == g_last_seq) return;

    t0 = CPU2_TIMER();
    per = t0 - g_prev_t0;
    g_prev_t0 = t0;
    if (per >= 1000u && per <= 400000u) g_last_per = per;

    sum = seq;
    for (i = 0; i < REQ_W_TRACKS_N; i++) {
        uint32_t v = SH_REG32(SH_OFF_REQ_DATA + 4u * i);
        req_w[i] = v;
        sum ^= v;
    }
    for (i = REQ_W_FXHDR; i < REQ_W_FXHDR + REQ_W_FXHDR_N; i++) {
        uint32_t v = SH_REG32(SH_OFF_REQ_DATA + 4u * i);
        req_w[i] = v;
        sum ^= v;
    }
    dcnt = g_req.fx_hdr.delta_cnt;
    if (dcnt > RACK_DELTA_MAX) dcnt = RACK_DELTA_MAX;
    for (i = 0; i < dcnt; i++) {
        uint32_t v = SH_REG32(SH_OFF_REQ_DATA + 4u * (REQ_W_DELTAS + i));
        req_w[REQ_W_DELTAS + i] = v;
        sum ^= v;
    }
    with_fx = (g_req.fx_hdr.flags & RK_F_FX_ACTIVE) != 0;
    sends = SH_REG32(SH_OFF_BUS_SEND);
    s1 = (sends >> 24) & 255u;
    s9 = (sends >> 16) & 255u;
    sin = (sends >> 8) & 255u;
    aux = !(g_req.fx_hdr.flags & RK_F_MASHUP) && (s1 != 127u || s9 != 127u || sin != 127u);
    if (with_fx) {
        for (i = REQ_W_FXIN; i < REQ_W_FXIN + REQ_W_FXIN_N; i++) {
            req_w[i] = SH_REG32(SH_OFF_REQ_DATA + 4u * i);
        }
    }
    if (sum != SH_REG32(SH_OFF_REQ_SUM) || seq != SH_REG32(SH_OFF_REQ_SEQ)) {
        return;
    }

    /* 1. Drain Control Delta Plane events (FX params, Phase 2 poly notes/params, sys cmds) */
    for (i = 0; i < dcnt; i++) {
        const struct ctrl_delta *d = &g_req.deltas[i];
        uint8_t op = d->op & DELTA_OP_MASK;
        uint8_t ch = d->op & DELTA_CH_MASK;
        if (op == D_OP_NOTE) {
            int is_on = (d->p3 & 1u) != 0;
            if (!poly_arp_feed_note(ch, d->p1, d->p2, is_on)) {
                if (is_on) poly_note_on(ch, d->p1, d->p2);
                else       poly_note_off(ch, d->p1);
            }
        } else if (op == D_OP_POLY_PARAM) {
            poly_set_param(ch, d->p1, d->p2);
        } else if (op == D_OP_ARP_CFG) {
            poly_arp_set_cfg(ch, d->p1, d->p2);
        } else if (op == D_OP_ARP_STEP) {
            poly_arp_set_step(ch, d->p1, (int8_t)d->p2, d->p3);
        } else if (op == D_OP_SYS_CMD && ch == 2u) {
            poly_arp_set_disp_trk(d->p1);
        } else {
            fx_chain_apply_delta(d);
        }
    }

    /* 2. Render fast-plane Tracks 1-8 CPU 2 synths */
    for (i = 0; i < RACK_TRACKS; i++) {
        if (g_req.tracks[i].engine != ENG_OFF) {
            render_track(i, &g_req.tracks[i], g_voice_out[i]);
        } else {
            g_slots[i].active_engine = ENG_OFF;
        }
    }

    /* 3. Tick CPU 2 16-Step Poly Arpeggiator + Render Tracks 9-16 + 4-Slot FX Rack */
    {
        int32_t poly_fx[64], poly_dry[64];
        uint16_t pmask;
        poly_arp_tick(g_req.fx_hdr.tempo_bpm120, &g_status);
        pmask = poly_render_stereo(poly_fx, poly_dry, g_req.fx_hdr.tempo_bpm120);
        g_status.poly_active_mask = pmask;
        if (with_fx && aux) {
            int tails = (g_req.fx_hdr.flags & RK_F_TRAILS) && g_status.slot_active_mask;
            int active = (s1 | s9 | sin) != 0;
            for (i = 0; i < 64; i++) {
                g_req.fx_in[i] = active ? bus_add(g_req.fx_in[i], bus_scale(poly_fx[i], s9)) : 0;
                g_fx_out[i] = g_req.fx_in[i];
            }
            if (!active && tails) {
                struct rack_fx_hdr tail_hdr = g_req.fx_hdr;
                tail_hdr.flags |= RK_F_GLOBAL_BYP;
                fx_chain_process(g_fx_out, &tail_hdr, &g_status, t0, g_last_per);
            } else if (active) {
                fx_chain_process(g_fx_out, &g_req.fx_hdr, &g_status, t0, g_last_per);
            }
            for (i = 0; i < 64; i++) {
                int32_t dry = bus_add(poly_fx[i], poly_dry[i]);
                g_fx_out[i] = (active || tails) ? bus_add(dry, bus_sub(g_fx_out[i], g_req.fx_in[i])) : dry;
            }
        } else if (with_fx) {
            for (i = 0; i < 64; i++) {
                int32_t s = (g_req.fx_in[i] >> 1) + (poly_fx[i] >> 1);
                if (s > 0x3FFFFFFF) s = 0x3FFFFFFF; else if (s < -0x3FFFFFFF) s = -0x3FFFFFFF;
                g_fx_out[i] = s << 1;
            }
            fx_chain_process(g_fx_out, &g_req.fx_hdr, &g_status, t0, g_last_per);
            if (pmask) {
                for (i = 0; i < 64; i++) {
                    int32_t s = (g_fx_out[i] >> 1) + (poly_dry[i] >> 1);
                    if (s > 0x3FFFFFFF) s = 0x3FFFFFFF; else if (s < -0x3FFFFFFF) s = -0x3FFFFFFF;
                    g_fx_out[i] = s << 1;
                }
            }
        } else if (pmask) {
            for (i = 0; i < 64; i++) {
                int32_t s = (g_req.fx_in[i] >> 1) + ((poly_fx[i] + poly_dry[i]) >> 1);
                if (s > 0x3FFFFFFF) s = 0x3FFFFFFF; else if (s < -0x3FFFFFFF) s = -0x3FFFFFFF;
                g_fx_out[i] = s << 1;
            }
            g_status.slot_active_mask = 0;
            g_status.slot_overload_mask = 0;
            for (i = 0; i < RACK_FX_SLOTS; i++) g_status.slot_cpu_pct[i] = 0;
        } else {
            g_status.meter_l = 0;
            g_status.meter_r = 0;
            g_status.slot_active_mask = 0;
            g_status.slot_overload_mask = 0;
            for (i = 0; i < RACK_FX_SLOTS; i++) g_status.slot_cpu_pct[i] = 0;
        }
        /* Process the complete stereo return, after the poly dry path rejoins. */
        if (with_fx && (g_req.fx_hdr.flags & RK_F_MASHUP)) {
            mashup_process(g_fx_out, g_req.fx_hdr.mash_keys, g_req.fx_hdr.tempo_bpm120);
        } else if (!(g_req.fx_hdr.flags & RK_F_MASHUP)) {
            mashup_reset();
        }
        with_fx = with_fx || (pmask != 0u);
    }

    g_blocks++;
    g_status.blocks = g_blocks;
    t1 = CPU2_TIMER();
    g_status.cpu2_permille = (g_last_per >= 1000u && g_last_per <= 400000u)
        ? (uint16_t)(((t1 - t0) * 1000u) / g_last_per) : 0u;

    v_w = (const uint32_t *)g_voice_out;
    for (i = 0; i < RACK_TRACKS; i++) {
        uint32_t j;
        if (g_req.tracks[i].engine == ENG_OFF) continue;
        for (j = 0; j < 16; j++) {
            SH_REG32(SH_OFF_VOICE_OUT + 64u * i + 4u * j) = v_w[16u * i + j];
        }
    }
    if (with_fx) {
        fx_w = (const uint32_t *)g_fx_out;
        for (i = 0; i < RACK_FX_OUT_WORDS; i++) {
            SH_REG32(SH_OFF_FX_OUT + 4u * i) = fx_w[i];
        }
    }
    st_w = (const uint32_t *)&g_status;
    for (i = 0; i < RACK_STATUS_WORDS; i++) {
        SH_REG32(SH_OFF_STATUS + 4u * i) = st_w[i];
    }

    g_last_seq = seq;
    __asm__ volatile ("" ::: "memory");
    SH_REG32(SH_OFF_DONE_SEQ) = seq;
    NOTIFY_CPU1();
}
