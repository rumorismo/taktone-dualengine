/* SPDX-License-Identifier: GPL-2.0-or-later */
/* CPU 2 Generic 4-Slot Concurrent Stereo FX Rack:
 *   - Uniform struct fx_plugin interface across 11 FX engines (Tone-FX, pedals, and native CPU2 DSP).
 *   - Each pedal has its OWN permanent non-overlapping SDRAM bank (64 MiB total out of CPU 2's 127 MiB):
 *       HALO  @ 0x40100000 (1.13 MB) | PRISM @ 0x40400000 (7.0 MB) | SWARM @ 0x40C00000 (27.0 MB)
 *       TIDE  @ 0x42800000 (3.39 MB) | TRIAD @ 0x42C00000 (388 KB) | REEL  @ 0x42D00000 (2.0 MB)
 *       HOARD @ 0x43000000 (17.0 MB)
 *   - Lazy one-time bank zeroing on first enable (HALO pre-zeroed at boot) -> 0 ms slot switching, full trails!
 *   - Series & Parallel routing, reorderable chain, per-slot Mix, per-slot CPU2 % meter, 82% overload guard. */
#include <stdint.h>
#include "../common/protocol.h"
#include "../third_party/digihalo/dhalo.h"
#include "../third_party/tonefx/corea.h"
#include "native_fx.h"

/* Pedal external states & entry points (each compiled with its own permanent SDRAM base) */
extern struct pd_state dtide_st, dtriad_st, dreel_st, dhoard_st;
extern volatile uint8_t dtide_on, dtriad_on, dreel_on, dhoard_on;
extern void dtide_render(int32_t *out, const int32_t *in);
extern void dtriad_render(int32_t *out, const int32_t *in);
extern void dreel_render(int32_t *out, const int32_t *in);
extern void dhoard_render(int32_t *out, const int32_t *in);
extern void dtide_dsp_reset(void);
extern void dtriad_dsp_reset(void);
extern void dreel_dsp_reset(void);
extern void dhoard_dsp_reset(void);

extern void wrap_prism_init(void);
extern void wrap_prism_reset(void);
extern void wrap_prism_set_param(uint8_t pid, uint8_t val);
extern int  wrap_prism_active(void);
extern void wrap_prism_process(int32_t *buf, int bypass, int trails, int hold, int mono);

extern void wrap_swarm_init(void);
extern void wrap_swarm_reset(void);
extern void wrap_swarm_set_param(uint8_t pid, uint8_t val);
extern int  wrap_swarm_active(void);
extern void wrap_swarm_process(int32_t *buf, int bypass, int trails, int hold, int mono);

#ifdef HOST_TEST
#define CPU2_TIMER() (0u)
#else
#define CPU2_TIMER() (*(volatile uint32_t *)0xFC07000Cu)
#endif

volatile uint16_t dhalo_ext_tempo = 14400;
volatile uint16_t fw_tempo        = 14400;
volatile uint32_t fw_timeline     = 0;

/* Tone-FX shared buffer & module controls */
int tfx_blk[64];
static uint8_t g_tfx_lim_en = 1u;

extern volatile int digiring_on, digiring_depth, digiring_freq;
extern volatile int digieq_on, digieq_lo, digieq_hi;
extern volatile int digifold_on, digifold_amount, digifold_mode;
extern volatile int digicrush_on, digicrush_mode, digicrush_amount, digicrush_tune;
extern volatile int digiwave_on, digiwave_pmode, digiwave_smode, digiwave_page;
extern volatile int digiwave_speed, digiwave_depth, digiwave_mix, digiwave_fb;
extern volatile int digimeter_on;
extern int digimeter_l, digimeter_r;
extern void digimeter_tick(void *ctrl);

extern void digiring_render_out(void);
extern void digieq_render_out(void);
extern void digicrush_render_out(void);
extern void digifold_render_out(void);
extern void digiwave_render_out(void);
extern void digimeter_render_out(void);

#define DN_LIM_KNEE 0x600000
#define DN_LIM_MAX  0x740000

