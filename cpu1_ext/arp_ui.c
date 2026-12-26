/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Unified-1 16-Step Visual ARP Editor with Access Virus-style GROOVE presets + velocity accents.
 *   - struct arp_ui_trk kept exact 24 B (C2R8 persistence stays 890 B!); step_vel lives in BSS.
 *   - Encoders A-H: MODE / RATE / OCT / LEN / GATE / HOLD / GROOVE / OFFS
 *   - TRIG 1..16: toggle step ON/OFF; LEFT/RIGHT: step cursor; UP/DOWN: +-semitone offset
 *   - YES: quick-toggle ARP ON/OFF; NO: close overlay */
#pragma GCC optimize("Os", "no-tree-loop-distribute-patterns")
#include <stdint.h>
#include "digitakt-mk1/core3.h"
#include "../common/protocol.h"
#include "../common/ext_api.h"
#include "ui_gfx.h"

#define KEY_YES    12
#define KEY_NO     13
#define KEY_UP     14
#define KEY_DOWN   15
#define KEY_LEFT   16
#define KEY_RIGHT  17
#define KEY_TRK     2
#define KEY_TEMPO   8
#define KEY_PAGE   18
#define KEY_LFO    23
#define KEY_TRIG1  24
#define KF_DOWN    0x01
#define KF_REPEAT  0x08

#define FW_ACTIVE_TRK (*(volatile int32_t *)0x4197c6b4u)

#define ARP_GROOVE_CNT 16u

/* Exact 24 B struct embedded in C2R8 rack_persist_blob — DO NOT ADD FIELDS! */
struct arp_ui_trk {
    uint8_t  mode;
    uint8_t  rate;
    uint8_t  oct;
    uint8_t  len;
    uint8_t  gate;
    uint8_t  hold;
    uint16_t step_mask;
    int8_t   step_ofs[16];
};

struct arp_ui_trk g_arp_ui[8];
static uint8_t g_arp_vel[8][16];    /* 2-bit tier per step: 0=norm, 1=ghost, 2=soft, 3=accent */
static uint8_t g_arp_groove[8];

struct arp_groove {
    const char name[5];
    uint8_t  len;
    uint8_t  gate;
    uint16_t mask;
    uint32_t vel_bits;              /* 2 bits per step (s=0 -> bits 0..1) */
    uint8_t  ofs_pk[8];             /* 2x 4-bit indices into g_groove_ofs_lut[] */
};

static const int8_t g_groove_ofs_lut[8] = { 0, 3, 5, 7, 10, 12, -5, -12 };

#define PK2(a,b) ((uint8_t)((a) | ((b) << 4)))
#define OFS16(a,b,c,d,e,f,g,h,i,j,k,l,m,n,o,p) \
    { PK2(a,b), PK2(c,d), PK2(e,f), PK2(g,h), PK2(i,j), PK2(k,l), PK2(m,n), PK2(o,p) }

/* Indices: 0=0, 1=+3, 2=+5, 3=+7, 4=+10, 5=+12, 6=-5, 7=-12 */
#define Z 0
#define T 1
#define F 2
#define S 3
#define X 4
#define O 5
#define N 6
#define D 7

/* Pack 16 2-bit velocity tiers: 0=100%, 1=50% ghost, 2=75% soft, 3=127% accent */
#define VEL16(a,b,c,d,e,f,g,h,i,j,k,l,m,n,o,p) \
    ((uint32_t)(a)|((uint32_t)(b)<<2)|((uint32_t)(c)<<4)|((uint32_t)(d)<<6)| \
     ((uint32_t)(e)<<8)|((uint32_t)(f)<<10)|((uint32_t)(g)<<12)|((uint32_t)(h)<<14)| \
     ((uint32_t)(i)<<16)|((uint32_t)(j)<<18)|((uint32_t)(k)<<20)|((uint32_t)(l)<<22)| \
     ((uint32_t)(m)<<24)|((uint32_t)(n)<<26)|((uint32_t)(o)<<28)|((uint32_t)(p)<<30))

