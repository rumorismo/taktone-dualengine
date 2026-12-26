/* SPDX-License-Identifier: GPL-2.0-or-later */
/* CPU 2 Dynamic 8-Voice Polyphonic Synth Pool for MIDI Tracks 9-16 (mt = 0..7):
 *   - Shares all 12 CPU 2 synth engines (SOPHIE, 8 MNM, MACRO, DH-101, OB-1)
 *   - Per-voice fast fixed-point Chamberlin SVF (LP2 / BP2 / HP2 / NOTCH) + state clamping
 *   - Per-voice AMP+-derived Poly ADSR (5 curves STK/LIN/EXP/LOG/PNCH, log block-time table,
 *     SUS=0 acts as punchy AHD, SUS>0 gives full polyphonic ADSR pads)
 *   - Dual BPM-synced per-track/per-voice LFOs + CC1 Mod Wheel + Aftertouch
 *   - Stereo Pan + per-track FX Rack Send (mixed into dry_pair[64] pre-FX inside CPU 2!) */
#pragma GCC optimize("Os", "no-tree-loop-distribute-patterns")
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

#define POLY_TRACKS 8u
#define POLY_VOICES 8u

/* Per-track poly parameter IDs (sent via D_OP_POLY_PARAM | mt) */
enum poly_param_id {
    PP_ENGINE  = 0,  /* 0=OFF(MIDI), 1..12=ENG_* */
    PP_K1      = 1,  /* VAL1 -> synth param 1 */
    PP_K2      = 2,  /* VAL2 -> synth param 2 */
    PP_K3      = 3,  /* VAL3 -> synth param 3 */
    PP_K4      = 4,  /* VAL4 -> synth param 4 */
    PP_FTYPE   = 5,  /* VAL5 -> filter type (0=LP2,1=BP2,2=HP2,3=NOTCH) */
    PP_FCUT    = 6,  /* VAL6 -> filter cutoff 0..127 */
    PP_FRES    = 7,  /* VAL7 -> filter resonance 0..127 */
    PP_FENV    = 8,  /* VAL8 -> filter env depth 0..127 (64=0) */
    PP_ATK     = 9,  /* SEL1 -> attack 0..127 */
    PP_DEC     = 10, /* SEL2 -> decay 0..127 */
    PP_SUS     = 11, /* SEL3 -> sustain 0..127 (0 = AHD mode) */
    PP_REL     = 12, /* SEL4 -> release 0..127 */
    PP_CRV_PLY = 13, /* SEL5 -> bits 0..2: curve (0..4), bits 3..4: poly (0=AUTO,1=MONO,2=2V,3=4V) */
    PP_PAN     = 14, /* SEL6 -> pan 0..127 (64=center) */
    PP_FX_SEND = 15, /* SEL7 -> FX rack send 0..127 */
    PP_LEVEL   = 16, /* SEL8 -> track level 0..127 */
    PP_PBEND   = 17, /* Pitch bend 0..127 (64=center, +-2 semitones) */
    PP_MOD     = 18, /* Mod wheel 0..127 */
    PP_X0      = 19, /* 19..33 -> engine knob x[0..14] (UI knob index of the stock SRC machine: 0=TUNE/FRQ1, 1..7 page 1, 8..14 page 2) */
    PP_FATK    = 34, /* Filter ADSR attack 0..127 */
    PP_FDEC    = 35, /* Filter ADSR decay 0..127 */
    PP_FSUS    = 36, /* Filter ADSR sustain 0..127 */
    PP_FREL    = 37, /* Filter ADSR release 0..127 */
    PP_OVER    = 38, /* Amp Overdrive 0..127 */
    PP_AT      = 39, /* Channel Aftertouch 0..127 */
    PP_LFO0    = 40, /* 40..47 -> LFO 1 (SPD, MULT, FADE, DEST, WAVE, SPH, MODE, DEP) */
    PP_LFO1    = 48, /* 48..55 -> LFO 2 (SPD, MULT, FADE, DEST, WAVE, SPH, MODE, DEP) */
    PP_COUNT   = 56
};

#define POLY_LFOS 2u

enum poly_lfo_dest {
    LD_OFF   = 0,
    LD_PITCH = 1,
    LD_FREQ  = 2,
    LD_RESO  = 3,
    LD_FENV  = 4,
    LD_OVER  = 5,
    LD_PAN   = 6,
    LD_VOL   = 7,
    LD_X0    = 8  /* 8..22 -> engine knob x[0..14] */
};

/* 33-entry Q15 quarter-wave sine table (0..pi/2) */
static const uint16_t lfo_qsin[33] = {
        0,  1608,  3212,  4808,  6393,  7962,  9512, 11039,
    12539, 14010, 15446, 16846, 18204, 19519, 20787, 22005,
    23170, 24279, 25329, 26319, 27245, 28105, 28898, 29621,
    30273, 30852, 31356, 31785, 32137, 32412, 32609, 32728,
    32767
};

static uint32_t lfo_xorshift(uint32_t *st)
{
    uint32_t x = *st;
    if (!x) x = 0x2468ACE1u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *st = x;
    return x;
}

static uint32_t lfo_phase_inc(uint8_t spd_u7, uint8_t mult_idx, uint16_t tempo_bpm120)
{
    int32_t s = (int32_t)(spd_u7 & 127u) - 64;
    uint32_t as = (uint32_t)(s < 0 ? -s : s);
    uint32_t base, inc;
    uint8_t m = mult_idx > 11u ? 11u : mult_idx;
    if (as == 0u) return 0u;
    if (tempo_bpm120 < 3600u) tempo_bpm120 = 14400u;
    base = ((uint32_t)tempo_bpm120 * 199u) >> 8;
    inc  = base * as;
    while (m > 0u) {
        if (inc >= 0x20000000u) return 0x40000000u;
        inc <<= 1;
        m--;
    }
    return inc > 0x40000000u ? 0x40000000u : inc;
}

static int32_t lfo_sin_q15(uint32_t p15)
{
    uint32_t q = (p15 >> 13) & 3u;
    uint32_t r = p15 & 8191u;
    uint32_t idx, frac, a, b;
    int32_t v;
    if (q & 1u) r = 8191u - r;
    idx  = r >> 8;
    frac = r & 255u;
    a = lfo_qsin[idx];
    b = lfo_qsin[idx + 1u];
    v = (int32_t)(a + (((b - a) * frac) >> 8));
    return (q & 2u) ? -v : v;
}

