/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Pure-DSP implementations for DIGIWAVE, UNDERTONE, VILNIS, ZIBENS, and LYRA on CPU 2. */
#include "extra_synths.h"
#include "../third_party/digimono/mono.h"

/* ---- Shared helpers & tables ------------------------------------------- */
static inline int32_t clampi(int32_t v, int32_t lo, int32_t hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static inline uint32_t inc_from_q7(int32_t pitch_q7)
{
    if (pitch_q7 < 0) pitch_q7 = 0;
    if (pitch_q7 > (127 << 7)) pitch_q7 = 127 << 7;
    return mono_pitch_inc(pitch_q7);
}

/* 2^(e/2048) as m (Q13, 8192..16383) << oct, using 17-point LUT (0.04% max error) */
static const uint16_t exp2_q13_lut[17] = {
    8192, 8555, 8934, 9330, 9743, 10175, 10626, 11097,
    11588, 12101, 12637, 13197, 13781, 14392, 15029, 15695, 16384
};
static inline int32_t exp2q(int32_t e, int32_t *oct)
{
    int32_t rem = e & 2047;
    int32_t idx = rem >> 7;
    int32_t fr  = rem & 127;
    int32_t a = exp2_q13_lut[idx], b = exp2_q13_lut[idx + 1];
    *oct = e >> 11;
    return a + (((b - a) * fr) >> 7);
}

static const int16_t ex_sin[1024] = {
    0,201,402,603,804,1005,1206,1407,1608,1809,2009,2210,2410,2611,2811,3011,
    3211,3411,3611,3811,4011,4210,4409,4608,4807,5006,5205,5403,5601,5799,5997,6195,
    6392,6589,6786,6982,7179,7375,7571,7766,7961,8156,8351,8545,8739,8932,9126,9319,
    9511,9703,9895,10087,10278,10469,10659,10849,11038,11227,11416,11604,11792,11980,12166,12353,
    12539,12725,12910,13094,13278,13462,13645,13827,14009,14191,14372,14552,14732,14911,15090,15268,
    15446,15623,15799,15975,16150,16325,16499,16672,16845,17017,17189,17360,17530,17699,17868,18036,
    18204,18371,18537,18702,18867,19031,19194,19357,19519,19680,19840,20000,20159,20317,20474,20631,
    20787,20942,21096,21249,21402,21554,21705,21855,22004,22153,22301,22448,22594,22739,22883,23027,
    23169,23311,23452,23592,23731,23869,24006,24143,24278,24413,24546,24679,24811,24942,25072,25200,
    25328,25455,25581,25706,25831,25954,26076,26198,26318,26437,26556,26673,26789,26904,27019,27132,
    27244,27355,27465,27574,27682,27789,27895,28000,28104,28207,28309,28409,28509,28608,28705,28801,
    28897,28991,29084,29176,29267,29357,29446,29534,29620,29706,29790,29873,29955,30036,30116,30194,
    30272,30348,30423,30497,30570,30642,30713,30782,30851,30918,30984,31048,31112,31174,31236,31296,
    31355,31413,31469,31525,31579,31632,31684,31735,31784,31832,31879,31925,31970,32013,32056,32097,
    32137,32175,32213,32249,32284,32317,32350,32381,32411,32440,32468,32494,32520,32544,32566,32588,
    32608,32627,32645,32662,32677,32691,32704,32716,32727,32736,32744,32751,32756,32760,32764,32765,
    32766,32765,32764,32760,32756,32751,32744,32736,32727,32716,32704,32691,32677,32662,32645,32627,
    32608,32588,32566,32544,32520,32494,32468,32440,32411,32381,32350,32317,32284,32249,32213,32175,
    32137,32097,32056,32013,31970,31925,31879,31832,31784,31735,31684,31632,31579,31525,31469,31413,
    31355,31296,31236,31174,31112,31048,30984,30918,30851,30782,30713,30642,30570,30497,30423,30348,
    30272,30194,30116,30036,29955,29873,29790,29706,29620,29534,29446,29357,29267,29176,29084,28991,
    28897,28801,28705,28608,28509,28409,28309,28207,28104,28000,27895,27789,27682,27574,27465,27355,
    27244,27132,27019,26904,26789,26673,26556,26437,26318,26198,26076,25954,25831,25706,25581,25455,
    25328,25200,25072,24942,24811,24679,24546,24413,24278,24143,24006,23869,23731,23592,23452,23311,
    23169,23027,22883,22739,22594,22448,22301,22153,22004,21855,21705,21554,21402,21249,21096,20942,
    20787,20631,20474,20317,20159,20000,19840,19680,19519,19357,19194,19031,18867,18702,18537,18371,
    18204,18036,17868,17699,17530,17360,17189,17017,16845,16672,16499,16325,16150,15975,15799,15623,
    15446,15268,15090,14911,14732,14552,14372,14191,14009,13827,13645,13462,13278,13094,12910,12725,
    12539,12353,12166,11980,11792,11604,11416,11227,11038,10849,10659,10469,10278,10087,9895,9703,
    9511,9319,9126,8932,8739,8545,8351,8156,7961,7766,7571,7375,7179,6982,6786,6589,
    6392,6195,5997,5799,5601,5403,5205,5006,4807,4608,4409,4210,4011,3811,3611,3411,
    3211,3011,2811,2611,2410,2210,2009,1809,1608,1407,1206,1005,804,603,402,201,
    0,-201,-402,-603,-804,-1005,-1206,-1407,-1608,-1809,-2009,-2210,-2410,-2611,-2811,-3011,
    -3211,-3411,-3611,-3811,-4011,-4210,-4409,-4608,-4807,-5006,-5205,-5403,-5601,-5799,-5997,-6195,
    -6392,-6589,-6786,-6982,-7179,-7375,-7571,-7766,-7961,-8156,-8351,-8545,-8739,-8932,-9126,-9319,
    -9511,-9703,-9895,-10087,-10278,-10469,-10659,-10849,-11038,-11227,-11416,-11604,-11792,-11980,-12166,-12353,
    -12539,-12725,-12910,-13094,-13278,-13462,-13645,-13827,-14009,-14191,-14372,-14552,-14732,-14911,-15090,-15268,
    -15446,-15623,-15799,-15975,-16150,-16325,-16499,-16672,-16845,-17017,-17189,-17360,-17530,-17699,-17868,-18036,
    -18204,-18371,-18537,-18702,-18867,-19031,-19194,-19357,-19519,-19680,-19840,-20000,-20159,-20317,-20474,-20631,
    -20787,-20942,-21096,-21249,-21402,-21554,-21705,-21855,-22004,-22153,-22301,-22448,-22594,-22739,-22883,-23027,
    -23169,-23311,-23452,-23592,-23731,-23869,-24006,-24143,-24278,-24413,-24546,-24679,-24811,-24942,-25072,-25200,
    -25328,-25455,-25581,-25706,-25831,-25954,-26076,-26198,-26318,-26437,-26556,-26673,-26789,-26904,-27019,-27132,
    -27244,-27355,-27465,-27574,-27682,-27789,-27895,-28000,-28104,-28207,-28309,-28409,-28509,-28608,-28705,-28801,
    -28897,-28991,-29084,-29176,-29267,-29357,-29446,-29534,-29620,-29706,-29790,-29873,-29955,-30036,-30116,-30194,
    -30272,-30348,-30423,-30497,-30570,-30642,-30713,-30782,-30851,-30918,-30984,-31048,-31112,-31174,-31236,-31296,
    -31355,-31413,-31469,-31525,-31579,-31632,-31684,-31735,-31784,-31832,-31879,-31925,-31970,-32013,-32056,-32097,
    -32137,-32175,-32213,-32249,-32284,-32317,-32350,-32381,-32411,-32440,-32468,-32494,-32520,-32544,-32566,-32588,
    -32608,-32627,-32645,-32662,-32677,-32691,-32704,-32716,-32727,-32736,-32744,-32751,-32756,-32760,-32764,-32765,
    -32766,-32765,-32764,-32760,-32756,-32751,-32744,-32736,-32727,-32716,-32704,-32691,-32677,-32662,-32645,-32627,
    -32608,-32588,-32566,-32544,-32520,-32494,-32468,-32440,-32411,-32381,-32350,-32317,-32284,-32249,-32213,-32175,
    -32137,-32097,-32056,-32013,-31970,-31925,-31879,-31832,-31784,-31735,-31684,-31632,-31579,-31525,-31469,-31413,
    -31355,-31296,-31236,-31174,-31112,-31048,-30984,-30918,-30851,-30782,-30713,-30642,-30570,-30497,-30423,-30348,
    -30272,-30194,-30116,-30036,-29955,-29873,-29790,-29706,-29620,-29534,-29446,-29357,-29267,-29176,-29084,-28991,
    -28897,-28801,-28705,-28608,-28509,-28409,-28309,-28207,-28104,-28000,-27895,-27789,-27682,-27574,-27465,-27355,
    -27244,-27132,-27019,-26904,-26789,-26673,-26556,-26437,-26318,-26198,-26076,-25954,-25831,-25706,-25581,-25455,
    -25328,-25200,-25072,-24942,-24811,-24679,-24546,-24413,-24278,-24143,-24006,-23869,-23731,-23592,-23452,-23311,
    -23169,-23027,-22883,-22739,-22594,-22448,-22301,-22153,-22004,-21855,-21705,-21554,-21402,-21249,-21096,-20942,
    -20787,-20631,-20474,-20317,-20159,-20000,-19840,-19680,-19519,-19357,-19194,-19031,-18867,-18702,-18537,-18371,
    -18204,-18036,-17868,-17699,-17530,-17360,-17189,-17017,-16845,-16672,-16499,-16325,-16150,-15975,-15799,-15623,
    -15446,-15268,-15090,-14911,-14732,-14552,-14372,-14191,-14009,-13827,-13645,-13462,-13278,-13094,-12910,-12725,
    -12539,-12353,-12166,-11980,-11792,-11604,-11416,-11227,-11038,-10849,-10659,-10469,-10278,-10087,-9895,-9703,
    -9511,-9319,-9126,-8932,-8739,-8545,-8351,-8156,-7961,-7766,-7571,-7375,-7179,-6982,-6786,-6589,
    -6392,-6195,-5997,-5799,-5601,-5403,-5205,-5006,-4807,-4608,-4409,-4210,-4011,-3811,-3611,-3411,
    -3211,-3011,-2811,-2611,-2410,-2210,-2009,-1809,-1608,-1407,-1206,-1005,-804,-603,-402,-201
};

static inline int32_t ex_sin_q15(uint32_t ph) { return ex_sin[ph >> 22]; }

/* ---- 1. DIGIWAVE (Machine 33) ------------------------------------------ */
#define DW_TABLES 26
#define DW_FRAMES 16
#define DW_LEN    128
#define DW_LAST   (DW_FRAMES - 1)
static const int8_t dw_dtab[DW_TABLES * DW_FRAMES * DW_LEN] = {
#include "../third_party/digiwave/dw_dtab.inc"
};
static const uint16_t dw_dec_mult[128] = {
    57355,57801,58225,58626,59007,59368,59710,60033,60339,60628,60902,61161,61407,61639,61858,62066,
    62262,62448,62624,62790,62947,63095,63235,63368,63494,63612,63725,63831,63931,64026,64116,64201,
    64281,64357,64429,64497,64561,64622,64679,64734,64785,64834,64880,64923,64964,65003,65040,65074,
    65107,65138,65168,65196,65222,65247,65270,65293,65314,65334,65353,65370,65387,65403,65418,65432,
    65446,65458,65470,65482,65492,65502,65512,65521,65529,65535,65535,65535,65535,65535,65535,65535,
    65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,
    65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,
    65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535
};
#define DW_ROM ((int8_t (*)[DW_FRAMES][DW_LEN])(uintptr_t)EX_DW_TAB_BASE)

void extra_synths_init(void)
{
    uint8_t *dst = (uint8_t *)(uintptr_t)EX_DW_TAB_BASE;
    uint32_t i;
    uint8_t acc = 0u;
    for (i = 0; i < (uint32_t)sizeof(dw_dtab); i++) {
        acc = (uint8_t)(acc + (uint8_t)dw_dtab[i]);
        dst[i] = acc;
    }
    /* Clear delay-line SDRAM pools (ks_line 32 KB + zb_dly 64 KB + ly_line 120 KB) */
    {
        uint32_t *p;
        p = (uint32_t *)(uintptr_t)EX_KS_LINE_BASE;
        for (i = 0; i < 32768u / 4u; i++) p[i] = 0u;
        p = (uint32_t *)(uintptr_t)EX_ZB_DLY_BASE;
        for (i = 0; i < 65536u / 4u; i++) p[i] = 0u;
        p = (uint32_t *)(uintptr_t)EX_LY_LINE_BASE;
        for (i = 0; i < (16u * 3760u * 2u) / 4u; i++) p[i] = 0u;
    }
}

void dw_voice_init(struct dw_voice *v) { v->ph1 = v->ph2 = v->phs = 0u; v->env = 65536u; }

void dw_voice_render(struct dw_voice *v, const uint8_t *p, int32_t pitch_q7, int trig, int16_t *out16)
{
    int32_t tmp[32];
    int32_t tab1, tab2, envamt, step, ofs, sweep, pos1, pos2;
    int32_t f1, g1, r1, f2, g2, r2, mix, sub, bits, mask;
    uint32_t i1, i2, is, q1, q2, qs;
    int i;
    if (trig) { v->ph1 = v->ph2 = v->phs = 0u; v->env = 65536u; }
    tab1 = clampi(((int32_t)p[0] * DW_TABLES) / 128, 0, DW_TABLES - 1);
    tab2 = (p[6] < 5u) ? tab1 : clampi(((int32_t)(p[6] - 5) * DW_TABLES) / 123, 0, DW_TABLES - 1);
    envamt = (int32_t)p[2] - 64;
    step   = (int32_t)p[4];
    ofs    = ((int32_t)p[7] - 64) * (DW_LAST * 256) / 64;
    sweep  = ((envamt * (int32_t)v->env) >> 16) * (DW_LAST * 256) / 64;
    pos1   = clampi(((int32_t)p[1] * (DW_LAST * 256)) / 127 + sweep, 0, DW_LAST * 256);
    pos2   = clampi(pos1 + ofs, 0, DW_LAST * 256);
    v->env = (v->env * dw_dec_mult[p[3] & 127u]) >> 16;

    f1 = pos1 >> 8; g1 = f1 < DW_LAST ? f1 + 1 : f1;
    r1 = clampi((((((pos1 & 255) - 128) * (256 + step * step * 4)) >> 8) + 128), 0, 255);
    f2 = pos2 >> 8; g2 = f2 < DW_LAST ? f2 + 1 : f2;
    r2 = clampi((((((pos2 & 255) - 128) * (256 + step * step * 4)) >> 8) + 128), 0, 255);

    mix  = (int32_t)p[10];
    sub  = (int32_t)p[11] * 96;
    bits = (int32_t)p[5];
    mask = bits ? ~((1 << (4 + bits * 9 / 127)) - 1) : ~0;

    i1 = inc_from_q7(pitch_q7);
    q1 = v->ph1;
    if (mix < 127) {
        const int8_t *a = DW_ROM[tab1][f1], *b = DW_ROM[tab1][g1];
        int32_t w = 127 - mix;
        for (i = 0; i < 32; i++, q1 += i1) {
            int32_t x = (int32_t)(q1 >> 25), u = a[x];
            tmp[i] = (u + (((b[x] - u) * r1) >> 8)) * w;
        }
    } else {
        for (i = 0; i < 32; i++) tmp[i] = 0;
        q1 += i1 * 32u;
    }

    {
        int32_t semis2 = clampi(((int32_t)p[8] - 64) * 24 / 63, -24, 24);
        int32_t det_q7 = (((int32_t)p[9] * 50) << 7) / 12700;
        i2 = inc_from_q7(pitch_q7 + (semis2 << 7) + det_q7);
    }
    q2 = v->ph2;
    if (mix > 0) {
        const int8_t *a = DW_ROM[tab2][f2], *b = DW_ROM[tab2][g2];
        for (i = 0; i < 32; i++, q2 += i2) {
            int32_t x = (int32_t)(q2 >> 25), u = a[x];
            tmp[i] += (u + (((b[x] - u) * r2) >> 8)) * mix;
        }
    } else {
        q2 += i2 * 32u;
    }

    is = i1 >> 1; qs = v->phs;
    for (i = 0; i < 32; i++, qs += is) {
        int32_t val = (tmp[i] * 3) >> 1;
        if (sub) val += ((int32_t)qs < 0) ? -sub : sub;
        val = clampi(val, -32767, 32767) & mask;
        out16[i] = (int16_t)val;
    }
    v->ph1 = q1; v->ph2 = q2; v->phs = qs;
}

/* ---- 2. UNDERTONE (Machine 35) ----------------------------------------- */
static const uint8_t ut_ji_num[12] = { 1, 16, 9, 6, 5, 4, 45, 3, 8, 5, 9, 15 };
static const uint8_t ut_ji_den[12] = { 1, 15, 8, 5, 4, 3, 32, 2, 5, 3, 5, 8 };

static inline int32_t ut_fold(int32_t x)
{
    uint32_t u = (uint32_t)(x + 32768) & 131071u;
    int32_t v = (int32_t)u;
    if (v > 65536) v = 131072 - v;
    return v - 32768;
}

void ut_voice_init(struct ut_voice *v, uint32_t seed)
{
    int i;
    for (i = 0; i < 6; i++) { v->ph[i] = (uint32_t)i * 0x2aaaaaaau; v->drift[i] = v->dtarget[i] = 0; }
    v->noise = 0x9e3779b9u + seed * 7919u;
}

void ut_voice_render(struct ut_voice *v, const uint8_t *p, int32_t pitch_q7, int trig, int16_t *out16)
{
    int32_t drft = p[11], iv, q, wave, oscl, subl, fg;
    uint32_t i1, i2, inc[6];
    uint32_t a, b, c, d, e, f;
    int i;
    if (trig) for (i = 0; i < 6; i++) v->ph[i] = (uint32_t)i * 0x2aaaaaaau;
    if (!v->noise) v->noise = 0x9e3779b9u;
    for (i = 0; i < 6; i++) {
        if (drft) {
            uint32_t x = v->noise;
            x ^= x << 13; x ^= x >> 17; x ^= x << 5;
            v->noise = x;
            if ((x & 255u) == 0u) v->dtarget[i] = ((int32_t)(x >> 20) - 2048) * drft / 1024;
            v->drift[i] += (v->dtarget[i] - v->drift[i]) >> 6;
        } else v->drift[i] = 0;
    }

    iv = clampi(((int32_t)p[3] - 64) * 24 / 63, -24, 24);
    q  = clampi(((int32_t)p[10] * 3) / 128, 0, 2);
    i1 = inc_from_q7(pitch_q7 + ((v->drift[0] * 41) >> 9));
    if (q == 2) {
        int32_t oct = iv >= 0 ? iv / 12 : -((-iv + 11) / 12), n = iv - oct * 12;
        uint32_t base = inc_from_q7(pitch_q7 + (oct * 12 << 7) + ((v->drift[1] * 41) >> 9));
        i2 = (base / ut_ji_den[n]) * ut_ji_num[n];
    } else {
        int32_t fine_q7 = (q == 0) ? (((int32_t)p[6] - 64)) : 0; /* +-0.5 semitone = +-64 in Q7 */
        i2 = inc_from_q7(pitch_q7 + (iv << 7) + fine_q7 + ((v->drift[1] * 41) >> 9));
    }
    inc[0] = i1; inc[1] = i2;
    inc[2] = i1 / (uint32_t)(1 + clampi(((int32_t)p[1] * 16) / 128, 0, 15));
    inc[3] = i1 / (uint32_t)(1 + clampi(((int32_t)p[2] * 16) / 128, 0, 15));
    inc[4] = i2 / (uint32_t)(1 + clampi(((int32_t)p[4] * 16) / 128, 0, 15));
    inc[5] = i2 / (uint32_t)(1 + clampi(((int32_t)p[5] * 16) / 128, 0, 15));
    for (i = 2; i < 6; i++) inc[i] += (uint32_t)((int32_t)(inc[i] >> 15) * v->drift[i] * 19 / 16);

    wave = p[0]; oscl = p[7]; subl = p[8];
    fg = 256 + (int32_t)p[9] * 24;
    a = v->ph[0]; b = v->ph[1]; c = v->ph[2]; d = v->ph[3]; e = v->ph[4]; f = v->ph[5];
    for (i = 0; i < 32; i++) {
        int32_t so = ((int32_t)(a >> 17) + (int32_t)(b >> 17)) - 32768;
        int32_t ss = ((int32_t)(c >> 18) + (int32_t)(d >> 18) + (int32_t)(e >> 18) + (int32_t)(f >> 18)) - 32768;
        int32_t qo = ((int32_t)(a >> 31) + (int32_t)(b >> 31)) * -32767 + 32767;
        int32_t qs = (((int32_t)(c >> 31) + (int32_t)(d >> 31) + (int32_t)(e >> 31) + (int32_t)(f >> 31)) * -16383) + 32767;
        int32_t vo = so + (((qo - so) * wave) >> 7);
        int32_t vs = ss + (((qs - ss) * wave) >> 7);
        int32_t val = (vo * oscl + vs * subl) >> 7;
        out16[i] = (int16_t)ut_fold((val * fg) >> 8);
        a += inc[0]; b += inc[1]; c += inc[2]; d += inc[3]; e += inc[4]; f += inc[5];
    }
    v->ph[0] = a; v->ph[1] = b; v->ph[2] = c; v->ph[3] = d; v->ph[4] = e; v->ph[5] = f;
}

/* ---- 3. VILNIS (Machine 36) -------------------------------------------- */
static const uint16_t vl_dcy[128] = {
    1455,1393,1333,1276,1221,1168,1118,1070,1024,980,938,898,859,822,787,753,
    721,690,660,632,605,579,554,530,508,486,465,445,426,408,390,373,
    357,342,327,313,300,287,275,263,252,241,231,221,211,202,193,185,
    177,170,162,155,149,142,136,130,125,119,114,109,105,100,96,92,
    88,84,81,77,74,71,68,65,62,59,57,54,52,50,48,46,
    44,42,40,38,37,35,34,32,31,29,28,27,26,25,24,23,
    22,21,20,19,18,17,17,16,15,15,14,13,13,12,12,11,
    11,10,10,9,9,9,8,8,8,7,7,7,6,6,6,6
};
static const uint32_t vl_puls[128] = {
    0,715828,743931,773137,803490,835034,867817,901887,937294,974091,1012333,1052077,1093381,1136307,1180917,1227279,
    1275461,1325535,1377575,1431657,1487863,1546275,1606981,1670070,1735636,1803775,1874590,1948185,2024669,2104156,2186764,2272615,
    2361836,2454560,2550924,2651071,2755150,2863315,2975727,3092552,3213963,3340141,3471273,3607552,3749182,3896372,4049341,4208315,
    4373530,4545231,4723673,4909121,5101849,5302144,5510302,5726632,5951456,6185106,6427929,6680285,6942549,7215108,7498367,7792747,
    8098685,8416634,8747064,9090466,9447350,9818245,10203702,10604291,11020607,11453268,11902914,12370213,12855858,13360570,13885099,14430217,
    14996736,15585495,16197371,16833269,17494130,18180933,18894700,19636490,20407404,21208582,22041214,22906536,23805829,24740427,25711717,26721141,
    27770198,28860434,29993472,31170991,32394743,33666539,34988260,36361867,37789401,39272981,40814809,42417165,44082429,45813073,47611659,49480855,
    51423435,53442282,55540397,57720869,59986945,62341982,64789486,67333078,69976521,72723735,75578803,78545963,81629619,84834330,88164858,91626146
};
static const uint8_t vl_r_num[16] = { 1, 1, 3, 1, 5, 3, 7, 2, 5, 3, 7, 4, 5, 6, 7, 8 };
static const uint8_t vl_r_den[16] = { 4, 2, 4, 1, 4, 2, 4, 1, 2, 1, 2, 1, 1, 1, 1, 1 };

static void vl_strike(struct vl_voice *s, uint8_t vel)
{
    uint32_t x = s->noise;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    s->noise = x;
    s->rnd = (int32_t)(x >> 17) - 16384;
    s->peak = (1 << 29) + ((int32_t)vel << 22);
    s->rising = 1;
}

void vl_voice_init(struct vl_voice *v, uint32_t seed)
{
    v->ph = v->mph = v->vph = v->pph = 0u;
    v->lpg = v->peak = v->rising = v->low = v->band = v->rnd = 0;
    v->noise = 0x9e3779b9u + seed * 7919u;
}

void vl_voice_render(struct vl_voice *s, const uint8_t *p, int32_t pitch_q7, int trig, uint8_t vel, int16_t *out16)
{
    int32_t gate = clampi((p[8] * 4) / 128, 0, 3), puls = p[10];
    int32_t vib = p[12], r, fine_q7, rnd, harm, fg, bias, mod, mode, pm, am;
    int32_t dk, res, q, L, L0, l15, l15_end, l15_step, lp, vca, f, open, hk;
    uint32_t inc, minc, a, m;
    int32_t low, band;
    int i;
    if (!s->noise) s->noise = 0x9e3779b9u;
    if (trig) { s->ph = s->mph = s->pph = 0u; vl_strike(s, vel); }
    if (puls) {
        uint32_t bef = s->pph;
        s->pph += vl_puls[puls];
        if (s->pph < bef) vl_strike(s, vel);
    }
    if (gate >= 2 && !s->rising && s->lpg < (1 << 22)) {
        for (i = 0; i < 32; i++) out16[i] = 0;
        s->lpg = s->low = s->band = 0;
        return;
    }
    s->vph += 15748365u;
    if (vib) pitch_q7 += (ex_sin_q15(s->vph) * vib) / (106 * 512);
    inc = inc_from_q7(pitch_q7);
    r = clampi((p[3] * 16) / 128, 0, 15);
    fine_q7 = ((int32_t)p[7] - 64) * 2; /* +-1 semitone = +-128 Q7 */
    minc = fine_q7 ? inc_from_q7(pitch_q7 + fine_q7) : inc;
    minc = (minc / vl_r_den[r]) * vl_r_num[r];

    rnd  = (s->rnd * (int32_t)p[11]) >> 7;
    harm = p[0];
    fg   = 256 + clampi((int32_t)p[1] + (rnd >> 8), 0, 127) * 26;
    bias = ((int32_t)p[2] - 64) * 512;
    mod  = clampi((int32_t)p[4] + (rnd >> 8), 0, 127);
    mode = clampi((p[6] * 3) / 128, 0, 2);
    pm   = mode != 1 ? mod : 0;
    am   = mode == 1 ? mod : (mode == 2 ? (mod >> 1) : 0);

    dk  = vl_dcy[p[5] & 127u];
    res = p[9];
    q   = 32768 - res * 242;

    L = s->lpg; L0 = L;
    if (s->rising) {
        L += (s->peak - L) - ((s->peak - L) >> 2);
        if (L >= s->peak - (s->peak >> 6)) s->rising = 0;
    } else {
        L -= (L >> 20) * (dk + ((dk * (L >> 15)) >> 13)) * 32;
        if (L < 0) L = 0;
    }
    l15 = L0 >> 15; l15_end = L >> 15; l15_step = (l15_end - l15) / 32;
    lp = (gate == 1 || gate == 3); vca = (gate >= 2);
    f = 330 + ((((l15_end * l15_end) >> 15) * 29000) >> 15);
    open = l15_end > 24576 ? (l15_end - 24576) * 4 : 0;
    hk = harm >= 64 ? (harm - 64) * 520 : 0;

    a = s->ph; m = s->mph; low = s->low; band = s->band;
    for (i = 0; i < 32; i++) {
        int32_t ms = (pm || am) ? ex_sin_q15(m) : 0, x, v;
        uint32_t pa = pm ? a + ((uint32_t)(ms * pm) << 10) : a;
        v = (int32_t)(pa >> 16);
        {
            int32_t tri = v < 32768 ? v * 2 - 32768 : (65535 - v) * 2 - 32767;
            if (harm < 64) {
                int32_t sn = ex_sin_q15(pa - 0x40000000u);
                x = harm ? sn + (((tri - sn) * harm) >> 6) : sn;
            } else {
                x = tri + ((((v - 32768) - tri) * hk) >> 15);
            }
        }
        x = ex_sin_q15((uint32_t)(((x * fg) >> 8) + bias) << 15);
        if (am) x = (x * (32768 - ((am * (32768 - ms)) >> 8))) >> 15;
        if (lp) {
            int32_t high;
            low  = clampi(low + ((f * band) >> 15), -65535, 65535);
            high = clampi(x - low - ((q * band) >> 14), -65535, 65535);
            band = clampi(band + ((f * high) >> 15), -65535, 65535);
            x = open ? low + ((((x - low) >> 1) * open) >> 14) : low;
        }
        if (vca) {
            x = (x * l15) >> 15;
            l15 += l15_step;
        }
        out16[i] = (int16_t)clampi(x, -32767, 32767);
        a += inc; m += minc;
    }
    s->ph = a; s->mph = m; s->lpg = L; s->low = low; s->band = band;
}

/* ---- 4. ZIBENS (Machine 34) -------------------------------------------- */
static const uint16_t zb_dec_mult[128] = {
    36853,37881,38885,39867,40825,41758,42666,43550,44410,45247,46060,46850,47619,48365,49091,49795,
    50480,51145,51790,52417,53026,53617,54191,54748,55288,55813,56323,56817,57298,57764,58217,58656,
    59083,59497,59899,60289,60668,61035,61391,61737,62073,62398,62714,63020,63317,63605,63884,64155,
    64418,64673,64920,65160,65393,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,
    65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,
    65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,
    65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,
    65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535
};
static const uint16_t zb_pdec_mult[128] = {
    6554,7200,7880,8592,9336,10110,10912,11742,12598,13478,14380,15304,16247,17208,18184,19175,
    20179,21193,22217,23248,24285,25326,26370,27416,28461,29505,30547,31584,32616,33642,34659,35668,
    36668,37657,38635,39600,40553,41492,42416,43326,44220,45098,45960,46805,47633,48444,49238,50014,
    50772,51513,52236,52941,53629,54299,54952,55587,56206,56807,57392,57960,58512,59049,59570,60075,
    60565,61041,61502,61949,62383,62803,63209,63603,63984,64353,64710,65055,65389,65535,65535,65535,
    65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,
    65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,
    65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535,65535
};
static const uint16_t zb_fc24[128] = {
    343,359,375,393,411,430,449,470,491,514,538,562,588,615,643,672,703,735,769,804,841,879,919,961,
    1005,1051,1099,1149,1202,1257,1314,1374,1437,1503,1571,1643,1718,1796,1878,1964,2053,2147,2245,2347,2454,2566,2683,2805,
    2933,3067,3207,3353,3506,3665,3832,4007,4189,4380,4579,4788,5006,5233,5471,5720,5980,6252,6536,6833,7143,7467,7806,8160,
    8530,8917,9320,9742,10183,10643,11124,11626,12150,12698,13270,13867,14490,15141,15820,16529,17268,18039,18844,19683,20558,21470,22421,23412,
    24445,25521,26641,27808,29022,30286,31600,32967,34388,35865,37400,38995,40650,42369,44151,46000,47915,49899,51952,54076,56272,58540,60881,63297,
    65535,65535,65535,65535,65535,65535,65535,65535
};
static const int8_t zb_voice_semis[4] = { -26, -12, -5, 0 };
static const uint16_t zb_hat_ratio[6] = { 256, 371, 450, 637, 658, 975 };
#define ZB_HALF 16
#define ZB_RND(x) ((x) ^= (x) << 13, (x) ^= (x) >> 17, (x) ^= (x) << 5, (int32_t)((x) >> 16) - 32768)
#define ZB_SVF(lo, bd, in, f, q, hi) do { (lo) += ((f) * (bd)) >> 15; (hi) = (in) - (lo) - (((q) * (bd)) >> 15); \
    (bd) += ((f) * (hi)) >> 15; (lo) = clampi((lo), -65535, 65535); (bd) = clampi((bd), -65535, 65535); } while (0)

