/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Phase 2/A: Tracks 9-16 (mt = 0..7) Polyphonic CPU 2 Synth UI.
 * Matches Digitakt OS 1.54 stock 2x4 knob grid + left sidebar + real knob sprites + momentary value display!
 * Also integrates directly with taktone-scenes (fixed DDR2 state) with ZERO changes to taktone-scenes!
 *
 * Parameter shadow / scene index map (0..36 -> PP_* IDs sent via D_OP_POLY_PARAM | mt):
 *   0      -> PP_ENGINE (0)
 *   1..4   -> PP_K1..K4 (1..4, legacy VAL1..4)
 *   5..8   -> PP_FTYPE/FCUT/FRES/FENV (5..8, backed by VAL5..8)
 *   9..16  -> PP_ATK/DEC/SUS/REL/CRV_PLY/PAN/FX_SEND/LEVEL (9..16, backed by SEL1..8)
 *   17..31 -> PP_X0..PP_X0+14 (19..33, g_px[mt][0..14] full engine knob set)
 *   32..35 -> PP_FATK..PP_FREL (34..37, g_pf[mt][0..3] Filter ADSR)
 *   36     -> PP_OVER (38, g_pa_over[mt] Amp Overdrive) */
#pragma GCC optimize("Os", "no-tree-loop-distribute-patterns")
#include <stdint.h>
#include "digitakt-mk1/core3.h"
#include "../common/protocol.h"
#include "../common/ext_api.h"
#include "../common/keyscale.h"
#include "keyscale_state.h"
#include "ui_gfx.h"

#define KEY_FUNC    1
#define KEY_TRK     2
#define KEY_TEMPO   8
#define KEY_REC     9
#define KEY_PLAY   10
#define KEY_STOP   11
#define KEY_YES    12
#define KEY_NO     13
#define KEY_UP     14
#define KEY_DOWN   15
#define KEY_LEFT   16
#define KEY_RIGHT  17
#define KEY_PAGE   18 /* DN wire 17 -> DT semantic 18 (PAGE) */
#define KEY_SYN1   20 /* DN wire 19 -> DT semantic 20 (SRC / SYN1) */
#define KEY_FLTR   21 /* DT semantic 21 (FLTR) */
#define KEY_AMP    22 /* DT semantic 22 (AMP) */
#define KEY_LFO    23
#define KEY_TRIG1  24
#define KEY_PUSH_A 40
#define KEY_PUSH_D 43
#define KF_DOWN    0x01
#define KF_FUNC    0x02
#define KF_REPEAT  0x08

#define FW_ACTIVE_TRK       (*(volatile int32_t  *)0x4197c6b4u)
#define FW_KIT_PP           (*(uint8_t *volatile *)0x4199ec44u)
#define FW_IS_KEY_DOWN(k)   (((int32_t (*)(int32_t))0x400d399cu)(k))
#define LIVE_MIDI_PARAMS(m) ((volatile int16_t  *)(0x421c9188u + 106u * (uint32_t)(m)))
#define LIVE_MIDI_EN(m)     (*(volatile uint32_t *)(0x421c9564u + 4u * (uint32_t)(m)))

/* Fixed taktone-scenes 1.0.1 OS 1.54 DDR2 state (read-only!) */
#define SC_HELD             (*(volatile int32_t  *)0x431b8008u)
#define SC_PAT              (*(volatile int32_t  *)0x431b800cu)
#define SC_ENABLED(p, s)    ((*(volatile uint8_t *)(0x431c0000u + ((uint32_t)(p) << 12) + ((uint32_t)(s) << 10))) & 1u)

#define SLOT_CHAN  17
#define SLOT_BANK  18
#define SLOT_PROG  19
#define SLOT_VAL1  25
#define SLOT_SEL1  33
#define POLY_BANK_SENTINEL 127u
#define POLY_ENG_COUNT     21u /* 0=MIDI OUT + 1..19 synths + 20 KeyScale */
#define POLY_PARAM_N       53u /* 0..36 synth/fltr/amp + 37..44 LFO1 + 45..52 LFO2 */

extern const struct {
    const void *vt; int32_t w, h, one; const uint32_t *px, *mask; int32_t zero;
} ic_sophie, ic_sin, ic_nois, ic_saw, ic_puls, ic_ens, ic_vo, ic_psin, ic_macr, ic_chrd, ic_101, ic_ob1,
  ic_string, ic_dtfm, ic_dwav, ic_zibn, ic_undr, ic_vlns, ic_lyra;
extern struct cm_ui   ui_sophie, ui_msin, ui_mnoi, ui_msaw, ui_mpls, ui_mens, ui_mvo, ui_psin, ui_macro, ui_chrd, ui_string;
extern struct cm_ui32 ui_101, ui_ob1, ui_dtfm, ui_dwav, ui_zibn, ui_undr, ui_vlns, ui_lyra;

/* LED renderers in mute_groups.c (view updateLEDs vtable hooks) */
extern void rack_leds_set_hdr(const struct rack_fx_hdr *h);

static const char *const g_eng_names[POLY_ENG_COUNT] = {
    "MIDI OUT", "SOPHIE", "M-SIN", "M-NOIS", "M-SAW", "M-PULS",
    "M-ENS", "M-VO", "P-SIN", "M-CHRD", "OB-1", "MACRO", "DH-101",
    "STRING", "DT-FM", "DIGIWAV", "ZIBENS", "UNDRTON", "VILNIS", "LYRA",
    "KEYSCALE"
};
static const char g_eng_short[POLY_ENG_COUNT][5] = {
    "MIDI", "SOPH", "MSIN", "MNOI", "MSAW", "MPLS",
    "MENS", "MVO",  "PSIN", "CHRD", "OB-1", "MACR", "101",
    "STRG", "DTFM", "DWAV", "ZIBN", "UNDR", "VLNS", "LYRA",
    "KSCL"
};
static const char *const g_flt_names[4] = { "LP2", "BP2", "HP2", "NTCH" };
static const char *const g_crv_names[5] = { "STK", "LIN", "EXP", "LOG", "PNCH" };
static const char *const g_ply_names[4] = { "AUTO", "MONO", "2V", "4V" };
static const char *const g_lfo_mult_names[12] = {
    "1", "2", "4", "8", "16", "32", "64", "128", "256", "512", "1K", "2K"
};
static const char *const g_lfo_wave_names[7] = {
    "TRI", "SIN", "SQR", "SAW", "EXP", "RMP", "RND"
};
static const char *const g_lfo_mode_names[5] = {
    "FREE", "TRIG", "HOLD", "ONE", "HALF"
};
static const char *const g_lfo_fix_dest[8] = {
    "OFF", "PTCH", "FREQ", "RESO", "FENV", "OVER", "PAN", "VOL"
};

/* Full engine knob set per CPU 2 synth: idx = stock SRC knob index (0..14), shown 8 per SYN1 page */
struct pk { uint8_t idx, max, def; const char *nm; };
#define PK(i, n, m, d) { (i), (m), (d), (n) }
static const struct pk pk_sophie[] = { PK(0,"TUNE",127,64), PK(1,"MODL",127,0), PK(2,"FOLD",127,0), PK(4,"SWP",127,64), PK(5,"METL",127,40), PK(6,"FBK",127,32), PK(7,"COLR",127,64) };
static const struct pk pk_msin[]   = { PK(0,"TUNE",127,64) };
static const struct pk pk_mnois[]  = { PK(0,"TUNE",127,64), PK(1,"ST",127,0), PK(2,"RED",127,0), PK(4,"STON",127,0) };
static const struct pk pk_msaw[]   = { PK(0,"TUNE",127,64), PK(1,"UNIL",127,0), PK(2,"UNIW",127,40), PK(4,"UNIX",127,0), PK(5,"SUBX",127,0), PK(6,"SUB1",127,0), PK(7,"SUB2",127,0) };
static const struct pk pk_mpuls[]  = { PK(0,"TUNE",127,64), PK(1,"UNIL",127,0), PK(2,"UNIW",127,40), PK(3,"SUB2",127,0), PK(4,"SUB1",127,0), PK(5,"PW",127,64), PK(6,"PWAD",127,0), PK(7,"PWRS",127,40) };
static const struct pk pk_mens[]   = { PK(0,"TUNE",127,64), PK(1,"PCH2",127,63), PK(2,"PCH3",127,63), PK(3,"PW",127,0), PK(4,"PCH4",127,63), PK(5,"WAVE",127,0), PK(6,"CHRL",127,0), PK(7,"CHRW",127,127) };
static const struct pk pk_mvo[]    = { PK(0,"TUNE",127,64), PK(1,"VOC1",127,43), PK(2,"VOC2",127,113), PK(3,"VOIC",127,0), PK(4,"V-SW",127,64), PK(5,"CONS",127,0), PK(6,"CLEN",127,40), PK(7,"CVOL",127,100) };
static const struct pk pk_psin[]   = { PK(0,"TUNE",127,64), PK(1,"NOT1",127,63), PK(2,"NOT2",127,63), PK(3,"NOT3",127,63), PK(4,"EDEP",127,64), PK(5,"ESPD",127,64) };
static const struct pk pk_mchrd[]  = { PK(0,"TUNE",127,64), PK(1,"TYPE",127,0), PK(2,"INV",127,0), PK(3,"PW",127,0), PK(4,"SPRD",127,0), PK(5,"WAVE",127,16), PK(6,"CHRL",127,0), PK(7,"CHRW",127,127) };
static const struct pk pk_ob1[]    = { PK(0,"FRQ1",63,32), PK(1,"FIN1",127,64), PK(2,"TYP1",1,0), PK(3,"WAV1",63,63),
                                       PK(4,"FRQ2",63,32), PK(5,"FIN2",127,67), PK(6,"TYP2",1,0), PK(7,"WAV2",63,63),
                                       PK(8,"FND1",127,106), PK(9,"OCT1",127,0), PK(10,"XMOD",127,0), PK(11,"FND2",127,64),
                                       PK(12,"OCT2",127,0), PK(13,"SYNC",127,0), PK(14,"NOIS",127,0) };
static const struct pk pk_macro[]  = { PK(0,"TUNE",127,64), PK(1,"ENGN",127,0), PK(2,"HARM",127,64), PK(3,"TIMB",127,64), PK(4,"MORP",127,64) };
static const struct pk pk_101[]    = { PK(0,"TUNE",127,64), PK(1,"RNGE",127,32), PK(2,"SAW",127,100), PK(3,"NOIS",127,0), PK(4,"PULS",127,0), PK(5,"PW",127,0), PK(6,"PWM",127,0), PK(7,"SUB",127,0),
                                       PK(8,"PORT",127,0), PK(9,"FREQ",127,127), PK(10,"RESO",127,0), PK(11,"ENV",127,0), PK(12,"KYB",127,0), PK(13,"VIB",127,0), PK(14,"RATE",127,85) };
static const struct pk pk_string[] = { PK(0,"TUNE",127,64), PK(1,"EXC",127,96), PK(2,"STIF",127,0), PK(4,"POS",64,16), PK(5,"SOFT",63,0), PK(6,"TONE",127,0), PK(7,"DCAY",127,100) };
static const struct pk pk_dtfm[]   = { PK(0,"TUNE",127,64), PK(1,"ALGO",127,0), PK(2,"R1",127,16), PK(3,"D1",127,127), PK(4,"R2",127,16), PK(5,"L2",127,80), PK(6,"D2",127,90), PK(7,"CHAR",127,32),
                                       PK(8,"R3",127,36), PK(9,"L3",127,40), PK(10,"D3",127,70), PK(11,"R4",127,16), PK(12,"L4",127,30), PK(13,"D4",127,60), PK(14,"ATK",127,0) };
static const struct pk pk_dwav[]   = { PK(0,"TUNE",127,64), PK(1,"TABL",127,0), PK(2,"WAVE",127,0), PK(3,"ENV",127,64), PK(4,"DEC",127,64), PK(5,"STEP",127,0), PK(6,"BITS",127,0),
                                       PK(8,"TBL2",127,0), PK(9,"OFS",127,64), PK(10,"TUN2",127,64), PK(11,"DET",127,0), PK(12,"MIX",127,0), PK(13,"SUB",127,0) };
static const struct pk pk_zibn[]   = { PK(0,"TUNE",127,64), PK(1,"VOIC",127,0), PK(2,"ALGO",127,0), PK(3,"PRM1",127,64), PK(4,"PRM2",127,64), PK(5,"DEC",127,60), PK(6,"DRIV",127,16),
                                       PK(8,"PENV",127,50), PK(9,"PDEC",127,40), PK(10,"SEND",127,0), PK(11,"TIME",127,60), PK(12,"FDBK",127,50), PK(13,"COMP",127,0) };
static const struct pk pk_undr[]   = { PK(0,"TUNE",127,64), PK(1,"WAVE",127,0), PK(2,"SUB1",127,8), PK(3,"SUB2",127,16), PK(4,"INTV",127,83), PK(5,"SUB3",127,24), PK(6,"SUB4",127,40),
                                       PK(8,"FINE",127,64), PK(9,"OSCL",127,100), PK(10,"SUBL",127,90), PK(11,"FOLD",127,0), PK(12,"QNT",127,64), PK(13,"DRFT",127,20) };
static const struct pk pk_vlns[]   = { PK(0,"TUNE",127,64), PK(1,"HARM",127,0), PK(2,"FOLD",127,30), PK(3,"BIAS",127,64), PK(4,"RATI",127,56), PK(5,"MOD",127,20), PK(6,"DCY",127,50),
                                       PK(8,"MODE",127,0), PK(9,"FINE",127,64), PK(10,"GATE",127,127), PK(11,"RES",127,20), PK(12,"PULS",127,0), PK(13,"RAND",127,0), PK(14,"VIB",127,0) };