static const struct arp_groove g_grooves[ARP_GROOVE_CNT] = {
    { "INIT", 16, 72, 0xFFFFu, VEL16(0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0), OFS16(Z,Z,Z,Z,Z,Z,Z,Z,Z,Z,Z,Z,Z,Z,Z,Z) },
    { "TRNC", 16, 62, 0xEFFBu, VEL16(3,1,2,3,0,1,3,2,3,1,2,3,0,1,3,1), OFS16(Z,Z,Z,O,Z,Z,Z,O,Z,Z,Z,S,Z,Z,O,Z) },
    { "EUCL", 16, 56, 0x2491u, VEL16(3,0,0,0,2,0,0,3,0,0,2,0,0,3,0,0), OFS16(Z,Z,Z,Z,S,Z,Z,O,Z,Z,F,Z,Z,O,Z,Z) },
    { "BASS", 16, 64, 0xDB6Du, VEL16(3,0,2,3,0,1,3,2,3,0,2,3,0,1,3,2), OFS16(Z,Z,O,Z,Z,Z,O,Z,Z,Z,O,Z,Z,S,O,Z) },
    { "SYNC", 16, 52, 0xAAAAu, VEL16(0,3,0,2,0,3,0,1,0,3,0,2,0,3,0,1), OFS16(Z,Z,Z,S,Z,O,Z,Z,Z,Z,Z,S,Z,O,Z,F) },
    { "OCT+",  8, 70, 0x00FFu, VEL16(3,2,3,2,3,2,3,2,0,0,0,0,0,0,0,0), OFS16(Z,O,Z,O,Z,O,Z,O,Z,Z,Z,Z,Z,Z,Z,Z) },
    { "OCT2",  8, 58, 0x00FFu, VEL16(3,1,3,2,3,1,3,2,0,0,0,0,0,0,0,0), OFS16(Z,Z,O,D,Z,Z,O,D,Z,Z,Z,Z,Z,Z,Z,Z) },
    { "5TH",   8, 74, 0x00FFu, VEL16(3,2,3,1,3,2,3,1,0,0,0,0,0,0,0,0), OFS16(Z,S,O,S,Z,S,O,S,Z,Z,Z,Z,Z,Z,Z,Z) },
    { "MIN7",  8, 76, 0x00FFu, VEL16(3,2,2,3,2,2,3,1,0,0,0,0,0,0,0,0), OFS16(Z,T,S,X,O,X,S,T,Z,Z,Z,Z,Z,Z,Z,Z) },
    { "STAB", 16, 40, 0x4925u, VEL16(3,0,3,0,0,3,0,0,3,0,0,2,0,0,3,0), OFS16(Z,Z,Z,Z,Z,Z,Z,Z,Z,Z,Z,S,Z,Z,O,Z) },
    { "GALL", 12, 48, 0x0DB6u, VEL16(0,3,2,0,3,2,0,3,1,0,3,2,0,0,0,0), OFS16(Z,Z,O,Z,Z,O,Z,Z,S,Z,Z,O,Z,Z,Z,Z) },
    { "DROP", 16, 92, 0x0909u, VEL16(3,0,0,2,0,0,0,0,3,0,0,2,0,0,0,0), OFS16(Z,Z,Z,N,Z,Z,Z,Z,Z,Z,Z,S,Z,Z,Z,Z) },
    { "SKIP", 16, 46, 0xD249u, VEL16(3,0,0,2,0,0,3,0,0,1,0,0,3,0,2,3), OFS16(Z,Z,Z,S,Z,Z,O,Z,Z,F,Z,Z,Z,Z,S,O) },
    { "ROLL",  8, 36, 0x00FFu, VEL16(3,1,1,2,3,1,2,3,0,0,0,0,0,0,0,0), OFS16(Z,Z,Z,Z,O,O,O,O,Z,Z,Z,Z,Z,Z,Z,Z) },
    { "ACID", 16, 54, 0xDF7Bu, VEL16(3,1,0,3,2,1,3,0,3,1,2,0,3,1,3,2), OFS16(Z,Z,O,Z,Z,O,S,Z,Z,Z,O,Z,T,Z,O,D) },
    { "GATE", 16, 86, 0xF7DEu, VEL16(0,3,2,3,2,0,3,2,3,2,0,3,3,2,3,1), OFS16(Z,Z,Z,Z,Z,Z,Z,Z,Z,Z,Z,Z,Z,Z,Z,Z) }
};
#undef Z
#undef T
#undef F
#undef S
#undef X
#undef O
#undef N
#undef D

static const struct ext_host_api *g_host;
static uint8_t g_sel_trk;     /* 0..7 (MIDI tracks 9..16) */
static uint8_t g_sel_step;    /* 0..15 */
static uint8_t g_last_mode = 2u; /* UP */
static uint8_t g_last_disp = 0xFFu;
static uint8_t g_last_knob = 0xFFu;
static uint8_t g_last_knob_ttl;
static uint8_t g_resync_mt, g_resync_item, g_resync_active, g_seen_ready;
static struct ui_enc_state g_arp_enc[8];