static inline int dn_lmt(int x)
{
    int s = x < 0 ? -1 : 1;
    int a = x < 0 ? -x : x;
    if (a > DN_LIM_KNEE) {
        a = DN_LIM_KNEE + ((a - DN_LIM_KNEE) >> 1);
        if (a > DN_LIM_MAX) a = DN_LIM_MAX;
    }
    return s * a;
}

static inline int32_t sat_add32(int32_t a, int32_t b)
{
    int32_t s = (a >> 1) + (b >> 1);
    if (s > 0x3FFFFFFF) return 0x7FFFFFFF;
    if (s < -0x3FFFFFFF) return -0x7FFFFFFF;
    return s << 1;
}

static inline int32_t sat_sub32(int32_t a, int32_t b)
{
    int32_t s = (a >> 1) - (b >> 1);
    if (s > 0x3FFFFFFF) return 0x7FFFFFFF;
    if (s < -0x3FFFFFFF) return -0x7FFFFFFF;
    return s << 1;
}

/* ---- Uniform FX Plugin Interface --------------------------------------- */
struct fx_plugin {
    uint32_t bulk_base;
    uint32_t clear_words;
    void (*init)(void);
    void (*reset)(void);
    void (*set_param)(uint8_t pid, uint8_t val);
    int  (*is_active)(void);
    void (*process)(int32_t *buf, int bypass, int trails, int hold, int mono);
};

/* Tone-FX plugin */
static void plg_tfx_init(void)
{
    digiring_on = 0;  digiring_depth = 0;  digiring_freq = 32;
    digieq_on = 0;    digieq_lo = 64;      digieq_hi = 64;
    digifold_on = 0;  digifold_amount = 0; digifold_mode = 0;
    digicrush_on = 0; digicrush_mode = 0;  digicrush_amount = 0; digicrush_tune = 0;
    digiwave_on = 0;  digiwave_pmode = 0;  digiwave_smode = 0;   digiwave_page = 0;
    digiwave_speed = 32; digiwave_depth = 0; digiwave_mix = 64;  digiwave_fb = 0;
    digimeter_on = 1;
    g_tfx_lim_en = 1u;
}
static void plg_tfx_reset(void) {}
static void plg_tfx_set(uint8_t p, uint8_t v)
{
    int v7 = v & 127u;
    switch (p) {
    case 0:  digiring_on      = v ? 1 : 0; break;
    case 1:  digiring_depth   = v7; break;
    case 2:  digiring_freq    = v7; break;
    case 3:  digieq_on        = v ? 1 : 0; break;
    case 4:  digieq_lo        = v7; break;
    case 5:  digieq_hi        = v7; break;
    case 6:  digifold_on      = v ? 1 : 0; break;
    case 7:  digifold_amount  = v7; break;
    case 8:  digifold_mode    = v7; break;
    case 9:  digicrush_on     = v ? 1 : 0; break;
    case 10: digicrush_mode   = v7; break;
    case 11: digicrush_amount = v7; break;
    case 12: digicrush_tune   = v7; break;
    case 13: digiwave_on      = v ? 1 : 0; break;
    case 14: digiwave_pmode   = v7; break;
    case 15: digiwave_smode   = v7; break;
    case 16: digiwave_page    = v ? 1 : 0; break;
    case 17: digiwave_speed   = v7; break;
    case 18: digiwave_depth   = v7; break;
    case 19: digiwave_mix     = v7; break;
    case 20: digiwave_fb      = v7; break;
    case 21: g_tfx_lim_en     = v ? 1u : 0u; break;
    default: break;
    }
}
static int plg_tfx_active(void)
{
    return (digiring_on || digieq_on || digifold_on || digicrush_on || digiwave_on) ? 1 : 0;
}
static void plg_tfx_proc(int32_t *buf, int bypass, int trails, int hold, int mono)
{
    int i;
    (void)trails; (void)hold; (void)mono;
    if (bypass) return;
    for (i = 0; i < 64; i++) tfx_blk[i] = buf[i] >> 8;
    digiring_render_out();
    digieq_render_out();
    digicrush_render_out();
    digifold_render_out();
    digiwave_render_out();
    if (g_tfx_lim_en) {
        for (i = 0; i < 64; i++) tfx_blk[i] = dn_lmt(tfx_blk[i]);
    }
    digimeter_render_out();
    digimeter_tick(0);
    for (i = 0; i < 64; i++) {
        int32_t d = tfx_blk[i] - (buf[i] >> 8);
        if (d) buf[i] += d << 8;
    }
}