static const struct pk pk_lyra[]   = { PK(0,"TUNE",127,64), PK(1,"SHRP",127,24), PK(2,"MOD",127,0), PK(3,"SRC",127,0), PK(4,"DETN",127,40), PK(5,"INTV",127,0), PK(6,"FBK",127,0),
                                       PK(8,"RT A",127,40), PK(9,"RT B",127,54), PK(10,"LOGC",127,0), PK(11,"VIB",127,24), PK(12,"TIME",127,90), PK(13,"DLY",127,40), PK(14,"DMOD",127,20) };
#define PKT(a) { (a), (uint8_t)(sizeof(a) / sizeof((a)[0])) }
static const struct { const struct pk *t; uint8_t n; } g_pk_tab[POLY_ENG_COUNT] = {
    { 0, 0 }, PKT(pk_sophie), PKT(pk_msin), PKT(pk_mnois), PKT(pk_msaw), PKT(pk_mpuls),
    PKT(pk_mens), PKT(pk_mvo), PKT(pk_psin), PKT(pk_mchrd), PKT(pk_ob1), PKT(pk_macro), PKT(pk_101),
    PKT(pk_string), PKT(pk_dtfm), PKT(pk_dwav), PKT(pk_zibn), PKT(pk_undr), PKT(pk_vlns), PKT(pk_lyra),
    { 0, 0 }
};

/* 24 discrete SYN1 enum knobs rendered as OEM square boxes + 5-row selector popup (OB-1 stays custom) */
struct syn_enum { uint8_t eng, idx, cnt, kind; }; /* kind: 0=EK_ZONE, 1=EK_SHIFT3, 2=EK_VOWEL, 3=EK_DWT2 */
static const struct syn_enum g_syn_enums[24] = {
    { 1,  1,  4, 0 }, /* SOPHIE MODL */
    { 4,  4,  3, 0 }, /* M-SAW UNIX */
    { 7,  1, 10, 2 }, /* M-VO VOC1 */
    { 7,  2, 10, 2 }, /* M-VO VOC2 */
    { 7,  5,  8, 0 }, /* M-VO CONS */
    { 9,  1, 24, 0 }, /* M-CHRD TYPE */
    { 9,  2,  4, 0 }, /* M-CHRD INV */
    { 9,  4,  4, 0 }, /* M-CHRD SPRD */
    { 11, 1,  8, 1 }, /* MACRO ENGN */
    { 12, 1,  4, 0 }, /* DH-101 RNGE */
    { 13, 1,  4, 0 }, /* STRING EXC */
    { 13, 6,  5, 0 }, /* STRING TONE */
    { 14, 1,  8, 0 }, /* DT-FM ALGO */
    { 15, 1, 26, 0 }, /* DIGIWAVE TABL */
    { 15, 8, 27, 3 }, /* DIGIWAVE TBL2 */
    { 16, 1,  4, 0 }, /* ZIBENS VOIC */
    { 16, 2,  3, 0 }, /* ZIBENS ALGO */
    { 17, 12, 3, 0 }, /* UNDERTONE QNT */
    { 18, 4, 16, 0 }, /* VILNIS RATI */
    { 18, 8,  3, 0 }, /* VILNIS MODE */
    { 18, 10, 4, 0 }, /* VILNIS GATE */
    { 19, 3,  6, 0 }, /* LYRA SRC */
    { 19, 5, 11, 0 }, /* LYRA INTV */
    { 19, 10, 6, 0 }  /* LYRA LOGC */
};

static const struct syn_enum *find_syn_enum(uint8_t eng, uint8_t idx)
{
    uint8_t i;
    for (i = 0; i < (uint8_t)(sizeof(g_syn_enums) / sizeof(g_syn_enums[0])); i++) {
        if (g_syn_enums[i].eng == eng && g_syn_enums[i].idx == idx) return &g_syn_enums[i];
    }
    return 0;
}

static uint8_t syn_val_to_zone(const struct syn_enum *se, uint8_t val)
{
    int z;
    if (se->kind == 1u)      z = (int)val >> 3;
    else if (se->kind == 2u) z = ((int)val * 18 + 127) / 254;
    else if (se->kind == 3u) z = (val < 5u) ? 0 : (1 + (((int)val - 5) * 26) / 123);
    else                     z = ((int)val * (int)se->cnt) >> 7;
    if (z < 0) z = 0;
    if (z >= (int)se->cnt) z = (int)se->cnt - 1;
    return (uint8_t)z;
}

static uint8_t syn_zone_to_val(const struct syn_enum *se, uint8_t z)
{
    int v;
    if (z >= se->cnt) z = (uint8_t)(se->cnt - 1u);
    if (se->kind == 1u)      v = (int)z * 8 + 4;
    else if (se->kind == 2u) v = ((int)z * 254 + 9) / 18;
    else if (se->kind == 3u) v = (z == 0u) ? 0 : (5 + (((int)z - 1) * 123 + 61) / 26);
    else                     v = ((int)z * 128 + 64) / (int)se->cnt;
    if (v < 0) v = 0;
    if (v > 127) v = 127;
    return (uint8_t)v;
}

/* Exported persistent state (saved/loaded by fx_ui_ext.c) */
uint8_t g_px[8][15];       /* engine knob values per MIDI track */
uint8_t g_px_eng[8];       /* engine that g_px[] belongs to */
uint8_t g_pf[8][4];        /* Filter ADSR (FATK, FDEC, FSUS, FREL) per MIDI track */
uint8_t g_pa_over[8];      /* Amp Overdrive per MIDI track */
uint8_t g_plfo[8][2][8];   /* 2 LFOs x 8 knobs (SPD, MULT, FADE, DEST, WAVE, SPH, MODE, DEP) */

/* taktone-scenes poly-synth sidecar in cpu1_ext DDR2 .bss */
struct poly_scene_trk {
    uint32_t lock_lo;      /* bits 0..31 */
    uint32_t lock_hi;      /* bits 32..52 */
    uint8_t  val[POLY_PARAM_N];
    uint8_t  pad[3];
};
static struct poly_scene_trk g_psc[128][4][8]; /* [pattern][scene][mt] */

static const struct ext_host_api *g_host;
static uint8_t  g_shadow[8][POLY_PARAM_N];
static uint8_t  g_seen_ready;
static uint8_t  g_picker_open;
static uint8_t  g_picker_tab;   /* 0=SYNTH, 1=MNM, 2=PERC */
static uint8_t  g_picker_row;
static uint8_t  g_syn_sub;

/* 4-tab Engine Picker (MIDI OUT in its own tab + SYNT | MNM | PERC) */
static const char *const g_ptab_names[4] = { "MIDI", "SYNT", "MNM", "PERC" };
static const uint8_t g_ptab_0[] = { 0, 20 };                           /* MIDI OUT, native KeyScale */
static const uint8_t g_ptab_1[] = { 10, 12, 11, 14, 13, 15, 17, 18, 19 }; /* OB-1, DH-101, MACRO, DT-FM, STRING, DIGIWAVE, UNDERTONE, VILNIS, LYRA */
static const uint8_t g_ptab_2[] = { 2, 3, 4, 5, 6, 7, 8, 9 };          /* 8 MNM engines */
static const uint8_t g_ptab_3[] = { 1, 16 };                           /* SOPHIE, ZIBENS */
static const struct { const uint8_t *e; uint8_t n; } g_ptab[4] = {
    { g_ptab_0, (uint8_t)sizeof(g_ptab_0) },
    { g_ptab_1, (uint8_t)sizeof(g_ptab_1) },
    { g_ptab_2, (uint8_t)sizeof(g_ptab_2) },
    { g_ptab_3, (uint8_t)sizeof(g_ptab_3) }
};

static void picker_locate_eng(uint8_t eng)
{
    uint8_t t, r;
    for (t = 0; t < 4u; t++) {
        for (r = 0; r < g_ptab[t].n; r++) {
            if (g_ptab[t].e[r] == eng) { g_picker_tab = t; g_picker_row = r; return; }
        }
    }
    g_picker_tab = 0u; g_picker_row = 0u;
}
static uint8_t  g_amp_sub;
static uint8_t  g_lfo_sub;
static uint8_t  g_dest_pop_ttl;
static uint8_t  g_dest_pop_pin;
static uint8_t  g_pop_slot = 0xFFu;
static __attribute__((noinline)) void pop_close(void)
{
    g_dest_pop_pin = 0u;
    g_dest_pop_ttl = 0u;
    g_pop_slot = 0xFFu;
}
static uint8_t  g_push_swallow;
static uint8_t  g_cur_page;
static uint8_t  g_last_knob = 0xFFu;
static uint8_t  g_last_knob_ttl;
static struct ui_enc_state g_enc_st[8];
static int8_t   g_pick_acc;
static struct ui_enc_state g_lvl_st;
static struct keyscale_cfg g_keyscale[8];
static uint8_t g_ks_target_sel[8];
static uint8_t g_ks_t18_targets[8];
static int8_t  g_ks_t18_tr[8][8];
static uint8_t g_ks_page;
static uint8_t g_ks_cursor;

static void ks_sync_host(uint8_t mt)
{
    if (!g_host) return;
    if (g_host->keyscale_set) g_host->keyscale_set(mt, &g_keyscale[mt]);
    if (g_host->keyscale_t18_set) {
        if (g_keyscale[mt].enabled) g_host->keyscale_t18_set(g_ks_t18_targets[mt], g_ks_t18_tr[mt]);
    }
}

static uint8_t track_poly_engine(uint8_t mt);

static uint8_t ks_eligible_t916(uint8_t target)
{
    uint8_t e = track_poly_engine(target);
    return (e != 0u && e != 20u) ? 1u : 0u;
}

static uint8_t ks_all_on(uint8_t mt)
{
    uint8_t i;
    if (g_ks_t18_targets[mt] != 0xFFu) return 0u;
    for (i = 0; i < 8u; i++) {
        if (ks_eligible_t916(i) && !(g_keyscale[mt].targets & (1u << i))) return 0u;
    }
    return 1u;
}

static void ks_set_all(uint8_t mt, int on)
{
    uint8_t i, m = 0u;
    if (on) {
        g_ks_t18_targets[mt] = 0xFFu;
        for (i = 0; i < 8u; i++) if (ks_eligible_t916(i)) m |= (uint8_t)(1u << i);
        g_keyscale[mt].targets = m;
    } else {
        g_ks_t18_targets[mt] = 0u;
        g_keyscale[mt].targets = 0u;
    }
    ks_sync_host(mt);
}

static const uint16_t g_scales[7] = {
    0x0AB5u, 0x05ADu, 0x06ADu, 0x05ABu, 0x0AD5u, 0x06B5u, 0x0FFFu
};
static const char *const g_scale_names[7] = {
    "MAJOR", "MINOR", "DORIAN", "PHRYG", "LYD", "MIX", "CHROM"
};

static int psc_is_locked(const struct poly_scene_trk *s, uint8_t idx)
{
    if (idx < 32u) return (s->lock_lo & (1u << idx)) != 0u;
    if (idx < POLY_PARAM_N) return (s->lock_hi & (1u << (idx - 32u))) != 0u;
    return 0;
}
static void psc_set(struct poly_scene_trk *s, uint8_t idx, uint8_t val)
{
    if (idx < 32u) s->lock_lo |= (1u << idx);
    else if (idx < POLY_PARAM_N) s->lock_hi |= (1u << (idx - 32u));
    if (idx < POLY_PARAM_N) s->val[idx] = val;
}
static uint8_t psc_get(const struct poly_scene_trk *s, uint8_t idx, uint8_t fallback)
{
    return psc_is_locked(s, idx) ? s->val[idx] : fallback;
}

static inline int sc_held_valid(int32_t *pat_out)
{
    int32_t h = SC_HELD;
    int32_t p = SC_PAT;
    if (h >= 0 && h < 4 && p >= 0 && p < 128) {
        if (pat_out) *pat_out = p;
        return (int)h;
    }
    return -1;
}

static inline uint8_t p_u7(const volatile int16_t *p, int slot)
{
    int32_t v = ((int32_t)p[slot]) >> 8;
    return (uint8_t)(v < 0 ? 0 : (v > 127 ? 127 : v));
}

static inline void set_midi_slot(uint8_t mt, int slot, uint8_t val, int enable_bit)
{
    volatile int16_t *lp = LIVE_MIDI_PARAMS(mt);
    uint8_t *kit = FW_KIT_PP;
    int16_t v88 = (int16_t)((uint16_t)val << 8);
    lp[slot] = v88;
    if (kit) {
        volatile int16_t *kp = (volatile int16_t *)(kit + 0x59au + 0x70u * mt);
        kp[slot] = v88;
        if (enable_bit >= 0) {
            *(volatile uint32_t *)(kit + 0x59au + 0x70u * mt + 0x6cu) |= (1u << enable_bit);
        }
    }
    if (enable_bit >= 0) {
        LIVE_MIDI_EN(mt) |= (1u << enable_bit);
    }
}

static void fmt_u(int v, char *buf)
{
    char d[10];
    int i = 0;
    char *o = buf;
    if (v < 0) { *o++ = '-'; v = -v; }
    do { d[i++] = (char)('0' + (v % 10)); v /= 10; } while (v);
    while (i) *o++ = d[--i];
    *o = 0;
}

static void fmt_bip(int v, char *buf)
{
    int s = v - 64;
    char *o = buf;
    if (s > 0) *o++ = '+';
    fmt_u(s, o);
}