static int32_t lfo_eval_wave(uint8_t wave, uint32_t phase, int32_t rnd_val)
{
    uint32_t p = phase >> 17; /* 0..32767 */
    if (wave == 0u) { /* TRI */
        if (p < 8192u)  return (int32_t)(p << 2);
        if (p < 24576u) return 32767 - (int32_t)((p - 8192u) << 2);
        return -32768 + (int32_t)((p - 24576u) << 2);
    }
    if (wave == 1u) return lfo_sin_q15(p); /* SIN */
    if (wave == 2u) return (p < 16384u) ? 32767 : -32768; /* SQR */
    if (wave == 3u) return 32767 - (int32_t)(p << 1); /* SAW (descending) */
    if (wave == 4u) { /* EXP (unipolar decay) */
        int32_t q = 32767 - (int32_t)p;
        return (q * q) >> 15;
    }
    if (wave == 5u) return (int32_t)p; /* RMP (unipolar ramp) */
    return rnd_val; /* 6: RND (S&H) */
}

static uint8_t clamp_u7_i32(int32_t v)
{
    return (uint8_t)(v < 0 ? 0 : (v > 127 ? 127 : v));
}

/* Compact 33-entry log time table in 32-sample blocks (48 kHz -> 1500 blocks/s; 0..127 interpolated) */
static const uint16_t env_blk_tab[33] = {
    1, 1, 2, 3, 5, 8, 12, 18,
    26, 36, 50, 68, 90, 118, 152, 195,
    248, 312, 390, 485, 600, 740, 910, 1110,
    1350, 1640, 1980, 2380, 2860, 3420, 4100, 4900, 6000
};

static uint32_t env_blocks(uint8_t v)
{
    uint32_t idx = (uint32_t)(v & 127u) >> 2;
    uint32_t frac = (uint32_t)(v & 3u);
    uint32_t a = env_blk_tab[idx], b = env_blk_tab[idx + 1u];
    return a + (((b - a) * frac) >> 2);
}

/* AMP+-derived Q15 curve shapers (0=STK, 1=LIN, 2=EXP, 3=LOG, 4=PNCH) */
static inline int32_t sq15(int32_t x) { return (x * x) >> 15; }

static int32_t shape_att(uint8_t curve, int32_t p)
{
    int32_t q = 32768 - p;
    if (curve == 2u) return sq15(p);                  /* EXP */
    if (curve == 3u) return 32768 - sq15(q);          /* LOG */
    if (curve == 4u) return 32768 - sq15(sq15(q));    /* PNCH */
    return p;                                          /* STK / LIN */
}

static int32_t shape_dec(uint8_t curve, int32_t p)
{
    int32_t q = 32768 - p;
    if (curve == 0u) return sq15(sq15(q));            /* STK exponential */
    if (curve == 2u) return sq15(sq15(sq15(q)));      /* EXP snappy */
    if (curve == 3u) return 32768 - sq15(p);          /* LOG round */
    if (curve == 4u) return 32768 - sq15(sq15(p));    /* PNCH gated */
    return q;                                          /* LIN */
}

/* SVF cutoff coefficient table (Q15: 2*sin(pi*fc/48000), 60 Hz .. 18 kHz) */
static const uint16_t svf_f_tab[33] = {
    260, 310, 370, 445, 530, 635, 760, 910,
    1090, 1300, 1555, 1860, 2220, 2650, 3160, 3770,
    4490, 5340, 6340, 7510, 8880, 10470, 12300, 14400,
    16780, 19430, 22320, 25380, 28500, 31500, 34200, 36500, 38500
};

static int32_t svf_f_from_u7(int32_t v)
{
    int32_t idx, frac, a, b;
    if (v < 0) v = 0;
    if (v > 127) v = 127;
    idx  = v >> 2;
    frac = v & 3;
    a = svf_f_tab[idx];
    b = svf_f_tab[idx + 1];
    return a + (((b - a) * frac) >> 2);
}

enum env_stage { ENV_IDLE = 0, ENV_ATK = 1, ENV_DEC = 2, ENV_SUS = 3, ENV_REL = 4 };