/* Shared helper for pd_state-based pedals (HALO, TIDE, TRIAD, REEL, HOARD) */
static void pd_init_common(struct pd_state *st, const uint8_t kd[8], const uint8_t sd[8], const uint8_t od[6])
{
    int i;
    for (i = 0; i < 8; i++) { st->knob[i] = kd[i]; st->sec[i] = sd[i]; st->opt[i] = 0; }
    for (i = 0; i < 6; i++) st->opt[i] = od[i];
    for (i = 0; i < 4; i++) { st->sw[i] = 0; st->held[i] = 0; st->cfg[i] = 0; }
    st->bypass = 1; st->trails = 1; st->clock = CL_TEMPO; st->mono = 0; st->active = 0; st->overload = 0;
}

static void pd_set_common(struct pd_state *st, uint8_t p, uint8_t v)
{
    if (p < 8u)       st->knob[p]      = v & 127u;
    else if (p < 16u) st->sec[p - 8u]  = v & 127u;
    else if (p < 22u) st->opt[p - 16u] = v;
}

static void plg_halo_init(void)
{
    static const uint8_t kd[8] = PD_KDEF, sd[8] = PD_SDEF, od[6] = { 1, 1, 1, 0, 0, 0 };
    pd_init_common(&dhalo_st, kd, sd, od);
    dhalo_on = 1;
}
static void plg_halo_set(uint8_t p, uint8_t v)
{
    pd_set_common(&dhalo_st, p, v);
    if (dhalo_st.opt[0] >= MC_N) dhalo_st.opt[0] = 0;
}
static int  plg_halo_act(void) { return dhalo_st.active != 0; }
static void plg_halo_proc(int32_t *buf, int byp, int trl, int hold, int mono)
{
    dhalo_st.bypass = (uint8_t)(byp ? 1u : 0u);
    dhalo_st.trails = (uint8_t)(trl ? 1u : 0u);
    dhalo_st.mono   = (uint8_t)(mono ? 1u : 0u);
    dhalo_st.clock  = (fw_tempo >= 2400u && fw_tempo <= 48000u) ? CL_TEMPO : CL_FREE;
    dhalo_st.sw[SW_HOLD] = (uint8_t)(hold ? 1u : 0u);
    dhalo_st.held[SW_HOLD] = 0u;
    if (!dhalo_st.bypass || dhalo_st.active) dhalo_render(buf, buf);
    dhalo_st.meter[0] = dhalo_st.meter[1] = 0;
}

static void plg_tide_init(void)
{
    static const uint8_t kd[8] = { 64,64,85,64,80,115,90,127 }, sd[8] = { 96,127,0,64,24,40,24,0 }, od[6] = { 0,1,1,0,0,0 };
    pd_init_common(&dtide_st, kd, sd, od);
    dtide_on = 1;
}
static void plg_tide_set(uint8_t p, uint8_t v)
{
    pd_set_common(&dtide_st, p, v);
    dtide_st.opt[0] %= 3u; dtide_st.opt[1] %= 3u; dtide_st.opt[2] %= 3u;
    dtide_st.opt[3] %= 3u; dtide_st.opt[4] &= 3u;
}
static int  plg_tide_act(void) { return dtide_st.active != 0; }
static void plg_tide_proc(int32_t *buf, int byp, int trl, int hold, int mono)
{
    dtide_st.bypass = (uint8_t)(byp ? 1u : 0u);
    dtide_st.trails = (uint8_t)(trl ? 1u : 0u);
    dtide_st.mono   = (uint8_t)(mono ? 1u : 0u);
    dtide_st.clock  = CL_TEMPO;
    dtide_st.sw[0] = 1u;
    dtide_st.sw[1] = (dtide_st.opt[5] & 1u);
    dtide_st.sw[2] = (uint8_t)(hold ? 1u : 0u);
    dtide_st.sw[3] = (dtide_st.opt[5] >> 1) & 1u;
    if (!dtide_st.bypass || dtide_st.active) dtide_render(buf, buf);
    dtide_st.meter[0] = dtide_st.meter[1] = 0;
}