static inline int32_t zb_soft(int32_t x)
{
    int32_t a = x < 0 ? -x : x;
    if (a >= 32768) return x < 0 ? -32767 : 32767;
    return x - (((x * ((x * x) >> 15)) >> 15) / 3);
}

void zb_voice_init(struct zb_voice *v, int8_t *dly, uint32_t seed)
{
    int i;
    for (i = 0; i < 6; i++) v->ph[i] = 0u;
    v->low1 = v->band1 = v->low2 = v->band2 = 0;
    v->amp = v->penv = v->dw = v->wow = 0u;
    v->dacc = v->dprev = v->dcur = v->dlp = v->dsub = v->dlive = 0;
    v->cenv = 0; v->cgain = 4096; v->hold = v->last = 0;
    v->lfsr = 0x7fffu; v->age = 0;
    v->noise = 0x1234567u + seed;
    if (dly) for (i = 0; i < 4096; i++) dly[i] = 0;
}

void zb_voice_render(struct zb_voice *s, int8_t *dl, const uint8_t *p, int32_t pitch_q7, int trig, uint8_t vel, int16_t *out16)
{
    int32_t voic = clampi((p[0] * 4) / 128, 0, 3);
    int32_t algo = clampi((p[1] * 3) / 128, 0, 2);
    int32_t p1 = p[2], p2 = p[3];
    uint32_t a0, e0, i0, i1, inc;
    int32_t da, amp, penv, di, drive, send, fdbk, dtime, comp, thr, makeup, cg, wetpk = 0, q1, clap_sp, clap_rcp;
    int32_t buf[ZB_HALF];
    int i;
    (void)vel;

    if (trig) {
        for (i = 0; i < 6; i++) s->ph[i] = 0u;
        s->amp = s->penv = 1u << 24;
        s->age = 0; s->hold = 0;
        s->low1 = s->band1 = s->low2 = s->band2 = 0;
        if (!s->noise) s->noise = 0x1234567u;
        if (!s->lfsr)  s->lfsr = 0x7fffu;
    }
    if (s->amp < 256u && s->dlive == 0) {
        for (i = 0; i < 32; i++) out16[i] = 0;
        return;
    }

    a0 = s->amp; e0 = s->penv;
    s->amp  = ((s->amp  >> 8) * zb_dec_mult[p[4]  & 127u]) >> 8;
    s->penv = ((s->penv >> 8) * zb_pdec_mult[p[7] & 127u]) >> 8;
    da  = ((int32_t)(s->amp >> 9) - (int32_t)(a0 >> 9)) / ZB_HALF;
    amp = (int32_t)(a0 >> 9);

    penv = ((int32_t)p[6] * 48) / 127;
    {
        int32_t base_q7 = pitch_q7 + ((int32_t)zb_voice_semis[voic] << 7);
        i0 = inc_from_q7(base_q7 + (int32_t)(((e0 >> 16) * (uint32_t)penv) >> 1));
        i1 = inc_from_q7(base_q7 + (int32_t)(((s->penv >> 16) * (uint32_t)penv) >> 1));
    }
    di  = ((int32_t)(i1 - i0)) / ZB_HALF * 2;
    inc = i0 * 2u;

    drive = 160 + (int32_t)p[5] * 12;
    send  = p[8];
    fdbk  = ((int32_t)p[10] * 7) / 8;
    dtime = 120 + (int32_t)p[9] * 31;
    comp  = p[11];
    thr   = 32767 - comp * 200;
    makeup = 4096 + comp * 40;
    if (comp) {
        int32_t e = s->cenv > 1 ? s->cenv : 1;
        s->cgain = e > thr ? ((thr + (e - thr) / 4) * 4096 / e) : 4096;
    } else s->cgain = 4096;
    cg = (s->cgain * makeup) >> 12;
    q1 = 32767 - p1 * 250;
    clap_sp = 100 + p1 * 4;
    clap_rcp = 32767 / clap_sp;

    {
        uint32_t a = s->ph[0], b = s->ph[1], nz = s->noise;
        int32_t lo = s->low1, bd = s->band1, h, ap = s->age;
        int which = voic * 3 + algo;
        int32_t f_inc = (int32_t)((inc >> 18) * 145u) >> 1;
        if (f_inc > 30000) f_inc = 30000;
        switch (which) {
        case 0:
            for (i = 0; i < ZB_HALF; i++, inc += (uint32_t)di) {
                int32_t x = ex_sin_q15(a);
                x = x + (((zb_soft(x * 2) - x) * p1) >> 7);
                buf[i] = ((x * 3) >> 2) + ((ex_sin_q15(b) * p2) >> 8);
                a += inc; b += inc >> 1;
            }
            break;
        case 1: {
            uint32_t ratio = 1u + (uint32_t)(p2 >> 5);
            int32_t idx = (p1 * (int32_t)(s->penv >> 12)) >> 7;
            for (i = 0; i < ZB_HALF; i++, inc += (uint32_t)di) {
                int32_t m = (ex_sin_q15(b) * idx) >> 2;
                buf[i] = ex_sin_q15(a + (uint32_t)(m << 4));
                a += inc; b += inc * ratio;
            }
            break;
        }
        case 2: {
            uint32_t w = 0x80000000u - (uint32_t)p1 * 0x00f00000u;
            int32_t f = zb_fc24[clampi(p2 + (int32_t)(s->penv >> 19), 0, 127)];
            for (i = 0; i < ZB_HALF; i++, inc += (uint32_t)di) {
                int32_t x = a < w ? 24000 : -24000;
                ZB_SVF(lo, bd, x, f, 20000, h);
                buf[i] = lo; a += inc;
            }
            break;
        }
        case 3: {
            uint32_t det = (inc >> 8) * (uint32_t)(p1 >> 1);
            for (i = 0; i < ZB_HALF; i++, inc += (uint32_t)di, ap++) {
                int32_t v = (ex_sin_q15(a) + ex_sin_q15(b)) >> 1;
                if (ap < 300) v += (((ZB_RND(nz) * p2) >> 7) * (300 - ap) * 218) >> 16;
                buf[i] = v; a += inc; b += inc + det;
            }
            break;
        }
        case 4: {
            int32_t q = clampi(q1 / 8, 40, 32767), len = 24 + p2 * 4;
            for (i = 0; i < ZB_HALF; i++, ap++) {
                int32_t ex = ap < len ? ZB_RND(nz) : 0;
                ZB_SVF(lo, bd, ex, f_inc, q, h);
                buf[i] = bd * 2;
            }
            break;
        }
        case 5: {
            int32_t f = clampi(f_inc * (1 + ((p2 * (int32_t)(s->penv >> 16)) >> 9)), 20, 30000);
            int32_t q = clampi(q1, 3000, 32767);
            for (i = 0; i < ZB_HALF; i++, inc += (uint32_t)di) {
                int32_t x = ((int32_t)(a >> 16) - 32768) >> 1;
                ZB_SVF(lo, bd, x, f, q, h);
                buf[i] = lo; a += inc;
            }
            break;
        }
        case 6: {
            int32_t f = zb_fc24[64 + (p2 >> 1)], nb = 127 - p1;
            uint32_t j2 = inc + (inc >> 1) - (inc >> 5);
            for (i = 0; i < ZB_HALF; i++) {
                int32_t body = (ex_sin_q15(a) + ex_sin_q15(b)) >> 1, n = ZB_RND(nz);
                ZB_SVF(lo, bd, n, f, 20000, h);
                buf[i] = (body * p1 + ((h + bd) >> 1) * nb) >> 7;
                a += inc; b += j2;
            }
            break;
        }
        case 7: {
            int32_t f = zb_fc24[60 + (p2 >> 1)], k = s->hold;
            for (i = 0; i < ZB_HALF; i++, ap++) {
                int32_t g = 32767;
                if (ap < 3 * clap_sp) {
                    if (++k >= clap_sp) k = 0;
                    g = 32767 - k * clap_rcp;
                }
                ZB_SVF(lo, bd, ZB_RND(nz), f, 9000, h);
                buf[i] = (bd * (g >> 7)) >> 8;
            }
            s->hold = k;
            break;
        }
        case 8: {
            uint32_t r = inc + ((inc >> 7) * (uint32_t)(p1 + 32));
            int32_t f = clampi(f_inc * 2, 20, 30000);
            for (i = 0; i < ZB_HALF; i++) {
                int32_t x = ((int32_t)(a ^ b) < 0) ? 20000 : -20000;
                if (p2) x += (ZB_RND(nz) * p2) >> 7;
                ZB_SVF(lo, bd, x, f, 12000, h);
                buf[i] = bd; a += inc; b += r;
            }
            break;
        }
        case 9: {
            uint32_t c = s->ph[2], d = s->ph[3], e = s->ph[4], g = s->ph[5];
            uint32_t ia = (inc >> 8) * zb_hat_ratio[0], ib = (inc >> 8) * zb_hat_ratio[1];
            uint32_t ic = (inc >> 8) * zb_hat_ratio[2], id = (inc >> 8) * zb_hat_ratio[3];
            uint32_t ie = (inc >> 8) * zb_hat_ratio[4], ig = (inc >> 8) * zb_hat_ratio[5];
            int32_t f = zb_fc24[64 + (p2 >> 1)], nm = 127 - p1;
            for (i = 0; i < ZB_HALF; i++) {
                int32_t m = (int32_t)((a >> 31) + (b >> 31) + (c >> 31) + (d >> 31) + (e >> 31) + (g >> 31));
                int32_t x = (3 - m) * 10000;
                a += ia; b += ib; c += ic; d += id; e += ie; g += ig;
                if (nm) x = (x * p1 + ZB_RND(nz) * nm) >> 7;
                ZB_SVF(lo, bd, x, f, 16000, h);
                buf[i] = h;
            }
            s->ph[2] = c; s->ph[3] = d; s->ph[4] = e; s->ph[5] = g;
            break;
        }
        case 10: {
            int32_t f = clampi(f_inc * 4, 20, 30000), q = clampi(q1, 1500, 32767), nb = 127 - p2;
            for (i = 0; i < ZB_HALF; i++) {
                ZB_SVF(lo, bd, ZB_RND(nz), f, q, h);
                buf[i] = (bd * nb + h * p2) >> 7;
            }
            break;
        }
        default: {
            uint32_t step = inc * (uint32_t)(1 + (p1 >> 3));
            uint16_t l = s->lfsr;
            int32_t hold = s->hold;
            for (i = 0; i < ZB_HALF; i++) {
                uint32_t bef = a;
                a += step;
                if (a < bef) {
                    uint16_t bit = (l ^ (l >> 1)) & 1u;
                    l = (l >> 1) | (uint16_t)(bit << 14);
                    if (p2 >= 64) l = (uint16_t)((l & ~0x40u) | (bit << 6));
                    hold = (l & 1u) ? 20000 : -20000;
                }
                buf[i] = hold;
            }
            s->lfsr = l; s->hold = hold;
            break;
        }
        }
        s->ph[0] = a; s->ph[1] = b; s->noise = nz;
        s->low1 = lo; s->band1 = bd; s->age = (int16_t)ap;
    }

    {
        int32_t ad = (amp * drive) >> 8, dad = (da * drive) >> 8;
        for (i = 0; i < ZB_HALF; i++, ad += dad) {
            int32_t v = zb_soft((buf[i] * (ad >> 4)) >> 11);
            if (comp) {
                int32_t r = v < 0 ? -v : v;
                s->cenv += r > s->cenv ? (r - s->cenv) >> 3 : (r - s->cenv) >> 11;
                v = clampi((v * cg) >> 12, -32767, 32767);
            }
            buf[i] = v;
        }
    }
    if ((send || s->dlive) && dl) {
        int32_t dacc = s->dacc, dprev = s->dprev, dcur = s->dcur, dlp = s->dlp, sub = s->dsub;
        uint32_t dw = s->dw;
        for (i = 0; i < ZB_HALF; i++) {
            int32_t wet, aw;
            dacc += (buf[i] * send) >> 7;
            wet = dprev + (((dcur - dprev) * sub) >> 1);
            if (++sub == 2) {
                int32_t d, w;
                sub = 0;
                s->wow += 0x00280000u;
                d = dtime + (ex_sin_q15(s->wow) >> 13);
                dprev = dcur;
                dcur = (int32_t)dl[(dw - (uint32_t)d) & 4095u] << 8;
                dlp += (dcur - dlp) >> 2;
                w = (dacc >> 1) + ((zb_soft(dlp) * fdbk) >> 7);
                w = w >= 0 ? (w >> 8) : -((-w) >> 8);
                dl[dw & 4095u] = (int8_t)clampi(w, -127, 127);
                dw++; dacc = 0;
            }
            aw = wet < 0 ? -wet : wet;
            if (aw > wetpk) wetpk = aw;
            buf[i] = clampi(buf[i] + wet, -32767, 32767);
        }
        s->dacc = dacc; s->dprev = dprev; s->dcur = dcur; s->dlp = dlp; s->dsub = sub; s->dw = dw;
        if (wetpk > 48 || (send && s->amp >= 256u)) s->dlive = dtime / 8 + 2;
        else if (s->dlive) s->dlive--;
    }

    if (voic >= 2) {
        for (i = 0; i < ZB_HALF; i++) out16[2 * i] = out16[2 * i + 1] = (int16_t)buf[i];
    } else {
        int32_t last = s->last;
        for (i = 0; i < ZB_HALF; i++) {
            out16[2 * i]     = (int16_t)((last + buf[i]) >> 1);
            out16[2 * i + 1] = (int16_t)buf[i];
            last = buf[i];
        }
    }
    s->last = buf[ZB_HALF - 1];
}

