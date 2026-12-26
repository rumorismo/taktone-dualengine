/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Authentic ported machine-pages 1.12 UI descriptors, 11x7 menu icons, value formatters,
 * and custom OB-1 CM_DRAW knob graphics for all 12 CPU 2 synth machines:
 *   7:  SOPHIE   (metallic percussion)
 *   20..26, 28: MNM (8 Monomachine engines with full digimono.c formatters + icons)
 *   27: MACRO    (Plaits 8-engine macro oscillator)
 *   29: DH-101   (Roland SH-101 2-page synth + ladder VCF)
 *   69: OB-1     (Oberheim OB-1 2-page 15-knob dual-VCO with custom CM_DRAW graphics) */
#pragma GCC optimize("Os", "no-tree-loop-distribute-patterns")
#include <stdint.h>
#include "digitakt-mk1/core3.h"

#define P_BR 134

/* ---- shared tiny text helpers ------------------------------------------ */
static char *put_s(char *o, const char *s)
{
    while ((*o = *s++)) o++;
    return o;
}

static char *put_u(char *o, uint32_t n)
{
    char d[10];
    int i = 0;
    do { d[i++] = (char)('0' + n % 10u); n /= 10u; } while (n);
    while (i) *o++ = d[--i];
    *o = 0;
    return o;
}

/* ---- 11x7 Bitmap icons (same format as stock Digitakt machine menu) ---- */
struct rack_bmp {
    const void *vt;
    int32_t w, h, one;
    const uint32_t *px, *mask;
    int32_t zero;
};

static const uint32_t icon_mask[11] = {
    0xfe000000u, 0xfe000000u, 0xfe000000u, 0xfe000000u, 0xfe000000u, 0xfe000000u,
    0xfe000000u, 0xfe000000u, 0xfe000000u, 0xfe000000u, 0xfe000000u
};
static const uint32_t px_sophie[11] = {
    0x10000000u, 0x38000000u, 0x54000000u, 0xfe000000u, 0x54000000u, 0x38000000u,
    0x54000000u, 0xfe000000u, 0x54000000u, 0x38000000u, 0x10000000u
};
static const uint32_t px_sin[11] = {
    0x10000000u, 0x08000000u, 0x04000000u, 0x04000000u, 0x08000000u, 0x10000000u,
    0x20000000u, 0x40000000u, 0x40000000u, 0x20000000u, 0x10000000u
};
static const uint32_t px_nois[11] = {
    0x10000000u, 0x7c000000u, 0x10000000u, 0x38000000u, 0x00000000u, 0xfe000000u,
    0x20000000u, 0x70000000u, 0x00000000u, 0x3c000000u, 0x10000000u
};
static const uint32_t px_saw[11] = {
    0x40000000u, 0x20000000u, 0x10000000u, 0x08000000u, 0x7c000000u, 0x40000000u,
    0x20000000u, 0x10000000u, 0x08000000u, 0x7c000000u, 0x40000000u
};
static const uint32_t px_puls[11] = {
    0x40000000u, 0x7c000000u, 0x04000000u, 0x7c000000u, 0x40000000u, 0x40000000u,
    0x40000000u, 0x7c000000u, 0x04000000u, 0x7c000000u, 0x40000000u
};
static const uint32_t px_ens[11] = {
    0x10000000u, 0x08000000u, 0x84000000u, 0x5e000000u, 0xe0000000u, 0x10000000u,
    0x08000000u, 0x84000000u, 0x5e000000u, 0xe0000000u, 0x00000000u
};
static const uint32_t px_vo[11] = {
    0x10000000u, 0x28000000u, 0x44000000u, 0x54000000u, 0x54000000u, 0x54000000u,
    0x54000000u, 0x54000000u, 0x44000000u, 0x28000000u, 0x10000000u
};
static const uint32_t px_psin[11] = {
    0x08000000u, 0x04000000u, 0x04000000u, 0x08000000u, 0x10000000u, 0x20000000u,
    0x40000000u, 0x00000000u, 0x44000000u, 0x54000000u, 0x7c000000u
};
static const uint32_t px_chrd[11] = {
    0x00000000u, 0x60000000u, 0x60000000u, 0x00000000u, 0x18000000u, 0x18000000u,
    0x00000000u, 0x0c000000u, 0x0c000000u, 0x00000000u, 0x00000000u
};
static const uint32_t px_macr[11] = {
    0x20000000u, 0x10000000u, 0x08000000u, 0x10000000u, 0x20000000u, 0x40000000u,
    0x20000000u, 0x10000000u, 0x08000000u, 0x10000000u, 0x20000000u
};
static const uint32_t px_101[11] = {
    0x84000000u, 0xfe000000u, 0x80000000u, 0x00000000u, 0x7c000000u, 0x82000000u,
    0x7c000000u, 0x00000000u, 0x84000000u, 0xfe000000u, 0x80000000u
};
static const uint32_t px_ob1[11] = {
    0x80000000u, 0x40000000u, 0x20000000u, 0x10000000u, 0x08000000u, 0x04000000u,
    0xfe000000u, 0x40000000u, 0x20000000u, 0x10000000u, 0x08000000u
};
static const uint32_t px_string[11] = {
    0x7c000000u, 0x82000000u, 0x10000000u, 0x28000000u, 0x44000000u, 0x28000000u,
    0x44000000u, 0x28000000u, 0x10000000u, 0x82000000u, 0x7c000000u
};
static const uint32_t px_dtfm[11] = {
    0xe0000000u, 0xa0000000u, 0xe0000000u, 0x10000000u, 0x0e000000u, 0x0a000000u,
    0x0e000000u, 0x10000000u, 0xe0000000u, 0xa0000000u, 0xe0000000u
};
static const uint32_t px_dwav[11] = {
    0x04000000u, 0x08000000u, 0x78000000u, 0x44000000u, 0x02000000u, 0x1c000000u,
    0x20000000u, 0x44000000u, 0x78000000u, 0x08000000u, 0x04000000u
};
static const uint32_t px_zibn[11] = {
    0x08000000u, 0x10000000u, 0x20000000u, 0x78000000u, 0x10000000u, 0x20000000u,
    0x7c000000u, 0x08000000u, 0x10000000u, 0x20000000u, 0x00000000u
};
static const uint32_t px_undr[11] = {
    0x10000000u, 0x10000000u, 0x7c000000u, 0x00000000u, 0x38000000u, 0x38000000u,
    0x00000000u, 0x6c000000u, 0x6c000000u, 0x00000000u, 0xfe000000u
};
static const uint32_t px_vlns[11] = {
    0x10000000u, 0x28000000u, 0x44000000u, 0x28000000u, 0x10000000u, 0x44000000u,
    0x28000000u, 0x10000000u, 0x28000000u, 0x44000000u, 0x28000000u
};
static const uint32_t px_lyra[11] = {
    0x70000000u, 0x88000000u, 0xfe000000u, 0x82000000u, 0xfe000000u, 0x82000000u,
    0xfe000000u, 0x82000000u, 0xfe000000u, 0x88000000u, 0x70000000u
};

#define DEF_ICON(nm, px) static const struct rack_bmp nm = { fw_bitmap_vt, 11, 7, 1, (px), icon_mask, 0 }
DEF_ICON(ic_sophie, px_sophie);
DEF_ICON(ic_sin,    px_sin);
DEF_ICON(ic_nois,   px_nois);
DEF_ICON(ic_saw,    px_saw);
DEF_ICON(ic_puls,   px_puls);
DEF_ICON(ic_ens,    px_ens);
DEF_ICON(ic_vo,     px_vo);
DEF_ICON(ic_psin,   px_psin);
DEF_ICON(ic_chrd,   px_chrd);
DEF_ICON(ic_macr,   px_macr);
DEF_ICON(ic_101,    px_101);
DEF_ICON(ic_ob1,    px_ob1);
DEF_ICON(ic_string, px_string);
DEF_ICON(ic_dtfm,   px_dtfm);
DEF_ICON(ic_dwav,   px_dwav);
DEF_ICON(ic_zibn,   px_zibn);
DEF_ICON(ic_undr,   px_undr);
DEF_ICON(ic_vlns,   px_vlns);
DEF_ICON(ic_lyra,   px_lyra);