static void plg_triad_init(void)
{
    static const uint8_t kd[8] = { 97,120,8,64,82,40,127,0 }, sd[8] = { 0,64,97,0,64,64,64,64 }, od[6] = { 1,0,0,1,1,0 };
    pd_init_common(&dtriad_st, kd, sd, od);
    dtriad_on = 1;
}
static void plg_triad_set(uint8_t p, uint8_t v)
{
    pd_set_common(&dtriad_st, p, v);
    dtriad_st.opt[0] &= 3u; dtriad_st.opt[1] %= 7u; dtriad_st.opt[2] &= 15u;
    dtriad_st.opt[3] %= 3u; dtriad_st.opt[4] &= 1u; dtriad_st.opt[5] &= 1u;
}
static int  plg_triad_act(void) { return dtriad_st.active != 0; }
static void plg_triad_proc(int32_t *buf, int byp, int trl, int hold, int mono)
{
    dtriad_st.bypass = (uint8_t)(byp ? 1u : 0u);
    dtriad_st.trails = (uint8_t)(trl ? 1u : 0u);
    dtriad_st.mono   = (uint8_t)(mono ? 1u : 0u);
    dtriad_st.clock  = CL_TEMPO;
    dtriad_st.sw[0] = 1u; dtriad_st.sw[2] = dtriad_st.opt[5]; dtriad_st.sw[3] = (uint8_t)(hold ? 1u : 0u);
    if (!dtriad_st.bypass || dtriad_st.active) dtriad_render(buf, buf);
    dtriad_st.meter[0] = dtriad_st.meter[1] = 0;
}

static void plg_reel_init(void)
{
    static const uint8_t kd[8] = { 96,64,64,64,40,20,64,0 }, sd[8] = { 50,40,64,64,64,64,64,64 }, od[6] = { 1,0,0,0,0,0 };
    pd_init_common(&dreel_st, kd, sd, od);
    dreel_on = 1;
}
static void plg_reel_set(uint8_t p, uint8_t v)
{
    pd_set_common(&dreel_st, p, v);
    dreel_st.opt[0] &= 1u; dreel_st.opt[1] %= 3u; dreel_st.opt[2] &= 1u;
    dreel_st.opt[3] &= 1u; dreel_st.opt[4] &= 1u; dreel_st.opt[5] &= 7u;
}
static int  plg_reel_act(void) { return dreel_st.active != 0; }
static void plg_reel_proc(int32_t *buf, int byp, int trl, int hold, int mono)
{
    dreel_st.bypass = (uint8_t)(byp ? 1u : 0u);
    dreel_st.trails = (uint8_t)(trl ? 1u : 0u);
    dreel_st.mono   = (uint8_t)(mono ? 1u : 0u);
    dreel_st.clock  = CL_TEMPO;
    dreel_st.sw[0] = (uint8_t)(hold ? 1u : 0u);
    dreel_st.sw[1] = (dreel_st.opt[1] == 1u) ? 1u : 0u;
    if (!dreel_st.bypass || dreel_st.active) dreel_render(buf, buf);
    dreel_st.meter[0] = dreel_st.meter[1] = 0;
}