/* ---- 5. LYRA (Machine 90) ---------------------------------------------- */
#define LY_DLEN 3760
static const int32_t ly_intv_ratio[11] = {
    4096, 4871, 5161, 5468, 6138, 6502, 7299, 8192, 9742, 10935, 12275
};
static const int8_t ly_detn_share[4] = { -16, 16, -11, 21 };
static int16_t ly_link_v[8][8];
static int16_t ly_link_d[8][8];

static inline int32_t ly_tri(uint32_t ph)
{
    int32_t x = (int32_t)(ph + 0x40000000u) >> 15, sg = x >> 31;
    return (x ^ sg) - sg - 16384;
}
static inline int32_t ly_clip(int32_t v) { return v < -32767 ? -32767 : (v > 32767 ? 32767 : v); }
static inline int32_t ly_sat(int32_t x)
{
    int32_t x2;
    if (x <= -32767) return -32767;
    if (x >= 32767)  return 32767;
    x2 = (x * x) >> 15;
    return (x * (49152 - ((x2 * 16384) >> 15))) >> 15;
}
static inline int32_t ly_fold(int32_t x, int32_t g)
{
    int32_t y = (x * g) >> 8;
    return y < -32767 ? -65534 - y : (y > 32767 ? 65534 - y : y);
}
static uint32_t ly_xorshift(uint32_t *s)
{
    uint32_t x = *s ? *s : 0x9e3779b9u;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return *s = x;
}
static uint32_t ly_detune(uint32_t u, int32_t dev)
{
    return u + (uint32_t)((int32_t)(u >> 16) * dev + (((int32_t)(u & 0xffffu) * dev) >> 16));
}