/* ---- Shared knob macros (336-byte cm_ui for 1-page machines!) ---------- */
#define K_HIDE()           { .flags = CM_HIDDEN }
#define K_HIDE_D()         { .flags = CM_HIDDEN | CM_NOT_SAMPLE }
#define K_U7(sn, ln, d, fn, flg) \
    { .name = (sn), .lname = (ln), .look = P_BR, .flags = (uint8_t)(CM_RANGE | CM_DEFAULT | (flg)), \
      .min = 0, .max = 0x7f00, .def = (int32_t)(d) << 8, .fmt = (fn) }

/* ---- 1. SOPHIE formatters & UI (ID 7) ---------------------------------- */
static int32_t fmt_sophie_model(char *buf, int32_t val, int32_t ctx, int32_t m)
{
    static const char *const nm[4] = { "FUSE", "BOOM", "PIPE", "SHARD" };
    (void)ctx; (void)m;
    put_s(buf, nm[(((uint32_t)val >> 8) & 31u) >> 3]);
    return 1;
}

static int32_t fmt_bip64(char *buf, int32_t val, int32_t ctx, int32_t m)
{
    int32_t n = (int32_t)(((uint32_t)val >> 8) & 127u) - 64;
    char *o = buf;
    (void)ctx; (void)m;
    if (n > 0) *o++ = '+';
    else if (n < 0) { *o++ = '-'; n = -n; }
    put_u(o, (uint32_t)n);
    return 1;
}

static const struct cm_ui ui_sophie = {
    .abi = cm_ui_v3, .page_from = 3, .group = "SOPH",
    .knob = {
        [1] = { .name = "MODL", .lname = "Model", .look = P_BR, .flags = CM_RANGE | CM_DEFAULT,
                .min = 0, .max = 0x1f00, .def = 0, .fmt = fmt_sophie_model },
        [2] = K_U7("FOLD", "Wavefold", 0,  0, 0),
        [3] = K_HIDE_D(),
        [4] = K_U7("SWP",  "Sweep",    64, fmt_bip64, 0),
        [5] = K_U7("METL", "Metal",    40, 0, 0),
        [6] = K_U7("FBK",  "Feedback", 32, 0, 0),
        [7] = K_U7("COLR", "Color",    64, 0, 0),
    }
};
const struct cm_machine mach_sophie = { 7, "SOPHIE", "SOPH", &ic_sophie, 3, 7, CM_UI_TAG, &ui_sophie };

/* ---- 2..9. Authentic MNM / Digi Mono formatters & UIs (IDs 20..26, 28) - */
enum {
    FM_NUM, FM_VOICES, FM_SEMI, FM_PW, FM_PWENS, FM_VOWEL, FM_CONS,
    FM_MS, FM_PCT, FM_BIPST, FM_BIPOFF, FM_CHORD, FM_INV, FM_SPRD, FM_CHWAVE
};

static const char *const mnm_chord_nm[24] = {
    "MAJ", "MIN", "SUS2", "SUS4", "DIM", "AUG",
    "MAJ6", "MIN6", "MAJ7", "MIN7", "DOM7", "MMAJ7",
    "M7B5", "DIM7", "7SUS4", "ADD9", "MADD9", "MAJ9",
    "MIN9", "DOM9", "QUART", "FIFTH", "OCT", "UNI"
};
static const char *const mnm_inv_nm[4]   = { "ROOT", "1ST", "2ND", "3RD" };
static const char *const mnm_sprd_nm[4]  = { "CLOSE", "OPEN", "WIDE", "XWIDE" };
static const char *const mnm_vowel_nm[10]= { "OO", "U", "AW", "AH", "UH", "AE", "EH", "IH", "EE", "ER" };
static const char *const mnm_cons_nm[8]  = { "-", "S", "SH", "F", "H", "T", "K", "P" };

/* Format table indexed by [mid - 20][knob 1..7] */
static const uint8_t mnm_fmt_tab[9][7] = {
    { FM_NUM,   FM_NUM,   FM_NUM,   FM_NUM,    FM_NUM,    FM_NUM,  FM_NUM },  /* 20 SIN */
    { FM_NUM,   FM_NUM,   FM_NUM,   FM_NUM,    FM_NUM,    FM_NUM,  FM_NUM },  /* 21 NOIS */
    { FM_NUM,   FM_NUM,   FM_NUM,   FM_VOICES, FM_PCT,    FM_NUM,  FM_NUM },  /* 22 SAW */
    { FM_NUM,   FM_NUM,   FM_NUM,   FM_NUM,    FM_PW,     FM_NUM,  FM_NUM },  /* 23 PULS */
    { FM_SEMI,  FM_SEMI,  FM_PWENS, FM_SEMI,   FM_PCT,    FM_NUM,  FM_NUM },  /* 24 ENS */
    { FM_VOWEL, FM_VOWEL, FM_NUM,   FM_NUM,    FM_CONS,   FM_MS,   FM_NUM },  /* 25 VO */
    { FM_SEMI,  FM_SEMI,  FM_SEMI,  FM_BIPST,  FM_BIPOFF, FM_NUM,  FM_NUM },  /* 26 PSIN */
    { FM_NUM,   FM_NUM,   FM_NUM,   FM_NUM,    FM_NUM,    FM_NUM,  FM_NUM },  /* 27 (MACRO) */
    { FM_CHORD, FM_INV,   FM_PWENS, FM_SPRD,   FM_CHWAVE, FM_NUM,  FM_NUM },  /* 28 CHRD */
};

static int32_t mnm_fmt_k(int k1, char *buf, int32_t val, int32_t m)
{
    int idx = (int)m - 20;
    int v = (int)((val >> 8) & 127);
    char *o = buf;
    if (idx < 0 || idx > 8) return 0;
    switch (mnm_fmt_tab[idx][k1 - 1]) {
    case FM_VOICES:
        o = put_u(o, v < 43 ? 1u : v < 86 ? 2u : 3u);
        put_s(o, v < 43 ? " SAW" : " SAWS");
        break;
    case FM_SEMI: {
        int s = v - 63;
        if (s < -36) s = -36; else if (s > 36) s = 36;
        if (s > 0) *o++ = '+'; else if (s < 0) { *o++ = '-'; s = -s; }
        put_s(put_u(o, (uint32_t)s), "st");
        break;
    }
    case FM_PWENS:
        v = 64 + (v >> 1);
        /* fall through */
    case FM_PW:
        put_s(put_u(o, (uint32_t)((50 * 131 + (v - 64) * 100 + 65) / 131)), "%");
        break;
    case FM_VOWEL:
        put_s(o, mnm_vowel_nm[(v * 18 + 127) / 254]);
        break;
    case FM_CONS:
        put_s(o, mnm_cons_nm[v >> 4]);
        break;
    case FM_CHORD:
        put_s(o, mnm_chord_nm[(v * 24) >> 7]);
        break;
    case FM_INV:
        put_s(o, mnm_inv_nm[v >> 5]);
        break;
    case FM_SPRD:
        put_s(o, mnm_sprd_nm[v >> 5]);
        break;
    case FM_CHWAVE:
        if (v < 16) put_s(o, "SINE");
        else        put_s(put_u(o, (uint32_t)(((v - 16) * 100 + 55) / 111)), "%");
        break;
    case FM_MS:
        put_s(put_u(o, (uint32_t)((96 + ((v * v * 1188) >> 10)) / 48)), "ms");
        break;
    case FM_BIPST:
    case FM_BIPOFF: {
        int s = v - 64;
        if (s == 0 && mnm_fmt_tab[idx][k1 - 1] == FM_BIPOFF) { put_s(o, "OFF"); break; }
        if (s > 0) *o++ = '+'; else if (s < 0) { *o++ = '-'; s = -s; }
        o = put_u(o, (uint32_t)s);
        if (mnm_fmt_tab[idx][k1 - 1] == FM_BIPST) put_s(o, "st");
        break;
    }
    case FM_PCT:
        put_s(put_u(o, (uint32_t)((v * 100 + 63) / 127)), "%");
        break;
    default:
        put_u(o, (uint32_t)v);
        break;
    }
    return 1;
}

