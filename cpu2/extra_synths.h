/* SPDX-License-Identifier: GPL-2.0-or-later */
/* CPU 2 pure-DSP engines for DIGIWAVE, ZIBENS, UNDERTONE, VILNIS, and LYRA.
 * Shared identically by Tracks 1-8 (cpu2/kernel.c) and Tracks 9-16 Poly Pool (cpu2/poly_synth.c).
 * Large buffers (dw_tab 53 KB, ks_line 32 KB, zb_dly 64 KB, lyra_line 120 KB) live in CPU 2 SDRAM @ 0x44200000+. */
#ifndef CPU2_EXTRA_SYNTHS_H
#define CPU2_EXTRA_SYNTHS_H

#include <stdint.h>

/* Non-overlapping CPU 2 SDRAM pools for synth delay lines & decoded wavetables */
#define EX_KS_LINE_BASE   0x44200000u /* 16 * 1024 * 2 B = 32 KB (slots 0..7 + poly 8..15) */
#define EX_DW_TAB_BASE    0x44210000u /* 26 * 16 * 128 B = 53,248 B decoded wavetables */
#define EX_ZB_DLY_BASE    0x44220000u /* 16 * 4096 * 1 B = 64 KB BBD delay lines */
#define EX_LY_LINE_BASE   0x44230000u /* 16 * 3760 * 2 B = 120,320 B Lyra delay lines */

#define EX_KS_LINE(slot)  ((int16_t *)(uintptr_t)(EX_KS_LINE_BASE + (uint32_t)(slot) * 2048u))
#define EX_ZB_DLY(slot)   ((int8_t  *)(uintptr_t)(EX_ZB_DLY_BASE  + (uint32_t)(slot) * 4096u))
#define EX_LY_LINE(slot)  ((int16_t *)(uintptr_t)(EX_LY_LINE_BASE + (uint32_t)(slot) * 7520u))

struct dw_voice {
    uint32_t ph1, ph2, phs;
    uint32_t env;
};

struct ut_voice {
    uint32_t ph[6];
    int32_t  drift[6], dtarget[6];
    uint32_t noise;
};

struct vl_voice {
    uint32_t ph, mph, vph, pph;
    int32_t  lpg, peak, rising;
    int32_t  low, band;
    int32_t  rnd;
    uint32_t noise;
};

struct zb_voice {
    uint32_t ph[6];
    int32_t  low1, band1, low2, band2;
    uint32_t amp, penv, dw, wow, noise;
    int32_t  dacc, dprev, dcur, dlp, dsub, dlive;
    int32_t  cenv, cgain, hold, last;
    uint16_t lfsr;
    int16_t  age;
};

struct ly_par {
    uint8_t  key[15];
    uint8_t  src, intv, logic;
    int32_t  g, drv, dbias, dzero, amt, famt, vd, wet, dry, regen, dm2, target;
    int32_t  fmd, gfb, fbfm, gin, ds2, dd, dw;
    uint32_t ia, ib;
};

struct ly_voice {
    struct ly_par par;
    uint32_t ph[4];
    int32_t  last[4];
    int32_t  walk[4], goal[4], wait[4];
    uint32_t la, lb;
    int32_t  hs, held, cx;
    int32_t  fl, fe, tl, fp, fq0, fq1;
    int32_t  ms[4];
    int32_t  dc, ldc, tdc, odc;
    uint32_t rnd;
    int32_t  acc, lp, dt, tap0, tap1, w;
};

void extra_synths_init(void);

/* p[] holds the 12..13 non-TUNE, non-LEV params packed cleanly:
 *   DIGIWAVE (12): TABL, WAVE, ENV, DEC, STEP, BITS, TBL2, OFS, TUN2, DET, MIX, SUB
 *   UNDERTONE(12): WAVE, SUB1, SUB2, INTV, SUB3, SUB4, FINE, OSCL, SUBL, FOLD, QNT, DRFT
 *   VILNIS   (13): HARM, FOLD, BIAS, RATIO, MOD, DCY, MODE, FINE, GATE, RES, PULS, RAND, VIB
 *   ZIBENS   (12): VOIC, ALGO, PRM1, PRM2, DEC, DRIV, PENV, PDEC, SEND, TIME, FDBK, COMP
 *   LYRA     (13): SHRP, MOD, SRC, DETN, INTV, FBK, RTA, RTB, LOGC, VIB, TIME, DLY, DMOD */
void dw_voice_init(struct dw_voice *v);
void dw_voice_render(struct dw_voice *v, const uint8_t *p12, int32_t pitch_q7, int trig, int16_t *out16);

void ut_voice_init(struct ut_voice *v, uint32_t seed);
void ut_voice_render(struct ut_voice *v, const uint8_t *p12, int32_t pitch_q7, int trig, int16_t *out16);

void vl_voice_init(struct vl_voice *v, uint32_t seed);
void vl_voice_render(struct vl_voice *v, const uint8_t *p13, int32_t pitch_q7, int trig, uint8_t vel, int16_t *out16);

void zb_voice_init(struct zb_voice *v, int8_t *dly, uint32_t seed);
void zb_voice_render(struct zb_voice *v, int8_t *dly, const uint8_t *p12, int32_t pitch_q7, int trig, uint8_t vel, int16_t *out16);

void ly_voice_init(struct ly_voice *v, int16_t *line, uint32_t seed);
void ly_voice_render(struct ly_voice *v, int16_t *line, const uint8_t *p13, int32_t pitch_q7,
                     uint8_t slot_idx, uint8_t lyra_awake_mask, int16_t *out16);

uint32_t ks_period_from_pitch_q7(int32_t pitch_q7);

#endif