static const struct cm_knob *ext_get_poly_knob(uint8_t eng, uint8_t idx)
{
    static const struct cm_ui *const uis[POLY_ENG_COUNT] = {
        0, &ui_sophie, &ui_msin, &ui_mnoi, &ui_msaw, &ui_mpls, &ui_mens, &ui_mvo, &ui_psin, &ui_chrd,
        &ui_ob1.base, &ui_macro, &ui_101.base, &ui_string, &ui_dtfm.base, &ui_dwav.base,
        &ui_zibn.base, &ui_undr.base, &ui_vlns.base, &ui_lyra.base, 0
    };
    const uint32_t m32 = (1u<<10)|(1u<<12)|(1u<<14)|(1u<<15)|(1u<<16)|(1u<<17)|(1u<<18)|(1u<<19);
    const struct cm_ui *ui;
    if (eng == 0u || eng >= POLY_ENG_COUNT || idx >= 15u) return 0;
    ui = uis[eng];
    if (!ui) return 0;
    if (idx < 8u) return &ui->knob[idx];
    if (m32 & (1u << eng)) return &((const struct cm_ui32 *)ui)->extra[idx - 8u];
    return 0;
}

static int ext_fmt_poly_param(uint8_t eng, uint8_t idx, uint8_t val, char *buf)
{
    static const uint8_t eng_mid[POLY_ENG_COUNT] = {
        0, 7, 20, 21, 22, 23, 24, 25, 26, 28, 69, 27, 29, 8, 9, 33, 34, 35, 36, 90
    };
    const struct cm_knob *k;
    int32_t v88, mid;

    if (eng == 0u || eng >= POLY_ENG_COUNT || idx >= 15u || !buf) return 0;
    if (eng != 10u && idx == 0u) {
        fmt_bip((int)val, buf);
        return 1;
    }
    k = ext_get_poly_knob(eng, idx);
    if (!k || !k->fmt) return 0;
    mid = (int32_t)eng_mid[eng];
    v88 = (eng == 1u && idx == 1u) ? ((int32_t)(val >> 2) << 8) : ((int32_t)val << 8);
    return k->fmt(buf, v88, 0, mid) != 0;
}

static const void *eng_icon(uint8_t eng)
{
    static const void *const ics[POLY_ENG_COUNT] = {
        0, &ic_sophie, &ic_sin, &ic_nois, &ic_saw, &ic_puls, &ic_ens, &ic_vo, &ic_psin, &ic_chrd,
        &ic_ob1, &ic_macr, &ic_101, &ic_string, &ic_dtfm, &ic_dwav, &ic_zibn, &ic_undr, &ic_vlns, &ic_lyra, 0
    };
    return (eng < POLY_ENG_COUNT) ? ics[eng] : 0;
}

static void px_defaults(uint8_t mt, uint8_t eng)
{
    uint8_t i;
    for (i = 0; i < 15u; i++) g_px[mt][i] = 0u;
    g_px[mt][0] = 64u;
    for (i = 0; i < g_pk_tab[eng].n; i++) g_px[mt][g_pk_tab[eng].t[i].idx] = g_pk_tab[eng].t[i].def;
    g_px_eng[mt] = eng;
}

static uint8_t track_poly_engine(uint8_t mt)
{
    const volatile int16_t *lp = LIVE_MIDI_PARAMS(mt);
    uint8_t bank = p_u7(lp, SLOT_BANK);
    uint8_t prog = p_u7(lp, SLOT_PROG);
    if (bank == POLY_BANK_SENTINEL && prog >= 1u && prog < POLY_ENG_COUNT) return prog;
    return 0u;
}

static const char *lfo_dest_name(uint8_t eng, uint8_t dest)
{
    if (dest < 8u) return g_lfo_fix_dest[dest];
    if (eng > 0u && eng < POLY_ENG_COUNT && dest < 23u) {
        uint8_t xi = (uint8_t)(dest - 8u);
        uint8_t i;
        for (i = 0; i < g_pk_tab[eng].n; i++) {
            if (g_pk_tab[eng].t[i].idx == xi) return g_pk_tab[eng].t[i].nm;
        }
    }
    return "OFF";
}

static const char *lfo_dest_group(uint8_t dest)
{
    if (dest == 0u) return "---";
    if (dest == 1u) return "TRK";
    if (dest <= 4u) return "FLT";
    if (dest <= 7u) return "AMP";
    return "SYN";
}

static uint8_t lfo_build_dest_list(uint8_t eng, uint8_t *list)
{
    uint8_t cnt = 0u, i;
    for (i = 0; i < 8u; i++) list[cnt++] = i;
    if (eng > 0u && eng < POLY_ENG_COUNT) {
        for (i = 0; i < g_pk_tab[eng].n && cnt < 23u; i++) {
            list[cnt++] = (uint8_t)(8u + g_pk_tab[eng].t[i].idx);
        }
    }
    return cnt;
}

static uint8_t lfo_step_dest(uint8_t eng, uint8_t cur, int dir)
{
    uint8_t list[23];
    uint8_t cnt = lfo_build_dest_list(eng, list);
    uint8_t i, pos = 0u;
    for (i = 0; i < cnt; i++) {
        if (list[i] == cur) { pos = i; break; }
    }
    if (dir > 0) pos = (uint8_t)((pos + 1u) % cnt);
    else         pos = (uint8_t)((pos + cnt - 1u) % cnt);
    return list[pos];
}

void poly_lfo_defaults(void)
{
    uint8_t m, l;
    static const uint8_t def[8] = { 80u, 3u, 64u, 0u, 0u, 0u, 0u, 64u };
    for (m = 0; m < 8u; m++) {
        for (l = 0; l < 2u; l++) {
            uint8_t k;
            for (k = 0; k < 8u; k++) g_plfo[m][l][k] = def[k];
        }
    }
}

void poly_ui_init(const struct ext_host_api *api)
{
    uint32_t m, i;
    g_host = api;
    rack_leds_set_hdr(api->fx_hdr); /* MASHUP purple renderer reads shared CPU1 hdr */
    g_seen_ready = 0u;
    g_picker_open = 0u;
    pop_close();
    g_push_swallow = 0u;
    g_last_knob = 0xFFu;
    g_last_knob_ttl = 0u;
    poly_lfo_defaults();
    for (m = 0; m < 8u; m++) {
        g_keyscale[m].enabled = 0u;
        g_keyscale[m].source_ch = (uint8_t)(8u + m);
        g_keyscale[m].targets = 0u;
        g_keyscale[m].root = 0u;
        g_keyscale[m].scale_mask = g_scales[0];
        g_ks_target_sel[m] = 0u;
        for (i = 0; i < 8u; i++) g_keyscale[m].transpose[i] = 0;
        g_keyscale[m].reserved[0] = g_keyscale[m].reserved[1] = 0u;
        g_pf[m][0] = 0u; g_pf[m][1] = 40u; g_pf[m][2] = 0u; g_pf[m][3] = 32u;
        g_pa_over[m] = 0u;
        for (i = 0; i < POLY_PARAM_N; i++) g_shadow[m][i] = 0xFFu;
    }
}

/* 3-char machine tag for 16-Track Mixer (T1-8 from core_track_machine, T9-16 from g_eng_short) */
const char *poly_trk_tag3(uint8_t trk)
{
    static const uint8_t m_id[] = { 0,1,2,3, 7,8,9, 20,21,22,23,24,25,26, 27,28,29, 33,34,35,36, 69,90 };
    static const char m_tag[][4] = {
        "1SH","WRP","RPT","SLC", "SOP","STR","DTF",
        "SIN","NOI","SAW","PLS","ENS","VOX","PSN",
        "MAC","CRD","101", "DWV","ZBN","UND","VLN", "OB1","LYR"
    };
    if (trk >= 8u && trk < 16u) return g_eng_short[track_poly_engine((uint8_t)(trk - 8u))];
    if (trk < 8u && g_host && g_host->track_machines) {
        uint8_t id = g_host->track_machines[trk];
        uint8_t i;
        for (i = 0; i < (uint8_t)sizeof(m_id); i++)
            if (m_id[i] == id) return m_tag[i];
        return "SMP";
    }
    return "1SH";
}

/* LED renderer query used by mute_groups.c KeyboardView/PatternGridView hooks:
 * 1 when track (0..15) is a MIDI track 9..16 with an armed KEYSCALE source. */
int poly_keyscale_armed(int32_t trk)
{
    return (trk >= 8 && trk < 16 && g_keyscale[trk - 8].enabled) ? 1 : 0;
}

static uint8_t shadow_to_pp(uint8_t i)
{
    if (i < 17u) return i;
    if (i < 37u) return (uint8_t)(i + 2u); /* 17..31 -> 19..33 (PP_X0..14), 32..35 -> 34..37 (PP_FATK..REL), 36 -> 38 (PP_OVER) */
    return (uint8_t)(i + 3u);              /* 37..44 -> 40..47 (PP_LFO0), 45..52 -> 48..55 (PP_LFO1) */
}

void poly_ui_tick(void)
{
    uint8_t mt, i, en_mask = 0u;
    uint8_t ch_map[16];
    int force = 0;
    int32_t sc_pat = 0;
    int sc_h = sc_held_valid(&sc_pat);
    int sc_on = (sc_h >= 0) && SC_ENABLED(sc_pat, sc_h);

    if (!g_host) return;
    ui_enc_tick(g_enc_st, 8);
    ui_enc_tick(&g_lvl_st, 1);
    if (FW_ACTIVE_TRK < 8 || FW_ACTIVE_TRK >= 16) {
        g_picker_open = 0u;
        pop_close();
    }
    if (g_cur_page != 16u && g_cur_page != 19u) {
        pop_close();
    } else if (!g_dest_pop_pin && g_dest_pop_ttl > 0u) {
        if (--g_dest_pop_ttl == 0u) g_pop_slot = 0xFFu;
    }
    if (g_last_knob_ttl > 0u) {
        if (--g_last_knob_ttl == 0u) g_last_knob = 0xFFu;
    }
    if (RACK_DIAG->status == 4u && !g_seen_ready) {
        g_seen_ready = 1u;
        force = 1;
    }
    for (i = 0; i < 16u; i++) ch_map[i] = 0xFFu;

    for (mt = 0; mt < 8u; mt++) {
        const volatile int16_t *lp = LIVE_MIDI_PARAMS(mt);
        uint8_t eng = track_poly_engine(mt);
        uint8_t cur[POLY_PARAM_N];

        if (eng == 20u) {
            g_keyscale[mt].enabled = 1u;
            g_keyscale[mt].source_ch = p_u7(lp, SLOT_CHAN) & 15u;
            ks_sync_host(mt);
            continue;
        }
        g_keyscale[mt].enabled = 0u;
        if (g_host->keyscale_set) g_host->keyscale_set(mt, &g_keyscale[mt]);
        if (eng != 0u) {
            uint8_t ch = p_u7(lp, SLOT_CHAN) & 15u;
            en_mask |= (uint8_t)(1u << mt);
            if (LIVE_MIDI_EN(mt) & 1u) ch_map[ch] = mt;
        }

        if (eng != 0u && g_px_eng[mt] != eng) px_defaults(mt, eng);
        cur[0] = eng;
        for (i = 0; i < 8u; i++) {
            cur[1u + i] = p_u7(lp, SLOT_VAL1 + (int)i);
            cur[9u + i] = p_u7(lp, SLOT_SEL1 + (int)i);
        }
        for (i = 0; i < 15u; i++) cur[17u + i] = g_px[mt][i];
        for (i = 0; i < 4u; i++)  cur[32u + i] = g_pf[mt][i];
        cur[36] = g_pa_over[mt];
        for (i = 0; i < 8u; i++) {
            cur[37u + i] = g_plfo[mt][0][i];
            cur[45u + i] = g_plfo[mt][1][i];
        }

        /* Overlay taktone-scenes poly sidecar while an enabled scene is held! */
        if (sc_on && eng != 0u) {
            const struct poly_scene_trk *ps = &g_psc[sc_pat][sc_h][mt];
            for (i = 1u; i < POLY_PARAM_N; i++) {
                if (psc_is_locked(ps, i)) cur[i] = ps->val[i];
            }
        }

        for (i = 0; i < POLY_PARAM_N; i++) {
            if (force || cur[i] != g_shadow[mt][i]) {
                g_shadow[mt][i] = cur[i];
                if (g_host->push_delta) {
                    g_host->push_delta((uint8_t)(D_OP_POLY_PARAM | mt), shadow_to_pp(i), cur[i], 0u);
                }
            }
        }
    }

    if (g_host->poly_ch_to_mt) {
        for (i = 0; i < 16u; i++) g_host->poly_ch_to_mt[i] = ch_map[i];
    }
    if (g_host->poly_enabled_mask) {
        *g_host->poly_enabled_mask = en_mask;
    }
}

static void apply_engine_selection(uint8_t mt, uint8_t eng)
{
    uint8_t old, old_eng = track_poly_engine(mt);
    if (eng == 0u) {
        set_midi_slot(mt, SLOT_BANK, 0u, -1);
        set_midi_slot(mt, SLOT_PROG, 0u, -1);
        g_keyscale[mt].enabled = 0u;
        if (g_host && g_host->keyscale_set) g_host->keyscale_set(mt, &g_keyscale[mt]);
        return;
    }
    if (!(LIVE_MIDI_EN(mt) & 1u)) {
        set_midi_slot(mt, SLOT_CHAN, (uint8_t)(8u + mt), 0);
    }
    if (eng == 20u) {
        for (old = 0; old < 8u; old++) {
            if (old != mt && track_poly_engine(old) == 20u) {
                set_midi_slot(old, SLOT_BANK, 0u, -1);
                set_midi_slot(old, SLOT_PROG, 0u, -1);
                g_keyscale[old].enabled = 0u;
                if (g_host && g_host->keyscale_set) g_host->keyscale_set(old, &g_keyscale[old]);
            }
        }
        g_keyscale[mt].enabled = 1u;
        g_keyscale[mt].source_ch = p_u7(LIVE_MIDI_PARAMS(mt), SLOT_CHAN) & 15u;
        set_midi_slot(mt, SLOT_BANK, POLY_BANK_SENTINEL, 1);
        set_midi_slot(mt, SLOT_PROG, 20u, 2);
        if (g_host && g_host->keyscale_set) g_host->keyscale_set(mt, &g_keyscale[mt]);
        g_syn_sub = 0u;
        return;
    }
    if (old_eng == 0u || old_eng == 20u) {
        static const uint8_t def_val[8] = { 64, 64, 32, 32, 0, 112, 16, 64 };
        static const uint8_t def_sel[8] = { 4, 48, 96, 32, 24, 64, 127, 100 };
        int i;
        for (i = 0; i < 8; i++) {
            set_midi_slot(mt, SLOT_VAL1 + i, def_val[i], 8 + i);
            set_midi_slot(mt, SLOT_SEL1 + i, def_sel[i], 16 + i);
        }
        g_pf[mt][0] = 0u; g_pf[mt][1] = 40u; g_pf[mt][2] = 0u; g_pf[mt][3] = 32u;
        g_pa_over[mt] = 0u;
    }
    set_midi_slot(mt, SLOT_BANK, POLY_BANK_SENTINEL, 1);
    set_midi_slot(mt, SLOT_PROG, eng, 2);
    px_defaults(mt, eng);
    g_syn_sub = 0u;
}