static const char *const g_arp_modes[8] = { "OFF","TRUE","UP","DOWN","CYC","SHUF","RND","CHRD" };
static const char *const g_arp_rates[8] = { "1/4","1/8","1/8T","1/16","1/16T","1/32","1/32T","1/64" };

static int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

static uint8_t active_mt(void)
{
    int32_t t = FW_ACTIVE_TRK;
    return (t >= 8 && t < 16) ? (uint8_t)(t - 8) : g_sel_trk;
}

static void push_cfg(uint8_t mt, uint8_t param, uint8_t val)
{
    if (g_host && g_host->push_delta) {
        g_host->push_delta((uint8_t)(D_OP_ARP_CFG | (mt & 7u)), param, val, 0u);
    }
}

static void push_step(uint8_t mt, uint8_t step)
{
    if (g_host && g_host->push_delta) {
        const struct arp_ui_trk *a = &g_arp_ui[mt];
        g_host->push_delta((uint8_t)(D_OP_ARP_STEP | (mt & 7u)),
                           step,
                           (uint8_t)a->step_ofs[step],
                           (uint8_t)(((g_arp_vel[mt][step] & 3u) << 1) |
                                     ((a->step_mask >> step) & 1u)));
    }
}

static void apply_groove(uint8_t mt, uint8_t gid)
{
    const struct arp_groove *g = &g_grooves[gid & 15u];
    struct arp_ui_trk *a = &g_arp_ui[mt];
    uint8_t s;
    g_arp_groove[mt] = (uint8_t)(gid & 15u);
    a->len = g->len;
    a->gate = g->gate;
    a->step_mask = g->mask;
    push_cfg(mt, 3u, a->len);
    push_cfg(mt, 4u, a->gate);
    for (s = 0; s < 16u; s++) {
        a->step_ofs[s] = g_groove_ofs_lut[(g->ofs_pk[s >> 1] >> ((s & 1u) << 2)) & 7u];
        g_arp_vel[mt][s] = (uint8_t)((g->vel_bits >> (s * 2u)) & 3u);
        push_step(mt, s);
    }
}

void arp_ui_reset_defaults(void)
{
    uint8_t m, s;
    for (m = 0; m < 8u; m++) {
        g_arp_ui[m].mode      = 0u;
        g_arp_ui[m].rate      = 3u;
        g_arp_ui[m].oct       = 1u;
        g_arp_ui[m].len       = 16u;
        g_arp_ui[m].gate      = 72u;
        g_arp_ui[m].hold      = 0u;
        g_arp_ui[m].step_mask = 0xFFFFu;
        g_arp_groove[m]       = 0u;
        for (s = 0; s < 16u; s++) {
            g_arp_ui[m].step_ofs[s] = 0;
            g_arp_vel[m][s] = 0u;
        }
    }
}

void arp_ui_export_vel(uint8_t out_packed[32])
{
    uint8_t m, s;
    for (m = 0; m < 8u; m++) {
        for (s = 0; s < 4u; s++) {
            out_packed[m * 4u + s] = (uint8_t)(
                (g_arp_vel[m][s * 4u + 0u] & 3u) |
                ((g_arp_vel[m][s * 4u + 1u] & 3u) << 2) |
                ((g_arp_vel[m][s * 4u + 2u] & 3u) << 4) |
                ((g_arp_vel[m][s * 4u + 3u] & 3u) << 6));
        }
    }
}

void arp_ui_import_vel(const uint8_t in_packed[32])
{
    uint8_t m, s;
    for (m = 0; m < 8u; m++) {
        for (s = 0; s < 4u; s++) {
            uint8_t b = in_packed[m * 4u + s];
            g_arp_vel[m][s * 4u + 0u] = (uint8_t)(b & 3u);
            g_arp_vel[m][s * 4u + 1u] = (uint8_t)((b >> 2) & 3u);
            g_arp_vel[m][s * 4u + 2u] = (uint8_t)((b >> 4) & 3u);
            g_arp_vel[m][s * 4u + 3u] = (uint8_t)((b >> 6) & 3u);
        }
    }
}