union poly_osc {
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

struct poly_voice {
    union poly_osc osc;
    uint8_t  active;
    uint8_t  track;      /* 0..7 (MIDI tracks 9..16) */
    uint8_t  engine;
    uint8_t  note;
    uint8_t  vel;
    uint8_t  stage;      /* enum env_stage */
    uint8_t  trig_pend;
    uint8_t  pad;
    uint32_t age;
    uint32_t env_pos;    /* 0..65536 Q16 progress in current stage */
    int32_t  env_lvl;    /* current Q15 level (0..32768) */
    int32_t  rel_start;  /* Q15 level when release began */
    uint8_t  fstage;     /* Filter ADSR stage */
    uint8_t  fpad[3];
    uint32_t fenv_pos;   /* Filter ADSR Q16 progress */
    int32_t  fenv_lvl;   /* Filter ADSR Q15 level */
    int32_t  frel_start; /* Filter ADSR release start */
    int32_t  svf_lp;     /* SVF lowpass state */
    int32_t  svf_bp;     /* SVF bandpass state */
    uint32_t lfo_phase[POLY_LFOS];
    uint32_t lfo_prog[POLY_LFOS];
    int32_t  lfo_fade[POLY_LFOS];
    int32_t  lfo_rnd[POLY_LFOS];
    int32_t  lfo_hold[POLY_LFOS];
    uint8_t  lfo_done[POLY_LFOS];
    uint8_t  lfo_pad[2];
};

struct poly_lfo_cfg {
    uint8_t spd;   /* 0..127 (64 = 0, signed -64..+63) */
    uint8_t mult;  /* 0..11 (x1..x2K BPM-synced) */
    uint8_t fade;  /* 0..127 (64 = 0, <64 fade-in, >64 fade-out) */
    uint8_t dest;  /* enum poly_lfo_dest (0..22) */
    uint8_t wave;  /* 0..6 (TRI/SIN/SQR/SAW/EXP/RMP/RND) */
    uint8_t sph;   /* 0..127 start phase */
    uint8_t mode;  /* 0..4 (FREE/TRIG/HOLD/ONE/HALF) */
    uint8_t dep;   /* 0..127 (64 = 0, signed -64..+63) */
};

struct poly_track_cfg {
    uint8_t engine;
    uint8_t k[4];        /* VAL1..4 */
    uint8_t ftype;       /* VAL5: 0..3 */
    uint8_t fcut;        /* VAL6: 0..127 */
    uint8_t fres;        /* VAL7: 0..127 */
    uint8_t fenv;        /* VAL8: 0..127 (64=0) */
    uint8_t atk;         /* SEL1 */
    uint8_t dec;         /* SEL2 */
    uint8_t sus;         /* SEL3 */
    uint8_t rel;         /* SEL4 */
    uint8_t curve;       /* 0..4 */
    uint8_t max_voices;  /* 0=AUTO(8), 1=MONO, 2=2V, 4=4V */
    uint8_t pan;         /* 0..127 (64=center) */
    uint8_t fx_send;     /* 0..127 */
    uint8_t level;       /* 0..127 */
    uint8_t pbend;       /* 0..127 (64=center) */
    uint8_t mod;         /* 0..127 (CC 1 Mod Wheel) */
    uint8_t at;          /* 0..127 (Channel Aftertouch) */
    uint8_t x[15];       /* full engine knob set (stock SRC knob indices 0..14) */
    uint8_t fatk;        /* Filter ADSR attack */
    uint8_t fdec;        /* Filter ADSR decay */
    uint8_t fsus;        /* Filter ADSR sustain */
    uint8_t frel;        /* Filter ADSR release */
    uint8_t over;        /* Amp Overdrive 0..127 */
    struct poly_lfo_cfg lfo[POLY_LFOS];
};

static struct poly_track_cfg g_pt[POLY_TRACKS];
static struct poly_voice     g_pv[POLY_VOICES];
static uint32_t              g_free_lfo_phase[POLY_TRACKS][POLY_LFOS];
static int32_t               g_free_lfo_rnd[POLY_TRACKS][POLY_LFOS];
static uint32_t              g_lfo_rng;
static uint32_t              g_vib_phase;
static uint32_t              g_age_ctr;

static void init_voice_osc(struct poly_voice *v, uint8_t slot_idx, uint8_t eng, uint32_t seed)
{
    v->engine = eng;
    if (eng == ENG_SOPHIE) {
        ds_voice_init(&v->osc.sophie);
    } else if (eng >= ENG_MONO_SIN && eng <= ENG_MONO_CHORD) {
        mono_init(&v->osc.mono);
        v->osc.mono.rng ^= seed * 0x9E3779B9u;
        if (!v->osc.mono.rng) v->osc.mono.rng = 1u;
    } else if (eng == ENG_OB1) {
        ob1_voice_init(&v->osc.ob1, seed);
    } else if (eng == ENG_MACRO) {
        macro_init(&v->osc.macro);
    } else if (eng == ENG_SH101) {
        sh101_init(&v->osc.sh101);
        v->osc.sh101.rng ^= seed * 0x9E3779B9u;
        if (!v->osc.sh101.rng) v->osc.sh101.rng = 1u;
    } else if (eng == ENG_STRING) {
        v->osc.ks.line = EX_KS_LINE(8u + slot_idx);
        digistring_voice_init(&v->osc.ks);
    } else if (eng == ENG_DTFM) {
        dtfm_voice_init(&v->osc.dtfm);
    } else if (eng == ENG_DIGIWAVE) {
        dw_voice_init(&v->osc.dw);
    } else if (eng == ENG_ZIBENS) {
        zb_voice_init(&v->osc.zb, EX_ZB_DLY(8u + slot_idx), seed);
    } else if (eng == ENG_UNDERTONE) {
        ut_voice_init(&v->osc.ut, seed);
    } else if (eng == ENG_VILNIS) {
        vl_voice_init(&v->osc.vl, seed);
    } else if (eng == ENG_LYRA) {
        ly_voice_init(&v->osc.ly, EX_LY_LINE(8u + slot_idx), seed);
    }
}

void poly_init(void)
{
    unsigned i, li;
    g_age_ctr = 0u;
    g_lfo_rng = 0x13579BDFu;
    g_vib_phase = 0u;
    for (i = 0; i < POLY_TRACKS; i++) {
        g_pt[i].engine     = ENG_OFF;
        g_pt[i].k[0]       = 64; g_pt[i].k[1] = 64; g_pt[i].k[2] = 32; g_pt[i].k[3] = 32;
        g_pt[i].ftype      = 0;
        g_pt[i].fcut       = 112;
        g_pt[i].fres       = 16;
        g_pt[i].fenv       = 64;
        g_pt[i].atk        = 4;
        g_pt[i].dec        = 48;
        g_pt[i].sus        = 96;
        g_pt[i].rel        = 32;
        g_pt[i].curve      = 0;
        g_pt[i].max_voices = 4;
        g_pt[i].pan        = 64;
        g_pt[i].fx_send    = 127;
        g_pt[i].level      = 100;
        g_pt[i].pbend      = 64;
        g_pt[i].mod        = 0;
        g_pt[i].at         = 0;
        g_pt[i].fatk       = 0;
        g_pt[i].fdec       = 40;
        g_pt[i].fsus       = 0;
        g_pt[i].frel       = 32;
        g_pt[i].over       = 0;
        for (li = 0; li < POLY_LFOS; li++) {
            g_pt[i].lfo[li].spd  = 80u; /* +16 (1 bar @ MULT x8) */
            g_pt[i].lfo[li].mult = 3u;  /* x8 */
            g_pt[i].lfo[li].fade = 64u; /* 0 */
            g_pt[i].lfo[li].dest = LD_OFF;
            g_pt[i].lfo[li].wave = 0u;  /* TRI */
            g_pt[i].lfo[li].sph  = 0u;
            g_pt[i].lfo[li].mode = 0u;  /* FREE */
            g_pt[i].lfo[li].dep  = 64u; /* 0 */
            g_free_lfo_phase[i][li] = 0u;
            g_free_lfo_rnd[i][li]   = (int32_t)(int16_t)(lfo_xorshift(&g_lfo_rng) >> 16);
        }
    }
    for (i = 0; i < POLY_VOICES; i++) {
        g_pv[i].active   = 0;
        g_pv[i].stage    = ENV_IDLE;
        g_pv[i].fstage   = ENV_IDLE;
        g_pv[i].fenv_lvl = 0;
        g_pv[i].svf_lp   = 0;
        g_pv[i].svf_bp   = 0;
    }
}

static struct poly_voice *alloc_voice(uint8_t trk, uint8_t note)
{
    const struct poly_track_cfg *cfg = &g_pt[trk];
    uint8_t lim = cfg->max_voices ? cfg->max_voices : POLY_VOICES;
    unsigned i, trk_cnt = 0;
    struct poly_voice *same_note = 0;
    struct poly_voice *free_v    = 0;
    struct poly_voice *trk_old   = 0;
    struct poly_voice *rel_old   = 0;
    struct poly_voice *any_old   = 0;