static void plg_hoard_init(void)
{
    static const uint8_t kd[8] = { 64,50,64,64,0,0,40,64 }, sd[8] = { 80,100,90,64,110,40,40,64 }, od[6] = { 1,0,1,0,0,0 };
    pd_init_common(&dhoard_st, kd, sd, od);
    dhoard_on = 1;
}
static void plg_hoard_set(uint8_t p, uint8_t v)
{
    pd_set_common(&dhoard_st, p, v);
    dhoard_st.opt[0] %= 3u; dhoard_st.opt[1] %= 3u; dhoard_st.opt[2] %= 3u;
    dhoard_st.opt[3] &= 1u; dhoard_st.opt[4] &= 3u; dhoard_st.opt[5] &= 1u;
}
static int  plg_hoard_act(void) { return dhoard_st.active != 0; }
static void plg_hoard_proc(int32_t *buf, int byp, int trl, int hold, int mono)
{
    dhoard_st.bypass = (uint8_t)(byp ? 1u : 0u);
    dhoard_st.trails = (uint8_t)(trl ? 1u : 0u);
    dhoard_st.mono   = (uint8_t)(mono ? 1u : 0u);
    dhoard_st.clock  = CL_TEMPO;
    dhoard_st.sw[1] = (uint8_t)(hold ? 1u : 0u);
    if (!dhoard_st.bypass || dhoard_st.active) dhoard_render(buf, buf);
    dhoard_st.meter[0] = dhoard_st.meter[1] = 0;
}

static void plg_dj_init(void) { native_fx_init(); }
static void plg_geq_init(void) {}
static void plg_smax_init(void) {}
static void plg_dj_reset(void) { native_fx_reset(FX_DJFILTER); }
static void plg_geq_reset(void) { native_fx_reset(FX_GEQ); }
static void plg_smax_reset(void) { native_fx_reset(FX_SONIC_MAX); }
static void plg_dj_set(uint8_t p, uint8_t v) { native_fx_set(FX_DJFILTER, p, v); }
static void plg_geq_set(uint8_t p, uint8_t v) { native_fx_set(FX_GEQ, p, v); }
static void plg_smax_set(uint8_t p, uint8_t v) { native_fx_set(FX_SONIC_MAX, p, v); }
static int plg_dj_act(void) { return native_fx_active(FX_DJFILTER); }
static int plg_geq_act(void) { return native_fx_active(FX_GEQ); }
static int plg_smax_act(void) { return native_fx_active(FX_SONIC_MAX); }
static void plg_dj_proc(int32_t *b, int byp, int trl, int hold, int mono)
{ (void)trl; (void)hold; (void)mono; native_fx_process(FX_DJFILTER, b, byp); }
static void plg_geq_proc(int32_t *b, int byp, int trl, int hold, int mono)
{ (void)trl; (void)hold; (void)mono; native_fx_process(FX_GEQ, b, byp); }
static void plg_smax_proc(int32_t *b, int byp, int trl, int hold, int mono)
{ (void)trl; (void)hold; (void)mono; native_fx_process(FX_SONIC_MAX, b, byp); }

/* Uniform plugin table (permanent non-overlapping SDRAM banks!) */
static const struct fx_plugin g_plugins[FX_COUNT] = {
    /* 0: FX_OFF */    { 0u,          0u,             0,               0,                0,                    0,                0 },
    /* 1: FX_TONEFX */ { 0u,          0u,             plg_tfx_init,    plg_tfx_reset,    plg_tfx_set,          plg_tfx_active,   plg_tfx_proc },
    /* 2: FX_HALO */   { 0x40100000u, 0x120000u / 4u, plg_halo_init,   dhalo_dsp_reset,  plg_halo_set,         plg_halo_act,     plg_halo_proc },
    /* 3: FX_PRISM */  { 0x40400000u, 0x0C0000u / 4u, wrap_prism_init, wrap_prism_reset, wrap_prism_set_param, wrap_prism_active,wrap_prism_process },
    /* 4: FX_SWARM */  { 0x40C00000u, 0x344000u / 4u, wrap_swarm_init, wrap_swarm_reset, wrap_swarm_set_param, wrap_swarm_active,wrap_swarm_process },
    /* 5: FX_TIDE */   { 0x42800000u, 0x364000u / 4u, plg_tide_init,   dtide_dsp_reset,  plg_tide_set,         plg_tide_act,     plg_tide_proc },
    /* 6: FX_TRIAD */  { 0x42C00000u, 0x061000u / 4u, plg_triad_init,  dtriad_dsp_reset, plg_triad_set,        plg_triad_act,    plg_triad_proc },
    /* 7: FX_REEL */   { 0x42D00000u, 0x200000u / 4u, plg_reel_init,   dreel_dsp_reset,  plg_reel_set,         plg_reel_act,     plg_reel_proc },
    /* 8: FX_HOARD */  { 0x43000000u, 0x080000u / 4u, plg_hoard_init,  dhoard_dsp_reset, plg_hoard_set,        plg_hoard_act,    plg_hoard_proc },
    /* 9: FX_DJFILTER */ { 0u, 0u, plg_dj_init, plg_dj_reset, plg_dj_set, plg_dj_act, plg_dj_proc },
    /* 10: FX_GEQ */ { 0u, 0u, plg_geq_init, plg_geq_reset, plg_geq_set, plg_geq_act, plg_geq_proc },
    /* 11: FX_SONIC_MAX */ { 0u, 0u, plg_smax_init, plg_smax_reset, plg_smax_set, plg_smax_act, plg_smax_proc }
};