void arp_ui_init(const struct ext_host_api *api)
{
    g_host = api;
    g_sel_trk = 0u;
    g_sel_step = 0u;
    g_last_mode = 2u;
    g_last_disp = 0xFFu;
    g_last_knob = 0xFFu;
    g_last_knob_ttl = 0u;
    g_resync_active = 0u;
    g_seen_ready = 0u;
    arp_ui_reset_defaults();
}

void arp_ui_resync_start(void)
{
    g_resync_mt     = 0u;
    g_resync_item   = 0u;
    g_resync_active = 1u;
    g_last_disp     = 0xFFu;
}

void arp_ui_tick(void)
{
    uint8_t mt = active_mt();
    if (!g_host) return;
    ui_enc_tick(g_arp_enc, 8);
    if (g_last_knob_ttl > 0u) {
        if (--g_last_knob_ttl == 0u) g_last_knob = 0xFFu;
    }
    if (RACK_DIAG->status == 4u && !g_seen_ready) {
        g_seen_ready = 1u;
        arp_ui_resync_start();
    }
    if (mt != g_last_disp && g_host->push_delta) {
        g_last_disp = mt;
        g_host->push_delta((uint8_t)(D_OP_SYS_CMD | 2u), mt, 0u, 0u);
    }
    if (g_resync_active && g_host->push_delta) {
        int n = 8;
        while (n-- > 0 && g_resync_active) {
            const struct arp_ui_trk *a = &g_arp_ui[g_resync_mt];
            if (g_resync_item < 6u) {
                static const uint8_t off[6] = { 0, 1, 2, 3, 4, 5 };
                uint8_t vals[6] = { a->mode, a->rate, a->oct, a->len, a->gate, a->hold };
                push_cfg(g_resync_mt, off[g_resync_item], vals[g_resync_item]);
            } else {
                push_step(g_resync_mt, (uint8_t)(g_resync_item - 6u));
            }
            if (++g_resync_item >= 22u) {
                g_resync_item = 0u;
                if (++g_resync_mt >= 8u) g_resync_active = 0u;
            }
        }
    }
}

int arp_ui_is_on_active_trk(void)
{
    return g_arp_ui[active_mt()].mode != 0u;
}

void arp_ui_open(void)
{
    g_sel_trk = active_mt();
    g_last_knob = 0xFFu;
    g_last_knob_ttl = 0u;
    if (g_host && g_host->push_delta) {
        g_last_disp = g_sel_trk;
        g_host->push_delta((uint8_t)(D_OP_SYS_CMD | 2u), g_sel_trk, 0u, 0u);
    }
}

int arp_ui_key(void *brain, void *event)
{
    int kid   = *(int32_t *)((char *)event + 12);
    int flags = *(int32_t *)((char *)event + 16);
    int down  = (flags & KF_DOWN) != 0;
    struct arp_ui_trk *a = &g_arp_ui[g_sel_trk];
    (void)brain;
    if (!down) return 0;
    if (kid >= 9 && kid <= 11) return 0; /* never swallow REC / PLAY / STOP */

    if (kid == KEY_NO) return -1; /* caller closes overlay */
    if ((kid >= KEY_TRK && kid <= KEY_TEMPO) || (kid >= KEY_PAGE && kid <= KEY_LFO)) {
        return -2; /* caller closes & passes through */
    }
    if (kid == KEY_YES && !(flags & KF_REPEAT)) {
        if (a->mode != 0u) { g_last_mode = a->mode; a->mode = 0u; }
        else               { a->mode = g_last_mode ? g_last_mode : 2u; }
        push_cfg(g_sel_trk, 0u, a->mode);
        return 1;
    }
    if (kid == KEY_LEFT)  { g_sel_step = (uint8_t)((g_sel_step + 15u) & 15u); return 1; }
    if (kid == KEY_RIGHT) { g_sel_step = (uint8_t)((g_sel_step + 1u) & 15u);  return 1; }
    if (kid == KEY_UP) {
        a->step_ofs[g_sel_step] = (int8_t)clampi((int)a->step_ofs[g_sel_step] + 1, -24, 24);
        push_step(g_sel_trk, g_sel_step);
        return 1;
    }
    if (kid == KEY_DOWN) {
        a->step_ofs[g_sel_step] = (int8_t)clampi((int)a->step_ofs[g_sel_step] - 1, -24, 24);
        push_step(g_sel_trk, g_sel_step);
        return 1;
    }
    if (kid >= KEY_TRIG1 && kid <= KEY_TRIG1 + 15 && !(flags & KF_REPEAT)) {
        uint8_t s = (uint8_t)(kid - KEY_TRIG1);
        g_sel_step = s;
        a->step_mask ^= (uint16_t)(1u << s);
        push_step(g_sel_trk, s);
        return 1;
    }
    return 1;
}