#define DEF_MNM_FMT(k) static int32_t mnm_f##k(char *b, int32_t v, int32_t c, int32_t m) { (void)c; return mnm_fmt_k(k, b, v, m); }
DEF_MNM_FMT(1) DEF_MNM_FMT(2) DEF_MNM_FMT(3) DEF_MNM_FMT(4) DEF_MNM_FMT(5) DEF_MNM_FMT(6) DEF_MNM_FMT(7)

static const struct cm_ui ui_msin = {
    .abi = cm_ui_v3, .page_from = 3, .group = "MSIN",
    .knob = { [1]=K_HIDE(), [2]=K_HIDE(), [3]=K_HIDE_D(), [4]=K_HIDE(), [5]=K_HIDE(), [6]=K_HIDE(), [7]=K_HIDE() }
};
const struct cm_machine mach_msin = { 20, "MONO SIN", "MSIN", &ic_sin, 3, 20, CM_UI_TAG, &ui_msin };

static const struct cm_ui ui_mnoi = {
    .abi = cm_ui_v3, .page_from = 3, .group = "MNOI",
    .knob = {
        [1] = K_U7("ST",   "Sample Hold Rate", 0, mnm_f1, 0),
        [2] = K_U7("RED",  "Red Noise",        0, mnm_f2, 0),
        [3] = K_HIDE_D(),
        [4] = K_U7("STON", "Tuned Noise",      0, mnm_f4, 0),
        [5] = K_HIDE(), [6] = K_HIDE(), [7] = K_HIDE()
    }
};
const struct cm_machine mach_mnoi = { 21, "MONO NOISE", "MNOI", &ic_nois, 3, 21, CM_UI_TAG, &ui_mnoi };

static const struct cm_ui ui_msaw = {
    .abi = cm_ui_v3, .page_from = 3, .group = "MSAW",
    .knob = {
        [1] = K_U7("UNIL", "Unison Level",   0,  mnm_f1, 0),
        [2] = K_U7("UNIW", "Unison Detune",  40, mnm_f2, 0),
        [3] = K_HIDE_D(),
        [4] = K_U7("UNIX", "Unison Voices",  0,  mnm_f4, 0),
        [5] = K_U7("SUBX", "Sub Shape",      0,  mnm_f5, 0),
        [6] = K_U7("SUB1", "Sub 1 Oct Lev",  0,  mnm_f6, 0),
        [7] = K_U7("SUB2", "Sub 2 Oct Lev",  0,  mnm_f7, 0)
    }
};
const struct cm_machine mach_msaw = { 22, "MONO SAW", "MSAW", &ic_saw, 3, 22, CM_UI_TAG, &ui_msaw };

static const struct cm_ui ui_mpls = {
    .abi = cm_ui_v3, .page_from = 3, .group = "MPLS",
    .knob = {
        [1] = K_U7("UNIL", "Unison Level",  0,  mnm_f1, 0),
        [2] = K_U7("UNIW", "Unison Detune", 40, mnm_f2, 0),
        [3] = K_U7("SUB2", "Sub 2 Oct Lev", 0,  mnm_f3, CM_NOT_SAMPLE),
        [4] = K_U7("SUB1", "Sub 1 Oct Lev", 0,  mnm_f4, 0),
        [5] = K_U7("PW",   "Pulse Width",   64, mnm_f5, 0),
        [6] = K_U7("PWAD", "PWM Depth",     0,  mnm_f6, 0),
        [7] = K_U7("PWRS", "PWM Rate",      40, mnm_f7, 0)
    }
};
const struct cm_machine mach_mpls = { 23, "MONO PULSE", "MPLS", &ic_puls, 3, 23, CM_UI_TAG, &ui_mpls };

static const struct cm_ui ui_mens = {
    .abi = cm_ui_v3, .page_from = 3, .group = "MENS",
    .knob = {
        [1] = K_U7("PCH2", "Pitch Osc 2",  63,  mnm_f1, 0),
        [2] = K_U7("PCH3", "Pitch Osc 3",  63,  mnm_f2, 0),
        [3] = K_U7("PW",   "Pulse Width",  0,   mnm_f3, CM_NOT_SAMPLE),
        [4] = K_U7("PCH4", "Pitch Osc 4",  63,  mnm_f4, 0),
        [5] = K_U7("WAVE", "Saw-Pulse",    0,   mnm_f5, 0),
        [6] = K_U7("CHRL", "Chorus Level", 0,   mnm_f6, 0),
        [7] = K_U7("CHRW", "Chorus Width", 127, mnm_f7, 0)
    }
};
const struct cm_machine mach_mens = { 24, "MONO ENS", "MENS", &ic_ens, 3, 24, CM_UI_TAG, &ui_mens };

static const struct cm_ui ui_mvo = {
    .abi = cm_ui_v3, .page_from = 3, .group = "MVO",
    .knob = {
        [1] = K_U7("VOC1", "Vowel 1",      43,  mnm_f1, 0),
        [2] = K_U7("VOC2", "Vowel 2",      113, mnm_f2, 0),
        [3] = K_U7("VOIC", "Breath",       0,   mnm_f3, CM_NOT_SAMPLE),
        [4] = K_U7("V-SW", "Vowel Glide",  64,  mnm_f4, 0),
        [5] = K_U7("CONS", "Consonant",    0,   mnm_f5, 0),
        [6] = K_U7("CLEN", "Cons. Length", 40,  mnm_f6, 0),
        [7] = K_U7("CVOL", "Cons. Level",  100, mnm_f7, 0)
    }
};
const struct cm_machine mach_mvo = { 25, "MONO VO", "MVO", &ic_vo, 3, 25, CM_UI_TAG, &ui_mvo };

static const struct cm_ui ui_psin = {
    .abi = cm_ui_v3, .page_from = 3, .group = "PSIN",
    .knob = {
        [1] = K_U7("NOT1", "Note 1",    63, mnm_f1, 0),
        [2] = K_U7("NOT2", "Note 2",    63, mnm_f2, 0),
        [3] = K_U7("NOT3", "Note 3",    63, mnm_f3, CM_NOT_SAMPLE),
        [4] = K_U7("EDEP", "Env Depth", 64, mnm_f4, 0),
        [5] = K_U7("ESPD", "Env Speed", 64, mnm_f5, 0),
        [6] = K_HIDE(), [7] = K_HIDE()
    }
};
const struct cm_machine mach_psin = { 26, "POLY SIN", "PSIN", &ic_psin, 3, 26, CM_UI_TAG, &ui_psin };