#define BANK_CLEAR_CHUNK 8192u
static uint16_t g_bank_ready;
static uint32_t g_bank_pos[FX_COUNT];
static uint8_t  g_last_reset_tog[RACK_FX_SLOTS];
/* Auto Kill-Dry for PAR slots (studio aux-send behavior — dry never doubles!):
 *   - Pedals 2..8: pin internal MIX/BLEND to 127 (and HALO S_DRY=0) while in PAR;
 *     restore saved user values smoothly when returning to SER.
 *   - Zero-latency FX (TONE/DJF/G-EQ/SMAX): subtract dry_in after process. */
static const uint8_t g_par_mix_p[FX_COUNT] = { 0, 0, 2, 3, 4, 1, 3, 3, 7, 0, 0, 0 };
static uint8_t  g_user_mix[FX_COUNT];
static uint8_t  g_user_halo_dry;
static uint16_t g_par_kd_mask;

static void bank_clear_step(uint8_t pid)
{
    const struct fx_plugin *pl;
    if (pid >= FX_COUNT || (g_bank_ready & (1u << pid))) return;
    pl = &g_plugins[pid];
    if (pl->clear_words == 0u) {
        g_bank_ready |= (uint16_t)(1u << pid);
        return;
    }
#ifdef HOST_TEST
    g_bank_ready |= (uint16_t)(1u << pid);
    if (pl->reset) pl->reset();
    return;
#else
    volatile uint32_t *p;
    uint32_t pos, end, i;
    p   = (volatile uint32_t *)(uintptr_t)pl->bulk_base;
    pos = g_bank_pos[pid];
    end = pos + BANK_CLEAR_CHUNK;
    if (end > pl->clear_words) end = pl->clear_words;
    for (i = pos; i < end; i++) p[i] = 0;
    g_bank_pos[pid] = end;
    if (end >= pl->clear_words) {
        g_bank_ready |= (uint16_t)(1u << pid);
        if (pl->reset) pl->reset();
    }
#endif
}

void fx_chain_init(void)
{
    uint32_t i;
    g_bank_ready = (1u << FX_OFF) | (1u << FX_TONEFX);
    for (i = 0; i < FX_COUNT; i++) { g_bank_pos[i] = 0u; g_user_mix[i] = 64u; }
    g_user_mix[FX_PRISM] = 96u;
    g_user_halo_dry = 127u;
    g_par_kd_mask = 0u;
    for (i = 0; i < RACK_FX_SLOTS; i++) g_last_reset_tog[i] = 0u;

    /* Pre-clear HALO bank at boot so default reverb is ready immediately on first note */
#ifndef HOST_TEST
    {
        volatile uint32_t *p = (volatile uint32_t *)(uintptr_t)g_plugins[FX_HALO].bulk_base;
        for (i = 0; i < g_plugins[FX_HALO].clear_words; i++) p[i] = 0;
    }
#endif
    g_bank_pos[FX_HALO] = g_plugins[FX_HALO].clear_words;
    g_bank_ready |= (1u << FX_HALO);

    dhalo_ext_tempo = fw_tempo = 14400;
    fw_timeline = 0;

    for (i = 1; i < FX_COUNT; i++) {
        if (g_plugins[i].init) g_plugins[i].init();
        if (g_plugins[i].clear_words == 0u) g_bank_ready |= (uint16_t)(1u << i);
    }
    dhalo_dsp_reset();
}