int arp_ui_enc(void *brain, void *event)
{
    int knob   = *(int32_t *)((char *)event + 12);
    int raw    = *(int32_t *)((char *)event + 16);
    int pushed = (*(const uint8_t *)((const char *)event + 20)) != 0;
    int d;
    struct arp_ui_trk *a = &g_arp_ui[g_sel_trk];
    (void)brain;
    if (knob < 1 || knob > 8) return 0;
    d = ui_enc_step(&g_arp_enc[knob - 1], raw, pushed, knob == 5 ? 4 : 8, knob == 5);
    if (d == 0) return 1;

    switch (knob) {
    case 1:
        a->mode = (uint8_t)clampi((int)a->mode + (d > 0 ? 1 : -1), 0, 7);
        if (a->mode) g_last_mode = a->mode;
        push_cfg(g_sel_trk, 0u, a->mode);
        break;
    case 2: a->rate = (uint8_t)clampi((int)a->rate + (d > 0 ? 1 : -1), 0, 7);  push_cfg(g_sel_trk, 1u, a->rate); break;
    case 3: a->oct  = (uint8_t)clampi((int)a->oct  + (d > 0 ? 1 : -1), 1, 4);  push_cfg(g_sel_trk, 2u, a->oct);  break;
    case 4: a->len  = (uint8_t)clampi((int)a->len  + (d > 0 ? 1 : -1), 1, 16); push_cfg(g_sel_trk, 3u, a->len);  break;
    case 5: a->gate = (uint8_t)clampi((int)a->gate + d, 1, 127);               push_cfg(g_sel_trk, 4u, a->gate); break;
    case 6: a->hold = d > 0 ? 1u : 0u;                                         push_cfg(g_sel_trk, 5u, a->hold); break;
    case 7:
        apply_groove(g_sel_trk, (uint8_t)clampi((int)g_arp_groove[g_sel_trk] + (d > 0 ? 1 : -1),
                                                0, (int)ARP_GROOVE_CNT - 1));
        break;
    case 8:
        a->step_ofs[g_sel_step] = (int8_t)clampi((int)a->step_ofs[g_sel_step] + (d > 0 ? 1 : -1), -24, 24);
        push_step(g_sel_trk, g_sel_step);
        break;
    }
    g_last_knob = (uint8_t)(knob - 1);
    g_last_knob_ttl = 30u;
    return 1;
}

static void fmt_i(int v, char *out)
{
    int i = 0;
    if (v < 0) { out[i++] = '-'; v = -v; }
    else if (v > 0) out[i++] = '+';
    if (v >= 10) out[i++] = (char)('0' + (v / 10) % 10);
    out[i++] = (char)('0' + (v % 10));
    out[i] = 0;
}

static void fmt_u(int v, char *out)
{
    int i = 0;
    if (v >= 100) out[i++] = (char)('0' + (v / 100) % 10);
    if (v >= 10)  out[i++] = (char)('0' + (v / 10) % 10);
    out[i++] = (char)('0' + (v % 10));
    out[i] = 0;
}