int32_t poly_ui_key(void *brain, void *event)
{
    int kid   = *(int32_t *)((char *)event + 12);
    int flags = *(int32_t *)((char *)event + 16);
    int down  = (flags & KF_DOWN) != 0;
    int func  = (flags & KF_FUNC) != 0;
    int32_t trk = FW_ACTIVE_TRK;
    (void)brain;

    if (kid == KEY_FUNC) return 0;
    if (!down) {
        if (g_push_swallow && kid == (int)g_push_swallow) {
            g_push_swallow = 0u;
            return 1;
        }
        return 0;
    }
    if (kid >= KEY_REC && kid <= KEY_STOP) return 0; /* never swallow REC / PLAY / STOP */

    if (trk < 8 || trk >= 16) {
        g_picker_open = 0u;
        pop_close();
        return 0;
    }

    if (g_picker_open) {
        if (kid == KEY_NO) { g_picker_open = 0u; return 1; }
        if (kid == KEY_LEFT) {
            g_picker_tab = (uint8_t)((g_picker_tab + 3u) & 3u);
            if (g_picker_row >= g_ptab[g_picker_tab].n) g_picker_row = 0u;
            return 1;
        }
        if (kid == KEY_RIGHT) {
            g_picker_tab = (uint8_t)((g_picker_tab + 1u) & 3u);
            if (g_picker_row >= g_ptab[g_picker_tab].n) g_picker_row = 0u;
            return 1;
        }
        if (kid == KEY_UP) {
            uint8_t n = g_ptab[g_picker_tab].n;
            g_picker_row = (uint8_t)((g_picker_row + n - 1u) % n);
            return 1;
        }
        if (kid == KEY_DOWN) {
            uint8_t n = g_ptab[g_picker_tab].n;
            g_picker_row = (uint8_t)((g_picker_row + 1u) % n);
            return 1;
        }
        if (kid == KEY_YES) {
            apply_engine_selection((uint8_t)(trk - 8), g_ptab[g_picker_tab].e[g_picker_row]);
            g_picker_open = 0u;
            return 1;
        }
        if ((kid >= KEY_TRK && kid <= KEY_TEMPO) || (kid >= KEY_PAGE && kid <= KEY_LFO)) {
            g_picker_open = 0u;
            return 0;
        }
        return 1;
    }

    if (track_poly_engine((uint8_t)(trk - 8)) == 20u) {
        uint8_t mt = (uint8_t)(trk - 8);
        if (func && kid >= KEY_TRIG1 && kid < KEY_TRIG1 + 8 && !(flags & KF_REPEAT)) {
            uint8_t target = (uint8_t)(kid - KEY_TRIG1);
            if (ks_eligible_t916(target)) {
                g_keyscale[mt].targets ^= (uint8_t)(1u << target);
                g_ks_cursor = (uint8_t)(8u + target);
                g_ks_target_sel[mt] = target;
                ks_sync_host(mt);
            }
            return 1;
        }
        if (!func && kid == KEY_SYN1 && !(flags & KF_REPEAT)) {
            g_ks_page = (uint8_t)((g_ks_page + 1u) % 3u);
            return 1;
        }
        if (kid == KEY_LEFT) {
            g_ks_cursor = (uint8_t)((g_ks_cursor + 15u) & 15u);
            if (g_ks_cursor >= 8u) g_ks_target_sel[mt] = (uint8_t)(g_ks_cursor - 8u);
            return 1;
        }
        if (kid == KEY_RIGHT) {
            g_ks_cursor = (uint8_t)((g_ks_cursor + 1u) & 15u);
            if (g_ks_cursor >= 8u) g_ks_target_sel[mt] = (uint8_t)(g_ks_cursor - 8u);
            return 1;
        }
        if (kid == KEY_UP || kid == KEY_DOWN) {
            g_ks_cursor ^= 8u;
            if (g_ks_cursor >= 8u) g_ks_target_sel[mt] = (uint8_t)(g_ks_cursor - 8u);
            return 1;
        }
        if (kid == KEY_YES && !(flags & KF_REPEAT)) {
            if (g_ks_cursor < 8u) g_ks_t18_targets[mt] |= (uint8_t)(1u << g_ks_cursor);
            else if (ks_eligible_t916((uint8_t)(g_ks_cursor - 8u)))
                g_keyscale[mt].targets |= (uint8_t)(1u << (g_ks_cursor - 8u));
            ks_sync_host(mt);
            return 1;
        }
        if (kid == KEY_NO && !(flags & KF_REPEAT)) {
            if (g_ks_cursor < 8u) g_ks_t18_targets[mt] &= (uint8_t)~(1u << g_ks_cursor);
            else g_keyscale[mt].targets &= (uint8_t)~(1u << (g_ks_cursor - 8u));
            ks_sync_host(mt);
            return 1;
        }
    }

    /* SYN1 discrete enum selector popup controls (page 16, encoder push & UP/DOWN/YES/NO) */
    if (g_cur_page == 16u) {
        uint8_t mt = (uint8_t)(trk - 8);
        uint8_t eng = track_poly_engine(mt);
        if (eng != 0u && eng != 20u) {
            if (!func && !(flags & KF_REPEAT) && kid >= KEY_PUSH_A && kid < KEY_PUSH_A + 8) {
                uint8_t slot = (uint8_t)(kid - KEY_PUSH_A);
                int vi = (int)g_syn_sub * 8 + (int)slot;
                if (vi < (int)g_pk_tab[eng].n && find_syn_enum(eng, g_pk_tab[eng].t[vi].idx)) {
                    if (g_dest_pop_pin && g_pop_slot == slot) {
                        pop_close();
                    } else {
                        g_dest_pop_pin = 1u;
                        g_dest_pop_ttl = 0u;
                        g_pop_slot = slot;
                    }
                    g_push_swallow = (uint8_t)kid;
                    return 1;
                }
            }
            if ((g_dest_pop_pin || g_dest_pop_ttl > 0u) && g_pop_slot < 8u) {
                if (kid == KEY_YES || kid == KEY_NO) {
                    pop_close();
                    return 1;
                }
                if (kid == KEY_UP || kid == KEY_DOWN) {
                    int vi = (int)g_syn_sub * 8 + (int)g_pop_slot;
                    if (vi < (int)g_pk_tab[eng].n) {
                        const struct pk *k = &g_pk_tab[eng].t[vi];
                        const struct syn_enum *se = find_syn_enum(eng, k->idx);
                        if (se) {
                            uint8_t sidx = (uint8_t)(17u + k->idx);
                            int32_t sc_pat = 0;
                            int sc_h = sc_held_valid(&sc_pat);
                            struct poly_scene_trk *ps = (sc_h >= 0) ? &g_psc[sc_pat][sc_h][mt] : 0;
                            uint8_t cur = ps ? psc_get(ps, sidx, g_px[mt][k->idx]) : g_px[mt][k->idx];
                            uint8_t z = syn_val_to_zone(se, cur);
                            uint8_t nz = (uint8_t)(((int)z + (kid == KEY_DOWN ? 1 : (int)se->cnt - 1)) % (int)se->cnt);
                            uint8_t nv = syn_zone_to_val(se, nz);
                            if (ps) psc_set(ps, sidx, nv);
                            else    g_px[mt][k->idx] = nv;
                            if (!g_dest_pop_pin) g_dest_pop_ttl = 45u;
                            return 1;
                        }
                    }
                }
            }
        }
    }
    /* Plain SYN1 on a synth track's SYN1 page flips between knob pages 1/2 and 2/2 */
    if (!func && kid == KEY_SYN1 && !(flags & KF_REPEAT) && g_cur_page == 16u) {
        uint8_t e = track_poly_engine((uint8_t)(trk - 8));
        if (e != 0u && g_pk_tab[e].n > 8u) {
            g_syn_sub ^= 1u;
            pop_close();
            return 1;
        }
    }
    /* Plain AMP on a synth track's AMP page flips between 1/2 (ADSR/OVER/FX/PAN/VOL) and 2/2 (CRV/POLY) */
    if (!func && kid == KEY_AMP && !(flags & KF_REPEAT) && g_cur_page == 18u) {
        uint8_t e = track_poly_engine((uint8_t)(trk - 8));
        if (e != 0u && e != 20u) { g_amp_sub ^= 1u; return 1; }
    }
    /* LFO DEST selector popup controls (page 19, encoder D push & UP/DOWN/YES/NO) */
    if (g_cur_page == 19u) {
        uint8_t mt = (uint8_t)(trk - 8);
        uint8_t eng = track_poly_engine(mt);
        if (eng != 0u && eng != 20u) {
            if (!func && kid == KEY_PUSH_D && !(flags & KF_REPEAT)) {
                if (g_dest_pop_pin && g_pop_slot == 3u) {
                    pop_close();
                } else {
                    g_dest_pop_pin = 1u;
                    g_dest_pop_ttl = 0u;
                    g_pop_slot = 3u;
                }
                g_push_swallow = KEY_PUSH_D;
                return 1;
            }
            if ((g_dest_pop_pin || g_dest_pop_ttl > 0u) && g_pop_slot == 3u) {
                if (kid == KEY_YES || kid == KEY_NO) {
                    pop_close();
                    return 1;
                }
                if (kid == KEY_UP || kid == KEY_DOWN) {
                    uint8_t li = g_lfo_sub & 1u;
                    uint8_t sidx = (uint8_t)(37u + li * 8u + 3u);
                    int32_t sc_pat = 0;
                    int sc_h = sc_held_valid(&sc_pat);
                    struct poly_scene_trk *ps = (sc_h >= 0) ? &g_psc[sc_pat][sc_h][mt] : 0;
                    uint8_t cur = ps ? psc_get(ps, sidx, g_plfo[mt][li][3]) : g_plfo[mt][li][3];
                    uint8_t nv = lfo_step_dest(eng, cur, kid == KEY_DOWN ? 1 : -1);
                    if (ps) psc_set(ps, sidx, nv);
                    else    g_plfo[mt][li][3] = nv;
                    if (!g_dest_pop_pin) g_dest_pop_ttl = 45u;
                    return 1;
                }
            }
        }
    }

    /* Plain LFO on a synth track's LFO page flips between LFO 1/2 and LFO 2/2 */
    if (!func && kid == KEY_LFO && !(flags & KF_REPEAT) && g_cur_page == 19u) {
        uint8_t e = track_poly_engine((uint8_t)(trk - 8));
        if (e != 0u && e != 20u) {
            g_lfo_sub ^= 1u;
            pop_close();
            return 1;
        }
    }
    /* FUNC + SYN1 on MIDI Tracks 9-16 opens the 3-tab CPU 2 Poly Engine Picker! */
    if (func && kid == KEY_SYN1 && !(flags & KF_REPEAT)) {
        picker_locate_eng(track_poly_engine((uint8_t)(trk - 8)));
        g_picker_open = 1u;
        return 1;
    }
    return 0;
}

static uint8_t clamp_u8(int v, int lo, int hi) { return (uint8_t)(v < lo ? lo : (v > hi ? hi : v)); }