static const struct cm_ui ui_chrd = {
    .abi = cm_ui_v3, .page_from = 3, .group = "CHRD",
    .knob = {
        [1] = K_U7("TYPE", "Chord Type",      0,   mnm_f1, 0),
        [2] = K_U7("INV",  "Inversion",       0,   mnm_f2, 0),
        [3] = K_U7("PW",   "Pulse Width",     0,   mnm_f3, CM_NOT_SAMPLE),
        [4] = K_U7("SPRD", "Spread",          0,   mnm_f4, 0),
        [5] = K_U7("WAVE", "Sine-Saw-Pulse",  16,  mnm_f5, 0),
        [6] = K_U7("CHRL", "Chorus Level",    0,   mnm_f6, 0),
        [7] = K_U7("CHRW", "Chorus Width",    127, mnm_f7, 0)
    }
};
const struct cm_machine mach_chrd = { 28, "CHORDS", "CHRD", &ic_chrd, 3, 28, CM_UI_TAG, &ui_chrd };

/* ---- 10. MACRO (ID 27, Plaits 8-engine Macro Oscillator) --------------- */
static int32_t fmt_macro_eng(char *buf, int32_t val, int32_t ctx, int32_t m)
{
    static const char *const nm[8] = { "WSHP", "2OPFM", "NOISE", "PRTCL", "BDRUM", "SNARE", "HIHAT", "GRAIN" };
    int idx = ((val >> 8) & 127) >> 3;
    (void)ctx; (void)m;
    if (idx > 7) idx = 7;
    put_s(buf, nm[idx]);
    return 1;
}

static const struct cm_ui ui_macro = {
    .abi = cm_ui_v3, .page_from = 3, .group = "MACR",
    .knob = {
        [1] = K_U7("ENGN", "Engine",    0,  fmt_macro_eng, 0),
        [2] = K_U7("HARM", "Harmonics", 64, 0, 0),
        [3] = K_U7("TIMB", "Timbre",    64, 0, CM_NOT_SAMPLE),
        [4] = K_U7("MORP", "Morph",     64, 0, 0),
        [5] = K_HIDE(), [6] = K_HIDE(), [7] = K_HIDE()
    }
};
const struct cm_machine mach_macro = { 27, "MACRO", "MACR", &ic_macr, 3, 27, CM_UI_TAG, &ui_macro };

/* ---- 11. DH-101 (ID 29, 2-page Roland SH-101 + ladder VCF) ------------- */
static int32_t fmt_101_rng(char *b, int32_t v, int32_t c, int32_t m)
{
    static const char *const r[4] = { "16'", "8'", "4'", "2'" };
    (void)c; (void)m;
    put_s(b, r[((v >> 8) & 127) >> 5]);
    return 1;
}
static int32_t fmt_101_pwm(char *b, int32_t v, int32_t c, int32_t m)
{
    int x = (v >> 8) & 127;
    (void)c; (void)m;
    if (x < 10)      put_s(b, "MAN");
    else if (x < 69) put_u(put_s(b, "LFO "), (uint32_t)(x - 9));
    else             put_u(put_s(b, "ENV "), (uint32_t)(x - 68));
    return 1;
}
static int32_t fmt_101_sub(char *b, int32_t v, int32_t c, int32_t m)
{
    int x = (v >> 8) & 127;
    (void)c; (void)m;
    if (x < 43)      put_u(put_s(b, "-1 "),  (uint32_t)((x * 127) / 42));
    else if (x < 86) put_u(put_s(b, "-2 "),  (uint32_t)(((x - 43) * 127) / 42));
    else             put_u(put_s(b, "-2P "), (uint32_t)(((x - 86) * 127) / 41));
    return 1;
}
static int32_t fmt_101_offnum(char *b, int32_t v, int32_t c, int32_t m)
{
    int x = (v >> 8) & 127;
    (void)c; (void)m;
    if (x) put_u(b, (uint32_t)x); else put_s(b, "OFF");
    return 1;
}
static int32_t fmt_101_kyb(char *b, int32_t v, int32_t c, int32_t m)
{
    int x = (v >> 8) & 127;
    (void)c; (void)m;
    if (x) put_s(put_u(b, (uint32_t)((x * 100 + 63) / 127)), "%"); else put_s(b, "OFF");
    return 1;
}

static const struct cm_src_page pg_101[2] = {
    { "DH-101 1/2", { 0, 1, 2, 3, 4, 5, 6, 7 }, 0, { 0, 0, 0 } },
    { "DH-101 2/2", { 8, 9, 10, 11, 59, 12, 13, 14 }, CM_SRC_STOCK(4), { 0, 0, 0 } }
};
static const struct cm_ui32 ui_101 = {
    .base = {
        .abi = cm_ui_v32, .page_from = 3, .group = "101",
        .knob = {
            [1] = K_U7("RNGE", "Range",       32,  fmt_101_rng, 0),
            [2] = K_U7("SAW",  "Saw Level",   100, 0, 0),
            [3] = K_U7("NOIS", "Noise Level", 0,   0, CM_NOT_SAMPLE),
            [4] = K_U7("PULS", "Pulse Level", 0,   0, 0),
            [5] = K_U7("PW",   "Pulse Width", 0,   0, 0),
            [6] = K_U7("PWM",  "PWM Source",  0,   fmt_101_pwm, 0),
            [7] = K_U7("SUB",  "Sub Osc",     0,   fmt_101_sub, 0),
        }
    },
    .extra = {
        K_U7("PORT", "Portamento",      0,   fmt_101_offnum, 0),
        K_U7("FREQ", "Filter Freq",     127, 0, 0),
        K_U7("RESO", "Filter Reso",     0,   0, 0),
        K_U7("ENV",  "Env Depth",       0,   0, 0),
        K_U7("KYB",  "Keyboard Follow", 0,   fmt_101_kyb, 0),
        K_U7("VIB",  "Vibrato",         0,   0, 0),
        K_U7("RATE", "LFO Rate",        85,  0, 0),
    },
    .page_count = 2, .pages = pg_101
};
const struct cm_machine mach_101 = { 29, "DH-101", "101", &ic_101, 3, 29, CM_UI_TAG, &ui_101.base };

/* ---- 12. OB-1 (ID 69, authentic 15-knob 2-page UI + CM_DRAW graphics) -- */
#define OB_PX 17
#define OB_BIT(c) (1u << (OB_PX - 1 - (c)))
#define ZONE_AT(s, n) (((s) * 128 + 64) / (n))

static int32_t ob_zone(int32_t value, int32_t n)
{
    int32_t v = value >> 8;
    return (v < 0 ? 0 : v > 127 ? 127 : v) * n >> 7;
}
static int32_t ob_fine(int32_t value)
{
    int32_t v = (value < 0 ? 0 : value > 0x7f00 ? 0x7f00 : value) - 0x4000;
    return v <= 0 ? v * 2 : v * 128 / 63;
}
static int32_t ob_frq_txt(char *b, int32_t v, int32_t c, int32_t m)
{
    int32_t s = (v >> 8);
    char *o = b;
    (void)c; (void)m;
    if (s < 0) s = 0; else if (s > 63) s = 63;
    s -= 32;
    *o++ = s < 0 ? '-' : '+';
    if (s < 0) s = -s;
    put_u(o, (uint32_t)s);
    return 1;
}
static int32_t ob_fin_txt(char *b, int32_t v, int32_t c, int32_t m)
{
    int32_t cents = ob_fine(v), n = 1;
    int32_t x = (cents * 1000 + (cents < 0 ? -32768 : 32768)) / 65536;
    (void)c; (void)m;
    b[0] = x < 0 ? '-' : '+';
    if (x < 0) x = -x;
    if (x >= 100) b[n++] = (char)('0' + x / 100);
    b[n++] = (char)('0' + (x / 10) % 10);
    b[n++] = '.';
    b[n++] = (char)('0' + x % 10);
    b[n] = 0;
    return 1;
}
static int32_t ob_typ_txt(char *b, int32_t v, int32_t c, int32_t m)
{
    (void)c; (void)m;
    put_s(b, v >= 0x80 ? "PULS" : "SAW");
    return 1;
}
static int32_t ob_sw_txt(char *b, int32_t v, int32_t c, int32_t m)
{
    (void)c; (void)m;
    put_s(b, ob_zone(v, 2) ? "ON" : "OFF");
    return 1;
}
static int32_t ob_lvl_txt(char *b, int32_t v, int32_t c, int32_t m)
{
    static const char *const w[3] = { "OFF", "-3DB", "ON" };
    (void)c; (void)m;
    put_s(b, w[ob_zone(v, 3)]);
    return 1;
}