void fx_chain_apply_delta(const struct ctrl_delta *d)
{
    uint8_t op  = d->op & DELTA_OP_MASK;
    uint8_t ch  = d->op & DELTA_CH_MASK;
    if (op == D_OP_FX_PARAM) {
        if (ch > FX_OFF && ch < FX_COUNT && g_plugins[ch].set_param) {
            uint8_t mp = g_par_mix_p[ch];
            if (mp && d->p1 == mp) {
                g_user_mix[ch] = d->p2 & 127u;
                if (g_par_kd_mask & (uint16_t)(1u << ch)) return;
            } else if (ch == FX_HALO && d->p1 == 15u) {
                g_user_halo_dry = d->p2 & 127u;
                if (g_par_kd_mask & (uint16_t)(1u << FX_HALO)) return;
            }
            g_plugins[ch].set_param(d->p1, d->p2);
        }
    } else if (op == D_OP_SYS_CMD) {
        if (ch == 1u && d->p1 > FX_OFF && d->p1 < FX_COUNT) {
            /* Explicit plugin DSP reset */
            if ((g_bank_ready & (1u << d->p1)) && g_plugins[d->p1].reset) {
                g_plugins[d->p1].reset();
            }
        }
    }
}

void fx_chain_process(int32_t *buf, const struct rack_fx_hdr *hdr, struct fx_status *st,
                      uint32_t block_t0, uint32_t block_per)
{
    int32_t dry_in[64];
    int32_t par_acc[64];
    int32_t slot_tmp[64];
    int global_byp = (hdr->flags & RK_F_GLOBAL_BYP) != 0;
    int trails     = (hdr->flags & RK_F_TRAILS) != 0;
    int mono       = (hdr->flags & RK_F_MONO) != 0;
    int mix        = hdr->master_mix & 127u;
    int boost      = hdr->out_boost & 127u;
    int any_par    = 0;
    uint8_t active_mask = 0u, ovl_mask = 0u;
    uint32_t guard_lim = (block_per >= 1000u && block_per <= 400000u) ? ((block_per * 82u) / 100u) : 0u;
    int i, k;

    if (hdr->tempo_bpm120 >= 2400u && hdr->tempo_bpm120 <= 48000u) {
        fw_tempo = dhalo_ext_tempo = hdr->tempo_bpm120;
    }
    native_fx_set_tempo(fw_tempo);
    fw_timeline += (uint32_t)fw_tempo * 2u;
    g_tfx_lim_en = (hdr->flags & RK_F_LIM_EN) ? 1u : 0u;

    for (i = 0; i < 64; i++) {
        dry_in[i]  = buf[i];
        par_acc[i] = 0;
    }

    for (k = 0; k < (int)RACK_FX_SLOTS; k++) {
        uint8_t s   = hdr->order[k] & 3u;
        uint8_t pid = hdr->slot_fx[s];
        uint8_t sf  = hdr->slot_flags[s];
        uint8_t sm  = hdr->slot_mix[s] & 127u;
        const struct fx_plugin *pl;
        uint32_t st0, st1;
        int byp, hold, par, is_act;

        st->slot_cpu_pct[s] = 0u;
        if (pid == FX_OFF || pid >= FX_COUNT) continue;
        pl = &g_plugins[pid];

        /* Progress lazy one-time SDRAM bank clear for this pedal if not ready yet */
        if (!(g_bank_ready & (1u << pid))) {
            bank_clear_step(pid);
            continue;
        }

        /* Optional per-slot reset edge */
        {
            uint8_t rt = (sf & SL_F_RESET_TOG) ? 1u : 0u;
            if (rt != g_last_reset_tog[s]) {
                g_last_reset_tog[s] = rt;
                if (pl->reset) pl->reset();
            }
        }

        byp  = global_byp || !(sf & SL_F_EN);
        hold = (sf & SL_F_HOLD) != 0;
        par  = (sf & SL_F_PARALLEL) != 0;

        /* Auto Kill-Dry state sync (runs even while bypassed so SER<->PAR stays consistent) */
        {
            uint8_t mp = g_par_mix_p[pid];
            if (mp) {
                uint16_t bit = (uint16_t)(1u << pid);
                if (par && !(g_par_kd_mask & bit)) {
                    pl->set_param(mp, 127u);
                    if (pid == FX_HALO) pl->set_param(15u, 0u);
                    g_par_kd_mask |= bit;
                } else if (!par && (g_par_kd_mask & bit)) {
                    pl->set_param(mp, g_user_mix[pid]);
                    if (pid == FX_HALO) pl->set_param(15u, g_user_halo_dry);
                    g_par_kd_mask &= (uint16_t)~bit;
                }
            }
        }

        /* Skip idle bypassed slots quickly */
        if (byp && (!trails || !(pl->is_active && pl->is_active()))) continue;

        /* CPU 2 overload guard: protect real-time audio deadline before running heavy slot */
        st0 = CPU2_TIMER();
        if (guard_lim && (st0 - block_t0) > guard_lim) {
            ovl_mask |= (uint8_t)(1u << s);
            continue;
        }

        if (par) {
            uint8_t sub_dry = (g_par_mix_p[pid] == 0u);
            for (i = 0; i < 64; i++) slot_tmp[i] = dry_in[i];
            pl->process(slot_tmp, byp, trails, hold, mono);
            for (i = 0; i < 64; i++) {
                int32_t wet = sub_dry ? sat_sub32(slot_tmp[i], dry_in[i]) : slot_tmp[i];
                int32_t w = (wet >> 7) * sm;
                par_acc[i] = sat_add32(par_acc[i], w);
            }
            any_par = 1;
        } else {
            if (sm < 127u) {
                for (i = 0; i < 64; i++) slot_tmp[i] = buf[i];
            }
            pl->process(buf, byp, trails, hold, mono);
            if (sm < 127u) {
                for (i = 0; i < 64; i++) {
                    int32_t d = slot_tmp[i] >> 7;
                    int32_t w = buf[i] >> 7;
                    buf[i] = d * (127 - (int)sm) + w * (int)sm;
                }
            }
        }

        st1 = CPU2_TIMER();
        if (block_per >= 1000u && block_per <= 400000u) {
            uint32_t pct = ((st1 - st0) * 100u) / block_per;
            st->slot_cpu_pct[s] = (uint8_t)(pct > 100u ? 100u : pct);
        }
        is_act = (!byp) || (pl->is_active && pl->is_active());
        if (is_act) active_mask |= (uint8_t)(1u << s);
    }

    if (any_par) {
        for (i = 0; i < 64; i++) buf[i] = sat_add32(buf[i], par_acc[i]);
    }

    if (mix < 127) {
        for (i = 0; i < 64; i++) {
            int32_t d = dry_in[i] >> 7;
            int32_t w = buf[i] >> 7;
            buf[i] = d * (127 - mix) + w * mix;
        }
    }

    if (boost != 64) {
        for (i = 0; i < 64; i++) {
            int32_t v = (buf[i] >> 8) * boost;
            if (v > 0x1FFFFFFF) v = 0x1FFFFFFF;
            if (v < -0x1FFFFFFF) v = -0x1FFFFFFF;
            buf[i] = v << 2;
        }
    }

    /* Live L/R peak meters (0..60) */
    {
        int32_t pl = 0, pr = 0;
        for (i = 0; i < 64; i += 2) {
            int32_t al = buf[i] < 0 ? -(buf[i] >> 16) : (buf[i] >> 16);
            int32_t ar = buf[i + 1] < 0 ? -(buf[i + 1] >> 16) : (buf[i + 1] >> 16);
            if (al > pl) pl = al;
            if (ar > pr) pr = ar;
        }
        st->meter_l = (uint8_t)((pl * 60) >> 15);
        st->meter_r = (uint8_t)((pr * 60) >> 15);
    }

    st->slot_active_mask   = active_mask;
    st->slot_overload_mask = ovl_mask;
    st->bank_ready_mask    = g_bank_ready;
}