int32_t poly_ui_enc(void *brain, void *event)
{
    int knob, raw, pushed;
    (void)brain;
    knob   = *(int32_t *)((char *)event + 12);
    raw    = *(int32_t *)((char *)event + 16);
    pushed = (*(const uint8_t *)((const char *)event + 20)) != 0;

    /* LEVEL/DATA knob (ev+12 == 0 or 9) always adjusts active T9-16 volume across picker/KSCL/synth pages */
    if (knob == 0 || knob == 9) {
        int32_t trk = FW_ACTIVE_TRK;
        if (trk >= 8 && trk < 16) {
            uint8_t mt = (uint8_t)(trk - 8);
            int st = ui_enc_step(&g_lvl_st, raw, pushed, 4, 1);
            if (st != 0) {
                uint8_t nv = clamp_u8((int)p_u7(LIVE_MIDI_PARAMS(mt), SLOT_SEL1 + 7) + st, 0, 127);
                set_midi_slot(mt, SLOT_SEL1 + 7, nv, 23);
            }
            return 1;
        }
    }

    if (g_picker_open) {
        if (knob >= 1 && knob <= 8) {
            uint8_t n = g_ptab[g_picker_tab].n;
            int a = g_pick_acc + (raw > 64 ? 64 : (raw < -64 ? -64 : raw));
            while (a >= 6)  { a -= 6; g_picker_row = (uint8_t)((g_picker_row + 1u) % n); }
            while (a <= -6) { a += 6; g_picker_row = (uint8_t)((g_picker_row + n - 1u) % n); }
            g_pick_acc = (int8_t)a;
        }
        return 1;
    }

    {
        int32_t trk = FW_ACTIVE_TRK;
        uint8_t mt, eng;
        int i, st;
        int32_t sc_pat = 0;
        int sc_h;
        struct poly_scene_trk *ps = 0;

        if (trk < 8 || trk >= 16) return 0;
        mt = (uint8_t)(trk - 8);
        eng = track_poly_engine(mt);
        if (eng == 20u) {
            int d;
            if (knob < 1 || knob > 8) return 0;
            d = ui_enc_step(&g_enc_st[knob - 1], raw, pushed, 8, 0);
            if (!d) return 1;
            if (g_ks_page == 0u) {
                if (knob == 1) g_keyscale[mt].root = (uint8_t)(((int)g_keyscale[mt].root + d + 120) % 12);
                else if (knob == 2) {
                    int si;
                    for (si = 0; si < 7 && g_scales[si] != g_keyscale[mt].scale_mask; si++) {}
                    si = (si + (d > 0 ? 1 : 6)) % 7;
                    g_keyscale[mt].scale_mask = g_scales[si];
                } else if (knob == 3) {
                    if (g_ks_cursor < 8u) {
                        g_ks_t18_tr[mt][g_ks_cursor] = (int8_t)clamp_u8(
                            (int)g_ks_t18_tr[mt][g_ks_cursor] + d + 48, 0, 96) - 48;
                    } else {
                        uint8_t target = (uint8_t)(g_ks_cursor - 8u);
                        g_keyscale[mt].transpose[target] = (int8_t)clamp_u8(
                            (int)g_keyscale[mt].transpose[target] + d + 48, 0, 96) - 48;
                    }
                } else if (knob == 4) {
                    ks_set_all(mt, d > 0);
                }
            } else if (g_ks_page == 1u) {
                int t = knob - 1;
                g_ks_t18_tr[mt][t] = (int8_t)clamp_u8(
                    (int)g_ks_t18_tr[mt][t] + d + 48, 0, 96) - 48;
            } else {
                int t = knob - 1;
                g_keyscale[mt].transpose[t] = (int8_t)clamp_u8(
                    (int)g_keyscale[mt].transpose[t] + d + 48, 0, 96) - 48;
            }
            ks_sync_host(mt);
            return 1;
        }
        if (eng == 0u) return 0;

        /* LEVEL/DATA knob (ev+12 == 0 or 9) directly adjusts this track's Volume (SLOT_SEL8) */
        if (knob == 0 || knob == 9) {
            st = ui_enc_step(&g_lvl_st, raw, pushed, 4, 1);
            if (st != 0) {
                uint8_t nv = clamp_u8((int)p_u7(LIVE_MIDI_PARAMS(mt), SLOT_SEL1 + 7) + st, 0, 127);
                set_midi_slot(mt, SLOT_SEL1 + 7, nv, 23);
            }
            return 1;
        }

        if (knob < 1 || knob > 8) return 0;
        if (g_cur_page < 16u || g_cur_page > 19u) return 0;

        i = knob - 1;
        {
            int is_disc = 0;
            if (g_cur_page == 16u) {
                int vi = (int)g_syn_sub * 8 + i;
                if (vi < (int)g_pk_tab[eng].n && find_syn_enum(eng, g_pk_tab[eng].t[vi].idx)) is_disc = 1;
            } else if (g_cur_page == 17u) {
                is_disc = (i == 6);
            } else if (g_cur_page == 18u) {
                is_disc = (g_amp_sub != 0u || (i == 0 && FW_IS_KEY_DOWN(KEY_FUNC)));
            } else if (g_cur_page == 19u) {
                is_disc = (i == 1 || i == 3 || i == 4 || i == 6);
            }
            st = ui_enc_step(&g_enc_st[i], raw, pushed, is_disc ? 8 : 4, !is_disc);
        }
        if (st == 0) return 1;

        g_last_knob = (uint8_t)i;
        g_last_knob_ttl = 30u;

        sc_h = sc_held_valid(&sc_pat);
        if (sc_h >= 0) ps = &g_psc[sc_pat][sc_h][mt];

        if (g_cur_page == 16u) {
            int vi = (int)g_syn_sub * 8 + i;
            if (vi < (int)g_pk_tab[eng].n) {
                const struct pk *k = &g_pk_tab[eng].t[vi];
                const struct syn_enum *se = find_syn_enum(eng, k->idx);
                uint8_t sidx = (uint8_t)(17u + k->idx);
                uint8_t cur = ps ? psc_get(ps, sidx, g_px[mt][k->idx]) : g_px[mt][k->idx];
                uint8_t nv;
                if (se) {
                    uint8_t z = syn_val_to_zone(se, cur);
                    uint8_t nz = (uint8_t)(((int)z + (st > 0 ? 1 : (int)se->cnt - 1)) % (int)se->cnt);
                    nv = syn_zone_to_val(se, nz);
                    g_pop_slot = (uint8_t)i;
                    if (!g_dest_pop_pin) g_dest_pop_ttl = 45u;
                } else {
                    nv = clamp_u8((int)cur + st, 0, (int)k->max);
                    pop_close();
                }
                if (ps) psc_set(ps, sidx, nv);
                else    g_px[mt][k->idx] = nv;
            }
            return 1;
        }
        if (g_cur_page == 17u) {
            /* FLTR: A-D = FATK/FDEC/FSUS/FREL, E=FREQ(VAL6), F=RESO(VAL7), G=TYPE(VAL5), H=ENV(VAL8) */
            const volatile int16_t *lp = LIVE_MIDI_PARAMS(mt);
            if (i < 4) {
                uint8_t sidx = (uint8_t)(32u + i);
                uint8_t cur = ps ? psc_get(ps, sidx, g_pf[mt][i]) : g_pf[mt][i];
                uint8_t nv = clamp_u8((int)cur + st, 0, 127);
                if (ps) psc_set(ps, sidx, nv);
                else    g_pf[mt][i] = nv;
            } else if (i == 4) { /* FREQ -> VAL6 (slot 30, shadow 6) */
                uint8_t cur = ps ? psc_get(ps, 6u, p_u7(lp, SLOT_VAL1 + 5)) : p_u7(lp, SLOT_VAL1 + 5);
                uint8_t nv = clamp_u8((int)cur + st, 0, 127);
                if (ps) psc_set(ps, 6u, nv);
                else    set_midi_slot(mt, SLOT_VAL1 + 5, nv, 13);
            } else if (i == 5) { /* RESO -> VAL7 (slot 31, shadow 7) */
                uint8_t cur = ps ? psc_get(ps, 7u, p_u7(lp, SLOT_VAL1 + 6)) : p_u7(lp, SLOT_VAL1 + 6);
                uint8_t nv = clamp_u8((int)cur + st, 0, 127);
                if (ps) psc_set(ps, 7u, nv);
                else    set_midi_slot(mt, SLOT_VAL1 + 6, nv, 14);
            } else if (i == 6) { /* TYPE -> VAL5 (slot 29, shadow 5) */
                uint8_t cur = (uint8_t)((ps ? psc_get(ps, 5u, p_u7(lp, SLOT_VAL1 + 4)) : p_u7(lp, SLOT_VAL1 + 4)) >> 5) & 3u;
                uint8_t nt = (uint8_t)(((int)cur + (st > 0 ? 1 : 3)) & 3);
                uint8_t nv = (uint8_t)(nt << 5);
                if (ps) psc_set(ps, 5u, nv);
                else    set_midi_slot(mt, SLOT_VAL1 + 4, nv, 12);
            } else { /* ENV -> VAL8 (slot 32, shadow 8) */
                uint8_t cur = ps ? psc_get(ps, 8u, p_u7(lp, SLOT_VAL1 + 7)) : p_u7(lp, SLOT_VAL1 + 7);
                uint8_t nv = clamp_u8((int)cur + st, 0, 127);
                if (ps) psc_set(ps, 8u, nv);
                else    set_midi_slot(mt, SLOT_VAL1 + 7, nv, 15);
            }
            return 1;
        }
        if (g_cur_page == 18u) {
            /* AMP 1/2: A-D=ATK/DEC/SUS/REL, E=OVER, F=FX, G=PAN, H=VOL (FUNC+A=CRV); 2/2: E=CRV, F=POLY */
            const volatile int16_t *lp = LIVE_MIDI_PARAMS(mt);
            if (!g_amp_sub) {
                if (i == 0 && FW_IS_KEY_DOWN(KEY_FUNC)) {
                    uint8_t cp = ps ? psc_get(ps, 13u, p_u7(lp, SLOT_SEL1 + 4)) : p_u7(lp, SLOT_SEL1 + 4);
                    uint8_t crv = (uint8_t)((cp & 7u) % 5u);
                    uint8_t ply = (uint8_t)((cp >> 3) & 3u);
                    int nc = (int)crv + (st > 0 ? 1 : -1);
                    if (nc < 0) nc = 4; else if (nc > 4) nc = 0;
                    {
                        uint8_t nv = (uint8_t)((uint8_t)nc | (ply << 3));
                        if (ps) psc_set(ps, 13u, nv);
                        else    set_midi_slot(mt, SLOT_SEL1 + 4, nv, 20);
                    }
                    return 1;
                }
                if (i < 4) {
                    uint8_t sidx = (uint8_t)(9u + i);
                    uint8_t cur = ps ? psc_get(ps, sidx, p_u7(lp, SLOT_SEL1 + i)) : p_u7(lp, SLOT_SEL1 + i);
                    uint8_t nv = clamp_u8((int)cur + st, 0, 127);
                    if (ps) psc_set(ps, sidx, nv);
                    else    set_midi_slot(mt, SLOT_SEL1 + i, nv, 16 + i);
                } else if (i == 4) { /* OVER */
                    uint8_t cur = ps ? psc_get(ps, 36u, g_pa_over[mt]) : g_pa_over[mt];
                    uint8_t nv = clamp_u8((int)cur + st, 0, 127);
                    if (ps) psc_set(ps, 36u, nv);
                    else    g_pa_over[mt] = nv;
                } else if (i == 5) { /* FX -> SEL7 (shadow 15) */
                    uint8_t cur = ps ? psc_get(ps, 15u, p_u7(lp, SLOT_SEL1 + 6)) : p_u7(lp, SLOT_SEL1 + 6);
                    uint8_t nv = clamp_u8((int)cur + st, 0, 127);
                    if (ps) psc_set(ps, 15u, nv);
                    else    set_midi_slot(mt, SLOT_SEL1 + 6, nv, 22);
                } else if (i == 6) { /* PAN -> SEL6 (shadow 14) */
                    uint8_t cur = ps ? psc_get(ps, 14u, p_u7(lp, SLOT_SEL1 + 5)) : p_u7(lp, SLOT_SEL1 + 5);
                    uint8_t nv = clamp_u8((int)cur + st, 0, 127);
                    if (ps) psc_set(ps, 14u, nv);
                    else    set_midi_slot(mt, SLOT_SEL1 + 5, nv, 21);
                } else { /* VOL -> SEL8 (shadow 16) */
                    uint8_t cur = ps ? psc_get(ps, 16u, p_u7(lp, SLOT_SEL1 + 7)) : p_u7(lp, SLOT_SEL1 + 7);
                    uint8_t nv = clamp_u8((int)cur + st, 0, 127);
                    if (ps) psc_set(ps, 16u, nv);
                    else    set_midi_slot(mt, SLOT_SEL1 + 7, nv, 23);
                }
            } else {
                uint8_t cp = ps ? psc_get(ps, 13u, p_u7(lp, SLOT_SEL1 + 4)) : p_u7(lp, SLOT_SEL1 + 4);
                uint8_t crv = (uint8_t)((cp & 7u) % 5u);
                uint8_t ply = (uint8_t)((cp >> 3) & 3u);
                if (i == 0 || i == 4) {
                    int nc = (int)crv + (st > 0 ? 1 : -1);
                    if (nc < 0) nc = 4; else if (nc > 4) nc = 0;
                    crv = (uint8_t)nc;
                } else if (i == 1 || i == 5) {
                    ply = (uint8_t)(((int)ply + (st > 0 ? 1 : 3)) & 3);
                } else {
                    return 1;
                }
                {
                    uint8_t nv = (uint8_t)(crv | (ply << 3));
                    if (ps) psc_set(ps, 13u, nv);
                    else    set_midi_slot(mt, SLOT_SEL1 + 4, nv, 20);
                }
            }
            return 1;
        }
        if (g_cur_page == 19u) {
            /* LFO 1/2 & 2/2: A=SPD, B=MULT, C=FADE, D=DEST, E=WAVE, F=SPH, G=MODE, H=DEP */
            uint8_t li = g_lfo_sub & 1u;
            uint8_t sidx = (uint8_t)(37u + li * 8u + (uint8_t)i);
            uint8_t cur = ps ? psc_get(ps, sidx, g_plfo[mt][li][i]) : g_plfo[mt][li][i];
            uint8_t nv;
            if (i == 1)      nv = clamp_u8((int)cur + (st > 0 ? 1 : -1), 0, 11);
            else if (i == 3) {
                nv = lfo_step_dest(eng, cur, st > 0 ? 1 : -1);
                g_pop_slot = 3u;
                if (!g_dest_pop_pin) g_dest_pop_ttl = 45u;
            }
            else if (i == 4) nv = (uint8_t)(((int)cur + (st > 0 ? 1 : 6)) % 7);
            else if (i == 6) nv = (uint8_t)(((int)cur + (st > 0 ? 1 : 4)) % 5);
            else             nv = clamp_u8((int)cur + st, 0, 127);
            if (i != 3) {
                pop_close();
            }
            if (ps) psc_set(ps, sidx, nv);
            else    g_plfo[mt][li][i] = nv;
            return 1;
        }
    }
    return 0;
}

static int view_is_named(const void *view, const char *expected)
{
    void *const *vt = *(void *const *const *)view;
    const char *nm = ((const char *const *)vt[-1])[1];
    while (*expected && *nm == *expected) { nm++; expected++; }
    return !*expected && !*nm;
}