void ly_voice_init(struct ly_voice *v, int16_t *line, uint32_t seed)
{
    int i;
    for (i = 0; i < 4; i++) { v->ph[i] = 0u; v->last[i] = v->walk[i] = v->goal[i] = v->wait[i] = v->ms[i] = 0; }
    v->la = v->lb = 0u;
    v->hs = v->held = 0; v->cx = 12345;
    v->fl = v->fe = v->tl = v->fp = v->fq0 = v->fq1 = 0;
    v->dc = v->ldc = v->tdc = v->odc = 0;
    v->acc = v->lp = v->dt = v->tap0 = v->tap1 = v->w = 0;
    v->rnd = 0x9e3779b9u + seed * 7919u;
    v->par.key[0] = 0u;
    if (line) for (i = 0; i < LY_DLEN; i++) line[i] = 0;
}

void ly_voice_render(struct ly_voice *s, int16_t *line, const uint8_t *p, int32_t pitch_q7,
                     uint8_t slot_idx, uint8_t lyra_awake_mask, int16_t *out16)
{
    struct ly_par *pp = &s->par;
    int changed = 0, k, i;
    uint32_t base, inc[4];
    int32_t hsv[32];
    if (!line) { for (i = 0; i < 32; i++) out16[i] = 0; return; }

    for (k = 0; k < 13; k++) {
        uint8_t kv = p[k] & 127u;
        if (kv != pp->key[k + 1]) { pp->key[k + 1] = kv; changed = 1; }
    }
    if (changed || pp->key[0] != 0xa5u) {
        int32_t shrp = p[0], mod = p[1], src = clampi((p[2] * 6) / 128, 0, 5);
        int32_t detn = p[3], intv = clampi((p[4] * 11) / 128, 0, 10), fbk = p[5];
        int32_t rta = p[6], rtb = p[7], logic = clampi((p[8] * 6) / 128, 0, 5);
        int32_t vib = p[9], dtime = p[10], dly = p[11], dmod = p[12];
        int32_t oct;
        pp->key[0] = 0xa5u;
        pp->src = (uint8_t)src; pp->intv = (uint8_t)intv; pp->logic = (uint8_t)logic;
        pp->g     = 256 + ((shrp < 64 ? shrp * shrp : 4096) >> 1);
        pp->drv   = shrp > 64 ? 256 + ((shrp - 64) * (shrp - 64) * 1792) / 3969 : 0;
        pp->dbias = shrp > 64 ? (shrp - 64) * 224 : 0;
        pp->dzero = ly_sat(pp->dbias);
        pp->amt   = mod < 72 ? mod * mod : 5184;
        pp->famt  = fbk < 88 ? (fbk * fbk) >> 2 : 1936;
        pp->vd    = vib * vib;
        pp->ia    = (uint32_t)((4474 * exp2q(rta * 195, &oct)) >> 13) << oct;
        pp->ib    = (uint32_t)((4474 * exp2q(rtb * 195, &oct)) >> 13) << oct;
        pp->wet   = dly < 64 ? (dly * 90) / 64 : 90;
        pp->dry   = 128 - (pp->wet * 26) / 90;
        pp->regen = dly < 32 ? 0 : ((dly - 32) * (dly - 32) * 32440) / 9025;
        pp->dm2   = dmod * dmod;
        pp->target = ((24 * 256 * exp2q(dtime * 117, &oct)) >> 13) << oct;
        pp->fmd   = mod > 48 ? ((mod - 48) * (mod - 48) * 16129) / 6241 : 0;
        pp->gfb   = fbk > 64 ? 256 + ((fbk - 64) * (fbk - 64) * 256) / 3969 : 256;
        pp->fbfm  = fbk > 64 ? ((fbk - 64) * (fbk - 64) * 12288) / 3969 : 0;
        pp->gin   = dly > 64 ? 256 + ((dly - 64) * (dly - 64) * 384) / 3969 : 256;
        pp->ds2   = dmod > 64 ? ((dmod - 64) * (dmod - 64) * 16129) / 3969 : 0;
        pp->dd    = (detn * detn * 84) >> 10;
        pp->dw    = detn * detn;
    }

    base = inc_from_q7(pitch_q7);
    {
        uint32_t r2 = (base >> 10) * (uint32_t)(ly_intv_ratio[pp->intv] >> 6);
        int32_t dd = pp->dd, dw = pp->dw;
        for (k = 0; k < 4; k++) {
            if (--s->wait[k] <= 0) {
                uint32_t r = ly_xorshift(&s->rnd);
                s->goal[k] = ((int32_t)(r >> 17) - 16384) * 2;
                s->wait[k] = 200 + (int32_t)((r >> 3) & 511u);
            }
            s->walk[k] += (s->goal[k] - s->walk[k]) >> 8;
            inc[k] = ly_detune(k < 2 ? base : r2, ((dd * ly_detn_share[k]) >> 4) + ((s->walk[k] * dw) >> 19));
        }
    }

    /* HYPER LFO pass */
    {
        uint32_t la = s->la, lb = s->lb, ia = pp->ia, ib = pp->ib;
        int32_t hs = s->hs, h;
        for (i = 0; i < 32; i++) {
            la += ia; lb += ib;
            if (pp->logic == 0u) h = (ly_tri(la) + ly_tri(lb)) >> 1;
            else if (pp->logic <= 3u) {
                uint32_t tt = (pp->logic == 1u) ? 8u : ((pp->logic == 2u) ? 14u : 6u);
                h = ((tt >> (((la >> 31) << 1) | (lb >> 31))) & 1u) ? 32767 : -32767;
            } else if (pp->logic == 4u) {
                if (la < ia) s->held = (int32_t)(ly_xorshift(&s->rnd) >> 16) - 32768;
                h = s->held;
            } else {
                if (la < ia) {
                    int32_t cx = s->cx, y = (cx * (32768 - cx)) >> 15;
                    int32_t r = 14336 + (((ly_tri(lb) + 32769) * 2007) >> 16);
                    cx = (y * r) >> 12;
                    s->cx = (cx <= 0 || cx >= 32767) ? 12345 : cx;
                }
                h = s->cx * 2 - 32767;
            }
            hsv[i] = hs += (h - hs) >> 4;
        }
        s->la = la; s->lb = lb; s->hs = hs;
    }

    if (s->cx <= 0 || s->cx >= 32767) s->cx = 12345;
    if (s->dt < (2 << 8)) s->dt = pp->target;

    {
        uint32_t p0 = s->ph[0], p1 = s->ph[1], p2 = s->ph[2], p3 = s->ph[3];
        int32_t l0 = s->last[0], l1 = s->last[1], l2 = s->last[2], l3 = s->last[3];
        int32_t acc = s->acc, tap0 = s->tap0, tap1 = s->tap1, dt = s->dt, w = s->w;
        int32_t fd = 0, fq0 = s->fq0, fq1 = s->fq1;
        uint32_t c0 = inc[0], c1 = inc[1], c2 = inc[2], c3 = inc[3];
        int trk = (pp->src == 5u && slot_idx < 8u);
        uint8_t pt = slot_idx ^ 1u;
        const int16_t *pv = (trk && (lyra_awake_mask & (1u << pt))) ? ly_link_v[pt] : 0;
        const int16_t *pd = (trk && (lyra_awake_mask & (1u << pt))) ? ly_link_d[pt] : 0;
        int dcb = pp->drv || pp->famt || (pp->amt && (pp->src == 4u || trk));

        for (i = 0; i < 32; i++) {
            int32_t ph4 = (i & 3) + 1, hs = hsv[i], d = tap0 + (((tap1 - tap0) * ph4) >> 2);
            int32_t s0 = 0, s1 = 0, s2 = 0, s3 = 0, o0, o1, o2, o3, m;
            uint32_t q0, q1, q2, q3;
            if (pp->amt) {
                switch (pp->src) {
                case 0: s0 = l0; s1 = l1; s2 = l2; s3 = l3; break;
                case 1: s0 = s1 = (l2 + l3) >> 1; s2 = s3 = (l0 + l1) >> 1; break;
                case 2: s0 = s1 = s2 = s3 = hs; break;
                case 3: s0 = l1; s1 = l2; s2 = l3; s3 = l0; break;
                case 4: s0 = s1 = s2 = s3 = d; break;
                default: s0 = s1 = s2 = s3 = pv ? pv[i >> 2] : 0; break;
                }
            }
            if (pp->famt) {
                fd = (pp->gfb != 256) ? (fq0 + (((fq1 - fq0) * ph4) >> 2)) : (trk ? (pd ? pd[i >> 2] : 0) : ly_clip(d));
            }
            if (ph4 == 1) {
                c0 = inc[0]; c1 = inc[1]; c2 = inc[2]; c3 = inc[3];
                if (pp->vd) {
                    int32_t dv = (hs * pp->vd) >> 13;
                    if (dv < 0) dv >>= 1;
                    dv >>= 6;
                    c0 += (uint32_t)((int32_t)(c0 >> 10) * dv); c1 += (uint32_t)((int32_t)(c1 >> 10) * dv);
                    c2 += (uint32_t)((int32_t)(c2 >> 10) * dv); c3 += (uint32_t)((int32_t)(c3 >> 10) * dv);
                }
                if (pp->fmd || pp->fbfm) {
                    int32_t fb, f0, f1, f2, f3, ad = fd < 0 ? -fd : fd;
                    s->ms[0] += (s0 - s->ms[0]) >> 5; s->ms[1] += (s1 - s->ms[1]) >> 5;
                    s->ms[2] += (s2 - s->ms[2]) >> 5; s->ms[3] += (s3 - s->ms[3]) >> 5;
                    s->fl += (fd - s->fl) >> 5; s->fe += (ad - s->fe) >> 6;
                    fb = ((s->fl + s->fe) * pp->fbfm) >> 15;
                    f0 = (((s->ms[0] * pp->fmd) >> 15) + fb) >> 4;
                    f1 = (((s->ms[1] * pp->fmd) >> 15) + fb) >> 4;
                    f2 = (((s->ms[2] * pp->fmd) >> 15) + fb) >> 4;
                    f3 = (((s->ms[3] * pp->fmd) >> 15) + fb) >> 4;
                    if (f0 < -900) f0 = -900; if (f1 < -900) f1 = -900;
                    if (f2 < -900) f2 = -900; if (f3 < -900) f3 = -900;
                    c0 += (uint32_t)((int32_t)(c0 >> 10) * f0); c1 += (uint32_t)((int32_t)(c1 >> 10) * f1);
                    c2 += (uint32_t)((int32_t)(c2 >> 10) * f2); c3 += (uint32_t)((int32_t)(c3 >> 10) * f3);
                }
            }
            p0 += c0; p1 += c1; p2 += c2; p3 += c3;
            q0 = p0; q1 = p1; q2 = p2; q3 = p3;
            if (pp->amt) {
                q0 += (uint32_t)(s0 * pp->amt) << 3; q1 += (uint32_t)(s1 * pp->amt) << 3;
                q2 += (uint32_t)(s2 * pp->amt) << 3; q3 += (uint32_t)(s3 * pp->amt) << 3;
            }
            if (pp->famt) {
                uint32_t pfb = (uint32_t)(fd * pp->famt) << 4;
                q0 += pfb; q1 += pfb; q2 += pfb; q3 += pfb;
            }
            {
                int32_t r0 = ly_tri(q0), r1 = ly_tri(q1), r2 = ly_tri(q2), r3 = ly_tri(q3);
                l0 = (l0 + r0) >> 1; l1 = (l1 + r1) >> 1; l2 = (l2 + r2) >> 1; l3 = (l3 + r3) >> 1;
                if (pp->g != 256) {
                    o0 = ly_clip((r0 * pp->g) >> 8); o1 = ly_clip((r1 * pp->g) >> 8);
                    o2 = ly_clip((r2 * pp->g) >> 8); o3 = ly_clip((r3 * pp->g) >> 8);
                } else { o0 = r0; o1 = r1; o2 = r2; o3 = r3; }
            }
            m = (o0 + o1 + o2 + o3) >> 2;
            if (pp->drv) m = ly_sat(((m * pp->drv) >> 8) + pp->dbias) - pp->dzero;
            if (dcb) { if (ph4 == 4) s->dc += (m * 256 - s->dc) >> 8; m -= s->dc >> 8; }
            acc += m;
            if (ph4 == 4) {
                int32_t in = acc >> 2, dd2, ri, f, a, b, din;
                acc = 0;
                if (pp->gin != 256) in = ly_fold(in, pp->gin);
                s->lp += (in - s->lp) >> 1;
                dt += (pp->target - dt) >> 7;
                dd2 = dt;
                if (pp->dm2) dd2 += ((dt >> 6) * ((hs * pp->dm2) >> 15)) >> 9;
                if (pp->ds2) { s->tl += (tap1 - s->tl) >> 6; dd2 += ((dt >> 6) * ((s->tl * pp->ds2) >> 15)) >> 9; }
                dd2 = clampi(dd2, 2 << 8, (LY_DLEN - 2) << 8);
                ri = w - (dd2 >> 8); if (ri < 0) ri += LY_DLEN;
                f = dd2 & 255; a = line[ri]; b = line[ri > 0 ? ri - 1 : LY_DLEN - 1];
                tap0 = tap1; tap1 = a + (((b - a) * f) >> 8);
                if (pp->ds2) { s->tdc += (tap1 * 256 - s->tdc) >> 9; tap1 -= s->tdc >> 8; }
                if (pp->gfb != 256) {
                    int32_t xs = trk ? (pd ? pd[i >> 2] : 0) : tap1;
                    fq0 = fq1; s->fp += (ly_fold(xs, pp->gfb) - s->fp) >> 1; fq1 = s->fp;
                }
                din = ly_sat(s->lp + ((tap1 * pp->regen) >> 15));
                s->ldc += (din * 256 - s->ldc) >> 9;
                line[w] = (int16_t)ly_clip(din - (s->ldc >> 8));
                if (++w == LY_DLEN) w = 0;
                if (slot_idx < 8u) {
                    ly_link_v[slot_idx][i >> 2] = (int16_t)ly_clip(m);
                    ly_link_d[slot_idx][i >> 2] = (int16_t)ly_clip(tap1);
                }
            }
            {
                int32_t o = ly_clip((m * pp->dry + d * pp->wet) >> 7);
                if (pp->drv) { if (ph4 == 4) s->odc += (o * 256 - s->odc) >> 8; o = ly_clip(o - (s->odc >> 8)); }
                out16[i] = (int16_t)o;
            }
        }
        s->ph[0] = p0; s->ph[1] = p1; s->ph[2] = p2; s->ph[3] = p3;
        s->last[0] = l0; s->last[1] = l1; s->last[2] = l2; s->last[3] = l3;
        s->fq0 = fq0; s->fq1 = fq1; s->acc = acc; s->tap0 = tap0; s->tap1 = tap1; s->dt = dt; s->w = w;
    }
}

/* ---- 6. STRING period helper (without 64-bit divide!) -------------------- */
uint32_t ks_period_from_pitch_q7(int32_t pitch_q7)
{
    uint32_t inc = inc_from_q7(pitch_q7);
    uint32_t shift = 0u, norm, inv;
    if (inc < 2048u) inc = 2048u;
    while ((inc >> shift) >= (1u << 16)) shift++;
    norm = inc >> shift; /* in [32768, 65535] */
    inv = (1u << 31) / norm; /* 2^31 / norm in [32768, 65536] */
    /* period_q8 = 2^40 / inc = (2^31 / norm) * 2^(9 - shift) */
    if (shift <= 9u) return inv << (9u - shift);
    return inv >> (shift - 9u);
}