static int32_t ob_draw_rows(void *bmp, int32_t x, int32_t y, const uint32_t *rows)
{
    int32_t r, c, c0;
    fw_fillrect(bmp, x + 1, y, x + OB_PX, y + OB_PX - 1, 0);
    for (r = 0; r < OB_PX; r++) {
        for (c = 0; c < OB_PX; ) {
            if (!((rows[r] >> (OB_PX - 1 - c)) & 1u)) { c++; continue; }
            for (c0 = c; c < OB_PX && ((rows[r] >> (OB_PX - 1 - c)) & 1u); c++) ;
            fw_fillrect(bmp, x + 1 + c0, y + OB_PX - 1 - r, x + c, y + OB_PX - 1 - r, 1);
        }
    }
    return 1;
}

static void ob_vline(uint32_t *rows, int c, int r0, int r1)
{
    int r;
    if (r0 > r1) { r = r0; r0 = r1; r1 = r; }
    for (r = r0; r <= r1; r++) rows[r] |= OB_BIT(c);
}

static void ob_mk_wave(int is_pulse, int pos, uint32_t *rows)
{
    int32_t v[OB_PX], lo = 32767, hi = -32768;
    int c, r, prev = 0;
    int32_t g = -32768 + pos * 1040; /* -32768 (tri) .. +32768 (saw) */
    int32_t pw = 4400 + pos * 450;   /* narrow pulse .. 50% square (Q16) */
    if (g > 32767) g = 32767;
    if (pw > 32768) pw = 32768;
    for (c = 0; c < OB_PX; c++) {
        int32_t p = (c <= 8 ? c : (c - 9)) << 13;
        if (is_pulse) {
            v[c] = (p < pw && p < 65536) ? 32767 : -32768;
        } else {
            int32_t s = p - 32768;
            v[c] = s > 0 ? s : (g * s) >> 15;
        }
        if (v[c] < lo) lo = v[c];
        if (v[c] > hi) hi = v[c];
    }
    for (r = 0; r < OB_PX; r++) rows[r] = 0;
    for (c = 0; c < OB_PX; c++) {
        r = hi > lo ? 14 - (int)(((v[c] - lo) * 13 + (hi - lo) / 2) / (hi - lo)) : 8;
        ob_vline(rows, c, c ? prev : r, r);
        prev = r;
    }
}

static int32_t ob_draw_frq(void *bmp, int32_t x, int32_t y, int32_t val, int32_t flg)
{
    uint32_t rows[OB_PX];
    int32_t f = val >> 8, st, px, c, k;
    (void)flg;
    if (f < 0) f = 0; else if (f > 63) f = 63;
    st = f - 32;
    px = 8 + (st * 8 + (st < 0 ? -16 : 16)) / 32;
    if (px < 0) px = 0; else if (px > 16) px = 16;
    for (c = 0; c < OB_PX; c++) rows[c] = 0;
    rows[8] = OB_BIT(0) * 2u - 1u;
    for (k = -24; k <= 24; k += 12) { c = 8 + k / 4; rows[7] |= OB_BIT(c); rows[9] |= OB_BIT(c); }
    for (c = px < 8 ? px : 8; c <= (px > 8 ? px : 8); c++) ob_vline(rows, c, 6, 10);
    ob_vline(rows, 8, 5, 11);
    ob_vline(rows, px, 3, 13);
    return ob_draw_rows(bmp, x, y, rows);
}

static int32_t ob_draw_typ(void *bmp, int32_t x, int32_t y, int32_t val, int32_t flg)
{
    uint32_t rows[OB_PX];
    (void)flg;
    ob_mk_wave(val >= 0x80, 63, rows);
    return ob_draw_rows(bmp, x, y, rows);
}

static int32_t ob_draw_w1(void *bmp, int32_t x, int32_t y, int32_t val, int32_t flg)
{
    uint32_t rows[OB_PX];
    int32_t typ = cm_src_shown(2);
    int pos = (val >> 8);
    (void)flg;
    if (pos < 0) pos = 0; else if (pos > 63) pos = 63;
    ob_mk_wave(typ != CM_NO_VALUE && typ >= 0x80, pos, rows);
    return ob_draw_rows(bmp, x, y, rows);
}

static int32_t ob_draw_w2(void *bmp, int32_t x, int32_t y, int32_t val, int32_t flg)
{
    uint32_t rows[OB_PX];
    int32_t typ = cm_src_shown(6);
    int pos = (val >> 8);
    (void)flg;
    if (pos < 0) pos = 0; else if (pos > 63) pos = 63;
    ob_mk_wave(typ != CM_NO_VALUE && typ >= 0x80, pos, rows);
    return ob_draw_rows(bmp, x, y, rows);
}

static int32_t ob_draw_lvl(void *bmp, int32_t x, int32_t y, int32_t val, int32_t flg)
{
    uint32_t rows[OB_PX];
    int r, top = 12 - 6 * ob_zone(val, 3);
    (void)flg;
    for (r = 0; r < OB_PX; r++) rows[r] = (r == 0 || r == 16) ? 0x00fe0u : 0x00820u;
    for (r = top; r < top + 5; r++) rows[r] |= 0x01ff0u;
    rows[top + 2] &= ~0x00fe0u;
    rows[2] |= 7u; rows[8] |= 7u; rows[14] |= 7u;
    return ob_draw_rows(bmp, x, y, rows);
}

static const uint32_t ob_mod_px[3][OB_PX] = {
    {0,0,0,0,0,0,0x08006,0x18001,0x08002,0x08004,0x1c007,0,0,0,0,0,0},
    {0,0,0x00040,0x00020,0x01ff0,0x00020,0x08046,0x18001,0x08002,0x08004,0x1c007,0,0,0,0,0,0},
    {0,0,0,0,0,0,0x08006,0x18001,0x08002,0x08004,0x1c407,0x00800,0x01ff0,0x00800,0x00400,0,0},
};
static int32_t ob_draw_sync(void *bmp, int32_t x, int32_t y, int32_t val, int32_t flg)
{
    (void)flg;
    return ob_draw_rows(bmp, x, y, ob_mod_px[ob_zone(val, 2) ? 1 : 0]);
}
static int32_t ob_draw_xmod(void *bmp, int32_t x, int32_t y, int32_t val, int32_t flg)
{
    (void)flg;
    return ob_draw_rows(bmp, x, y, ob_mod_px[ob_zone(val, 2) ? 2 : 0]);
}

#define OB_K(sn, ln, mx, df, fn, dr, flg) \
    { .name = (sn), .lname = (ln), .look = P_BR, .flags = (uint8_t)(CM_RANGE | CM_DEFAULT | (flg)), \
      .min = 0, .max = (mx) << 8, .def = (df) << 8, .fmt = (fn), .draw = (dr) }