static uint32_t find_active_midi_page_id(void *ctrl)
{
    void *end  = (uint8_t *)ctrl + 20;
    void *node = *(void *const *)((const uint8_t *)ctrl + 28);
    int n;
    for (n = 0; node != end && n < 24; n++, node = *(void *const *)node) {
        void *cand = *(void *const *)((const uint8_t *)node + 8);
        if (((const uint8_t *)cand)[21] &&
            (view_is_named(cand, "21MidiParameterPageView") || view_is_named(cand, "11LfoPageView"))) {
            const uint32_t *pids = *(const uint32_t *const *)((const uint8_t *)cand + 0x7c);
            uint32_t sub = *(const uint32_t *)((const uint8_t *)cand + 0x90);
            if (pids && sub < 4u) return pids[sub];
        }
    }
    return 0u;
}

void poly_ui_draw(void *bmp, void *ctrl)
{
    int32_t trk = FW_ACTIVE_TRK;
    uint8_t mt, eng;
    uint32_t page_id;
    int32_t sc_pat = 0;
    int sc_h = sc_held_valid(&sc_pat);
    const struct poly_scene_trk *ps = 0;
    char trk_lbl[4];
    int trk_vol;

    if (!g_host) return;
    ui_enc_tick(g_enc_st, 8);
    ui_enc_tick(&g_lvl_st, 1);

    if (trk < 8 || trk >= 16) {
        g_cur_page = 0u;
        pop_close();
        return;
    }
    mt = (uint8_t)(trk - 8);
    if (sc_h >= 0) ps = &g_psc[sc_pat][sc_h][mt];

    trk_lbl[0] = 'T';
    if (trk == 8) { trk_lbl[1] = '9'; trk_lbl[2] = 0; }
    else          { trk_lbl[1] = '1'; trk_lbl[2] = (char)('0' + (trk - 9)); trk_lbl[3] = 0; }
    trk_vol = (int)p_u7(LIVE_MIDI_PARAMS(mt), SLOT_SEL1 + 7);

    /* 4-tab Engine Picker modal (FUNC + SYN1 on MIDI track): open borderless 3-column layout
     * matching stock Digitakt OS 1.54 (framed [TAG/track#] + LEV bar, zero vertical dividers!). */
    if (g_picker_open) {
        uint8_t tn = g_ptab[g_picker_tab].n;
        uint8_t current = track_poly_engine(mt);
        int i, start = (int)g_picker_row - 2, ty;
        if (start < 0) start = 0;
        if (start > (int)tn - 6) start = (int)tn - 6;
        if (start < 0) start = 0;
        fw_fillrect(bmp, 0, 0, 127, 63, 0);
        /* Top inverted header bar */
        fw_fillrect(bmp, 0, 56, 127, 63, 0);
        fw_textf(bmp, fw_font5, 2, 57, 124, "FUNC+SYN1   YES:LOAD NO:BACK");
        fw_fillrect(bmp, 0, 56, 127, 63, -1);
        /* Left column: framed [TAG / big track#] + ticked vertical LEV bar (no divider line!) */
        ui_stock_sidebar_ex(bmp, trk_lbl, g_ptab_names[g_picker_tab], 1, 1, -1, 0, 0);
        fw_fillrect(bmp, 0, 56, 21, 63, 0);
        fw_textf(bmp, fw_font5, 2, 57, 19, "%s", trk_lbl);
        fw_fillrect(bmp, 0, 56, 21, 63, -1);
        fw_fillrect(bmp, 21, 0, 21, 55, 0); /* erase sidebar divider line */
        fw_framerect(bmp, 8, 9, 12, 22, 1);
        {
            int fh = (trk_vol * 11) / 127;
            if (fh > 0) fw_fillrect(bmp, 9, 10, 11, 10 + fh, 1);
        }
        for (ty = 9; ty <= 22; ty += 3) {
            fw_fillrect(bmp, 5, ty, 6, ty, 1);
            fw_fillrect(bmp, 14, ty, 15, ty, 1);
        }
        ui_text_fit_center(bmp, 1, 19, 2, "LEV");
        /* Center column: table-driven large per-tab hero art (32x29 px) + < TAB > + 4 dots */
        {
            static const uint8_t art_ops[] = {
                /* tab 0: MIDI — DIN-5 jack (r=11 rounded octagon + keyway + 5 pins) */
                0x80|35,49,43,49, 0x80|44,48,49,43, 0x80|50,42,50,34, 0x80|49,33,44,28,
                0x80|43,27,35,27, 0x80|34,28,29,33, 0x80|28,34,28,42, 0x80|29,43,34,48,
                37,46,41,48, 31,36,32,37, 34,31,35,32, 38,29,39,30, 42,31,43,32, 45,36,46,37,
                /* tab 1: SYNT — dual bold sawtooth + dashed axis */
                0x80|24,28,38,49, 0x80|24,29,37,49, 0x80|38,49,38,28,
                0x80|39,28,53,49, 0x80|39,29,52,49, 0x80|53,49,53,28,
                24,38,26,38, 30,38,32,38, 44,38,46,38, 50,38,54,38,
                /* tab 2: MNM — digital stepped wave + 2x2 FM operator matrix */
                26,45,33,50, 0x40|26,39,33,44, 0x40|34,42,41,47, 42,45,49,50, 49,39,53,44,
                26,26,36,35, 0x40|42,26,52,35, 37,30,41,31, 46,29,48,32,
                0x80|31,36,31,39, 0x80|47,36,47,39,
                /* tab 3: PERC — decaying drum transient waveform */
                24,38,54,38, 25,26,26,50, 28,28,29,48, 31,25,32,51, 34,30,35,46,
                37,32,38,44, 40,33,41,43, 43,35,44,41, 46,36,47,40, 49,37,50,39, 52,37,53,39
            };
            static const uint8_t art_off[5] = { 0, 14, 24, 35, 46 };
            int s = (int)art_off[g_picker_tab], e = (int)art_off[g_picker_tab + 1];
            for (i = s; i < e; i++) {
                const uint8_t *p = &art_ops[i * 4];
                int op = p[0] >> 6, x0 = p[0] & 63, y0 = p[1], x1 = p[2], y1 = p[3];
                if (op == 0)      fw_fillrect(bmp, x0, y0, x1, y1, 1);
                else if (op == 1) fw_framerect(bmp, x0, y0, x1, y1, 1);
                else              ui_line(bmp, x0, y0, x1, y1);
            }
        }
        ui_text_fit_center(bmp, 22, 57, 14, g_ptab_names[g_picker_tab]);
        fw_textf(bmp, fw_font5, 23, 14, 6, "<");
        fw_textf(bmp, fw_font5, 53, 14, 6, ">");
        for (i = 0; i < 4; i++) {
            int x = 28 + i * 7;
            if (i == (int)g_picker_tab) fw_fillrect(bmp, x, 6, x + 3, 9, 1);
            else                        fw_fillrect(bmp, x + 1, 7, x + 2, 8, 1);
        }
        /* Right column: open 6-row icon + label list; draw FIRST then invert selected/current ONCE! */
        for (i = 0; i < 6 && (start + i) < (int)tn; i++) {
            uint8_t row = (uint8_t)(start + i);
            uint8_t idx = g_ptab[g_picker_tab].e[row];
            int y = 46 - i * 8;
            const void *ic = eng_icon(idx);
            if (ic) fw_blit(bmp, ic, 60, y + 1, 0);
            fw_textf(bmp, fw_font5, 73, y + 1, 50, "%s", g_eng_names[idx]);
            if (idx == current) fw_fillrect(bmp, 59, y, 126, y + 7, -1);
            if (row == g_picker_row) fw_framerect(bmp, 59, y, 126, y + 7, 1);
        }
        return;
    }

    eng = track_poly_engine(mt);
    if (eng == 20u) {
        static const char *const notes[12] = { "C","C#","D","D#","E","F","F#","G","G#","A","A#","B" };
        int i;
        g_cur_page = 0u;
        fw_fillrect(bmp, 0, 0, 127, 63, 0);
        ui_stock_sidebar_ex(bmp, trk_lbl, "KSCL", (int)g_ks_page + 1, 3,
                            (int)g_keyscale[mt].source_ch + 1, 16, 0);
        if (g_ks_page == 0u) {
            int si = 0, trn;
            int all_on = ks_all_on(mt);
            for (i = 0; i < 7; i++) if (g_scales[i] == g_keyscale[mt].scale_mask) { si = i; break; }
            trn = (g_ks_cursor < 8u) ? (int)g_ks_t18_tr[mt][g_ks_cursor]
                                     : (int)g_keyscale[mt].transpose[g_ks_cursor - 8u];
            fw_textf(bmp, fw_font5, 25, 56, 100, "KSCL 1/3   ALL:%s", all_on ? "ON" : "OFF");
            fw_fillrect(bmp, 22, 54, 127, 54, 1);
            ui_text_fit_center(bmp, 23, 47, 46, "ROOT");
            ui_text_fit_center(bmp, 23, 47, 38, notes[g_keyscale[mt].root % 12u]);
            ui_text_fit_center(bmp, 49, 73, 46, "SCALE");
            ui_text_fit_center(bmp, 49, 73, 38, g_scale_names[si]);
            ui_text_fit_center(bmp, 75, 99, 46, "TRN");
            {
                char tb[8];
                fmt_bip((uint8_t)(trn + 64), tb);
                ui_text_fit_center(bmp, 75, 99, 38, tb);
            }
            fw_framerect(bmp, 102, 36, 124, 51, 1);
            ui_text_fit_center(bmp, 103, 123, 45, "ALL");
            ui_text_fit_center(bmp, 103, 123, 38, all_on ? "ON" : "OFF");
            if (all_on) fw_fillrect(bmp, 103, 37, 123, 50, -1);

            /* Row A: T1..T8 — draw text on black, then invert affected tracks ONCE */
            fw_textf(bmp, fw_font5, 24, 24, 6, "A");
            for (i = 0; i < 8; i++) {
                int x = 31 + i * 12;
                int on = (g_ks_t18_targets[mt] & (1u << i)) != 0;
                char nb[4];
                nb[0] = (char)('1' + i); nb[1] = 0;
                ui_text_fit_center(bmp, x, x + 9, 24, nb);
                if (on) fw_fillrect(bmp, x, 22, x + 9, 30, -1);
                if (g_ks_cursor == (uint8_t)i) fw_framerect(bmp, x - 1, 21, x + 10, 31, 1);
            }
            /* Row M: T9..T16 — draw text on black, then invert affected tracks ONCE */
            fw_textf(bmp, fw_font5, 24, 12, 6, "M");
            for (i = 0; i < 8; i++) {
                int x = 31 + i * 12;
                int elig = ks_eligible_t916((uint8_t)i);
                int on = elig && ((g_keyscale[mt].targets & (1u << i)) != 0);
                char nb[4];
                if (i == 0) { nb[0] = '9'; nb[1] = 0; }
                else { nb[0] = '1'; nb[1] = (char)('0' + (i - 1)); nb[2] = 0; }
                ui_text_fit_center(bmp, x, x + 9, 12, nb);
                if (on) fw_fillrect(bmp, x, 10, x + 9, 18, -1);
                if (!elig) fw_fillrect(bmp, x + 1, 9, x + 8, 9, 1);
                if (g_ks_cursor == (uint8_t)(8 + i)) fw_framerect(bmp, x - 1, 9, x + 10, 19, 1);
            }
            fw_textf(bmp, fw_font5, 24, 1, 102, "L/R:SEL Y/N:ON SYN1:PG");
        } else {
            int p2 = (g_ks_page == 2u);
            fw_textf(bmp, fw_font5, 25, 56, 100, p2 ? "KSCL 3/3  T9-T16" : "KSCL 2/3  T1-T8");
            fw_fillrect(bmp, 22, 54, 127, 54, 1);
            for (i = 0; i < 8; i++) {
                int col = i & 3;
                int x0 = 24 + col * 26, y = (i < 4) ? 31 : 9;
                int on = p2 ? ((g_keyscale[mt].targets & (1u << i)) != 0)
                            : ((g_ks_t18_targets[mt] & (1u << i)) != 0);
                int tr = p2 ? (int)g_keyscale[mt].transpose[i] : (int)g_ks_t18_tr[mt][i];
                char lb[6], tb[8];
                lb[0] = 'T';
                if (!p2) { lb[1] = (char)('1' + i); lb[2] = on ? '*' : 0; lb[3] = 0; }
                else if (i == 0) { lb[1] = '9'; lb[2] = on ? '*' : 0; lb[3] = 0; }
                else { lb[1] = '1'; lb[2] = (char)('0' + (i - 1)); lb[3] = on ? '*' : 0; lb[4] = 0; }
                fmt_bip((uint8_t)(tr + 64), tb);
                ui_text_fit_center(bmp, x0, x0 + 22, y + 10, lb);
                ui_text_fit_center(bmp, x0, x0 + 22, y + 2,
                    (p2 && !ks_eligible_t916((uint8_t)i)) ? (track_poly_engine((uint8_t)i) == 20u ? "SRC" : "MID") : tb);
            }
            fw_textf(bmp, fw_font5, 24, 1, 102, "A-H:TRN +-48  SYN1:PG");
        }
        return;
    }
    if (eng == 0u || !ctrl) { g_cur_page = 0u; return; }
    page_id = find_active_midi_page_id(ctrl);
    g_cur_page = (uint8_t)page_id;
    if (page_id != 16u && page_id != 19u) { pop_close(); }

    if (page_id == 16u) {
        /* SYN1 -> Authentic stock Digitakt 2x4 knob grid + custom CM_DRAW sprites + voice dots! */
        uint8_t n = g_pk_tab[eng].n;
        int pages = (n + 7) / 8, k;
        uint16_t pm = g_host->fx_status ? g_host->fx_status->poly_active_mask : 0u;
        if (g_syn_sub >= pages) g_syn_sub = 0u;
        fw_fillrect(bmp, 0, 0, 127, 63, 0);
        ui_stock_sidebar(bmp, trk_lbl, g_eng_short[eng], (int)g_syn_sub + 1, pages, trk_vol, eng_icon(eng));
        /* Top strip: engine name + page + 8 live poly voice dots (or live param readout!) */
        {
            const char *live_nm = 0;
            char live_vb[20];
            if (g_last_knob < 8u) {
                int lvi = (int)g_syn_sub * 8 + (int)g_last_knob;
                if (lvi < (int)n) {
                    const struct pk *lpp = &g_pk_tab[eng].t[lvi];
                    uint8_t lsi = (uint8_t)(17u + lpp->idx);
                    uint8_t lv = ps ? psc_get(ps, lsi, g_px[mt][lpp->idx]) : g_px[mt][lpp->idx];
                    if (!ext_fmt_poly_param(eng, lpp->idx, lv, live_vb)) fmt_u((int)lv, live_vb);
                    live_nm = lpp->nm;
                }
            }
            if (live_nm) {
                fw_textf(bmp, fw_font5, 25, 56, 100, "%s: %s", live_nm, live_vb);
            } else {
                fw_textf(bmp, fw_font5, 25, 56, 70, "%s %d/%d", g_eng_names[eng], (int)g_syn_sub + 1, pages);
                for (k = 0; k < 8; k++) {
                    int vx = 97 + k * 4;
                    if (pm & (1u << k)) fw_fillrect(bmp, vx, 57, vx + 2, 60, 1);
                    else                fw_fillrect(bmp, vx + 1, 58, vx + 1, 59, 1);
                }
            }
        }
        fw_fillrect(bmp, 22, 54, 127, 54, 1);
        for (k = 0; k < 8; k++) {
            int vi = (int)g_syn_sub * 8 + k;
            if (vi < (int)n) {
                const struct pk *pp = &g_pk_tab[eng].t[vi];
                const struct cm_knob *ck = ext_get_poly_knob(eng, pp->idx);
                uint8_t sidx = (uint8_t)(17u + pp->idx);
                uint8_t val = ps ? psc_get(ps, sidx, g_px[mt][pp->idx]) : g_px[mt][pp->idx];
                char vbuf[20];
                int is_act = (g_last_knob == (uint8_t)k);
                int locked = ps ? psc_is_locked(ps, sidx) : 0;
                int drawn = 0;
                if (!ext_fmt_poly_param(eng, pp->idx, val, vbuf)) fmt_u((int)val, vbuf);
                if (ck && ck->draw) {
                    int kx = 24 + 26 * (k & 3);
                    int ky = (k < 4) ? 34 : 7;
                    int yt = (k < 4) ? 27 : 0;
                    if (ck->draw(bmp, kx, ky, (int32_t)val << 8, 0)) {
                        ui_stock_label(bmp, k, pp->nm, vbuf, 0, 0);
                        if (locked) fw_fillrect(bmp, kx - 2, yt + 6, kx + 20, yt + 24, -1);
                        drawn = 1;
                    }
                }
                if (!drawn) {
                    const struct syn_enum *se = find_syn_enum(eng, pp->idx);
                    if (se) {
                        ui_draw_oem_dest_box(bmp, k, pp->nm, vbuf, locked);
                        ui_stock_label(bmp, k, pp->nm, 0, 0, locked);
                    } else {
                        ui_stock_knob(bmp, k, pp->nm, vbuf, ((int)val * 127) / (pp->max ? pp->max : 1), KN_UNI, 0, locked);
                    }
                }
                if (is_act) ui_hl_label(bmp, k);
            }
        }
        if ((g_dest_pop_pin || g_dest_pop_ttl > 0u) && g_pop_slot < 8u) {
            int vi = (int)g_syn_sub * 8 + (int)g_pop_slot;
            if (vi < (int)n) {
                const struct pk *pp = &g_pk_tab[eng].t[vi];
                const struct syn_enum *se = find_syn_enum(eng, pp->idx);
                if (se) {
                    uint8_t sidx = (uint8_t)(17u + pp->idx);
                    uint8_t val = ps ? psc_get(ps, sidx, g_px[mt][pp->idx]) : g_px[mt][pp->idx];
                    int pos = (int)syn_val_to_zone(se, val);
                    int start = pos - 2, r;
                    if (start > (int)se->cnt - 5) start = (int)se->cnt - 5;
                    if (start < 0) start = 0;
                    fw_fillrect(bmp, 26, 6, 123, 57, 0);
                    fw_framerect(bmp, 26, 6, 123, 57, 1);
                    for (r = 0; r < 5 && (start + r) < (int)se->cnt; r++) {
                        int z = start + r;
                        int ry = 46 - r * 9;
                        char rowbuf[20];
                        if (!ext_fmt_poly_param(eng, pp->idx, syn_zone_to_val(se, (uint8_t)z), rowbuf)) {
                            fmt_u(z, rowbuf);
                        }
                        fw_textf(bmp, fw_font5, 31, ry + 2, 90, "%s  %s", pp->nm, rowbuf);
                        if (z == pos) fw_fillrect(bmp, 28, ry, 121, ry + 8, -1);
                    }
                }
            }
        }
    } else if (page_id == 17u) {
        /* FLTR -> OEM Digitakt OS 1.54 FilterPageView layout (0x4003774a):
         *   Top row: OS 1.54 Filter ADSR (0x4003197e) above ATK/DEC/SUS/REL labels (no circular knobs)
         *   Bottom row: OS 1.54 Filter curve (0x40031ef6) above FREQ/RESO + stock TYPE icon + ENV knob */
        static const uint8_t ft_ico[4] = { 1, 3, 2, 4 };
        const volatile int16_t *lp = LIVE_MIDI_PARAMS(mt);
        uint8_t fa = ps ? psc_get(ps, 32u, g_pf[mt][0]) : g_pf[mt][0];
        uint8_t fd = ps ? psc_get(ps, 33u, g_pf[mt][1]) : g_pf[mt][1];
        uint8_t fs = ps ? psc_get(ps, 34u, g_pf[mt][2]) : g_pf[mt][2];
        uint8_t fr = ps ? psc_get(ps, 35u, g_pf[mt][3]) : g_pf[mt][3];
        uint8_t fq = ps ? psc_get(ps, 6u, p_u7(lp, SLOT_VAL1 + 5)) : p_u7(lp, SLOT_VAL1 + 5);
        uint8_t re = ps ? psc_get(ps, 7u, p_u7(lp, SLOT_VAL1 + 6)) : p_u7(lp, SLOT_VAL1 + 6);
        uint8_t ft = (uint8_t)((ps ? psc_get(ps, 5u, p_u7(lp, SLOT_VAL1 + 4)) : p_u7(lp, SLOT_VAL1 + 4)) >> 5) & 3u;
        uint8_t ev = ps ? psc_get(ps, 8u, p_u7(lp, SLOT_VAL1 + 7)) : p_u7(lp, SLOT_VAL1 + 7);
        char b[8][12];
        fmt_u(fa, b[0]); fmt_u(fd, b[1]); fmt_u(fs, b[2]); fmt_u(fr, b[3]);
        fmt_u(fq, b[4]); fmt_u(re, b[5]);
        { int j = 0; const char *fn = g_flt_names[ft]; while ((b[6][j] = fn[j])) j++; }
        fmt_bip(ev, b[7]);

        fw_fillrect(bmp, 0, 0, 127, 63, 0);
        /* Draw OS 1.54 Filter ADSR & Curve BEFORE sidebar because both touch x=20! */
        ui_draw_oem_flt_adsr(bmp, fa, fd, fs, fr);
        ui_draw_oem_flt_curve(bmp, ft, fq, re);
        static const char *const fl_lbl[8] = { "ATTACK","DECAY","SUSTAIN","RELEASE","FREQ","RESO","TYPE","ENV" };
        ui_stock_sidebar(bmp, trk_lbl, "FLTR", 1, 1, trk_vol, eng_icon(eng));
        if (g_last_knob < 8u) fw_textf(bmp, fw_font5, 25, 56, 100, "%s: %s", fl_lbl[g_last_knob], b[g_last_knob]);
        else                  fw_textf(bmp, fw_font5, 25, 56, 60, "FLTR 1/1");
        fw_fillrect(bmp, 22, 54, 127, 54, 1);

        ui_stock_label(bmp, 0, "ATK",  b[0], 0, ps ? psc_is_locked(ps, 32u) : 0);
        ui_stock_label(bmp, 1, "DEC",  b[1], 0, ps ? psc_is_locked(ps, 33u) : 0);
        ui_stock_label(bmp, 2, "SUS",  b[2], 0, ps ? psc_is_locked(ps, 34u) : 0);
        ui_stock_label(bmp, 3, "REL",  b[3], 0, ps ? psc_is_locked(ps, 35u) : 0);
        ui_stock_label(bmp, 4, "FREQ", b[4], 0, ps ? psc_is_locked(ps, 6u)  : 0);
        ui_stock_label(bmp, 5, "RESO", b[5], 0, ps ? psc_is_locked(ps, 7u)  : 0);
        ui_stock_knob(bmp, 6, "TYPE", b[6], ft_ico[ft], KN_FTYPE, 1, ps ? psc_is_locked(ps, 5u) : 0);
        ui_stock_knob(bmp, 7, "ENV",  b[7], ev,         KN_ENV,   0, ps ? psc_is_locked(ps, 8u) : 0);
        if (g_last_knob < 8u) ui_hl_label(bmp, g_last_knob);
    } else if (page_id == 18u) {
        /* AMP -> OEM Digitakt AmpPageView layout keeping poly ADSR (no hold):
         *   Top row (x=24..123, y=35..51): OEM ADSR envelope graphic w/ hollow square handles
         *   + centered ATK/DEC/SUS/REL labels at y=27 (NO circular knobs on top row!)
         *   Bottom row: stock OS 1.54 rotary knobs OVER / FX / PAN / VOL (Page 1/2) or CRV / POLY (Page 2/2) */
        const volatile int16_t *lp = LIVE_MIDI_PARAMS(mt);
        uint8_t a   = ps ? psc_get(ps, 9u,  p_u7(lp, SLOT_SEL1))     : p_u7(lp, SLOT_SEL1);
        uint8_t d   = ps ? psc_get(ps, 10u, p_u7(lp, SLOT_SEL1 + 1)) : p_u7(lp, SLOT_SEL1 + 1);
        uint8_t s   = ps ? psc_get(ps, 11u, p_u7(lp, SLOT_SEL1 + 2)) : p_u7(lp, SLOT_SEL1 + 2);
        uint8_t r   = ps ? psc_get(ps, 12u, p_u7(lp, SLOT_SEL1 + 3)) : p_u7(lp, SLOT_SEL1 + 3);
        uint8_t cp  = ps ? psc_get(ps, 13u, p_u7(lp, SLOT_SEL1 + 4)) : p_u7(lp, SLOT_SEL1 + 4);
        uint8_t ov  = ps ? psc_get(ps, 36u, g_pa_over[mt])           : g_pa_over[mt];
        uint8_t fx  = ps ? psc_get(ps, 15u, p_u7(lp, SLOT_SEL1 + 6)) : p_u7(lp, SLOT_SEL1 + 6);
        uint8_t pan = ps ? psc_get(ps, 14u, p_u7(lp, SLOT_SEL1 + 5)) : p_u7(lp, SLOT_SEL1 + 5);
        uint8_t lv  = ps ? psc_get(ps, 16u, p_u7(lp, SLOT_SEL1 + 7)) : p_u7(lp, SLOT_SEL1 + 7);
        uint8_t crv = (uint8_t)((cp & 7u) % 5u);
        uint8_t ply = (uint8_t)((cp >> 3) & 3u);
        char b[8][12];

        fw_fillrect(bmp, 0, 0, 127, 63, 0);
        ui_stock_sidebar(bmp, trk_lbl, "AMP", (int)g_amp_sub + 1, 2, trk_vol, eng_icon(eng));
        if (!g_amp_sub) {
            static const char *const am_lbl[8] = { "ATTACK","DECAY","SUSTAIN","RELEASE","OVERDRIVE","FX","PANNING","VOLUME" };
            fmt_u(a, b[0]); fmt_u(d, b[1]); fmt_u(s, b[2]); fmt_u(r, b[3]);
            fmt_u(ov, b[4]); fmt_u(fx, b[5]); fmt_bip(pan, b[6]); fmt_u(lv, b[7]);
            if (g_last_knob < 8u) fw_textf(bmp, fw_font5, 25, 56, 100, "%s: %s", am_lbl[g_last_knob], b[g_last_knob]);
            else {
                fw_textf(bmp, fw_font5, 25, 56, 60, "AMP 1/2");
                if (crv != 0u) fw_textf(bmp, fw_font5, 98, 56, 28, "%s", g_crv_names[crv]);
            }
        } else {
            if (g_last_knob == 4u)      fw_textf(bmp, fw_font5, 25, 56, 100, "CURVE: %s", g_crv_names[crv]);
            else if (g_last_knob == 5u) fw_textf(bmp, fw_font5, 25, 56, 100, "POLY: %s", g_ply_names[ply]);
            else {
                fw_textf(bmp, fw_font5, 25, 56, 60, "AMP 2/2");
                if (crv != 0u) fw_textf(bmp, fw_font5, 98, 56, 28, "%s", g_crv_names[crv]);
            }
        }
        fw_fillrect(bmp, 22, 54, 127, 54, 1);

        ui_draw_oem_amp_adsr(bmp, 24, 35, 100, 16, a, d, s, r, crv);
        if (!g_amp_sub) {
            ui_stock_label(bmp, 0, "ATK", b[0], 0, ps ? psc_is_locked(ps, 9u)  : 0);
            ui_stock_label(bmp, 1, "DEC", b[1], 0, ps ? psc_is_locked(ps, 10u) : 0);
            ui_stock_label(bmp, 2, "SUS", b[2], 0, ps ? psc_is_locked(ps, 11u) : 0);
            ui_stock_label(bmp, 3, "REL", b[3], 0, ps ? psc_is_locked(ps, 12u) : 0);
            ui_stock_knob(bmp, 4, "OVER", b[4], ov,  KN_OVER, 0, ps ? psc_is_locked(ps, 36u) : 0);
            ui_stock_knob(bmp, 5, "FX",   b[5], fx,  KN_SEND, 0, ps ? psc_is_locked(ps, 15u) : 0);
            ui_stock_knob(bmp, 6, "PAN",  b[6], pan, KN_PAN,  0, ps ? psc_is_locked(ps, 14u) : 0);
            ui_stock_knob(bmp, 7, "VOL",  b[7], lv,  KN_VOL,  0, ps ? psc_is_locked(ps, 16u) : 0);
            if (g_last_knob < 8u) ui_hl_label(bmp, g_last_knob);
        } else {
            ui_stock_label(bmp, 0, "ATK", 0, 0, 0);
            ui_stock_label(bmp, 1, "DEC", 0, 0, 0);
            ui_stock_label(bmp, 2, "SUS", 0, 0, 0);
            ui_stock_label(bmp, 3, "REL", 0, 0, 0);
            ui_stock_knob(bmp, 4, "CRV",  g_crv_names[crv], (int)crv * 31, KN_UNI, 1, ps ? psc_is_locked(ps, 13u) : 0);
            ui_stock_knob(bmp, 5, "POLY", g_ply_names[ply], (int)ply * 42, KN_UNI, 1, ps ? psc_is_locked(ps, 13u) : 0);
            if (g_last_knob == 4u || g_last_knob == 5u) ui_hl_label(bmp, g_last_knob);
        }
    } else if (page_id == 19u) {
        /* LFO -> OEM Digitakt LfoPageView layout (2 native CPU 2 LFOs per track!):
         *   Top row:    SPD (bipolar), MULT (x1..x2K), FADE (bipolar), DEST (global + active SYN1 knobs!)
         *   Bottom row: OS 1.54 OEM LFO waveform renderer (0x4009700a) across WAVE/SPH + MODE + DEP */
        uint8_t li = g_lfo_sub & 1u;
        uint8_t base = (uint8_t)(37u + li * 8u);
        uint8_t spd  = ps ? psc_get(ps, (uint8_t)(base + 0u), g_plfo[mt][li][0]) : g_plfo[mt][li][0];
        uint8_t mult = ps ? psc_get(ps, (uint8_t)(base + 1u), g_plfo[mt][li][1]) : g_plfo[mt][li][1];
        uint8_t fade = ps ? psc_get(ps, (uint8_t)(base + 2u), g_plfo[mt][li][2]) : g_plfo[mt][li][2];
        uint8_t dest = ps ? psc_get(ps, (uint8_t)(base + 3u), g_plfo[mt][li][3]) : g_plfo[mt][li][3];
        uint8_t wave = ps ? psc_get(ps, (uint8_t)(base + 4u), g_plfo[mt][li][4]) : g_plfo[mt][li][4];
        uint8_t sph  = ps ? psc_get(ps, (uint8_t)(base + 5u), g_plfo[mt][li][5]) : g_plfo[mt][li][5];
        uint8_t mode = ps ? psc_get(ps, (uint8_t)(base + 6u), g_plfo[mt][li][6]) : g_plfo[mt][li][6];
        uint8_t dep  = ps ? psc_get(ps, (uint8_t)(base + 7u), g_plfo[mt][li][7]) : g_plfo[mt][li][7];
        const char *dnm;
        char b_spd[12], b_fade[12], b_sph[12], b_dep[12];

        if (mult > 11u) mult = 11u;
        if (wave > 6u)  wave = 6u;
        if (mode > 4u)  mode = 4u;
        dnm = lfo_dest_name(eng, dest);
        fmt_bip(spd, b_spd); fmt_bip(fade, b_fade); fmt_u(sph, b_sph); fmt_bip(dep, b_dep);

        fw_fillrect(bmp, 0, 0, 127, 63, 0);
        /* Draw OEM LFO waveform first (clears x=20..72, y=6..24), then sidebar preserves x=21 border! */
        ui_draw_oem_lfo_wave(bmp, wave, sph, mode, spd, dep);
        ui_stock_sidebar(bmp, trk_lbl, li ? "LFO2" : "LFO1", (int)li + 1, 2, trk_vol, eng_icon(eng));
        {
            static const char *const lf_lbl[8] = { "SPEED","MULT","FADE","DEST","WAVE","SPH","MODE","DEPTH" };
            const char *lv = 0;
            switch (g_last_knob) {
            case 0: lv = b_spd; break;
            case 1: lv = g_lfo_mult_names[mult]; break;
            case 2: lv = b_fade; break;
            case 3: lv = dnm; break;
            case 4: lv = g_lfo_wave_names[wave]; break;
            case 5: lv = b_sph; break;
            case 6: lv = g_lfo_mode_names[mode]; break;
            case 7: lv = b_dep; break;
            default: break;
            }
            if (lv) fw_textf(bmp, fw_font5, 25, 56, 100, "%s: %s", lf_lbl[g_last_knob], lv);
            else    fw_textf(bmp, fw_font5, 25, 56, 100, "LFO %d/2  %s", (int)li + 1, dnm);
        }
        fw_fillrect(bmp, 22, 54, 127, 54, 1);

        ui_stock_knob(bmp, 0, "SPD",  b_spd,                  spd,            KN_ENV, 0, ps ? psc_is_locked(ps, (uint8_t)(base + 0u)) : 0);
        ui_stock_knob(bmp, 1, "MULT", g_lfo_mult_names[mult], (int)mult * 11, KN_UNI, 1, ps ? psc_is_locked(ps, (uint8_t)(base + 1u)) : 0);
        ui_stock_knob(bmp, 2, "FADE", b_fade,                 fade,           KN_ENV, 0, ps ? psc_is_locked(ps, (uint8_t)(base + 2u)) : 0);
        ui_draw_oem_dest_box(bmp, 3, lfo_dest_group(dest), dnm, ps ? psc_is_locked(ps, (uint8_t)(base + 3u)) : 0);
        ui_stock_label(bmp, 3, "DEST", 0, 0, ps ? psc_is_locked(ps, (uint8_t)(base + 3u)) : 0);
        ui_stock_label(bmp, 4, "WAVE", g_lfo_wave_names[wave], 0, ps ? psc_is_locked(ps, (uint8_t)(base + 4u)) : 0);
        ui_stock_label(bmp, 5, "SPH",  b_sph,                  0, ps ? psc_is_locked(ps, (uint8_t)(base + 5u)) : 0);
        ui_stock_knob(bmp, 6, "MODE", g_lfo_mode_names[mode], (int)mode * 31, KN_UNI, 1, ps ? psc_is_locked(ps, (uint8_t)(base + 6u)) : 0);
        ui_stock_knob(bmp, 7, "DEP",  b_dep,                  dep,            KN_ENV, 0, ps ? psc_is_locked(ps, (uint8_t)(base + 7u)) : 0);
        if (g_last_knob < 8u) ui_hl_label(bmp, g_last_knob);
        if ((g_dest_pop_pin || g_dest_pop_ttl > 0u) && g_pop_slot == 3u) {
            uint8_t list[23];
            uint8_t cnt = lfo_build_dest_list(eng, list);
            int pos = 0, start, r;
            for (r = 0; r < (int)cnt; r++) if (list[r] == dest) { pos = r; break; }
            start = pos - 2;
            if (start > (int)cnt - 5) start = (int)cnt - 5;
            if (start < 0) start = 0;
            fw_fillrect(bmp, 26, 6, 123, 57, 0);
            fw_framerect(bmp, 26, 6, 123, 57, 1);
            for (r = 0; r < 5 && (start + r) < (int)cnt; r++) {
                uint8_t d = list[start + r];
                int ry = 46 - r * 9;
                fw_textf(bmp, fw_font5, 31, ry + 2, 90, "%s  %s", lfo_dest_group(d), lfo_dest_name(eng, d));
                if (start + r == pos) fw_fillrect(bmp, 28, ry, 121, ry + 8, -1);
            }
        }
    }
    if (sc_h >= 0 && page_id >= 16u && page_id <= 19u) {
        fw_fillrect(bmp, 24, 55, 76, 63, 0);
        fw_textf(bmp, fw_font5, 25, 56, 80, "SCENE %d", sc_h + 1);
        fw_fillrect(bmp, 24, 55, 76, 63, -1);
    }
}