void arp_ui_draw(void *bmp)
{
    static const char *const kl[8] = { "MODE","RATE","OCT","LEN","GATE","HOLD","GROV","OFFS" };
    static const char *const fn[8] = { "MODE","RATE","OCTAVE","LENGTH","GATE","HOLD","GROOVE","OFFSET" };
    const struct arp_ui_trk *a = &g_arp_ui[g_sel_trk];
    const struct fx_status *st = g_host ? g_host->fx_status : 0;
    int play_on = st && (st->arp_flags & 1u) && (st->arp_disp_trk == g_sel_trk);
    int play_s  = play_on ? (int)(st->arp_step & 15u) : -1;
    char tlbl[4], rib[24], vb[8][10];
    int s, i;
    const int y_mid = 39;

    tlbl[0] = 'T';
    if (g_sel_trk == 0u) { tlbl[1] = '9'; tlbl[2] = 0; }
    else { tlbl[1] = '1'; tlbl[2] = (char)('0' + (int)(g_sel_trk - 1u)); tlbl[3] = 0; }

    {
        int j = 0;
        const char *m = g_arp_modes[a->mode & 7u], *r = g_arp_rates[a->rate & 7u];
        const char *gn = g_grooves[g_arp_groove[g_sel_trk] & 15u].name;
        while ((vb[0][j] = m[j]) && j < 8) j++; vb[0][j] = 0;
        j = 0; while ((vb[1][j] = r[j]) && j < 8) j++; vb[1][j] = 0;
        fmt_u((int)a->oct, vb[2]);
        fmt_u((int)a->len, vb[3]);
        fmt_u((int)a->gate, vb[4]);
        vb[5][0] = a->hold ? 'O' : 'O';
        vb[5][1] = a->hold ? 'N' : 'F';
        vb[5][2] = a->hold ? 0 : 'F';
        vb[5][3] = 0;
        j = 0; while ((vb[6][j] = gn[j]) && j < 8) j++; vb[6][j] = 0;
        fmt_i((int)a->step_ofs[g_sel_step], vb[7]);
    }

    /* Unified-1 sidebar inside x=0..20 */
    ui_stock_sidebar_ex(bmp, tlbl, "ARP", 1, 1, (int)a->gate, 127, 0);

    /* Full-width live top ribbon when turning a knob */
    if (g_last_knob < 8u) {
        int o = 0, j = 0;
        const char *nm = fn[g_last_knob], *vv = vb[g_last_knob];
        while (nm[j] && o < 12) rib[o++] = nm[j++];
        rib[o++] = ':'; rib[o++] = ' ';
        j = 0; while (vv[j] && o < 23) rib[o++] = vv[j++];
        rib[o] = 0;
        ui_fx_header(bmp, 0, rib, 0, 0, -1, 0, 0);
    } else {
        ui_fx_header(bmp, "ARP", g_grooves[g_arp_groove[g_sel_trk] & 15u].name, 1, 1,
                     -1, 0, a->mode == 0u);
    }

    /* 16-step piano-roll/offset graph with velocity-tiered bar width & accent cap */
    fw_fillrect(bmp, 24, 30, 125, 51, 0);
    fw_fillrect(bmp, 24, y_mid, 125, y_mid, 1);
    for (s = 0; s < 16; s++) {
        int x = 25 + s * 6;
        int on = (a->step_mask & (uint16_t)(1u << s)) != 0;
        int ofs = (int)a->step_ofs[s];
        uint8_t tier = g_arp_vel[g_sel_trk][s] & 3u;
        int bh = (ofs * 10) / 24;
        if (on) {
            int xl = (tier == 1u) ? x + 2 : (tier == 2u ? x + 1 : x);
            int xr = (tier == 1u) ? x + 2 : (tier == 2u ? x + 3 : x + 4);
            if (bh > 0)      fw_fillrect(bmp, xl, y_mid, xr, y_mid + bh, 1);
            else if (bh < 0) fw_fillrect(bmp, xl, y_mid + bh, xr, y_mid, 1);
            else             fw_fillrect(bmp, xl, y_mid - 1, xr, y_mid + 1, 1);
            if (tier == 3u)  fw_fillrect(bmp, x, 50, x + 4, 50, 1); /* accent cap */
        } else {
            ui_px(bmp, x + 2, y_mid, 1);
        }
        if (s == (int)a->len - 1) {
            fw_fillrect(bmp, x + 5, 31, x + 5, 50, 1);
        }
        if (s == (int)g_sel_step) {
            fw_fillrect(bmp, x, 30, x + 4, 30, 1);
        }
        if (s == play_s) {
            fw_fillrect(bmp, x, 31, x + 4, 50, -1);
        }
    }

    /* Borderless 2x4 Elektron parameter grid (x=22..127, y=0..28) */
    fw_fillrect(bmp, 22, 28, 127, 28, 1);
    fw_fillrect(bmp, 22, 14, 127, 14, 1);
    for (i = 0; i < 8; i++) {
        int col = i & 3;
        int x = 22 + col * 26;
        int y = (i < 4) ? 15 : 0;
        if (col < 3) fw_fillrect(bmp, x + 25, y + 1, x + 25, y + 12, 1);
        ui_text_fit_center(bmp, x + 1, x + 24, y + 8, kl[i]);
        ui_text_fit_center(bmp, x + 1, x + 24, y + 2, vb[i]);
        if (g_last_knob == (uint8_t)i) fw_fillrect(bmp, x + 1, y + 1, x + 24, y + 6, -1);
    }
}