static const struct cm_src_page pg_ob1[2] = {
    { "OB-1 OSC", { 0, 1, 2, 3, 4, 5, 6, 7 }, 0, { 0, 0, 0 } },
    { "OB-1 MIX", { 8, 9, 10, CM_SRC_BLANK, 11, 12, 13, 14 }, 0, { 0, 0, 0 } }
};
static const struct cm_ui32 ui_ob1 = {
    .base = {
        .abi = cm_ui_v32, .page_from = 3, .group = "OB-1",
        .knob = {
            OB_K("FRQ1", "VCO1 frequency", 63,  32, ob_frq_txt, ob_draw_frq, CM_DRAW),
            OB_K("FIN1", "VCO1 fine tune", 127, 64, ob_fin_txt, 0,           0),
            OB_K("TYP1", "VCO1 family",    1,   0,  ob_typ_txt, ob_draw_typ, CM_DRAW),
            OB_K("WAV1", "VCO1 shape",     63,  63, 0,          ob_draw_w1,  CM_NOT_SAMPLE | CM_DRAW),
            OB_K("FRQ2", "VCO2 frequency", 63,  32, ob_frq_txt, ob_draw_frq, CM_DRAW),
            OB_K("FIN2", "VCO2 fine tune", 127, 67, ob_fin_txt, 0,           0),
            OB_K("TYP2", "VCO2 family",    1,   0,  ob_typ_txt, ob_draw_typ, CM_DRAW),
            OB_K("WAV2", "VCO2 shape",     63,  63, 0,          ob_draw_w2,  CM_DRAW),
        }
    },
    .extra = {
        OB_K("FND1", "VCO1 fund level", 127, ZONE_AT(2, 3), ob_lvl_txt, ob_draw_lvl,  CM_DRAW),
        OB_K("OCT1", "VCO1 sub octave", 127, 0,             ob_lvl_txt, ob_draw_lvl,  CM_DRAW),
        OB_K("XMOD", "Cross mod",       127, 0,             ob_sw_txt,  ob_draw_xmod, CM_DRAW),
        OB_K("FND2", "VCO2 fund level", 127, ZONE_AT(1, 3), ob_lvl_txt, ob_draw_lvl,  CM_DRAW),
        OB_K("OCT2", "VCO2 sub octave", 127, 0,             ob_lvl_txt, ob_draw_lvl,  CM_DRAW),
        OB_K("SYNC", "VCO2 sync",       127, 0,             ob_sw_txt,  ob_draw_sync, CM_DRAW),
        OB_K("NOIS", "Noise level",     127, 0,             ob_lvl_txt, ob_draw_lvl,  CM_DRAW),
    },
    .page_count = 2, .pages = pg_ob1
};
const struct cm_machine mach_ob1 = { 69, "OB-1", "OB-1", &ic_ob1, 3, 69, CM_UI_TAG, &ui_ob1.base };

/* ---- 13. STRING (ID 8) ------------------------------------------------- */
static int32_t fmt_str_exc(char *buf, int32_t val, int32_t ctx, int32_t m)
{
    static const char *const nm[4] = { "BOW", "HIT", "NOIS", "PLCK" };
    (void)ctx; (void)m;
    put_s(buf, nm[ob_zone(val, 4)]);
    return 1;
}
static int32_t fmt_str_pos(char *buf, int32_t val, int32_t ctx, int32_t m)
{
    int32_t v = ((uint32_t)val >> 8) & 127u;
    (void)ctx; (void)m;
    if (!v) put_s(buf, "OFF");
    else put_u(buf, (uint32_t)(v > 64 ? 64 : v));
    return 1;
}
static int32_t fmt_str_tone(char *buf, int32_t val, int32_t ctx, int32_t m)
{
    (void)ctx; (void)m;
    put_u(buf, (uint32_t)ob_zone(val, 5));
    return 1;
}
static const struct cm_ui ui_string = {
    .abi = cm_ui_v3, .page_from = 3, .group = "STRG",
    .knob = {
        [1] = K_U7("EXC",  "Exciter",   96, fmt_str_exc,  0),
        [2] = K_U7("STIF", "Stiffness", 0,  0,            0),
        [3] = K_HIDE(),
        [4] = { .name = "POS",  .lname = "Pluck pos", .look = P_BR, .flags = CM_RANGE | CM_DEFAULT, .min = 0, .max = 0x4000, .def = 0x1000, .fmt = fmt_str_pos },
        [5] = { .name = "SOFT", .lname = "Softness",  .look = P_BR, .flags = CM_RANGE | CM_DEFAULT, .min = 0, .max = 0x3f00, .def = 0,      .fmt = 0 },
        [6] = K_U7("TONE", "Tone",      0,  fmt_str_tone, 0),
        [7] = K_U7("DCAY", "Decay",     100,0,            0),
    }
};
const struct cm_machine mach_string = { 8, "STRING", "STRG", &ic_string, 3, 8, CM_UI_TAG, &ui_string };

/* ---- 14. DT-FM (ID 9, 2-page direct 4-op FM) ---------------------------- */
static int32_t fmt_dtfm_algo(char *buf, int32_t val, int32_t ctx, int32_t m)
{
    char *o = buf;
    (void)ctx; (void)m;
    *o++ = 'A'; *o++ = 'L'; *o++ = 'G';
    *o++ = (char)('1' + ((((uint32_t)val >> 8) & 127u) >> 4));
    *o = 0;
    return 1;
}
static int32_t fmt_dtfm_rat(char *buf, int32_t val, int32_t ctx, int32_t m)
{
    static const uint16_t rc[32] = {
        25,50,71,75,100,125,141,150,173,200,224,250,283,300,314,350,
        400,424,450,500,550,600,700,800,900,1000,1100,1200,1300,1400,1500,1600
    };
    uint32_t c = rc[(((uint32_t)val >> 8) & 127u) >> 2];
    uint32_t wh = c / 100u, fr = c % 100u;
    char *o = put_u(buf, wh);
    (void)ctx; (void)m;
    if (fr) {
        *o++ = '.';
        if (fr % 10u == 0u) { *o++ = (char)('0' + fr / 10u); *o = 0; }
        else                { *o++ = (char)('0' + fr / 10u); *o++ = (char)('0' + fr % 10u); *o = 0; }
    }
    return 1;
}
static int32_t fmt_dtfm_dec(char *buf, int32_t val, int32_t ctx, int32_t m)
{
    uint32_t v = ((uint32_t)val >> 8) & 127u;
    (void)ctx; (void)m;
    if (v >= 127u) { put_s(buf, "HOLD"); return 1; }
    put_u(buf, v);
    return 1;
}
static const struct cm_src_page pg_dtfm[2] = {
    { "DT-FM 1/2", { 0, 1, 2, 3, 4, 5, 6, 7 }, 0, { 0, 0, 0 } },
    { "DT-FM 2/2", { 8, 9, 10, 11, 12, 13, 14, 7 }, 0, { 0, 0, 0 } }
};
static const struct cm_ui32 ui_dtfm = {
    .base = {
        .abi = cm_ui_v32, .page_from = 3, .group = "DTFM",
        .knob = {
            [1] = K_U7("ALGO", "Algorithm", 0,  fmt_dtfm_algo, 0),
            [2] = K_U7("R1",   "Op1 Ratio", 16, fmt_dtfm_rat,  0),
            [3] = K_U7("D1",   "Op1 Decay", 127,fmt_dtfm_dec,  0),
            [4] = K_U7("R2",   "Op2 Ratio", 16, fmt_dtfm_rat,  0),
            [5] = K_U7("L2",   "Op2 Level", 80, 0,             0),
            [6] = K_U7("D2",   "Op2 Decay", 90, fmt_dtfm_dec,  0),
            [7] = K_U7("CHAR", "Character", 32, 0,             0),
        }
    },
    .extra = {
        K_U7("R3",  "Op3 Ratio", 36, fmt_dtfm_rat, 0),
        K_U7("L3",  "Op3 Level", 40, 0,            0),
        K_U7("D3",  "Op3 Decay", 70, fmt_dtfm_dec, 0),
        K_U7("R4",  "Op4 Ratio", 16, fmt_dtfm_rat, 0),
        K_U7("L4",  "Op4 Level", 30, 0,            0),
        K_U7("D4",  "Op4 Decay", 60, fmt_dtfm_dec, 0),
        K_U7("ATK", "Op Attack", 0,  0,            0),
    },
    .page_count = 2, .pages = pg_dtfm
};
const struct cm_machine mach_dtfm = { 9, "DT-FM", "DTFM", &ic_dtfm, 3, 9, CM_UI_TAG, &ui_dtfm.base };