void poly_ui_resync(void)
{
    uint32_t m, i;
    for (m = 0; m < 8u; m++)
        for (i = 0; i < POLY_PARAM_N; i++) g_shadow[m][i] = 0xFFu;
}

uint8_t poly_ui_get_vol(uint8_t mt)
{
    if (mt >= 8u) return 0u;
    return p_u7(LIVE_MIDI_PARAMS(mt), SLOT_SEL1 + 7);
}
void poly_ui_set_vol(uint8_t mt, uint8_t vol)
{
    if (mt >= 8u) return;
    set_midi_slot(mt, SLOT_SEL1 + 7, vol > 127u ? 127u : vol, 23);
}

void poly_keyscale_reset(void)
{
    uint8_t i, j;
    g_ks_page = 0u;
    g_ks_cursor = 8u;
    for (i = 0; i < 8u; i++) {
        g_keyscale[i].enabled = 0u;
        g_keyscale[i].source_ch = (uint8_t)(8u + i);
        g_keyscale[i].targets = 0u;
        g_keyscale[i].root = 0u;
        g_keyscale[i].scale_mask = g_scales[0];
        g_keyscale[i].reserved[0] = g_keyscale[i].reserved[1] = 0u;
        g_ks_target_sel[i] = 0u;
        g_ks_t18_targets[i] = 0u;
        for (j = 0; j < 8u; j++) {
            g_keyscale[i].transpose[j] = 0;
            g_ks_t18_tr[i][j] = 0;
        }
        ks_sync_host(i);
    }
    if (g_host && g_host->keyscale_t18_set) {
        int8_t z[8] = {0,0,0,0,0,0,0,0};
        g_host->keyscale_t18_set(0u, z);
    }
}