    for (i = 0; i < POLY_VOICES; i++) {
        struct poly_voice *v = &g_pv[i];
        if (!v->active) {
            if (!free_v) free_v = v;
            continue;
        }
        if (v->track == trk) {
            trk_cnt++;
            if (v->note == note) same_note = v;
            if (!trk_old || v->age < trk_old->age) trk_old = v;
        }
        if (v->stage == ENV_REL) {
            if (!rel_old || v->age < rel_old->age) rel_old = v;
        }
        if (!any_old || v->age < any_old->age) any_old = v;
    }

    if (same_note) return same_note;
    if (trk_cnt >= lim && trk_old) return trk_old;
    if (free_v)  return free_v;
    if (rel_old) return rel_old;
    return any_old ? any_old : &g_pv[0];
}

void poly_note_on(uint8_t trk, uint8_t note, uint8_t vel)
{
    struct poly_voice *v;
    if (trk >= POLY_TRACKS) return;
    if (g_pt[trk].engine == ENG_OFF) return;
    if (vel == 0u) {
        unsigned i;
        for (i = 0; i < POLY_VOICES; i++) {
            if (g_pv[i].active && g_pv[i].track == trk && g_pv[i].note == note && g_pv[i].stage != ENV_REL) {
                g_pv[i].stage = ENV_REL;
                g_pv[i].env_pos = 0u;
                g_pv[i].rel_start = g_pv[i].env_lvl;
                g_pv[i].fstage = ENV_REL;
                g_pv[i].fenv_pos = 0u;
                g_pv[i].frel_start = g_pv[i].fenv_lvl;
            }
        }
        return;
    }

    v = alloc_voice(trk, note);
    if (!v->active || v->engine != g_pt[trk].engine) {
        init_voice_osc(v, (uint8_t)(v - &g_pv[0]), g_pt[trk].engine, g_age_ctr + 1u);
        v->svf_lp = 0;
        v->svf_bp = 0;
    }
    v->active    = 1u;
    v->track     = trk;
    v->note      = note & 127u;
    v->vel       = vel & 127u;
    v->age       = ++g_age_ctr;
    v->stage      = ENV_ATK;
    v->env_pos    = 0u;
    v->fstage     = ENV_ATK;
    v->fenv_pos   = 0u;
    v->trig_pend  = 1u;
    {
        unsigned li;
        for (li = 0; li < POLY_LFOS; li++) {
            const struct poly_lfo_cfg *lc = &g_pt[trk].lfo[li];
            uint32_t sph_p = (uint32_t)(lc->sph & 127u) << 25;
            v->lfo_phase[li] = sph_p;
            v->lfo_prog[li]  = 0u;
            v->lfo_done[li]  = 0u;
            v->lfo_rnd[li]   = (int32_t)(int16_t)(lfo_xorshift(&g_lfo_rng) >> 16);
            v->lfo_fade[li]  = (lc->fade < 64u) ? 0 : 32768;
            if (lc->mode == 2u) { /* HOLD: latch current free-running LFO sample */
                v->lfo_hold[li] = lfo_eval_wave(lc->wave, g_free_lfo_phase[trk][li] + sph_p, g_free_lfo_rnd[trk][li]);
            }
        }
    }
}

void poly_note_off(uint8_t trk, uint8_t note)
{
    unsigned i;
    if (trk >= POLY_TRACKS) return;
    for (i = 0; i < POLY_VOICES; i++) {
        struct poly_voice *v = &g_pv[i];
        if (v->active && v->track == trk && (note == 0xFFu || v->note == note) && v->stage != ENV_REL) {
            v->stage      = ENV_REL;
            v->env_pos    = 0u;
            v->rel_start  = v->env_lvl;
            v->fstage     = ENV_REL;
            v->fenv_pos   = 0u;
            v->frel_start = v->fenv_lvl;
        }
    }
}

void poly_set_param(uint8_t trk, uint8_t pid, uint8_t val)
{
    struct poly_track_cfg *c;
    if (trk >= POLY_TRACKS) return;
    c = &g_pt[trk];
    switch (pid) {
    case PP_ENGINE:
        if (val < ENG_COUNT && val != c->engine) {
            c->engine = val;
            poly_note_off(trk, 0xFFu);
        }
        break;
    case PP_K1:      c->k[0]   = val & 127u; break;
    case PP_K2:      c->k[1]   = val & 127u; break;
    case PP_K3:      c->k[2]   = val & 127u; break;
    case PP_K4:      c->k[3]   = val & 127u; break;
    case PP_FTYPE:   c->ftype  = (uint8_t)((val >> 5) & 3u); break;
    case PP_FCUT:    c->fcut   = val & 127u; break;
    case PP_FRES:    c->fres   = val & 127u; break;
    case PP_FENV:    c->fenv   = val & 127u; break;
    case PP_ATK:     c->atk    = val & 127u; break;
    case PP_DEC:     c->dec    = val & 127u; break;
    case PP_SUS:     c->sus    = val & 127u; break;
    case PP_REL:     c->rel    = val & 127u; break;
    case PP_CRV_PLY: {
        static const uint8_t pmap[4] = { 0, 1, 2, 4 };
        c->curve      = (uint8_t)((val & 7u) % 5u);
        c->max_voices = pmap[(val >> 3) & 3u];
        break;
    }
    case PP_PAN:     c->pan     = val & 127u; break;
    case PP_FX_SEND: c->fx_send = val & 127u; break;
    case PP_LEVEL:   c->level   = val & 127u; break;
    case PP_PBEND:   c->pbend   = val & 127u; break;
    case PP_MOD:     c->mod     = val & 127u; break;
    case PP_FATK:    c->fatk    = val & 127u; break;
    case PP_FDEC:    c->fdec    = val & 127u; break;
    case PP_FSUS:    c->fsus    = val & 127u; break;
    case PP_FREL:    c->frel    = val & 127u; break;
    case PP_OVER:    c->over    = val & 127u; break;
    case PP_AT:      c->at      = val & 127u; break;
    default:
        if (pid >= PP_X0 && pid < PP_X0 + 15u) {
            c->x[pid - PP_X0] = val & 127u;
        } else if (pid >= PP_LFO0 && pid < PP_LFO0 + POLY_LFOS * 8u) {
            uint8_t li = (uint8_t)((pid - PP_LFO0) >> 3);
            uint8_t pi = (uint8_t)((pid - PP_LFO0) & 7u);
            struct poly_lfo_cfg *lc = &c->lfo[li];
            uint8_t v7 = val & 127u;
            if (pi == 0u)      lc->spd  = v7;
            else if (pi == 1u) lc->mult = v7 > 11u ? 11u : v7;
            else if (pi == 2u) lc->fade = v7;
            else if (pi == 3u) lc->dest = v7 > 22u ? 22u : v7;
            else if (pi == 4u) lc->wave = v7 > 6u  ? 6u  : v7;
            else if (pi == 5u) lc->sph  = v7;
            else if (pi == 6u) lc->mode = v7 > 4u  ? 4u  : v7;
            else               lc->dep  = v7;
        }
        break;
    }
}

static int32_t step_poly_env(struct poly_voice *v, const struct poly_track_cfg *c)
{
    uint32_t step;
    int32_t sus_q15 = ((int32_t)c->sus * 32768) / 127;

    if (v->stage == ENV_ATK) {
        if (c->atk == 0u) {
            v->env_lvl = 32768;
            v->stage   = ENV_DEC;
            v->env_pos = 0u;
        } else {
            step = 65536u / env_blocks(c->atk);
            if (!step) step = 1u;
            v->env_pos += step;
            if (v->env_pos >= 65536u) {
                v->env_lvl = 32768;
                v->stage   = ENV_DEC;
                v->env_pos = 0u;
            } else {
                v->env_lvl = shape_att(c->curve, (int32_t)(v->env_pos >> 1));
            }
        }
    } else if (v->stage == ENV_DEC) {
        step = 65536u / env_blocks(c->dec);
        if (!step) step = 1u;
        v->env_pos += step;
        if (v->env_pos >= 65536u) {
            if (c->sus == 0u) {
                v->env_lvl = 0;
                v->stage   = ENV_IDLE;
                v->active  = 0u;
            } else {
                v->env_lvl = sus_q15;
                v->stage   = ENV_SUS;
            }
        } else {
            int32_t sh = shape_dec(c->curve, (int32_t)(v->env_pos >> 1));
            v->env_lvl = sus_q15 + (((32768 - sus_q15) * sh) >> 15);
        }
    } else if (v->stage == ENV_SUS) {
        v->env_lvl = sus_q15;
    } else if (v->stage == ENV_REL) {
        step = 65536u / env_blocks(c->rel);
        if (!step) step = 1u;
        v->env_pos += step;
        if (v->env_pos >= 65536u) {
            v->env_lvl = 0;
            v->stage   = ENV_IDLE;
            v->active  = 0u;
        } else {
            int32_t sh = shape_dec(c->curve, (int32_t)(v->env_pos >> 1));
            v->env_lvl = (v->rel_start * sh) >> 15;
        }
    } else {
        v->env_lvl = 0;
        v->active  = 0u;
    }
    return v->env_lvl;
}

static int32_t step_flt_env(struct poly_voice *v, const struct poly_track_cfg *c)
{
    uint32_t step;
    int32_t sus_q15 = ((int32_t)c->fsus * 32768) / 127;

    if (v->fstage == ENV_ATK) {
        if (c->fatk == 0u) {
            v->fenv_lvl = 32768;
            v->fstage   = ENV_DEC;
            v->fenv_pos = 0u;
        } else {
            step = 65536u / env_blocks(c->fatk);
            if (!step) step = 1u;
            v->fenv_pos += step;
            if (v->fenv_pos >= 65536u) {
                v->fenv_lvl = 32768;
                v->fstage   = ENV_DEC;
                v->fenv_pos = 0u;
            } else {
                v->fenv_lvl = shape_att(0u, (int32_t)(v->fenv_pos >> 1));
            }
        }
    } else if (v->fstage == ENV_DEC) {
        step = 65536u / env_blocks(c->fdec);
        if (!step) step = 1u;
        v->fenv_pos += step;
        if (v->fenv_pos >= 65536u) {
            v->fenv_lvl = sus_q15;
            v->fstage   = (c->fsus == 0u) ? ENV_IDLE : ENV_SUS;
        } else {
            int32_t sh = shape_dec(0u, (int32_t)(v->fenv_pos >> 1));
            v->fenv_lvl = sus_q15 + (((32768 - sus_q15) * sh) >> 15);
        }
    } else if (v->fstage == ENV_SUS) {
        v->fenv_lvl = sus_q15;
    } else if (v->fstage == ENV_REL) {
        step = 65536u / env_blocks(c->frel);
        if (!step) step = 1u;
        v->fenv_pos += step;
        if (v->fenv_pos >= 65536u) {
            v->fenv_lvl = 0;
            v->fstage   = ENV_IDLE;
        } else {
            int32_t sh = shape_dec(0u, (int32_t)(v->fenv_pos >> 1));
            v->fenv_lvl = (v->frel_start * sh) >> 15;
        }
    } else {
        v->fenv_lvl = 0;
    }
    return v->fenv_lvl;
}

static void render_voice_osc(struct poly_voice *v, uint8_t slot_idx, const struct poly_track_cfg *c,
                             int16_t *out16, int32_t pitch_mod_q7)
{
    int32_t tmp32[32];
    int32_t pitch_q7 = ((int32_t)v->note << 7) + (((int32_t)c->pbend - 64) << 2)
                     + pitch_mod_q7
                     + (v->engine == ENG_OB1 ? 0 : (((int32_t)c->x[0] - 64) << 7));
    uint32_t inc = mono_pitch_inc(pitch_q7 < 0 ? 0 : pitch_q7);
    int trig = v->trig_pend != 0u;
    unsigned i;
    v->trig_pend = 0u;

    if (v->engine == ENG_SOPHIE) {
        struct ds_params dp;
        ds_voice_gate(&v->osc.sophie, 1 << 20, 1);
        dp.phase_inc = (uint16_t)(inc >> 16);
        if (dp.phase_inc < 8u) dp.phase_inc = 8u;
        if (dp.phase_inc > 24576u) dp.phase_inc = 24576u;
        dp.model    = (c->x[1] >> 5) & 3u;
        dp.fold     = c->x[2];
        dp.sweep    = (int8_t)((int)c->x[4] - 64);
        dp.metal    = c->x[5];
        dp.feedback = c->x[6];
        dp.color    = c->x[7];
        dp.velocity = v->vel;
        ds_voice_render(&v->osc.sophie, &dp, trig, tmp32, 32);
        ds_fold_block(tmp32, 32, dp.fold);
        for (i = 0; i < 32; i++) out16[i] = (int16_t)(tmp32[i] >> 16);
    } else if (v->engine >= ENG_MONO_SIN && v->engine <= ENG_MONO_CHORD) {
        int m = (v->engine == ENG_MONO_CHORD) ? MONO_CHORD : (int)(v->engine - ENG_MONO_SIN);
        uint8_t mp[MONO_PARAMS];
        if (trig) mono_trig(&v->osc.mono, m);
        {
            uint8_t b = c->x[1], cv = c->x[2], d = c->x[3], e = c->x[4], f = c->x[5], g = c->x[6], h = c->x[7];
            uint8_t eg = v->engine;
            for (i = 0; i < MONO_PARAMS; i++) mp[i] = 0;
            if (eg == ENG_MONO_PULS || eg == ENG_MONO_VO) {
                mp[0] = b; mp[1] = cv; mp[2] = e; mp[3] = d; mp[4] = f; mp[5] = g; mp[6] = h;
            } else if (eg == ENG_MONO_ENS || eg == ENG_MONO_CHORD) {
                mp[0] = b; mp[1] = cv; mp[2] = e; mp[3] = f; mp[4] = (uint8_t)(64u + (d >> 1)); mp[5] = g; mp[6] = h;
            } else if (eg == ENG_MONO_SAW) {
                mp[0] = b; mp[1] = cv; mp[2] = e; mp[4] = f; mp[5] = g; mp[6] = h;
            } else if (eg == ENG_MONO_NOIS) {
                mp[0] = b; mp[1] = cv; mp[2] = e;
            } else if (eg == ENG_MONO_PSIN) {
                mp[0] = b; mp[1] = cv; mp[2] = d; mp[3] = e; mp[4] = f;
            }
        }
        mono_render(&v->osc.mono, m, mp, inc, out16, 32);
    } else if (v->engine == ENG_MACRO) {
        uint8_t mp[MACRO_PARAMS];
        if (trig) macro_trig(&v->osc.macro);
        for (i = 0; i < MACRO_PARAMS; i++) mp[i] = 0;
        mp[0] = c->x[1]; mp[1] = c->x[2]; mp[2] = c->x[3]; mp[3] = c->x[4];
        macro_render(&v->osc.macro, mp, inc, out16, 32);
    } else if (v->engine == ENG_SH101) {
        uint8_t sp[SH_PARAMS];
        if (trig) sh101_trig(&v->osc.sh101);
        sp[0] = c->x[1]; sp[1] = c->x[2]; sp[2] = c->x[4]; sp[3] = c->x[5];
        sp[4] = c->x[6]; sp[5] = c->x[7]; sp[6] = c->x[3];
        v->osc.sh101.port   = c->x[8];
        v->osc.sh101.f_cut  = c->x[9];
        v->osc.sh101.f_res  = c->x[10];
        v->osc.sh101.f_env  = c->x[11];
        v->osc.sh101.f_mod  = 0;
        v->osc.sh101.f_kyb  = c->x[12];
        v->osc.sh101.f_vib  = c->x[13];
        v->osc.sh101.f_rate = c->x[14];
        v->osc.sh101.envq  = (uint16_t)(v->env_lvl);
        sh101_render(&v->osc.sh101, sp, inc, out16, 32);
    } else if (v->engine == ENG_OB1) {
        struct ob1_knobs ok;
        int32_t f1 = (int32_t)(c->x[0] > 63u ? 63u : c->x[0]) - 32;
        int32_t f2 = (int32_t)(c->x[4] > 63u ? 63u : c->x[4]) - 32;
        int32_t q1 = pitch_q7 + (f1 << 7) + ((int32_t)c->x[1] - 64);
        int32_t q2 = pitch_q7 + (f2 << 7) + ((int32_t)c->x[5] - 64);
        int32_t m1 = (((int32_t)c->x[8] * 3) >> 7) * 3 + (((int32_t)c->x[9] * 3) >> 7);
        int32_t m2 = (((int32_t)c->x[11] * 3) >> 7) * 3 + (((int32_t)c->x[12] * 3) >> 7);
        uint32_t inc1 = mono_pitch_inc(q1 < 0 ? 0 : q1);
        uint32_t inc2 = mono_pitch_inc(q2 < 0 ? 0 : q2);
        ok.wav1 = (uint8_t)((c->x[2] ? 64u : 0u) + (c->x[3] > 63u ? 63u : c->x[3]));
        ok.wav2 = (uint8_t)((c->x[6] ? 64u : 0u) + (c->x[7] > 63u ? 63u : c->x[7]));
        ok.mix1 = (uint8_t)(m1 > 8 ? 8 : m1);
        ok.mix2 = (uint8_t)(m2 > 8 ? 8 : m2);
        ok.mod  = (uint8_t)((((int32_t)c->x[13] * 2) >> 7) | ((((int32_t)c->x[10] * 2) >> 7) << 1));
        ok.nois = (uint8_t)((((int32_t)c->x[14] * 3) >> 7));
        ob1_voice_render(&v->osc.ob1, &ok, inc1, inc2, tmp32);
        for (i = 0; i < 32; i++) out16[i] = (int16_t)(tmp32[i] >> 16);
    } else if (v->engine == ENG_STRING) {
        struct ks_params kp;
        v->osc.ks.line = EX_KS_LINE(8u + slot_idx);
        digistring_voice_gate(&v->osc.ks, 1 << 20, 1);
        kp.period_q8 = ks_period_from_pitch_q7(pitch_q7);
        kp.exciter   = (c->x[1] >> 5) & 3u;
        kp.stiff     = c->x[2];
        { uint32_t pos = (uint32_t)c->x[4] * 2u; kp.pos = (uint8_t)(pos > 127u ? 127u : pos); }
        { uint32_t soft = c->x[5]; kp.bright = (uint8_t)(127u - (soft * 2u + (soft >= 63u))); }
        kp.tone      = (uint8_t)((c->x[6] * 5u) >> 7);
        kp.decay     = c->x[7];
        kp.velocity  = v->vel;
        digistring_voice_render(&v->osc.ks, &kp, trig, tmp32, 32);
        for (i = 0; i < 32; i++) out16[i] = (int16_t)(tmp32[i] >> 16);
    } else if (v->engine == ENG_DTFM) {
        struct dtfm_params dp;
        dtfm_voice_gate(&v->osc.dtfm, 1 << 20, 1);
        dp.phase_inc = (uint16_t)(inc >> 16);
        if (dp.phase_inc < 8u) dp.phase_inc = 8u;
        dp.algo     = (c->x[1] >> 4) & 7u;
        dp.feedback = dp.tone = c->x[7];
        dp.velocity = v->vel;
        dp.op[0].ratio = c->x[2];  dp.op[0].level = 127u;     dp.op[0].attack = c->x[14]; dp.op[0].decay = c->x[3];
        dp.op[1].ratio = c->x[4];  dp.op[1].level = c->x[5];  dp.op[1].attack = c->x[14]; dp.op[1].decay = c->x[6];
        dp.op[2].ratio = c->x[8];  dp.op[2].level = c->x[9];  dp.op[2].attack = c->x[14]; dp.op[2].decay = c->x[10];
        dp.op[3].ratio = c->x[11]; dp.op[3].level = c->x[12]; dp.op[3].attack = c->x[14]; dp.op[3].decay = c->x[13];
        dtfm_voice_render(&v->osc.dtfm, &dp, trig, tmp32, 32);
        for (i = 0; i < 32; i++) out16[i] = (int16_t)(tmp32[i] >> 16);
    } else if (v->engine == ENG_DIGIWAVE) {
        uint8_t p12[12];
        for (i = 0; i < 6; i++) { p12[i] = c->x[1 + i]; p12[6 + i] = c->x[8 + i]; }
        dw_voice_render(&v->osc.dw, p12, pitch_q7, trig, out16);
    } else if (v->engine == ENG_ZIBENS) {
        uint8_t p12[12];
        for (i = 0; i < 6; i++) { p12[i] = c->x[1 + i]; p12[6 + i] = c->x[8 + i]; }
        zb_voice_render(&v->osc.zb, EX_ZB_DLY(8u + slot_idx), p12, pitch_q7, trig, v->vel, out16);
    } else if (v->engine == ENG_UNDERTONE) {
        uint8_t p12[12];
        for (i = 0; i < 6; i++) { p12[i] = c->x[1 + i]; p12[6 + i] = c->x[8 + i]; }
        ut_voice_render(&v->osc.ut, p12, pitch_q7, trig, out16);
    } else if (v->engine == ENG_VILNIS) {
        uint8_t p13[13];
        for (i = 0; i < 6; i++) p13[i] = c->x[1 + i];
        for (i = 0; i < 7; i++) p13[6 + i] = c->x[8 + i];
        vl_voice_render(&v->osc.vl, p13, pitch_q7, trig, v->vel, out16);
    } else if (v->engine == ENG_LYRA) {
        uint8_t p13[13];
        for (i = 0; i < 6; i++) p13[i] = c->x[1 + i];
        for (i = 0; i < 7; i++) p13[6 + i] = c->x[8 + i];
        ly_voice_render(&v->osc.ly, EX_LY_LINE(8u + slot_idx), p13, pitch_q7, (uint8_t)(8u + slot_idx), 0u, out16);
    } else {
        for (i = 0; i < 32; i++) out16[i] = 0;
    }
}

static void apply_lfo_dest(struct poly_track_cfg *mc, int32_t *pitch_mod_q7,
                           uint8_t dest, int32_t mod_q15, int32_t dep)
{
    if (dest == LD_OFF || dep == 0) return;
    if (dest == LD_PITCH) {
        *pitch_mod_q7 += (mod_q15 * dep * 24) >> 15; /* +-12 semitones at +-64 */
        return;
    }
    {
        int32_t d = (mod_q15 * dep) >> 15;
        if (dest == LD_FREQ)      mc->fcut  = clamp_u7_i32((int32_t)mc->fcut  + d);
        else if (dest == LD_RESO) mc->fres  = clamp_u7_i32((int32_t)mc->fres  + d);
        else if (dest == LD_FENV) mc->fenv  = clamp_u7_i32((int32_t)mc->fenv  + d);
        else if (dest == LD_OVER) mc->over  = clamp_u7_i32((int32_t)mc->over  + d);
        else if (dest == LD_PAN)  mc->pan   = clamp_u7_i32((int32_t)mc->pan   + d);
        else if (dest == LD_VOL)  mc->level = clamp_u7_i32((int32_t)mc->level + d);
        else if (dest >= LD_X0 && dest < LD_X0 + 15u) {
            uint8_t xi = (uint8_t)(dest - LD_X0);
            mc->x[xi] = clamp_u7_i32((int32_t)mc->x[xi] + d);
        }
    }
}

static int32_t step_voice_lfo(struct poly_voice *v, uint8_t trk, uint8_t li,
                              const struct poly_lfo_cfg *lc, uint16_t tempo_bpm120)
{
    uint32_t inc = lfo_phase_inc(lc->spd, lc->mult, tempo_bpm120);
    int neg = (lc->spd < 64u);
    int32_t raw;

    /* Per-voice fade envelope (<64 fade-in, >64 fade-out) */
    if (lc->fade != 64u) {
        int32_t mag = (int32_t)lc->fade - 64;
        uint8_t tidx = (uint8_t)(127 - ((mag < 0 ? -mag : mag) << 1));
        int32_t fstep = (int32_t)(32768u / env_blocks(tidx));
        if (fstep < 1) fstep = 1;
        if (mag < 0) {
            v->lfo_fade[li] += fstep;
            if (v->lfo_fade[li] > 32768) v->lfo_fade[li] = 32768;
        } else {
            v->lfo_fade[li] -= fstep;
            if (v->lfo_fade[li] < 0) v->lfo_fade[li] = 0;
        }
    } else {
        v->lfo_fade[li] = 32768;
    }

    if (lc->mode == 0u) { /* FREE */
        uint32_t ph = g_free_lfo_phase[trk][li] + ((uint32_t)(lc->sph & 127u) << 25);
        raw = lfo_eval_wave(lc->wave, ph, g_free_lfo_rnd[trk][li]);
    } else if (lc->mode == 2u) { /* HOLD */
        raw = v->lfo_hold[li];
    } else { /* TRIG (1), ONE (3), HALF (4) */
        if (v->lfo_done[li]) {
            raw = 0;
        } else {
            uint32_t prev = v->lfo_phase[li];
            uint32_t next = neg ? (prev - inc) : (prev + inc);
            int wrapped = neg ? (next > prev) : (next < prev);
            raw = lfo_eval_wave(lc->wave, prev, v->lfo_rnd[li]);
            if (wrapped && lc->wave == 6u) {
                v->lfo_rnd[li] = (int32_t)(int16_t)(lfo_xorshift(&g_lfo_rng) >> 16);
            }
            v->lfo_phase[li] = next;
            if (lc->mode == 3u || lc->mode == 4u) {
                uint32_t lim = (lc->mode == 4u) ? 0x80000000u : 0xFFFFFFFFu;
                if (inc >= (lim - v->lfo_prog[li])) v->lfo_done[li] = 1u;
                else v->lfo_prog[li] += inc;
            }
        }
    }
    return (raw * v->lfo_fade[li]) >> 15;
}

uint16_t poly_render_stereo(int32_t *fx_bus, int32_t *dry_bus, uint16_t tempo_bpm120)
{
    uint16_t mask = 0u;
    unsigned i, vi, ti, li;
    int32_t vib_q15;

    for (i = 0; i < 64u; i++) { fx_bus[i] = 0; dry_bus[i] = 0; }

    /* Advance shared 5.5 Hz vibrato LFO (~5.5 Hz @ 1500 blocks/s -> inc = 15,748,000) */
    vib_q15 = lfo_sin_q15(g_vib_phase >> 17);
    g_vib_phase += 15748000u;

    /* Advance per-track free-running LFOs */
    for (ti = 0; ti < POLY_TRACKS; ti++) {
        if (g_pt[ti].engine == ENG_OFF) continue;
        for (li = 0; li < POLY_LFOS; li++) {
            const struct poly_lfo_cfg *lc = &g_pt[ti].lfo[li];
            uint32_t inc = lfo_phase_inc(lc->spd, lc->mult, tempo_bpm120);
            uint32_t prev = g_free_lfo_phase[ti][li];
            int neg = (lc->spd < 64u);
            uint32_t next = neg ? (prev - inc) : (prev + inc);
            if ((neg ? (next > prev) : (next < prev)) && lc->wave == 6u) {
                g_free_lfo_rnd[ti][li] = (int32_t)(int16_t)(lfo_xorshift(&g_lfo_rng) >> 16);
            }
            g_free_lfo_phase[ti][li] = next;
        }
    }

    for (vi = 0; vi < POLY_VOICES; vi++) {
        struct poly_voice *v = &g_pv[vi];
        const struct poly_track_cfg *c;
        struct poly_track_cfg mc;
        int16_t osc16[32];
        int32_t env_prev, env_next, env_step, env_cur;
        int32_t fcut, f_q15, q_q15, lp, bp, gain_l, gain_r, fx_s, dry_s;
        int32_t pitch_mod_q7 = 0;
        int mod_used = 0, at_used = 0;

        if (!v->active) continue;
        c = &g_pt[v->track];
        if (c->engine == ENG_OFF) { v->active = 0; continue; }

        env_prev = v->env_lvl;
        env_next = step_poly_env(v, c);
        if (!v->active && env_prev == 0) continue;
        mask |= (uint16_t)(1u << vi);

        {
            const uint8_t *sp = (const uint8_t *)c;
            uint8_t *dp = (uint8_t *)&mc;
            for (i = 0; i < (unsigned)sizeof(mc); i++) dp[i] = sp[i];
        }
        for (li = 0; li < POLY_LFOS; li++) {
            const struct poly_lfo_cfg *lc = &c->lfo[li];
            int32_t dep = (int32_t)(lc->dep & 127u) - 64;
            if (lc->dest != LD_OFF) {
                if (li == 0u && dep == 0 && c->mod > 0u) {
                    dep = (int32_t)(c->mod >> 1);
                    mod_used = 1;
                } else if (li == 1u && dep == 0 && c->at > 0u) {
                    dep = (int32_t)(c->at >> 1);
                    at_used = 1;
                }
                if (dep != 0) {
                    int32_t mv = step_voice_lfo(v, v->track, (uint8_t)li, lc, tempo_bpm120);
                    apply_lfo_dest(&mc, &pitch_mod_q7, lc->dest, mv, dep);
                }
            }
        }
        /* Default expressive CC1 (Mod Wheel -> +-1 st vibrato) & Aftertouch (-> filter cutoff sweep) */
        if (c->mod > 0u && !mod_used) {
            pitch_mod_q7 += (vib_q15 * (int32_t)c->mod) >> 15; /* +-127 q7 ~= +-1 semitone */
        }
        if (c->at > 0u && !at_used) {
            mc.fcut = clamp_u7_i32((int32_t)mc.fcut + (((int32_t)c->at * 48) >> 7));
        }

        render_voice_osc(v, (uint8_t)vi, &mc, osc16, pitch_mod_q7);

        /* Fast Chamberlin SVF (LP2 / BP2 / HP2 / NOTCH) modulated by dedicated Filter ADSR */
        {
            int32_t fenv_v = step_flt_env(v, &mc);
            fcut = (int32_t)mc.fcut + ((((int32_t)mc.fenv - 64) * fenv_v) >> 15);
        }
        f_q15 = svf_f_from_u7(fcut);
        /* Q damping: 0 res -> 1.6 (52428), 127 res -> 0.08 (2621) */
        q_q15 = 52428 - ((int32_t)mc.fres * 392);
        lp    = v->svf_lp;
        bp    = v->svf_bp;

        /* Per-voice stereo gain: vel * level * pan (scaled cleanly for Q31 master headroom) */
        {
            int32_t g = (((int32_t)v->vel + 16) * (int32_t)mc.level) >> 7;
            int32_t pl = 127 - (int32_t)mc.pan;
            int32_t pr = (int32_t)mc.pan;
            gain_l = (g * pl) >> 4;
            gain_r = (g * pr) >> 4;
            fx_s   = (int32_t)mc.fx_send;
            dry_s  = 127 - fx_s;
        }

        env_cur  = env_prev;
        env_step = (env_next - env_prev) >> 5;

        for (i = 0; i < 32u; i++) {
            int32_t x = (int32_t)osc16[i];
            int32_t hp, notch, y, s, sl, sr;
            lp += (f_q15 * bp) >> 15;
            hp  = x - lp - ((q_q15 * bp) >> 15);
            bp += (f_q15 * hp) >> 15;
            if (lp > 65536) lp = 65536; else if (lp < -65536) lp = -65536;
            if (bp > 65536) bp = 65536; else if (bp < -65536) bp = -65536;
            notch = hp + lp;

            if (mc.ftype == 0u)      y = lp;
            else if (mc.ftype == 1u) y = bp;
            else if (mc.ftype == 2u) y = hp;
            else                     y = notch;

            if (mc.over > 0u) {
                /* Warm soft-clip overdrive (matches Digitakt AMP OVER feel) */
                int32_t drv = y + ((y * (int32_t)mc.over) >> 4);
                if (drv > 32767)      drv = 32767;
                else if (drv < -32768) drv = -32768;
                y = drv - ((drv * ((drv * drv) >> 15)) >> 17);
            }
            s = (y * env_cur) >> 15;
            env_cur += env_step;

            sl = (s * gain_l) << 4;
            sr = (s * gain_r) << 4;
            fx_bus[2u * i]       += (sl >> 7) * fx_s;
            fx_bus[2u * i + 1u]  += (sr >> 7) * fx_s;
            dry_bus[2u * i]      += (sl >> 7) * dry_s;
            dry_bus[2u * i + 1u] += (sr >> 7) * dry_s;
        }
        v->svf_lp = lp;
        v->svf_bp = bp;
    }
    return mask;
}