/* ---- 15. DIGIWAVE (ID 33) ---------------------------------------------- */
static const char *const dw_tbl_nm[26] = {
    "PWM","BILD","ODD","RSAW","RSQR","VOX","SYNC","PART","ORGN","FM1","FM2","FM3","FOLD",
    "PD","TRI","CHIM","BEL","NOIS","DIGI","GRIT","STEP","RING","JMX1","JMX2","JMX3","JMX4"
};
static int32_t fmt_dw_tab1(char *buf, int32_t val, int32_t ctx, int32_t m)
{
    int32_t i = (((uint32_t)val >> 8) & 127u) * 26 / 128;
    (void)ctx; (void)m;
    put_s(buf, dw_tbl_nm[i > 25 ? 25 : i]);
    return 1;
}
static int32_t fmt_dw_tab2(char *buf, int32_t val, int32_t ctx, int32_t m)
{
    int32_t v = ((uint32_t)val >> 8) & 127u;
    (void)ctx; (void)m;
    if (v < 5) { put_s(buf, "SAME"); return 1; }
    { int32_t i = (v - 5) * 26 / 123; put_s(buf, dw_tbl_nm[i > 25 ? 25 : i]); }
    return 1;
}
static int32_t fmt_dw_tun2(char *buf, int32_t val, int32_t ctx, int32_t m)
{
    int32_t s = (((int32_t)(((uint32_t)val >> 8) & 127u) - 64) * 24) / 63;
    char *o = buf;
    (void)ctx; (void)m;
    if (s > 0) *o++ = '+';
    else if (s < 0) { *o++ = '-'; s = -s; }
    put_u(o, (uint32_t)s);
    return 1;
}
static int32_t fmt_dw_bits(char *buf, int32_t val, int32_t ctx, int32_t m)
{
    int32_t v = ((uint32_t)val >> 8) & 127u;
    char *o;
    (void)ctx; (void)m;
    if (!v) { put_s(buf, "OFF"); return 1; }
    o = put_u(buf, (uint32_t)(12 - (v * 9) / 127));
    *o++ = 'b'; *o = 0;
    return 1;
}
static const struct cm_src_page pg_dwav[2] = {
    { "DIGIWAVE 1", { 0, 1, 2, 3, 4, 5, 6, 7 }, 0, { 0, 0, 0 } },
    { "DIGIWAVE 2", { 8, 9, 10, 11, 12, 13, 14, 7 }, 0, { 0, 0, 0 } }
};
static const struct cm_ui32 ui_dwav = {
    .base = {
        .abi = cm_ui_v32, .page_from = 3, .group = "DWAV",
        .knob = {
            [1] = K_U7("TABL", "Wavetable",     0,  fmt_dw_tab1, 0),
            [2] = K_U7("WAVE", "Wave position", 0,  0,           0),
            [3] = K_U7("ENV",  "Wave envelope", 64, fmt_bip64,   0),
            [4] = K_U7("DEC",  "Wave decay",    64, 0,           0),
            [5] = K_U7("STEP", "Step / smooth", 0,  0,           0),
            [6] = K_U7("BITS", "Bit crush",     0,  fmt_dw_bits, 0),
        }
    },
    .extra = {
        K_U7("TBL2", "Osc2 table",    0,  fmt_dw_tab2, 0),
        K_U7("OFS",  "Osc2 offset",   64, fmt_bip64,   0),
        K_U7("TUN2", "Osc2 tune",     64, fmt_dw_tun2, 0),
        K_U7("DET",  "Osc2 detune",   0,  0,           0),
        K_U7("MIX",  "Osc1/2 mix",    0,  0,           0),
        K_U7("SUB",  "Sub level",     0,  0,           0),
        K_U7("VIEW", "Table view",    0,  0,           0),
    },
    .page_count = 2, .pages = pg_dwav
};
const struct cm_machine mach_dwav = { 33, "DIGIWAVE", "DWAV", &ic_dwav, 3, 33, CM_UI_TAG, &ui_dwav.base };

/* ---- 16. ZIBENS (ID 34) ------------------------------------------------ */
static int32_t fmt_zb_voic(char *buf, int32_t val, int32_t ctx, int32_t m)
{
    static const char *const nm[4] = { "KICK", "LOW", "SNAR", "HATS" };
    (void)ctx; (void)m;
    put_s(buf, nm[ob_zone(val, 4)]);
    return 1;
}
static int32_t fmt_zb_algo(char *buf, int32_t val, int32_t ctx, int32_t m)
{
    static const char *const nm[3] = { "ALG1", "ALG2", "ALG3" };
    (void)ctx; (void)m;
    put_s(buf, nm[ob_zone(val, 3)]);
    return 1;
}
static const struct cm_src_page pg_zibn[2] = {
    { "ZIBENS 1/2", { 0, 1, 2, 3, 4, 5, 6, 7 }, 0, { 0, 0, 0 } },
    { "ZIBENS 2/2", { 8, 9, 10, 11, 12, 13, 14, 7 }, 0, { 0, 0, 0 } }
};
static const struct cm_ui32 ui_zibn = {
    .base = {
        .abi = cm_ui_v32, .page_from = 3, .group = "ZIBN",
        .knob = {
            [1] = K_U7("VOIC", "Voice",       0,  fmt_zb_voic, 0),
            [2] = K_U7("ALGO", "Algorithm",   0,  fmt_zb_algo, 0),
            [3] = K_U7("PRM1", "Algo param1", 64, 0,           0),
            [4] = K_U7("PRM2", "Algo param2", 64, 0,           0),
            [5] = K_U7("DEC",  "Decay",       60, 0,           0),
            [6] = K_U7("DRIV", "Drive",       16, 0,           0),
        }
    },
    .extra = {
        K_U7("PENV", "Pitch env",     50, 0, 0),
        K_U7("PDEC", "Pitch decay",   40, 0, 0),
        K_U7("SEND", "Delay send",    0,  0, 0),
        K_U7("TIME", "Delay time",    60, 0, 0),
        K_U7("FDBK", "Delay fdbk",    50, 0, 0),
        K_U7("COMP", "Compressor",    0,  0, 0),
        K_U7("VIEW", "Env view",      40, 0, 0),
    },
    .page_count = 2, .pages = pg_zibn
};
const struct cm_machine mach_zibn = { 34, "ZIBENS", "ZIBN", &ic_zibn, 3, 34, CM_UI_TAG, &ui_zibn.base };