void poly_keyscale_t18_export(uint8_t out[72])
{
    uint32_t i, j;
    for (i = 0; i < 8u; i++) out[i] = g_ks_t18_targets[i];
    for (i = 0; i < 8u; i++)
        for (j = 0; j < 8u; j++) out[8u + i * 8u + j] = (uint8_t)g_ks_t18_tr[i][j];
}

void poly_keyscale_t18_import(const uint8_t in[72])
{
    uint32_t i, j;
    for (i = 0; i < 8u; i++) {
        g_ks_t18_targets[i] = in[i];
        for (j = 0; j < 8u; j++) {
            int8_t v = (int8_t)in[8u + i * 8u + j];
            if (v < -48) v = -48;
            if (v >  48) v =  48;
            g_ks_t18_tr[i][j] = v;
        }
        ks_sync_host((uint8_t)i);
    }
}

uint32_t poly_keyscale_export(void *dst, uint32_t capacity)
{
    uint8_t *out = (uint8_t *)dst;
    uint32_t i, j;
    if (!dst || capacity < POLY_KEYSCALE_STATE_BYTES) return 0u;
    out[0] = (uint8_t)POLY_KEYSCALE_STATE_VERSION;
    out[1] = out[2] = out[3] = 0u;
    for (i = 0; i < 8u; i++) {
        const uint8_t *src = (const uint8_t *)&g_keyscale[i];
        for (j = 0; j < sizeof(struct keyscale_cfg); j++)
            out[4u + i * sizeof(struct keyscale_cfg) + j] = src[j];
    }
    return POLY_KEYSCALE_STATE_BYTES;
}

int32_t poly_keyscale_import(const void *src, uint32_t length)
{
    const uint8_t *in = (const uint8_t *)src;
    uint32_t i, j;
    uint8_t enabled = 0u;
    if (!src || length != POLY_KEYSCALE_STATE_BYTES || in[0] != POLY_KEYSCALE_STATE_VERSION ||
        in[1] || in[2] || in[3]) return -1;
    for (i = 0; i < 8u; i++)
        if (in[4u + i * sizeof(struct keyscale_cfg)] && ++enabled > 1u) return -1;
    for (i = 0; i < 8u; i++) {
        uint8_t *dst = (uint8_t *)&g_keyscale[i];
        for (j = 0; j < sizeof(struct keyscale_cfg); j++)
            dst[j] = in[4u + i * sizeof(struct keyscale_cfg) + j];
        g_keyscale[i].enabled = g_keyscale[i].enabled ? 1u : 0u;
        g_keyscale[i].source_ch &= 15u;
        g_keyscale[i].targets &= 0xFFu;
        g_keyscale[i].root %= 12u;
        g_keyscale[i].scale_mask &= 0x0FFFu;
        if (g_keyscale[i].scale_mask == 0x04ABu) g_keyscale[i].scale_mask = 0x05ABu;
        else if (g_keyscale[i].scale_mask == 0x09ADu) g_keyscale[i].scale_mask = 0x0AD5u;
        else if (g_keyscale[i].scale_mask == 0x0A95u) g_keyscale[i].scale_mask = 0x06B5u;
        for (j = 0; j < 8u; j++) {
            if (g_keyscale[i].transpose[j] < -48) g_keyscale[i].transpose[j] = -48;
            if (g_keyscale[i].transpose[j] > 48) g_keyscale[i].transpose[j] = 48;
        }
        g_ks_target_sel[i] = 0u;
        if (g_host && g_host->keyscale_set) g_host->keyscale_set(i, &g_keyscale[i]);
    }
    return 0;
}