/* ---- 17. UNDERTONE (ID 35) --------------------------------------------- */
static int32_t fmt_ut_div(char *buf, int32_t val, int32_t ctx, int32_t m)
{
    char *o = buf;
    (void)ctx; (void)m;
    *o++ = '/';
    put_u(o, (uint32_t)(1 + ob_zone(val, 16)));
    return 1;
}
static int32_t fmt_ut_qnt(char *buf, int32_t val, int32_t ctx, int32_t m)
{
    static const char *const nm[3] = { "FREE", "ET", "JI" };
    (void)ctx; (void)m;
    put_s(buf, nm[ob_zone(val, 3)]);
    return 1;
}
static const struct cm_src_page pg_undr[2] = {
    { "UNDRTON 1", { 0, 1, 2, 3, 4, 5, 6, 7 }, 0, { 0, 0, 0 } },
    { "UNDRTON 2", { 8, 9, 10, 11, 12, 13, 14, 7 }, 0, { 0, 0, 0 } }
};
static const struct cm_ui32 ui_undr = {
    .base = {
        .abi = cm_ui_v32, .page_from = 3, .group = "UNDR",
        .knob = {
            [1] = K_U7("WAVE", "Saw->Square", 0,  0,           0),
            [2] = K_U7("SUB1", "Osc1 Sub 1",  8,  fmt_ut_div,  0),
            [3] = K_U7("SUB2", "Osc1 Sub 2",  16, fmt_ut_div,  0),
            [4] = K_U7("INTV", "Osc2 Intv",   83, fmt_dw_tun2, 0),
            [5] = K_U7("SUB3", "Osc2 Sub 1",  24, fmt_ut_div,  0),
            [6] = K_U7("SUB4", "Osc2 Sub 2",  40, fmt_ut_div,  0),
        }
    },
    .extra = {
        K_U7("FINE", "Osc2 Fine",   64,  fmt_bip64,  0),
        K_U7("OSCL", "Osc Level",   100, 0,          0),
        K_U7("SUBL", "Sub Level",   90,  0,          0),
        K_U7("FOLD", "Wavefolder",  0,   0,          0),
        K_U7("QNT",  "Quantize",    64,  fmt_ut_qnt, 0),
        K_U7("DRFT", "Analog Drift",20,  0,          0),
        K_U7("VIEW", "Ladder view", 0,   0,          0),
    },
    .page_count = 2, .pages = pg_undr
};
const struct cm_machine mach_undr = { 35, "UNDERTONE", "UNDR", &ic_undr, 3, 35, CM_UI_TAG, &ui_undr.base };

/* ---- 18. VILNIS (ID 36) ------------------------------------------------ */
static int32_t fmt_vl_ratio(char *buf, int32_t val, int32_t ctx, int32_t m)
{
    static const char *const nm[16] = {
        "1/4","1/2","3/4","1","5/4","3/2","7/4","2","5/2","3","7/2","4","5","6","7","8"
    };
    (void)ctx; (void)m;
    put_s(buf, nm[ob_zone(val, 16)]);
    return 1;
}
static int32_t fmt_vl_mode(char *buf, int32_t val, int32_t ctx, int32_t m)
{
    static const char *const nm[3] = { "FM", "AM", "BOTH" };
    (void)ctx; (void)m;
    put_s(buf, nm[ob_zone(val, 3)]);
    return 1;
}
static int32_t fmt_vl_gate(char *buf, int32_t val, int32_t ctx, int32_t m)
{
    static const char *const nm[4] = { "OFF", "LP", "VCA", "BOTH" };
    (void)ctx; (void)m;
    put_s(buf, nm[ob_zone(val, 4)]);
    return 1;
}
static const struct cm_src_page pg_vlns[2] = {
    { "VILNIS 1", { 0, 1, 2, 3, 4, 5, 6, 7 }, 0, { 0, 0, 0 } },
    { "VILNIS 2", { 8, 9, 10, 11, 12, 13, 14, 7 }, 0, { 0, 0, 0 } }
};
static const struct cm_ui32 ui_vlns = {
    .base = {
        .abi = cm_ui_v32, .page_from = 3, .group = "VLNS",
        .knob = {
            [1] = K_U7("HARM", "Harmonics",   0,  0,            0),
            [2] = K_U7("FOLD", "Wavefolder",  30, 0,            0),
            [3] = K_U7("BIAS", "Folder bias", 64, fmt_bip64,    0),
            [4] = K_U7("RATI", "Mod ratio",   56, fmt_vl_ratio, 0),
            [5] = K_U7("MOD",  "Modulation",  20, 0,            0),
            [6] = K_U7("DCY",  "Gate decay",  50, 0,            0),
        }
    },
    .extra = {
        K_U7("MODE", "FM/AM/Both",  0,   fmt_vl_mode, 0),
        K_U7("FINE", "Mod detune",  64,  fmt_bip64,   0),
        K_U7("GATE", "Low pass gate",127,fmt_vl_gate, 0),
        K_U7("RES",  "Gate reso",   20,  0,           0),
        K_U7("PULS", "Pulser",      0,   0,           0),
        K_U7("RAND", "Random volt", 0,   0,           0),
        K_U7("VIB",  "Vibrato",     0,   0,           0),
    },
    .page_count = 2, .pages = pg_vlns
};
const struct cm_machine mach_vlns = { 36, "VILNIS", "VLNS", &ic_vlns, 3, 36, CM_UI_TAG, &ui_vlns.base };

/* ---- 19. LYRA (ID 90) -------------------------------------------------- */
static int32_t fmt_ly_src(char *buf, int32_t val, int32_t ctx, int32_t m)
{
    static const char *const nm[6] = { "SELF", "PAIR", "HLFO", "CHN", "DLY", "TRK" };
    (void)ctx; (void)m;
    put_s(buf, nm[ob_zone(val, 6)]);
    return 1;
}
static int32_t fmt_ly_intv(char *buf, int32_t val, int32_t ctx, int32_t m)
{
    static const char *const nm[11] = { "UNI","m3","M3","4th","5th","m6","m7","OCT","10","12","14" };
    (void)ctx; (void)m;
    put_s(buf, nm[ob_zone(val, 11)]);
    return 1;
}
static int32_t fmt_ly_logc(char *buf, int32_t val, int32_t ctx, int32_t m)
{
    static const char *const nm[6] = { "SUM", "AND", "OR", "XOR", "S&H", "CHS" };
    (void)ctx; (void)m;
    put_s(buf, nm[ob_zone(val, 6)]);
    return 1;
}
static const struct cm_src_page pg_lyra[2] = {
    { "LYRA 1/2", { 0, 1, 2, 3, 4, 5, 6, 7 }, 0, { 0, 0, 0 } },
    { "LYRA 2/2", { 8, 9, 10, 11, 12, 13, 14, 7 }, 0, { 0, 0, 0 } }
};
static const struct cm_ui32 ui_lyra = {
    .base = {
        .abi = cm_ui_v32, .page_from = 3, .group = "LYRA",
        .knob = {
            [1] = K_U7("SHRP", "Sharpness",    24, 0,           0),
            [2] = K_U7("MOD",  "FM Depth",     0,  0,           0),
            [3] = K_U7("SRC",  "FM Source",    0,  fmt_ly_src,  CM_NOT_SAMPLE),
            [4] = K_U7("DETN", "Detune Drift", 40, 0,           0),
            [5] = K_U7("INTV", "Pair2 Intv",   0,  fmt_ly_intv, 0),
            [6] = K_U7("FBK",  "Delay Fdbk",   0,  0,           0),
        }
    },
    .extra = {
        K_U7("RT A", "Hyper LFO A",  40, 0,           0),
        K_U7("RT B", "Hyper LFO B",  54, 0,           0),
        K_U7("LOGC", "LFO Logic",    0,  fmt_ly_logc, 0),
        K_U7("VIB",  "Vibrato",      24, 0,           0),
        K_U7("TIME", "Delay Time",   90, 0,           0),
        K_U7("DLY",  "Delay Amount", 40, 0,           0),
        K_U7("DMOD", "Delay Mod",    20, 0,           0),
    },
    .page_count = 2, .pages = pg_lyra
};
const struct cm_machine mach_lyra = { 90, "LYRA", "LYRA", &ic_lyra, 3, 90, CM_UI_TAG, &ui_lyra.base };
