/* SPDX-License-Identifier: GPL-2.0-or-later */
/* CPU 1 Extended UI & Project Persistence (linked at 0x43500000 -> 0 B of CPU 1 top-RAM!):
 *   - 4-Slot Concurrent Stereo FX Rack (SYN2 wire 20 -> key 53):
 *       1/3 FX RACK     : visual 4-slot block chain [1:TONE]->[2:HALO]->[3:PRSM]->[4:-]
 *                         (solid=ON, dashed=BYP, underline=selected, parallel rail, freeze/ovl badges)
 *                         + live L/R peak bars + CPU2 % meter
 *                         Row 1 A-D = FX/MIX/MODE/FRZ; Row 2 E-H = bus sends 1-8 / 9-16 / IN + OUT boost
 *       2/3 SLOT <N> A  : generic table-driven deep edit (Subpage A) for selected slot
 *       3/3 SLOT <N> B  : generic table-driven deep edit (Subpage B) for selected slot
 *     SYN2 repeats cycle 1/3 -> 2/3 -> 3/3 -> 1/3; LEFT/RIGHT cycle views; UP/DOWN switch Slot 1..4;
 *     NO closes (consumed); any other page/mode button closes & passes through immediately.
 *     FUNC + SYN2 toggles global CPU 2 FX bypass from any screen.
 *   - ADD NOTES / ARP (wire 0 -> key 54):
 *       Normal pages: short tap = Chromatic KB; long press (>=400 ms) = MIDI Arp overlay; FUNC+ARP = toggle arp.
 *       SYN2 open   : short tap = toggle Freeze/Hold on selected slot; FUNC+ARP = rotate slot order.
 *   - Direct physical Digitone LEDs 21 (SYN2: White bypassed / Green active / Red fault)
 *     and 18 (ARP: Dim White KB/Arp / Bright White Arp UI / Slow Blink Cyan Freeze).
 *   - Core 4.5 Project Persistence: saves/loads /mods/c2rk_<slot>.bin on ev_project_saved / ev_project_loaded. */
#pragma GCC optimize("Os", "no-tree-loop-distribute-patterns")
#include <stdint.h>
#include <stddef.h>
#include "digitakt-mk1/core3.h"
#include "../common/protocol.h"
#include "../common/ext_api.h"
#include "ui_gfx.h"

#define KEY_FUNC    1
#define KEY_TRK     2
#define KEY_SONG    5   /* Digitone ... / SONG button (MIDI+SONG = Track Rename) */
#define KEY_GLOBAL  6   /* Digitone SAVE PROJ / gear button (MIDI+SAVE PROJ = 16-Track Mixer) */
#define KEY_SAMPLE  7   /* Digitone VOICE button (MIDI+VOICE = MASHUP entry) */
#define KEY_TEMPO   8
#define KEY_YES     12
#define KEY_NO      13
#define KEY_UP      14
#define KEY_DOWN    15
#define KEY_LEFT    16
#define KEY_RIGHT   17
#define KEY_PAGE    18
#define KEY_LFO     23
#define KEY_TRIG1   24
#define KEY_PUSH_A  40
#define KEY_PUSH_H  47
#define KEY_T1      49
#define KEY_SYN2    53
#define KEY_ARP     54

#define KF_DOWN     0x01
#define KF_FUNC     0x02
#define KF_REPEAT   0x08

#define FW_MAIN_VIEW_PP        (*(uint8_t *volatile *)0x421fab50u)
#define FW_KB_IS_ACTIVE(k)     (((uint8_t (*)(void *))0x40028e1au)(k))
#define FW_IS_KEY_DOWN(k)      (((int32_t (*)(int32_t))0x400d399cu)(k))
#define FW_GET_PROJECT()       ((void *)(uintptr_t)(((uint32_t (*)(void))0x40138882u)()))
#define FW_GET_SETTINGS(p)     ((void *)(uintptr_t)(((uint32_t (*)(void *))0x40014d86u)(p)))
#define FW_GET_TRK_LVL(s, t)   (((int32_t (*)(void *, int32_t))0x4001fd74u)((s), (t)))
#define FW_SET_TRK_LVL(s,t,v)  (((int32_t (*)(void *, int32_t, int32_t, int32_t))0x4001fdeeu)((s), (t), (v), 1))
#define FW_UART_LOCK()     (((void (*)(uint32_t))0x40001884u)(0x421d2e24u))
#define FW_UART_UNLOCK()   (((void (*)(uint32_t))0x400019b6u)(0x421d2e24u))
#define FW_UART_TX(n, b)   (((void (*)(uint32_t, const uint8_t *))0x400024c0u)((n), (b)))
#define FW_SEL_EMIT(g, s)  (((void (*)(uint32_t, uint32_t))0x400e6460u)((g), (s)))
#define FW_KEYDISP(b, e)   (((void (*)(void *, void *))0x400084feu)((b), (e)))
#define TAKTONE_SEL_STATE  ((volatile uint8_t *)0x47BE01D0u)
#define TAKTONE_LED_INITED (*(volatile uint8_t *)0x47BE01E2u)

#define PAL_OFF       0
#define PAL_RED_HI    3
#define PAL_GRN_HI    9
#define PAL_GRN_LO   11
#define PAL_WHT_HI   20
#define PAL_WHT_LO   22
#define PAL_CYN_HI   25
#define PAL_PRP_HI   26
#define PAL_PRP_LO   29
#define PAL_ARP_RED  38 /* DN143 0x26 pure red for physical LED 41 (ARP side indicator) */

#define LED_ARP      18
#define LED_SYN2     21
#define LED_ARP_SIDE 41 /* Verified plain Digitone mk1 small side LED next to ADD NOTES/ARP */

extern uint16_t g_mg_masks[4];
extern void     mg_init(const void *sq_clock_ptr);
extern void     mg_tick(void);
extern int32_t  mg_key(void *brain, void *event);
extern void     poly_ui_init(const struct ext_host_api *api);
extern uint8_t  poly_ui_get_vol(uint8_t mt);
extern void     poly_ui_set_vol(uint8_t mt, uint8_t vol);
extern void     poly_ui_tick(void);
extern int32_t  poly_ui_key(void *brain, void *event);
extern void     poly_ui_draw(void *bmp, void *ctrl);
extern int32_t  poly_ui_enc(void *brain, void *event);

extern void poly_ui_resync(void);
extern void poly_lfo_defaults(void);
extern uint8_t g_px[8][15];
extern uint8_t g_px_eng[8];
extern uint8_t g_pf[8][4];
extern uint8_t g_pa_over[8];
extern uint8_t g_plfo[8][2][8];
extern int  mg_in_mute(void);
extern uint16_t mg_get_mutes(void);
extern void mg_toggle_mute(uint8_t trk);
extern int32_t mg_last_pg_page(void);
extern const char *poly_trk_tag3(uint8_t trk);
extern void rack_leds_mashup(uint8_t on, uint16_t held); /* mute_groups.c purple trig-key renderer */
extern void rack_leds_midi_retrig(uint8_t on, uint8_t held); /* mute_groups.c purple T1-T4 renderer */

struct arp_ui_trk {
    uint8_t  mode, rate, oct, len, gate, hold;
    uint16_t step_mask;
    int8_t   step_ofs[16];
};
extern struct arp_ui_trk g_arp_ui[8];
extern void arp_ui_init(const struct ext_host_api *api);
extern void arp_ui_reset_defaults(void);
extern void arp_ui_export_vel(uint8_t out_packed[32]);
extern void arp_ui_import_vel(const uint8_t in_packed[32]);
extern void arp_ui_resync_start(void);
extern void arp_ui_tick(void);
extern int  arp_ui_is_on_active_trk(void);
extern void arp_ui_open(void);
extern int  arp_ui_key(void *brain, void *event);
extern int  arp_ui_enc(void *brain, void *event);
extern void arp_ui_draw(void *bmp);
extern void poly_keyscale_t18_export(uint8_t out[72]);
extern void poly_keyscale_t18_import(const uint8_t in[72]);

/* core 4.5 ekFS routines declared in core3.h (struct fw_fs_file) and resolved via ext.ld */

static const struct ext_host_api *g_host;

int32_t ext_cm_src_shown(int32_t idx)
{
    if (g_host && g_host->cm_src_shown) return g_host->cm_src_shown(idx);
    return CM_NO_VALUE;
}

/* ---- Plugin Parameter Shadow & Descriptor Tables (in 0x43500000 DDR2!) - */
static uint8_t g_plg_params[FX_COUNT][FX_PARAMS_PER_PLUGIN];

/* Subpage B slot target encoding for pedals:
 *   0..7       -> sec[idx] (param 8 + idx)
 *   0x10..0x15 -> opt[idx] (param 16 + idx)
 *   0x20       -> global TRAILS toggle */
#define BS(i)  ((uint8_t)(i))
#define BO(i)  ((uint8_t)(0x10u + (i)))
#define B_TRL  0x20u

struct pedal_desc {
    const char *short4;
    const char *a_lbl[8];
    const char *b_lbl[8];
    uint8_t     b_tgt[8];
    uint8_t     b_max[8];
    uint8_t     kdef[8];
    uint8_t     sdef[8];
    uint8_t     odef[6];
    uint8_t     mode_cnt;
    const char *const *modes;
    const char *const *opt1_names;
};

static const char *const halo_modes[12] = {
    "ROOM","HALL","PLAT","SPRG","SWEL","SWRL","NEBU","VOWL","SHIM","TAPE","NLIN","REFL"
};
static const char *const halo_p1[12] = {
    "SIZE","SIZE","SIZE","DWEL","RISE","LEN","DIFF","VOWL","SHF1","HEAD","SHAP","LOCX"
};
static const char *const halo_p2[12] = {
    "DIFF","MID","-","SPRS","MODE","FDBK","-","RESO","SHF2","SPAC","DIFF","LOCY"
};
static const char *const prism_c_fx[5]   = { "DRIV","WARM","FUZZ","WAIL","SWEL" };
static const char *const prism_m_fx[5]   = { "DUBL","VIBR","PHAS","TREM","PTCH" };
static const char *const prism_a_fx[5]   = { "ECHO","TAPE","SPAC","SCTR","REV" };
static const char *const prism_g_fx[5]   = { "FLT","COMP","LOFI","GLCH","STAT" };
static const char *const swarm_modes[11] = { "SHRD","SEQ","GLID","MIST","DRON","RAKE","CHOP","STUT","ARP","PATN","WARP" };
static const char *const swarm_vars[4]   = { "V1","V2","V3","V4" };
static const char *const tide_modes[3]   = { "REV","DLY","GRAB" };
static const char *const tide_loops[3]   = { "ENV","TAPE","STRC" };
static const char *const tide_rout[3]    = { "IN","MLIN","ML" };
static const char *const tide_sync[3]    = { "OFF","LOOP","WET" };
static const char *const triad_modes[4]  = { "PFB","SERI","DULX","DUAL" };
static const char *const triad_scl[7]    = { "MAJ","MIN","MEL","HARM","DBL","LYD","MPNT" };
static const char *const reel_modes[2]   = { "TAPE","STRC" };
static const char *const reel_dirs[3]    = { "FWD","REV","ALT" };
static const char *const hoard_banks[3]  = { "BNKA","OFF","BNKB" };
static const char *const hoard_nums[3]   = { "M1","M2","M3" };
static const char *const hoard_modes[3]  = { "SCAN","OFF","ON" };
static const char *const dj_waves[4]     = { "TRI","SQR","SAW","ENV" };

static const struct pedal_desc g_fx_desc[FX_COUNT] = {
    /* 0: FX_OFF */
    { "-", { "-","-","-","-","-","-","-","-" }, { "-","-","-","-","-","-","-","-" },
      { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, 0, 0, 0 },
    /* 1: FX_TONEFX (custom UI layout in draw/enc) */
    { "TONE", { "RNG","FRQ","LO","HI","FLD","FMD","CRS","CMD" },
      { "WAV","WMD","SPD","DEP","MIX","FBK","LIM","ON" },
      { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, 0, 0, 0 },
    /* 2: FX_HALO (UI A/B swapped to PRE/DECY; DSP p[0]=DECY, p[1]=PRE preserved via fx_a_param!) */
    { "HALO",
      { "PRE","DECY","MIX","TONE","P1","P2","MOD","LOW" },
      { "TYPE","BOST","DIFF","MRAT","WIDE","DRY","CAB","TRLS" },
      { BO(0), BS(3), BS(4), BS(5), BS(6), BS(7), BO(4), B_TRL },
      { 11, 0, 0, 0, 0, 0, 1, 1 },
      { 50, 20, 64, 64, 32, 64, 40, 64 }, { 0, 0, 0, 64, 64, 64, 64, 127 }, { 1, 1, 1, 0, 0, 0 },
      12, halo_modes, 0 },
    /* 3: FX_PRISM */
    { "PRSM",
      { "TILT","RATE","TIME","MIX","COLR","MOTN","AMBI","GRIT" },
      { "C.FX","M.FX","A.FX","G.FX","ORDR","SENS","DRFT","OUT" },
      { BO(0), BO(1), BO(2), BO(3), BO(4), BS(0), BS(1), BS(3) },
      { 4, 4, 4, 4, 23, 0, 0, 0 },
      { 64, 56, 56, 96, 48, 0, 48, 0 }, { 64, 32, 32, 64, 96, 96, 96, 96 }, { 0, 0, 0, 0, 0, 0 },
      5, prism_c_fx, prism_m_fx },
    /* 4: FX_SWARM */
    { "SWRM",
      { "ACT","REP","SHP","FLT","MIX","TIME","SPC","LOOP" },
      { "ENGN","VAR","REV","RESO","FXV","MDEP","VERB","FADE" },
      { BO(0), BO(1), BO(2), BS(3), BS(4), BS(1), BS(6), BS(7) },
      { 10, 3, 1, 0, 0, 0, 0, 0 },
      { 64, 64, 64, 96, 64, 64, 48, 0 }, { 64, 24, 40, 32, 96, 64, 48, 32 }, { 0, 0, 0, 0, 0, 0 },
      11, swarm_modes, 0 },
    /* 5: FX_TIDE */
    { "TIDE",
      { "TIME","MIX","LEN","BAL","WMOD","CLK","LMOD","TONE" },
      { "WET","LOOP","ROUT","SYNC","WIDE","DAMP","WOBL","OUT" },
      { BO(0), BO(1), BO(2), BO(3), BS(0), BS(5), BS(4), BS(3) },
      { 2, 2, 2, 2, 0, 0, 0, 0 },
      { 64, 64, 85, 64, 80, 115, 90, 127 }, { 96, 127, 0, 64, 24, 40, 24, 0 }, { 0, 1, 1, 0, 0, 0 },
      3, tide_modes, tide_loops },
    /* 6: FX_TRIAD */
    { "TRID",
      { "P1","P2","P3","MIX","TIME","FDBK","KEY","MTUN" },
      { "MODE","SCAL","TD1","TD2","GLID","HALF","LEV1","OUT" },
      { BO(0), BO(1), BS(0), BS(1), BS(3), BO(5), BS(4), BS(7) },
      { 3, 6, 0, 0, 0, 1, 0, 0 },
      { 97, 120, 8, 64, 82, 40, 127, 0 }, { 0, 64, 97, 0, 64, 64, 64, 64 }, { 1, 0, 0, 1, 1, 0 },
      4, triad_modes, triad_scl },
    /* 7: FX_REEL */
    { "REEL",
      { "SPD","PTCH","TIME","BLND","RAND","GLID","TONE","SLIC" },
      { "MODE","DIR","GRN","XFAD","RSPD","RPCH","WIDE","OUT" },
      { BO(0), BO(1), BS(0), BS(1), BS(2), BS(3), BS(6), BS(7) },
      { 1, 2, 0, 0, 0, 0, 0, 0 },
      { 96, 64, 64, 64, 40, 20, 64, 0 }, { 50, 40, 64, 64, 64, 64, 64, 64 }, { 1, 0, 0, 0, 0, 0 },
      2, reel_modes, reel_dirs },
    /* 8: FX_HOARD */
    { "HORD",
      { "VOL","RPTS","SIZE","MOD","SPRD","SCAN","RAMP","MIX" },
      { "BANK","MOD#","MODE","SCNM","WIDE","TONE","GLID","OUT" },
      { BO(0), BO(1), BO(2), BO(3), BS(0), BS(4), BS(5), BS(3) },
      { 2, 2, 2, 1, 0, 0, 0, 0 },
      { 64, 50, 64, 64, 0, 0, 40, 64 }, { 80, 100, 90, 64, 110, 40, 40, 64 }, { 1, 0, 1, 0, 0, 0 },
      3, hoard_banks, 0 },
    [FX_DJFILTER] = {
        .short4 = "DJF", .a_lbl = { "SWEEP","RES","BUZZ","RATE","DEP","WAVE","SYNC","-" },
        .kdef = { 64,16,0,32,0,0,0,64 }
    },
    [FX_GEQ] = {
        .short4 = "G-EQ", .a_lbl = { "HP","LOW","LMG","LMF","HMG","HMF","HIGH","Q" },
        .kdef = { 0,64,64,48,64,80,64,64 }
    },
    [FX_SONIC_MAX] = {
        .short4 = "SMAX", .a_lbl = { "PROC","BASS","PRES","XOVR","LOW","HIGH","WET","OUT" },
        .kdef = { 0,64,64,64,64,64,127,64 }
    }
};

/* ---- UI State ---------------------------------------------------------- */
/* g_view: 0=closed, 1=FX RACK overview, 2=Selected Slot A, 3=Selected Slot B, 4=MIDI ARP */
static uint8_t g_inited;
static uint8_t g_view, g_sel_slot;
static uint16_t g_mash_held; /* releases still belong to us after exiting the mode */
static uint8_t  g_sample_swallow, g_global_swallow;
static uint8_t  g_mash_page, g_t14_mash_held;
static uint8_t  g_mash_t14_len[4] = { 1u, 2u, 3u, 4u }; /* defaults: 1/4, 1/8, 1/16, 1/32 */
static uint8_t  g_mash_t14_mod[4];
static uint8_t g_func_held, g_arp_down, g_arp_long, g_arp_ticks, g_kb_open, g_ui_dirty;
static uint32_t g_tick_cnt;
static struct ui_enc_state g_enc_st[8];
static uint8_t g_fx_push_mask, g_fx_push_turned, g_fx_push_view[8];
static uint8_t g_last_led21 = 0xFF, g_last_led18 = 0xFF, g_last_led41 = 0xFF, g_seen_led_init;
static uint8_t g_was_syn2_open;
static uint8_t g_pg_led_saved[5];
static uint8_t g_fx_last_knob = 0xFFu, g_fx_last_knob_ttl;
static uint8_t g_fs_mounted, g_save_failed;
static uint8_t g_resync_plg, g_resync_param, g_resync_active, g_seen_cpu2_ready;
char g_trk_names[16][6];
static uint8_t g_ren_trk, g_ren_pool, g_ren_swallow, g_ren_auto_seq;
static uint8_t g_prev_trk = 0xFFu, g_flash_ttl, g_flash_trk;
static uint16_t g_mix_trig_held;
static uint8_t g_ch_mt, g_ch_step, g_ch_oct = 4u, g_ch_arp_swallow, g_ch_undo[4];
static uint16_t g_ch_trig_held;

static const char g_ren_words[16][5] = {
    "AUTO","KICK","SNAR","CLAP",
    "OHAT","CHAT","PERC","RIM",
    "TOM","LOOP","STAB","SUB",
    "BASS","LEAD","PAD","FX"
};

static int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

static void emit_fx_param(uint8_t pid, uint8_t param_id, uint8_t val)
{
    if (pid <= FX_OFF || pid >= FX_COUNT || param_id >= FX_PARAMS_PER_PLUGIN) return;
    g_plg_params[pid][param_id] = val;
    if (g_host && g_host->push_delta) {
        g_host->push_delta((uint8_t)(D_OP_FX_PARAM | (pid & 0x0Fu)), param_id, val, 0u);
    }
}

static void start_full_resync(void)
{
    g_resync_plg    = FX_TONEFX;
    g_resync_param  = 0u;
    g_resync_active = 1u;
}

static void pump_resync(void)
{
    int n = 8; /* push 8 params per UI tick (~240/sec -> all 8 plugins synced in < 1s) */
    if (!g_resync_active || !g_host || !g_host->push_delta) return;
    while (n-- > 0 && g_resync_active) {
        g_host->push_delta((uint8_t)(D_OP_FX_PARAM | (g_resync_plg & 0x0Fu)),
                           g_resync_param, g_plg_params[g_resync_plg][g_resync_param], 0u);
        if (++g_resync_param >= FX_PARAMS_PER_PLUGIN) {
            g_resync_param = 0u;
            if (++g_resync_plg >= FX_COUNT) g_resync_active = 0u;
        }
    }
}

static void load_default_params(void)
{
    uint8_t pid;
    int i;
    /* Tone-FX defaults */
    g_plg_params[FX_TONEFX][0]  = 0;  g_plg_params[FX_TONEFX][1]  = 0;  g_plg_params[FX_TONEFX][2]  = 32;
    g_plg_params[FX_TONEFX][3]  = 0;  g_plg_params[FX_TONEFX][4]  = 64; g_plg_params[FX_TONEFX][5]  = 64;
    g_plg_params[FX_TONEFX][6]  = 0;  g_plg_params[FX_TONEFX][7]  = 0;  g_plg_params[FX_TONEFX][8]  = 0;
    g_plg_params[FX_TONEFX][9]  = 0;  g_plg_params[FX_TONEFX][10] = 0;  g_plg_params[FX_TONEFX][11] = 0;  g_plg_params[FX_TONEFX][12] = 0;
    g_plg_params[FX_TONEFX][13] = 0;  g_plg_params[FX_TONEFX][14] = 0;  g_plg_params[FX_TONEFX][15] = 0;  g_plg_params[FX_TONEFX][16] = 0;
    g_plg_params[FX_TONEFX][17] = 32; g_plg_params[FX_TONEFX][18] = 0;  g_plg_params[FX_TONEFX][19] = 64; g_plg_params[FX_TONEFX][20] = 0;
    g_plg_params[FX_TONEFX][21] = 1;

    for (pid = FX_HALO; pid < FX_COUNT; pid++) {
        const struct pedal_desc *pd = &g_fx_desc[pid];
        for (i = 0; i < 8; i++) g_plg_params[pid][i]      = pd->kdef[i];
        for (i = 0; i < 8; i++) g_plg_params[pid][8 + i]  = pd->sdef[i];
        for (i = 0; i < 6; i++) g_plg_params[pid][16 + i] = pd->odef[i];
    }
}

static void init_default_rack(struct rack_fx_hdr *h)
{
    h->flags         = RK_F_TRAILS | RK_F_LIM_EN;
    h->master_mix    = 127;
    h->out_boost     = 64;
    h->delta_cnt     = 0;
    h->mash_keys     = 0;
    h->tempo_bpm120  = 14400;
    h->slot_fx[0]    = FX_TONEFX;
    h->slot_fx[1]    = FX_HALO;
    h->slot_fx[2]    = FX_PRISM;
    h->slot_fx[3]    = FX_OFF;
    h->slot_flags[0] = 0u; /* all slots start cleanly bypassed so stock audio is untouched until engaged */
    h->slot_flags[1] = 0u;
    h->slot_flags[2] = 0u;
    h->slot_flags[3] = 0u;
    h->slot_mix[0]   = 127;
    h->slot_mix[1]   = 127;
    h->slot_mix[2]   = 127;
    h->slot_mix[3]   = 127;
    h->order[0]      = 0;
    h->order[1]      = 1;
    h->order[2]      = 2;
    h->order[3]      = 3;
}

extern struct cm_ui   ui_sophie, ui_msin, ui_mnoi, ui_msaw, ui_mpls, ui_mens, ui_mvo, ui_psin, ui_macro, ui_chrd, ui_string;
extern struct cm_ui32 ui_101, ui_ob1, ui_dtfm, ui_dwav, ui_zibn, ui_undr, ui_vlns, ui_lyra;

void ext_ui_init(const struct ext_host_api *api)
{
    g_host = api;
    if (!g_inited) {
        g_inited = 1u;
        g_last_led21 = 0xFFu;
        g_last_led18 = 0xFFu;
        g_last_led41 = 0xFFu;
        if (g_host) {
            mg_init(g_host->sq_clock_ptr);
            poly_ui_init(g_host);
            arp_ui_init(g_host);
            ui_sophie.abi = g_host->cm_ui_v3_addr;
            ui_msin.abi   = g_host->cm_ui_v3_addr;
            ui_mnoi.abi   = g_host->cm_ui_v3_addr;
            ui_msaw.abi   = g_host->cm_ui_v3_addr;
            ui_mpls.abi   = g_host->cm_ui_v3_addr;
            ui_mens.abi   = g_host->cm_ui_v3_addr;
            ui_mvo.abi    = g_host->cm_ui_v3_addr;
            ui_psin.abi   = g_host->cm_ui_v3_addr;
            ui_macro.abi  = g_host->cm_ui_v3_addr;
            ui_chrd.abi   = g_host->cm_ui_v3_addr;
            ui_string.abi = g_host->cm_ui_v3_addr;
            ui_101.base.abi  = g_host->cm_ui_v32_addr;
            ui_ob1.base.abi  = g_host->cm_ui_v32_addr;
            ui_dtfm.base.abi = g_host->cm_ui_v32_addr;
            ui_dwav.base.abi = g_host->cm_ui_v32_addr;
            ui_zibn.base.abi = g_host->cm_ui_v32_addr;
            ui_undr.base.abi = g_host->cm_ui_v32_addr;
            ui_vlns.base.abi = g_host->cm_ui_v32_addr;
            ui_lyra.base.abi = g_host->cm_ui_v32_addr;
        }
        load_default_params();
        if (g_host && g_host->fx_hdr) init_default_rack(g_host->fx_hdr);
    }
}

/* ---- Direct Physical LEDs (LED 21 SYN2, LED 18 ADD NOTES/ARP, LED 41 Small Side LED) --- */
void ext_set_phys_led(uint8_t led, uint8_t pal, uint8_t *cache)
{
    uint8_t pkt[6];
    uint32_t grp = led >> 2;
    uint8_t shift = (uint8_t)((led & 3u) * 2u);
    uint8_t sel;
    if (*cache == pal) return;
    *cache = pal;
    pkt[0] = 0xB4u; pkt[1] = led; pkt[2] = pal; pkt[3] = pal; pkt[4] = pal; pkt[5] = pal;
    FW_UART_LOCK();
    FW_UART_TX(6u, pkt);
    FW_UART_UNLOCK();
    sel = TAKTONE_SEL_STATE[grp];
    sel &= (uint8_t)~(3u << shift);
    TAKTONE_SEL_STATE[grp] = sel;
    FW_SEL_EMIT(grp, sel);
}

static int any_slot_enabled(const struct rack_fx_hdr *h)
{
    int i;
    for (i = 0; i < (int)RACK_FX_SLOTS; i++) {
        if (h->slot_fx[i] != FX_OFF && (h->slot_flags[i] & SL_F_EN)) return 1;
    }
    return 0;
}

static int any_slot_frozen(const struct rack_fx_hdr *h)
{
    int i;
    for (i = 0; i < (int)RACK_FX_SLOTS; i++) {
        if (h->slot_fx[i] != FX_OFF && (h->slot_flags[i] & SL_F_EN) && (h->slot_flags[i] & SL_F_HOLD)) return 1;
    }
    return 0;
}

static void update_leds(void)
{
    const struct rack_fx_hdr *h = g_host ? g_host->fx_hdr : 0;
    const struct fx_status *st  = g_host ? g_host->fx_status : 0;
    uint8_t p21, p18, p41;
    int glob_byp = (g_host && g_host->fx_global_byp) ? (*g_host->fx_global_byp != 0) : 1;
    int fx_on = h && !glob_byp && any_slot_enabled(h);
    int syn2_open = (g_view >= 1u && g_view <= 3u) || (g_view == 5u || g_view == 6u);
    int fault_ovl = (RACK_DIAG->status == 5u) || (st && st->slot_overload_mask != 0u);

    if (!TAKTONE_LED_INITED) return;
    if (!g_seen_led_init) {
        g_seen_led_init = 1u;
        g_last_led21 = 0xFFu;
        g_last_led18 = 0xFFu;
        g_last_led41 = 0xFFu;
    }

    /* LED 21 (SYN2): Purple = FX bypassed (dim closed / bright open) · Green = FX active (dim closed / bright open) · Blink Red = fault */
    if (fault_ovl)        p21 = (g_tick_cnt & 4u) ? PAL_RED_HI : PAL_OFF;
    else if (syn2_open)   p21 = fx_on ? PAL_GRN_HI : PAL_PRP_HI;
    else if (fx_on)       p21 = PAL_GRN_LO;
    else                  p21 = PAL_PRP_LO;

    /* LED 18 (ADD NOTES / ARP button): Off = normal · Dim White = Chromatic KB ON · Bright White = ARP page open */
    if (g_view == 4u)     p18 = PAL_WHT_HI;
    else if (g_kb_open)   p18 = PAL_WHT_LO;
    else                  p18 = PAL_OFF;

    /* LED 41 (Small side LED next to ADD NOTES / ARP — single-color Red 0x26):
     *   Off = Arp off · Steady Red = Arp ON on current track · Blinking Red = Slot FREEZE latched */
    if (h && any_slot_frozen(h))   p41 = (g_tick_cnt & 16u) ? PAL_ARP_RED : PAL_OFF;
    else if (arp_ui_is_on_active_trk()) p41 = PAL_ARP_RED;
    else                           p41 = PAL_OFF;

    ext_set_phys_led(LED_SYN2,     p21, &g_last_led21);
    ext_set_phys_led(LED_ARP,      p18, &g_last_led18);
    ext_set_phys_led(LED_ARP_SIDE, p41, &g_last_led41);

    /* While SYN2 (FX Rack or Mixer) is open, hide stale red LEDs on parameter-page buttons
     * (TRIG/SYN1/FLTR/AMP/LFO) using ONLY their 2-bit selector — NEVER send 0xB4 to stock LEDs! */
    {
        static const uint8_t pg_leds[5] = { 19u, 20u, 22u, 23u, 24u };
        int i;
        if (syn2_open) {
            if (!g_was_syn2_open) {
                g_was_syn2_open = 1u;
                for (i = 0; i < 5; i++) {
                    uint8_t led = pg_leds[i];
                    uint32_t grp = led >> 2;
                    uint8_t sh = (uint8_t)((led & 3u) * 2u);
                    g_pg_led_saved[i] = (uint8_t)((TAKTONE_SEL_STATE[grp] >> sh) & 3u);
                }
            }
            for (i = 0; i < 5; i++) {
                uint8_t led = pg_leds[i];
                uint32_t grp = led >> 2;
                uint8_t sh = (uint8_t)((led & 3u) * 2u);
                uint8_t sel = TAKTONE_SEL_STATE[grp];
                uint8_t cur = (uint8_t)((sel >> sh) & 3u);
                if (cur != 1u) {
                    sel = (uint8_t)((sel & ~(3u << sh)) | (1u << sh));
                    TAKTONE_SEL_STATE[grp] = sel;
                    FW_SEL_EMIT(grp, sel);
                }
            }
        } else if (g_was_syn2_open) {
            int any_bright = 0;
            g_was_syn2_open = 0u;
            for (i = 0; i < 5; i++) {
                uint8_t led = pg_leds[i];
                uint32_t grp = led >> 2;
                uint8_t sh = (uint8_t)((led & 3u) * 2u);
                if (((TAKTONE_SEL_STATE[grp] >> sh) & 3u) > 1u) any_bright = 1;
            }
            if (!any_bright) {
                for (i = 0; i < 5; i++) {
                    if (g_pg_led_saved[i] > 1u) {
                        uint8_t led = pg_leds[i];
                        uint32_t grp = led >> 2;
                        uint8_t sh = (uint8_t)((led & 3u) * 2u);
                        uint8_t sel = (uint8_t)((TAKTONE_SEL_STATE[grp] & ~(3u << sh)) | (g_pg_led_saved[i] << sh));
                        TAKTONE_SEL_STATE[grp] = sel;
                        FW_SEL_EMIT(grp, sel);
                    }
                }
            }
        }
    }
}

/* ---- Distinct Plugin Helper (prevents loading same FX in 2 slots) ------ */
static int plugin_in_other_slot(const struct rack_fx_hdr *h, uint8_t cur_slot, uint8_t pid)
{
    int i;
    if (pid == FX_OFF) return 0;
    for (i = 0; i < (int)RACK_FX_SLOTS; i++) {
        if ((uint8_t)i != cur_slot && h->slot_fx[i] == pid) return 1;
    }
    return 0;
}

static uint8_t step_distinct_plugin(const struct rack_fx_hdr *h, uint8_t cur_slot, int dir)
{
    int cur = (int)h->slot_fx[cur_slot];
    int step = dir > 0 ? 1 : -1;
    int tries;
    for (tries = 0; tries < (int)FX_COUNT; tries++) {
        cur += step;
        if (cur < 0) cur = 0;
        if (cur >= (int)FX_COUNT) cur = (int)FX_COUNT - 1;
        if (!plugin_in_other_slot(h, cur_slot, (uint8_t)cur)) return (uint8_t)cur;
        if (cur == 0 || cur == (int)FX_COUNT - 1) break;
    }
    return h->slot_fx[cur_slot];
}

/* ---- Views Drawing (Shared ui_gfx.c) ----------------------------------- */
static __attribute__((noinline)) void copy_lvb(char *d, const char *s)
{
    int j = 0;
    while (j < 9 && (d[j] = s[j])) j++;
    d[j] = 0;
}

static void fmt_mix_num(int v, char *buf)
{
    char d[10];
    int i = 0;
    char *o = buf;
    do { d[i++] = (char)('0' + (v % 10)); v /= 10; } while (v);
    while (i) *o++ = d[--i];
    *o = 0;
}

static void fmt_mix_s(int v, char *buf)
{
    if (v > 0) { *buf++ = '+'; fmt_mix_num(v, buf); }
    else if (v < 0) { *buf++ = '-'; fmt_mix_num(-v, buf); }
    else { buf[0] = '0'; buf[1] = 0; }
}

static int eq_str(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return !*a && !*b;
}

static int fx_lbl_style(const char *lbl)
{
    static const char tbl[] =
        "\x09TIME\0RATE\0MRAT\0RSPD\0SPD\0PRE\0LEN\0GLID\0LMF\0HMF\0XOVR\0FRQ\0\0"
        "\x0dMIX\0VOL\0WET\0DRY\0BLND\0LEV1\0\0"
        "\x0cVERB\0FXV\0AMBI\0\0"
        "\x0aTILT\0PTCH\0BAL\0LOW\0LMG\0HMG\0HIGH\0BASS\0MTUN\0SWEEP\0\0"
        "\x02BOST\0GRIT\0FLD\0CRS\0BUZZ\0PROC\0PRES\0DRFT\0\0"
        "\xff";
    const uint8_t *p = (const uint8_t *)tbl;
    if (!lbl || lbl[0] == '-') return -1;
    while (*p != 0xFFu) {
        int st = *p++;
        while (*p) {
            if (eq_str(lbl, (const char *)p)) return st;
            while (*p++) {}
        }
        p++;
    }
    return KN_UNI;
}

static int fx_is_bipolar_param(uint8_t pid, int subpage, int idx)
{
    if (pid == FX_HALO && idx == 7) return 1;      /* LOW */
    if (pid == FX_TIDE && idx == 3) return 1;      /* BAL */
    if (pid == FX_SONIC_MAX && idx == 7) return 1; /* OUT */
    if (subpage) return 0;
    if (pid == FX_PRISM && idx == 0) return 1;      /* TILT */
    if (pid == FX_REEL  && idx == 1) return 1;      /* PTCH */
    if (pid == FX_DJFILTER && idx == 0) return 1;   /* SWEEP */
    if (pid == FX_GEQ && (idx == 1 || idx == 2 || idx == 4 || idx == 6)) return 1;
    if (pid == FX_SONIC_MAX && (idx == 1 || idx == 4 || idx == 5 || idx == 7)) return 1;
    return 0;
}

static void fmt_ribbon_kv(char *out, const char *lbl, const char *val)
{
    static const char ab[] =
        "TRK\0TRACK\0PRE\0PRE-DELAY\0DECY\0DECAY\0FRQ\0FREQ\0RES\0RESO\0"
        "SPRD\0SPREAD\0FDBK\0FEEDBACK\0DIFF\0DIFFUSE\0BOST\0BOOST\0"
        "TRLS\0TRAILS\0FRZ\0FREEZE\0ATK\0ATTACK\0DEC\0DECAY\0"
        "SUS\0SUSTAIN\0REL\0RELEASE\0OVER\0OVERDRIVE\0PAN\0PANNING\0"
        "VOL\0VOLUME\0DEP\0DEPTH\0SPD\0SPEED\0RNG\0RING\0FLD\0FOLD\0"
        "CRS\0CRUSH\0WMD\0WAVEMODE\0LIM\0LIMITER\0SL\0SLOT\0FBK\0FEEDBACK\0"
        "OUT\0OUTPUT\0IN\0INPUT\0";
    const char *q = ab;
    int o = 0, i = 0;
    while (*q) {
        const char *full = q;
        while (*full++) {}
        if (lbl && eq_str(lbl, q)) { lbl = full; break; }
        q = full;
        while (*q++) {}
    }
    if (lbl) while (lbl[i] && o < 14) out[o++] = lbl[i++];
    if (o < 16) out[o++] = ':';
    if (o < 17) out[o++] = ' ';
    i = 0;
    if (val) while (val[i] && o < 23) out[o++] = val[i++];
    out[o] = 0;
}

static uint8_t fx_a_param(uint8_t pid, uint8_t halo_mc, int i)
{
    if (pid == FX_HALO && halo_mc != 9u && halo_mc != 10u && i < 2)
        return (uint8_t)(1 - i);
    return (uint8_t)i;
}

static int fx_has_hold(uint8_t pid)
{
    return (pid == FX_HALO || pid == FX_SWARM || pid == FX_TIDE ||
            pid == FX_TRIAD || pid == FX_REEL || pid == FX_HOARD);
}

static const char *rack_d_lbl(uint8_t pid)
{
    if (fx_has_hold(pid))      return "FRZ";
    if (pid == FX_TONEFX)      return "LIM";
    if (pid == FX_PRISM)       return "COLR";
    if (pid == FX_DJFILTER)    return "SWP";
    if (pid == FX_GEQ)         return "HP";
    if (pid == FX_SONIC_MAX)   return "PROC";
    return "-";
}

static void draw_view_rack(void *bmp)
{
    static const char *const rl[8] = { "FX","MIX","MODE","FRZ","1-8","9-16","IN","OUT" };
    struct rack_fx_hdr *h = g_host->fx_hdr;
    const struct fx_status *st = g_host->fx_status;
    int glob_byp = (*g_host->fx_global_byp != 0);
    int cpu = (int)(st->cpu2_permille / 10u);
    int vu = st->meter_l > st->meter_r ? (int)st->meter_l : (int)st->meter_r;
    uint8_t s = g_sel_slot & 3u;
    uint8_t spid = h->slot_fx[s] < FX_COUNT ? h->slot_fx[s] : FX_OFF;
    int k, i;
    char vals[8][10];
    const char *vptrs[8];
    char rib[24];
    const char *d_lbl = rack_d_lbl(spid);

    for (i = 0; i < 8; i++) {
        char *vb = vals[i];
        const char *vs = vb;
        switch (i) {
        case 0: vs = g_fx_desc[spid].short4; break;
        case 1: {
            int pct = ((int)h->slot_mix[s] * 100) / 127;
            int n = 0;
            fmt_mix_num(pct, vb);
            while (vb[n]) n++;
            vb[n++] = '%'; vb[n] = 0;
            break;
        }
        case 2: vs = (h->slot_flags[s] & SL_F_PARALLEL) ? "PAR" : "SER"; break;
        case 3:
            if (fx_has_hold(spid))         vs = (h->slot_flags[s] & SL_F_HOLD) ? "ON" : "OFF";
            else if (spid == FX_TONEFX)    vs = (h->flags & RK_F_LIM_EN) ? "ON" : "OFF";
            else if (spid == FX_PRISM)     fmt_mix_num(g_plg_params[FX_PRISM][4], vb);
            else if (spid == FX_DJFILTER)  fmt_mix_s((int)g_plg_params[FX_DJFILTER][0] - 64, vb);
            else if (spid == FX_GEQ)       fmt_mix_num(g_plg_params[FX_GEQ][0], vb);
            else if (spid == FX_SONIC_MAX) fmt_mix_num(g_plg_params[FX_SONIC_MAX][0], vb);
            else                           vs = "-";
            break;
        case 4: /* E: FX send bus 1-8   */
        case 5: /* F: FX send bus 9-16  */
        case 6: {
            /* G: FX send bus Ext IN L/R (continuous, 0..127 -> 0..100%) */
            int pct = ((int)g_host->fx_bus_send[i - 4] * 100) / 127;
            int n = 0;
            fmt_mix_num(pct, vb);
            while (vb[n]) n++;
            vb[n++] = '%'; vb[n] = 0;
            break;
        }
        default: {
            int db = ((int)h->out_boost - 64) * 6 / 63;
            vb[0] = db < 0 ? '-' : '+';
            vb[1] = (char)('0' + (db < 0 ? -db : db));
            vb[2] = 'd'; vb[3] = 'B'; vb[4] = 0;
            break;
        }
        }
        vptrs[i] = vs;
    }

    if (g_fx_last_knob < 8u && !g_save_failed) {
        fmt_ribbon_kv(rib, g_fx_last_knob == 3u ? d_lbl : rl[g_fx_last_knob], vptrs[g_fx_last_knob]);
        ui_header_vu(bmp, rib, 0, 0, -1, -1, 0, 0);
    } else {
        ui_header_vu(bmp, g_save_failed ? "SAVE ERR" : "FX RACK", 1,
                     spid >= FX_DJFILTER ? 2 : 3, cpu, vu, RACK_DIAG->status == 5u, glob_byp);
    }

    /* Taller centered chain diagram (y=39..51, symmetric 2px margins): [1TONE]->[2HALO]->[3PRSM]->[4-] */
    for (k = 0; k < (int)RACK_FX_SLOTS; k++) {
        uint8_t ns  = h->order[k] & 3u;
        uint8_t pid = h->slot_fx[ns] < FX_COUNT ? h->slot_fx[ns] : FX_OFF;
        uint8_t sf  = h->slot_flags[ns];
        int x0 = 2 + k * 32;
        int x1 = x0 + 28;
        int on  = !glob_byp && pid != FX_OFF && ((sf & SL_F_EN) != 0);
        int par = (sf & SL_F_PARALLEL) != 0;
        int frz = (sf & SL_F_HOLD) != 0 && on;
        int ovl = (st->slot_overload_mask & (1u << ns)) != 0;
        char lbl[7];
        const char *sn = g_fx_desc[pid].short4;
        int j = 0;
        lbl[0] = (char)('1' + ns);
        while (sn[j] && j < 4) { lbl[1 + j] = sn[j]; j++; }
        lbl[1 + j] = 0;

        ui_chain_node(bmp, x0, x1, par ? 34 : 39, par ? 44 : 51, lbl, on, ns == g_sel_slot, par, frz, ovl);
        if (k < 3) {
            if (!par) {
                fw_fillrect(bmp, x1 + 1, 45, x1 + 3, 45, 1);
                ui_px(bmp, x1 + 2, 46, 1);
                ui_px(bmp, x1 + 2, 44, 1);
            }
        }
    }

    /* Full-width horizontal divider rules separating chain & 2x4 parameter rows */
    fw_fillrect(bmp, 0, 31, 127, 31, 1);
    fw_fillrect(bmp, 0, 15, 127, 15, 1);

    /* Bottom borderless Elektron 2x4 parameter columns (bottom highlight padded 1px off y=0!) */
    for (i = 0; i < 8; i++) {
        int x = (i & 3) * 32, y = (i < 4) ? 16 : 0;
        if ((i & 3) < 3) fw_fillrect(bmp, x + 31, y + 2, x + 31, y + 12, 1);
        ui_text_fit_center(bmp, x + 1, x + 29, y + 8, i == 3 ? d_lbl : rl[i]);
        ui_text_fit_center(bmp, x + 1, x + 29, y + 2, vptrs[i]);
        if (g_fx_last_knob == (uint8_t)i) fw_fillrect(bmp, x + 1, y + 1, x + 29, y + 7, -1);
    }
}

static void draw_view_slot_edit(void *bmp, int subpage)
{
    struct rack_fx_hdr *h = g_host->fx_hdr;
    const struct fx_status *st = g_host->fx_status;
    uint8_t s   = g_sel_slot & 3u;
    uint8_t pid = h->slot_fx[s] < FX_COUNT ? h->slot_fx[s] : FX_OFF;
    uint8_t sf  = h->slot_flags[s];
    int byp = (*g_host->fx_global_byp != 0) || !(sf & SL_F_EN) || pid == FX_OFF;
    int cpu = (int)(st->cpu2_permille / 10u);
    int single_p = (pid == FX_OFF) || (pid >= FX_DJFILTER);
    int page_idx = single_p ? 1 : (subpage ? 2 : 1);
    int page_cnt = single_p ? 1 : 2;
    char slbl[4];
    char vb[10];
    int i;

    slbl[0] = 'S'; slbl[1] = (char)('1' + s); slbl[2] = 0;

    if (pid == FX_OFF) {
        ui_stock_sidebar(bmp, slbl, "OFF", 1, 1, -1, 0);
        ui_fx_header(bmp, slbl, "EMPTY", 1, 1, cpu, RACK_DIAG->status == 5u, 1);
        ui_text_fit_center(bmp, 24, 125, 29, "RACK B: LOAD FX");
        return;
    }

    if (pid == FX_TONEFX) {
        static const char *const fm[4] = { "CLN","MUD","DST","TRS" };
        static const char *const cm[3] = { "BIT","SR","CRN" };
        static const char *const wm[5] = { "WOB","SHF","FLN","PAN","WID" };
        const uint8_t *p = g_plg_params[FX_TONEFX];
        const char *live_l = 0, *live_v = vb;
        char lvb[10], rib[24];
        const char *title = subpage ? "TONE B" : "TONE A";
        int mix100 = ((int)h->slot_mix[s] * 100) / 127;
        ui_stock_sidebar_ex(bmp, slbl, "TONE", page_idx, page_cnt, mix100, 100, 0);
        if (!subpage) {
            static const char *const tl[8] = { "RNG","FRQ","LO","HI","FLD","FMD","CRS","CMD" };
            static const uint8_t tf_k[8] = { 1,2,4,5,7,8,11,10 };
            fmt_mix_num(p[1], vb); ui_stock_knob(bmp, 0, "RNG", vb, p[1], KN_UNI, 0, 0);
            fmt_mix_num(p[2], vb); ui_stock_knob(bmp, 1, "FRQ", vb, p[2], KN_CLOCK, 0, 0);
            ui_draw_curve2_box(bmp, 2, 0, p[4], p[5], CRV2_TILT_EQ);
            ui_stock_label(bmp, 2, "LO", 0, 0, 0);
            ui_stock_label(bmp, 3, "HI", 0, 0, 0);
            fmt_mix_num(p[7], vb); ui_stock_knob(bmp, 4, "FLD", vb, p[7], KN_OVER, 0, 0);
            ui_stock_pill(bmp, 5, "FMD", fm[(p[8] >> 5) & 3u], p[6] != 0, 0, 0);
            fmt_mix_num(p[11], vb); ui_stock_knob(bmp, 6, "CRS", vb, p[11], KN_OVER, 0, 0);
            ui_stock_pill(bmp, 7, "CMD", cm[(p[10] * 3) >> 7], p[9] != 0, 0, 0);
            if (g_fx_last_knob < 8u) {
                uint8_t k = g_fx_last_knob;
                live_l = tl[k];
                if (k == 5u)      live_v = fm[(p[8] >> 5) & 3u];
                else if (k == 7u) live_v = cm[(p[10] * 3) >> 7];
                else if (k == 2u || k == 3u) { fmt_mix_s((int)p[tf_k[k]] - 64, lvb); live_v = lvb; }
                else { fmt_mix_num(p[tf_k[k]], lvb); live_v = lvb; }
                ui_hl_label(bmp, k);
            }
        } else {
            static const char *const tl[8] = { "WAV","WMD","SPD","DEP","MIX","FBK","LIM","SL" };
            static const uint8_t tb_k[4] = { 17,18,19,20 };
            int wi = p[16] ? (2 + ((p[15] * 3) >> 7)) : ((p[14] * 2) >> 7);
            if (wi > 4) wi = 4;
            ui_stock_knob(bmp, 0, "WAV", p[13] ? "ON" : "OFF", p[13] ? 127 : 0, KN_TOGGLE, 0, 0);
            ui_stock_pill(bmp, 1, "WMD", wm[wi], p[13] != 0, 0, 0);
            ui_draw_curve2_box(bmp, 2, 0, p[17], p[18], CRV2_WAVE);
            ui_stock_label(bmp, 2, "SPD", 0, 0, 0);
            ui_stock_label(bmp, 3, "DEP", 0, 0, 0);
            fmt_mix_num(p[19], vb); ui_stock_knob(bmp, 4, "MIX", vb, p[19], KN_METER_SOL, 0, 0);
            fmt_mix_num(p[20], vb); ui_stock_knob(bmp, 5, "FBK", vb, p[20], KN_UNI, 0, 0);
            ui_stock_knob(bmp, 6, "LIM", (h->flags & RK_F_LIM_EN) ? "ON" : "OFF",
                          (h->flags & RK_F_LIM_EN) ? 127 : 0, KN_TOGGLE, 0, 0);
            ui_stock_knob(bmp, 7, "SL",  (sf & SL_F_EN) ? "ON" : "BYP",
                          (sf & SL_F_EN) ? 127 : 0, KN_TOGGLE, 0, 0);
            if (g_fx_last_knob < 8u) {
                uint8_t k = g_fx_last_knob;
                live_l = tl[k];
                if (k == 0u)      live_v = p[13] ? "ON" : "OFF";
                else if (k == 1u) live_v = wm[wi];
                else if (k == 6u) live_v = (h->flags & RK_F_LIM_EN) ? "ON" : "OFF";
                else if (k == 7u) live_v = (sf & SL_F_EN) ? "ON" : "BYP";
                else { fmt_mix_num(p[tb_k[k - 2u]], lvb); live_v = lvb; }
                ui_hl_label(bmp, k);
            }
        }
        if (live_l) {
            fmt_ribbon_kv(rib, live_l, live_v);
            ui_fx_header(bmp, 0, rib, 0, 0, -1, 0, 0);
        } else {
            ui_fx_header(bmp, slbl, title, page_idx, page_cnt, cpu, RACK_DIAG->status == 5u, byp);
        }
        return;
    }

    /* Native / pedal table-driven sidebar views (HALO..SONIC_MAX) */
    {
        const struct pedal_desc *pd = &g_fx_desc[pid];
        const uint8_t *p = g_plg_params[pid];
        const char *mstr = (!subpage && pd->modes && pd->mode_cnt) ? pd->modes[p[16] % pd->mode_cnt] : 0;
        char title_buf[16];
        const char *title = pd->short4;
        if (mstr) {
            int ti = 0, mi = 0;
            while (pd->short4[ti] && ti < 4) { title_buf[ti] = pd->short4[ti]; ti++; }
            title_buf[ti++] = ' ';
            while (mstr[mi] && ti < 14) title_buf[ti++] = mstr[mi++];
            title_buf[ti] = 0;
            title = title_buf;
        }
        uint8_t halo_mc = (pid == FX_HALO) ? (uint8_t)(p[16] % 12u) : 0u;
        int mix100 = ((int)h->slot_mix[s] * 100) / 127;
        char rib[24], lvb[10];
        const char *live_l = 0, *live_v = 0;

        ui_stock_sidebar_ex(bmp, slbl, pd->short4, page_idx, page_cnt, mix100, 100, 0);

        if (!subpage) {
            int skip01 = 0, skip45 = 0;
            int cv_idx = -1, cv_col = 0, cv_row = 0, cv_mode = 0;
            uint8_t cv_p0 = 0, cv_p1 = 0;
            int cv_s0 = 0, cv_s1 = 0;
            const char *cv_l0 = 0, *cv_l1 = 0;
            if (pid == FX_HALO && halo_mc != 9u && halo_mc != 10u) {
                cv_idx = 0; cv_mode = CRV2_ENV_DR; cv_p0 = p[1]; cv_p1 = p[0];
                cv_l0 = "PRE"; cv_l1 = "DECY"; skip01 = 1;
            } else if (pid == FX_DJFILTER) {
                cv_idx = 0; cv_mode = CRV2_RESO_FLT; cv_p0 = p[0]; cv_p1 = p[1];
                cv_l0 = "SWEEP"; cv_l1 = "RES"; cv_s0 = 1; skip01 = 1;
            } else if (pid == FX_SONIC_MAX) {
                cv_idx = 4; cv_row = 1; cv_mode = CRV2_TILT_EQ; cv_p0 = p[4]; cv_p1 = p[5];
                cv_l0 = "LOW"; cv_l1 = "HIGH"; cv_s0 = 1; cv_s1 = 1; skip45 = 1;
            }
            if (cv_idx >= 0) {
                ui_draw_curve2_box(bmp, cv_col, cv_row, cv_p0, cv_p1, cv_mode);
                ui_stock_label(bmp, cv_idx, cv_l0, 0, 0, 0);
                ui_stock_label(bmp, cv_idx + 1, cv_l1, 0, 0, 0);
                if (g_fx_last_knob == (uint8_t)cv_idx) {
                    live_l = cv_l0; live_v = lvb;
                    if (cv_s0) fmt_mix_s((int)cv_p0 - 64, lvb); else fmt_mix_num(cv_p0, lvb);
                } else if (g_fx_last_knob == (uint8_t)(cv_idx + 1)) {
                    live_l = cv_l1; live_v = lvb;
                    if (cv_s1) fmt_mix_s((int)cv_p1 - 64, lvb); else fmt_mix_num(cv_p1, lvb);
                }
            }
            for (i = 0; i < 8; i++) {
                const char *lbl = pd->a_lbl[i];
                uint8_t pi = fx_a_param(pid, halo_mc, i);
                int st_k;
                if (skip01 && i < 2) continue;
                if (skip45 && (i == 4 || i == 5)) continue;
                if (pid == FX_HALO) {
                    if (i == 0 && (halo_mc == 9u || halo_mc == 10u)) lbl = "TIME";
                    else if (i == 1 && (halo_mc == 9u || halo_mc == 10u)) lbl = "FDBK";
                    else if (i == 4) lbl = halo_p1[halo_mc];
                    else if (i == 5) lbl = halo_p2[halo_mc];
                }
                if (pid == FX_DJFILTER) {
                    if (i == 5) {
                        const char *wv = dj_waves[(p[5] >> 5) & 3u];
                        ui_stock_pill(bmp, i, lbl, wv, !byp, 0, 0);
                        if (g_fx_last_knob == 5u) { live_l = lbl; live_v = wv; }
                        continue;
                    }
                    if (i == 6) {
                        const char *sy = p[6] ? "ON" : "OFF";
                        ui_stock_knob(bmp, i, lbl, sy, p[6] ? 127 : 0, KN_TOGGLE, 0, 0);
                        if (g_fx_last_knob == 6u) { live_l = lbl; live_v = sy; }
                        continue;
                    }
                    if (i == 7) continue;
                }
                st_k = (pid == FX_SONIC_MAX && i == 7) ? KN_BIPOLAR : fx_lbl_style(lbl);
                if (st_k < 0) continue;
                if (fx_is_bipolar_param(pid, 0, i)) fmt_mix_s((int)p[pi] - 64, vb);
                else                                fmt_mix_num(p[pi], vb);
                ui_stock_knob(bmp, i, lbl, vb, p[pi], st_k, 0, 0);
                if (g_fx_last_knob == (uint8_t)i) {
                    copy_lvb(lvb, vb);
                    live_l = lbl; live_v = lvb;
                }
            }
        } else {
            for (i = 0; i < 8; i++) {
                uint8_t tgt = pd->b_tgt[i];
                const char *lbl = pd->b_lbl[i];
                const char *txt = 0;
                int val = 0, is_toggle = 0, act = !byp;
                if (tgt == B_TRL) {
                    act = (h->flags & RK_F_TRAILS) != 0;
                    val = act ? 127 : 0;
                    txt = act ? "ON" : "OFF";
                    is_toggle = 1;
                } else if (tgt >= 0x10u) {
                    uint8_t oi = (uint8_t)(tgt - 0x10u);
                    uint8_t v = p[16u + oi];
                    val = v;
                    if (i == 0 && pd->modes && pd->mode_cnt) txt = pd->modes[v % pd->mode_cnt];
                    else if (i == 1 && pd->opt1_names)       txt = pd->opt1_names[v % (pd->b_max[1] + 1u)];
                    else if (pid == FX_PRISM && i == 2)      txt = prism_a_fx[v % 5u];
                    else if (pid == FX_PRISM && i == 3)      txt = prism_g_fx[v % 5u];
                    else if (pid == FX_PRISM && i == 4)      { fmt_mix_num((int)(v % 24u) + 1, vb); txt = vb; }
                    else if (pid == FX_SWARM && i == 1)      txt = swarm_vars[v & 3u];
                    else if (pid == FX_TIDE  && i == 2)      txt = tide_rout[v % 3u];
                    else if (pid == FX_TIDE  && i == 3)      txt = tide_sync[v % 3u];
                    else if (pid == FX_HOARD && i == 1)      txt = hoard_nums[v % 3u];
                    else if (pid == FX_HOARD && i == 2)      txt = hoard_modes[v % 3u];
                    else if (pd->b_max[i] == 1u) {
                        act = v != 0;
                        val = act ? 127 : 0;
                        txt = (pid == FX_HOARD && i == 3) ? (act ? "MAN" : "AUTO") : (act ? "ON" : "OFF");
                        is_toggle = 1;
                    }
                    if (!txt) { fmt_mix_num(v, vb); txt = vb; }
                } else {
                    val = p[8u + tgt];
                    fmt_mix_num(val, vb);
                    ui_stock_knob(bmp, i, lbl, vb, val, fx_lbl_style(lbl), 0, 0);
                    if (g_fx_last_knob == (uint8_t)i) {
                        copy_lvb(lvb, vb);
                        live_l = lbl; live_v = lvb;
                    }
                    continue;
                }
                if (is_toggle)
                    ui_stock_knob(bmp, i, lbl, txt, val, KN_TOGGLE, 0, 0);
                else
                    ui_stock_pill(bmp, i, lbl, txt, act, 0, 0);
                if (g_fx_last_knob == (uint8_t)i) {
                    copy_lvb(lvb, txt);
                    live_l = lbl; live_v = lvb;
                }
            }
        }
        if (live_l) {
            ui_hl_label(bmp, g_fx_last_knob);
            fmt_ribbon_kv(rib, live_l, live_v);
            ui_fx_header(bmp, 0, rib, 0, 0, -1, 0, 0);
        } else {
            ui_fx_header(bmp, slbl, title, page_idx, page_cnt, cpu, RACK_DIAG->status == 5u, byp);
        }
    }
}

/* g_view == 4 delegates to Digitone-style 16-bar ARP editor in arp_ui.c */

/* ---- Encoder Handlers -------------------------------------------------- */
static int fx_knob_is_disc(const struct rack_fx_hdr *h, uint8_t view, int knob)
{
    uint8_t s, pid;
    if (view == 5u || view == 6u) return 0;
    /* Rack dashboard: A(FX)/C(MODE)/D(FRZ) are detented; B(MIX) + row-2 bus
     * sends E/F/G + H(OUT) are continuous cap-2x accel knobs. */
    if (view == 1u) return (knob == 1 || knob == 3 || knob == 4);
    s = g_sel_slot & 3u;
    pid = (h && h->slot_fx[s] < FX_COUNT) ? h->slot_fx[s] : FX_OFF;
    if (view == 2u) {
        if (pid == FX_TONEFX)   return (knob == 6 || knob == 8);
        if (pid == FX_DJFILTER) return (knob == 6 || knob == 7 || knob == 8);
        return 0;
    }
    if (view == 3u) {
        if (pid == FX_TONEFX) return (knob == 1 || knob == 2 || knob == 7 || knob == 8);
        if (pid >= FX_HALO && pid < FX_COUNT) {
            uint8_t tgt = g_fx_desc[pid].b_tgt[knob - 1];
            return (tgt == B_TRL || tgt >= 0x10u);
        }
    }
    return 1;
}

static void fx_apply_push_click(struct rack_fx_hdr *h, uint8_t view, int p)
{
    uint8_t s = g_sel_slot & 3u;
    if (view == 1u) {
        if (p == 0 || p == 1) {
            if (h->slot_fx[s] != FX_OFF) h->slot_flags[s] ^= SL_F_EN;
        }
        return;
    }
    if (view == 2u || view == 3u) {
        uint8_t pid = h->slot_fx[s];
        int sub = (view == 3u);
        if (pid == FX_TONEFX) {
            if (!sub) {
                if (p <= 1)      emit_fx_param(pid, 0, g_plg_params[pid][0] ^ 1u);
                else if (p <= 3) emit_fx_param(pid, 3, g_plg_params[pid][3] ^ 1u);
                else if (p <= 5) emit_fx_param(pid, 6, g_plg_params[pid][6] ^ 1u);
                else             emit_fx_param(pid, 9, g_plg_params[pid][9] ^ 1u);
            } else {
                if (p == 0)      emit_fx_param(pid, 13, g_plg_params[pid][13] ^ 1u);
                else if (p == 6) h->flags ^= RK_F_LIM_EN;
                else if (p == 7) h->slot_flags[s] ^= SL_F_EN;
            }
        } else if (pid >= FX_HALO && pid < FX_COUNT && !sub) {
            uint8_t mc = (pid == FX_HALO) ? (uint8_t)(g_plg_params[pid][16] % 12u) : 0u;
            uint8_t pi = fx_a_param(pid, mc, p);
            emit_fx_param(pid, pi, g_fx_desc[pid].kdef[pi]);
        }
    }
}

static void swap_slot_order(struct rack_fx_hdr *h, uint8_t s, int dir)
{
    int k, pos = -1, nxt;
    for (k = 0; k < 4; k++) if (h->order[k] == s) pos = k;
    if (pos < 0) return;
    nxt = clampi(pos + (dir > 0 ? 1 : -1), 0, 3);
    if (nxt != pos) {
        uint8_t tmp = h->order[pos];
        h->order[pos] = h->order[nxt];
        h->order[nxt] = tmp;
    }
}

static void handle_rack_enc(int k, int d)
{
    struct rack_fx_hdr *h = g_host->fx_hdr;
    uint8_t s = g_sel_slot & 3u;
    switch (k) {
    case 1: {
        uint8_t np = step_distinct_plugin(h, s, d);
        if (np != h->slot_fx[s]) {
            h->slot_fx[s] = np;
            if (np == FX_OFF) h->slot_flags[s] &= (uint8_t)~(SL_F_EN | SL_F_HOLD);
            else              h->slot_flags[s] |= SL_F_EN;
        }
        break;
    }
    case 2: h->slot_mix[s] = (uint8_t)clampi((int)h->slot_mix[s] + d, 0, 127); break;
    case 3: if (d > 0) h->slot_flags[s] |= SL_F_PARALLEL; else h->slot_flags[s] &= (uint8_t)~SL_F_PARALLEL; break;
    case 4: {
        uint8_t spid = h->slot_fx[s];
        if (fx_has_hold(spid)) {
            if (d > 0) h->slot_flags[s] |= SL_F_HOLD; else h->slot_flags[s] &= (uint8_t)~SL_F_HOLD;
        } else if (spid == FX_TONEFX) {
            if (d > 0) h->flags |= RK_F_LIM_EN; else h->flags &= (uint8_t)~RK_F_LIM_EN;
        } else if (spid == FX_PRISM) {
            emit_fx_param(FX_PRISM, 4, (uint8_t)clampi((int)g_plg_params[FX_PRISM][4] + d, 0, 127));
        } else if (spid == FX_DJFILTER || spid == FX_GEQ || spid == FX_SONIC_MAX) {
            emit_fx_param(spid, 0, (uint8_t)clampi((int)g_plg_params[spid][0] + d, 0, 127));
        }
        break;
    }
    /* Row 2 = real FX bus sends (E:1-8, F:9-16, G:IN) + H:OUT boost.
     * Continuous accel like MIX/WET, clamped 0..127; audio.c snapshots these
     * per block into SH_OFF_BUS_SEND and C2R8 persistence saves them. */
    case 5: g_host->fx_bus_send[0] = (uint8_t)clampi((int)g_host->fx_bus_send[0] + d, 0, 127); break;
    case 6: g_host->fx_bus_send[1] = (uint8_t)clampi((int)g_host->fx_bus_send[1] + d, 0, 127); break;
    case 7: g_host->fx_bus_send[2] = (uint8_t)clampi((int)g_host->fx_bus_send[2] + d, 0, 127); break;
    case 8: h->out_boost  = (uint8_t)clampi((int)h->out_boost + d, 0, 127); break;
    }
}

static void handle_slot_enc(int subpage, int k, int d)
{
    struct rack_fx_hdr *h = g_host->fx_hdr;
    uint8_t s   = g_sel_slot & 3u;
    uint8_t pid = h->slot_fx[s] < FX_COUNT ? h->slot_fx[s] : FX_OFF;
    uint8_t *p  = g_plg_params[pid];
    int i = k - 1;
    if (pid == FX_OFF) return;

    if (pid == FX_TONEFX) {
        if (!subpage) {
            switch (k) {
            case 1: { uint8_t v = (uint8_t)clampi((int)p[1] + d, 0, 127); emit_fx_param(pid, 1, v); emit_fx_param(pid, 0, v > 0); break; }
            case 2: emit_fx_param(pid, 2, (uint8_t)clampi((int)p[2] + d, 0, 127)); break;
            case 3: { uint8_t v = (uint8_t)clampi((int)p[4] + d, 0, 127); emit_fx_param(pid, 4, v); emit_fx_param(pid, 3, (v != 64 || p[5] != 64)); break; }
            case 4: { uint8_t v = (uint8_t)clampi((int)p[5] + d, 0, 127); emit_fx_param(pid, 5, v); emit_fx_param(pid, 3, (p[4] != 64 || v != 64)); break; }
            case 5: { uint8_t v = (uint8_t)clampi((int)p[7] + d, 0, 127); emit_fx_param(pid, 7, v); emit_fx_param(pid, 6, v > 0); break; }
            case 6: {
                int fm = clampi(((int)p[8] >> 5) + (d > 0 ? 1 : -1), 0, 3);
                emit_fx_param(pid, 8, (uint8_t)(fm * 32 + 16));
                break;
            }
            case 7: { uint8_t v = (uint8_t)clampi((int)p[11] + d, 0, 127); emit_fx_param(pid, 11, v); emit_fx_param(pid, 9, v > 0); break; }
            case 8: {
                int cm = clampi((((int)p[10] * 3) >> 7) + (d > 0 ? 1 : -1), 0, 2);
                emit_fx_param(pid, 10, (uint8_t)(cm * 43 + 21));
                break;
            }
            }
            if (p[0] || p[3] || p[6] || p[9] || p[13]) h->slot_flags[s] |= SL_F_EN;
        } else {
            switch (k) {
            case 1: emit_fx_param(pid, 13, d > 0 ? 1u : 0u); if (d > 0) h->slot_flags[s] |= SL_F_EN; break;
            case 2: {
                int wm = p[16] ? (2 + ((p[15] * 3) >> 7)) : ((p[14] * 2) >> 7);
                wm = clampi(wm + (d > 0 ? 1 : -1), 0, 4);
                if (wm < 2) { emit_fx_param(pid, 16, 0); emit_fx_param(pid, 14, (uint8_t)(wm * 64 + 32)); }
                else        { emit_fx_param(pid, 16, 1); emit_fx_param(pid, 15, (uint8_t)((wm - 2) * 43 + 21)); }
                break;
            }
            case 3: emit_fx_param(pid, 17, (uint8_t)clampi((int)p[17] + d, 0, 127)); break;
            case 4: emit_fx_param(pid, 18, (uint8_t)clampi((int)p[18] + d, 0, 127)); break;
            case 5: emit_fx_param(pid, 19, (uint8_t)clampi((int)p[19] + d, 0, 127)); break;
            case 6: emit_fx_param(pid, 20, (uint8_t)clampi((int)p[20] + d, 0, 127)); break;
            case 7: if (d > 0) h->flags |= RK_F_LIM_EN; else h->flags &= (uint8_t)~RK_F_LIM_EN; break;
            case 8: if (d > 0) h->slot_flags[s] |= SL_F_EN; else h->slot_flags[s] &= (uint8_t)~SL_F_EN; break;
            }
        }
        return;
    }

    /* Generic pedal edit */
    {
        const struct pedal_desc *pd = &g_fx_desc[pid];
        if (!subpage) {
            if (pid == FX_HALO && i == 5) {
                uint8_t mc = p[16] % 12u;
                if (mc == 2u || mc == 6u) return; /* PLAT/NEBU unused P2='-' */
            }
            if (pid == FX_DJFILTER) {
                if (k == 8) return; /* unused '-' slot */
                if (k == 6) {
                    int w = clampi(((int)p[5] >> 5) + (d > 0 ? 1 : -1), 0, 3);
                    emit_fx_param(pid, 5, (uint8_t)(w * 32 + 16));
                    return;
                }
                if (k == 7) {
                    emit_fx_param(pid, 6, d > 0 ? 1u : 0u);
                    return;
                }
            }
            {
                uint8_t mc = (pid == FX_HALO) ? (uint8_t)(p[16] % 12u) : 0u;
                uint8_t pi = fx_a_param(pid, mc, i);
                emit_fx_param(pid, pi, (uint8_t)clampi((int)p[pi] + d, 0, 127));
            }
        } else {
            uint8_t tgt = pd->b_tgt[i];
            if (tgt == B_TRL) {
                if (d > 0) h->flags |= RK_F_TRAILS; else h->flags &= (uint8_t)~RK_F_TRAILS;
            } else if (tgt >= 0x10u) {
                uint8_t oi = (uint8_t)(tgt - 0x10u);
                uint8_t v = (uint8_t)clampi((int)p[16u + oi] + (d > 0 ? 1 : -1), 0, (int)pd->b_max[i]);
                emit_fx_param(pid, (uint8_t)(16u + oi), v);
            } else {
                uint8_t v = (uint8_t)clampi((int)p[8u + tgt] + d, 0, 127);
                emit_fx_param(pid, (uint8_t)(8u + tgt), v);
            }
        }
    }
}

/* ---- Core 4.5 Project Persistence (/mods/c2r6_XX.bin via ekFS) --------- */
#define PERSIST_V5    0x43325235u
#define PERSIST_V6    0x43325236u
#define PERSIST_V7    0x43325237u
#define PERSIST_MAGIC 0x43325238u /* C2R8: C2R7 + FX bus sends */
#define LEGACY_FX_COUNT 9u
extern void poly_keyscale_reset(void);
extern uint32_t poly_keyscale_export(void *dst, uint32_t capacity);
extern int32_t poly_keyscale_import(const void *src, uint32_t length);
static void mash_exit(struct rack_fx_hdr *h);
struct rack_persist_blob {
    uint32_t           magic;
    uint32_t           checksum;
    struct rack_fx_hdr hdr;
    uint8_t            global_byp;
    uint8_t            sel_slot;
    uint8_t            pad[2];
    uint16_t           mg_masks[4];
    uint8_t            params[LEGACY_FX_COUNT][FX_PARAMS_PER_PLUGIN];
    struct arp_ui_trk  arp[8];
    uint8_t            px[8][15];
    uint8_t            pxe[8];
    uint8_t            pf[8][4];
    uint8_t            pa_over[8];
    /* V5 ended here; keep the prefix byte-for-byte compatible. */
    uint32_t keyscale[33];
    uint8_t fx[FX_COUNT - LEGACY_FX_COUNT][8];
    /* V6 ended here; keep the prefix byte-for-byte compatible. */
    uint8_t plfo[8][2][8];
    uint8_t bus_send[4];
};

#define V5_BYTES offsetof(struct rack_persist_blob, keyscale)
#define V6_BYTES offsetof(struct rack_persist_blob, plfo)
#define V7_BYTES offsetof(struct rack_persist_blob, bus_send)
_Static_assert(V5_BYTES == 602u, "C2R5 prefix must remain 602 B");
_Static_assert(V6_BYTES == 758u, "C2R6 prefix must remain 758 B");
_Static_assert(V7_BYTES == 886u, "C2R7 prefix must remain 886 B");
_Static_assert(sizeof(struct rack_persist_blob) == 890u, "C2R8 blob must be 890 B");
static uint32_t blob_crc(const struct rack_persist_blob *b, uint32_t len)
{
    const uint8_t *p = (const uint8_t *)b + 8;
    uint32_t n = len - 8u, h = 2166136261u, i;
    for (i = 0; i < n; i++) { h ^= p[i]; h *= 16777619u; }
    return h;
}

static void mk_proj_path(char *out, int32_t slot, int legacy)
{
    const char *pfx = legacy ? "/mods/c2rk_" : "/mods/c2r6_";
    int i = 0, s = slot < 0 ? 0 : (slot > 999 ? 999 : (int)slot);
    while (pfx[i]) { out[i] = pfx[i]; i++; }
    out[i++] = (char)('0' + (s / 100) % 10);
    out[i++] = (char)('0' + (s / 10)  % 10);
    out[i++] = (char)('0' + (s % 10));
    out[i++] = '.'; out[i++] = 'b'; out[i++] = 'i'; out[i++] = 'n'; out[i] = 0;
}

void ext_fs_ready(int32_t mounted)
{
    g_fs_mounted = (uint8_t)(mounted ? 1u : 0u);
    if (g_fs_mounted) fw_fs_mkdir("/mods");
}

/* ---- 128-Pattern RAM Bank (DDR2 BSS, 0 B top-RAM!) + /mods/c2p_XXX.bin ---- */
#define PAT_MAGIC     0x43325031u /* C2P1 */
#define PAT_SC_PTR    (*(volatile int32_t *)0x431b800cu)

struct pat_state {
    struct rack_fx_hdr hdr;
    uint8_t            global_byp;
    uint8_t            sel_slot;
    uint8_t            bus_send[4];
    uint16_t           mg_masks[4];
    uint8_t            params[FX_COUNT][FX_PARAMS_PER_PLUGIN];
    struct arp_ui_trk  arp[8];
    uint8_t            arp_vel[32];
    uint8_t            px[8][15];
    uint8_t            pxe[8];
    uint8_t            pf[8][4];
    uint8_t            pa_over[8];
    uint8_t            plfo[8][2][8];
    uint8_t            ks_t916[132];
    uint8_t            ks_t18[72];
    char               trk_names[16][6];
    uint8_t            mash_t14_len[4];
    uint8_t            mash_t14_mod[4];
};

struct pat_file_hdr {
    uint32_t magic;
    uint32_t checksum;
    uint16_t count;
    uint16_t rec_bytes;
};

static struct pat_state g_pat_bank[128];
static struct pat_state g_pat_clip;
static struct pat_state g_pat_undo;
static uint8_t g_pat_clip_valid, g_pat_undo_valid, g_pat_undo_pat;
static uint8_t g_pat_used[128];
static uint8_t g_cur_pat;
static uint8_t g_pat_seen;

static void mk_pat_path(char *out, int32_t slot)
{
    static const char pfx[] = "/mods/c2p_";
    int i = 0, s = slot < 0 ? 0 : (slot > 999 ? 999 : (int)slot);
    while (pfx[i]) { out[i] = pfx[i]; i++; }
    out[i++] = (char)('0' + (s / 100) % 10);
    out[i++] = (char)('0' + (s / 10)  % 10);
    out[i++] = (char)('0' + (s % 10));
    out[i++] = '.'; out[i++] = 'b'; out[i++] = 'i'; out[i++] = 'n'; out[i] = 0;
}

static __attribute__((noinline)) void copy_bytes(void *d, const void *s, uint32_t n)
{
    uint8_t *dp = (uint8_t *)d;
    const uint8_t *sp = (const uint8_t *)s;
    while (n--) *dp++ = *sp++;
}

static void pat_capture(struct pat_state *p)
{
    uint32_t i;
    copy_bytes(&p->hdr, g_host->fx_hdr, sizeof(p->hdr));
    p->hdr.flags &= (uint8_t)~RK_F_MASHUP;
    p->hdr.mash_keys = 0u;
    p->global_byp = *g_host->fx_global_byp;
    p->sel_slot   = g_sel_slot;
    for (i = 0; i < 4u; i++) { p->bus_send[i] = g_host->fx_bus_send[i]; p->mg_masks[i] = g_mg_masks[i]; }
    copy_bytes(p->params, g_plg_params, sizeof(p->params));
    copy_bytes(p->arp, g_arp_ui, sizeof(p->arp));
    arp_ui_export_vel(p->arp_vel);
    copy_bytes(p->px, g_px, sizeof(p->px));
    copy_bytes(p->pxe, g_px_eng, sizeof(p->pxe));
    copy_bytes(p->pf, g_pf, sizeof(p->pf));
    copy_bytes(p->pa_over, g_pa_over, sizeof(p->pa_over));
    copy_bytes(p->plfo, g_plfo, sizeof(p->plfo));
    poly_keyscale_export(p->ks_t916, sizeof(p->ks_t916));
    poly_keyscale_t18_export(p->ks_t18);
    copy_bytes(p->trk_names, g_trk_names, sizeof(g_trk_names));
    for (i = 0; i < 4u; i++) { p->mash_t14_len[i] = g_mash_t14_len[i]; p->mash_t14_mod[i] = g_mash_t14_mod[i]; }
}

static void pat_apply(const struct pat_state *p)
{
    uint32_t i;
    copy_bytes(g_host->fx_hdr, &p->hdr, sizeof(p->hdr));
    g_host->fx_hdr->flags &= (uint8_t)~RK_F_MASHUP;
    g_host->fx_hdr->mash_keys = 0u;
    *g_host->fx_global_byp = p->global_byp & 1u;
    g_sel_slot = p->sel_slot & 3u;
    for (i = 0; i < 4u; i++) {
        g_host->fx_bus_send[i] = p->bus_send[i] & (i == 3u ? 255u : 127u);
        g_mg_masks[i] = p->mg_masks[i];
    }
    copy_bytes(g_plg_params, p->params, sizeof(p->params));
    copy_bytes(g_arp_ui, p->arp, sizeof(p->arp));
    arp_ui_import_vel(p->arp_vel);
    copy_bytes(g_px, p->px, sizeof(p->px));
    copy_bytes(g_px_eng, p->pxe, sizeof(p->pxe));
    copy_bytes(g_pf, p->pf, sizeof(p->pf));
    copy_bytes(g_pa_over, p->pa_over, sizeof(p->pa_over));
    copy_bytes(g_plfo, p->plfo, sizeof(p->plfo));
    { uint8_t *lp = &g_plfo[0][0][0]; for (i = 0; i < sizeof(g_plfo); i++) lp[i] &= 127u; }
    if (poly_keyscale_import(p->ks_t916, sizeof(p->ks_t916)) != 0) poly_keyscale_reset();
    poly_keyscale_t18_import(p->ks_t18);
    copy_bytes(g_trk_names, p->trk_names, sizeof(g_trk_names));
    for (i = 0; i < 16u; i++) g_trk_names[i][5] = 0;
    for (i = 0; i < 4u; i++) {
        g_mash_t14_len[i] = p->mash_t14_len[i] % 7u;
        g_mash_t14_mod[i] = p->mash_t14_mod[i] % 11u;
    }
}

static void pat_reset_defaults(void)
{
    int i;
    poly_keyscale_reset();
    poly_lfo_defaults();
    load_default_params();
    init_default_rack(g_host->fx_hdr);
    arp_ui_reset_defaults();
    for (i = 0; i < 4; i++) {
        g_mg_masks[i] = 0u;
        g_mash_t14_len[i] = (uint8_t)(i + 1);
        g_mash_t14_mod[i] = 0u;
    }
    g_host->fx_bus_send[0] = 127u;
    g_host->fx_bus_send[1] = 127u;
    g_host->fx_bus_send[2] = 127u;
    g_host->fx_bus_send[3] = 0u;
    g_sel_slot = 0u;
    *g_host->fx_global_byp = 0u;
    {
        uint8_t *d = (uint8_t *)&g_trk_names[0][0];
        uint32_t j;
        for (j = 0; j < sizeof(g_trk_names); j++) d[j] = 0u;
    }
}

/* Called from native_cp.S MainScreenView pattern COPY/PASTE/UNDO hooks (actions 10..13) */
void ext_pat_cp(uint32_t action, int32_t pat_idx)
{
    uint8_t p;
    if (!g_host || !g_host->fx_hdr || pat_idx < 0 || pat_idx >= 128) return;
    p = (uint8_t)pat_idx;
    if (action == 10u) {
        if (p == g_cur_pat) { pat_capture(&g_pat_clip); g_pat_clip_valid = 1u; }
        else if (g_pat_used[p]) { copy_bytes(&g_pat_clip, &g_pat_bank[p], sizeof(g_pat_clip)); g_pat_clip_valid = 1u; }
        else g_pat_clip_valid = 0u;
    } else if (action == 11u) {
        if (p == g_cur_pat) { pat_capture(&g_pat_undo); g_pat_undo_valid = 1u; }
        else if (g_pat_used[p]) { copy_bytes(&g_pat_undo, &g_pat_bank[p], sizeof(g_pat_undo)); g_pat_undo_valid = 1u; }
        else g_pat_undo_valid = 0u;
        g_pat_undo_pat = p;
    } else if (action == 12u) {
        if (g_pat_clip_valid) {
            copy_bytes(&g_pat_bank[p], &g_pat_clip, sizeof(g_pat_clip));
            g_pat_used[p] = 1u;
            if (p == g_cur_pat) {
                pat_apply(&g_pat_bank[p]);
                poly_ui_resync(); start_full_resync(); arp_ui_resync_start(); g_ui_dirty = 1u;
            }
        }
    } else if (action == 13u && g_pat_undo_pat == p) {
        if (g_pat_undo_valid) {
            copy_bytes(&g_pat_bank[p], &g_pat_undo, sizeof(g_pat_undo));
            g_pat_used[p] = 1u;
            if (p == g_cur_pat) pat_apply(&g_pat_bank[p]);
        } else {
            g_pat_used[p] = 0u;
            if (p == g_cur_pat) pat_reset_defaults();
        }
        if (p == g_cur_pat) {
            poly_ui_resync(); start_full_resync(); arp_ui_resync_start(); g_ui_dirty = 1u;
        }
        g_pat_undo_valid = 0u;
    }
}

static void pat_sync_active(void)
{
    int32_t p = PAT_SC_PTR;
    if (!g_host || !g_host->fx_hdr || p < 0 || p >= 128) return;
    if (!g_pat_seen) { g_pat_seen = 1u; g_cur_pat = (uint8_t)p; return; }
    if ((uint8_t)p == g_cur_pat) return;
    if (g_pat_used[g_cur_pat]) pat_capture(&g_pat_bank[g_cur_pat]);
    g_cur_pat = (uint8_t)p;
    if (g_pat_used[g_cur_pat]) pat_apply(&g_pat_bank[g_cur_pat]);
    else                       pat_reset_defaults();
    poly_ui_resync();
    start_full_resync();
    arp_ui_resync_start();
    g_ui_dirty = 1u;
}

void ext_proj_saved(void *block, int32_t slot, int32_t ok)
{
    static struct rack_persist_blob b;
    struct fw_fs_file hnd;
    char path[32];
    uint8_t *dst, *src;
    uint32_t i;
    (void)block;
    if (!ok || !g_fs_mounted || !g_host || !g_host->fx_hdr) return;
    if (slot < 0 || slot > 999) return;
    b.magic = PERSIST_MAGIC;
    b.checksum = 0u;
    copy_bytes(&b.hdr, g_host->fx_hdr, sizeof(b.hdr));
    b.hdr.flags &= (uint8_t)~RK_F_MASHUP;
    b.hdr.mash_keys = 0u;
    b.global_byp = *g_host->fx_global_byp;
    b.sel_slot   = g_sel_slot;
    b.pad[0] = b.pad[1] = 0;
    for (i = 0; i < 4; i++) b.mg_masks[i] = g_mg_masks[i];
    copy_bytes(b.params, g_plg_params, sizeof(b.params));
    copy_bytes(b.arp, g_arp_ui, sizeof(b.arp));
    copy_bytes(b.px, g_px, sizeof(b.px));
    copy_bytes(b.pxe, g_px_eng, sizeof(b.pxe));
    copy_bytes(b.pf, g_pf, sizeof(b.pf));
    copy_bytes(b.pa_over, g_pa_over, sizeof(b.pa_over));
    for (i = LEGACY_FX_COUNT; i < FX_COUNT; i++)
        for (int j = 0; j < 8; j++) b.fx[i-LEGACY_FX_COUNT][j] = g_plg_params[i][j];
    copy_bytes(b.plfo, g_plfo, sizeof(b.plfo));
    copy_bytes(b.bus_send, (const void *)g_host->fx_bus_send, sizeof(b.bus_send));
    g_save_failed = 1u;
    if (poly_keyscale_export(b.keyscale, sizeof(b.keyscale)) != sizeof(b.keyscale)) return;
    b.checksum = blob_crc(&b, sizeof(b));
    mk_proj_path(path, slot, 0);
    if (fw_fs_open(path, "w", &hnd) == 0) {
        hnd.pos = 0u;
        int32_t written = fw_fs_write(&b, (uint32_t)sizeof(b), &hnd);
        fw_fs_close(&hnd);
        if (written == (int32_t)sizeof(b)) g_save_failed = 0;
    }
    /* Persist per-pattern bank sidecar (/mods/c2p_XXX.bin) for all edited patterns. */
    {
        struct pat_file_hdr ph;
        uint32_t p, cnt = 0u, crc = 2166136261u;
        uint8_t rec_hdr[2];
        if (g_cur_pat < 128u) {
            pat_capture(&g_pat_bank[g_cur_pat]);
            g_pat_used[g_cur_pat] = 1u;
        }
        for (p = 0; p < 128u; p++) if (g_pat_used[p]) {
            const uint8_t *bp = (const uint8_t *)&g_pat_bank[p];
            uint32_t j;
            cnt++;
            crc ^= p; crc *= 16777619u;
            for (j = 0; j < sizeof(struct pat_state); j++) { crc ^= bp[j]; crc *= 16777619u; }
        }
        ph.magic = PAT_MAGIC;
        ph.checksum = crc;
        ph.count = (uint16_t)cnt;
        ph.rec_bytes = (uint16_t)sizeof(struct pat_state);
        mk_pat_path(path, slot);
        if (fw_fs_open(path, "w", &hnd) == 0) {
            hnd.pos = 0u;
            fw_fs_write(&ph, (uint32_t)sizeof(ph), &hnd);
            for (p = 0; p < 128u; p++) if (g_pat_used[p]) {
                rec_hdr[0] = (uint8_t)p; rec_hdr[1] = 0u;
                fw_fs_write(rec_hdr, 2u, &hnd);
                fw_fs_write(&g_pat_bank[p], (uint32_t)sizeof(struct pat_state), &hnd);
            }
            fw_fs_close(&hnd);
        }
    }
}

void ext_proj_loaded(int32_t slot, int32_t err)
{
    static struct rack_persist_blob b;
    struct fw_fs_file hnd;
    char path[32];
    uint8_t *dst, *src;
    uint32_t i;
    if (err != 0 || !g_fs_mounted || !g_host || !g_host->fx_hdr) return;
    if (slot < 0 || slot > 999) return;
    mash_exit(g_host->fx_hdr);
    g_save_failed = 0;
    poly_keyscale_reset();
    poly_lfo_defaults();
    load_default_params();
    init_default_rack(g_host->fx_hdr);
    g_sel_slot = 0;
    *g_host->fx_global_byp = 0;
    start_full_resync();
    mk_proj_path(path, slot, 0);
    int legacy = fw_fs_open(path, "r", &hnd) != 0;
    if (legacy) {
        mk_proj_path(path, slot, 1);
        if (fw_fs_open(path, "r", &hnd) != 0) return;
    }
    hnd.pos = 0u;
    i = (uint32_t)fw_fs_read(&b, (uint32_t)sizeof(b), &hnd);
    fw_fs_close(&hnd);
    {
        uint32_t len = 0u;
        if (legacy && i == V5_BYTES && b.magic == PERSIST_V5) len = V5_BYTES;
        else if (!legacy && i == V6_BYTES && b.magic == PERSIST_V6) len = V6_BYTES;
        else if (!legacy && i == V7_BYTES && b.magic == PERSIST_V7) len = V7_BYTES;
        else if (!legacy && i == sizeof(b) && b.magic == PERSIST_MAGIC) len = (uint32_t)sizeof(b);
        else return;
        if (b.checksum != blob_crc(&b, len)) return;
        b.hdr.flags &= (uint8_t)~RK_F_MASHUP;
        b.hdr.mash_keys = 0;
        copy_bytes(g_host->fx_hdr, &b.hdr, sizeof(b.hdr));
        *g_host->fx_global_byp = b.global_byp & 1u;
        g_sel_slot = b.sel_slot & 3u;
        for (i = 0; i < 4; i++) g_mg_masks[i] = b.mg_masks[i];
        copy_bytes(g_plg_params, b.params, sizeof(b.params));
        if (len >= V6_BYTES) {
            for (i = LEGACY_FX_COUNT; i < FX_COUNT; i++)
                for (int j = 0; j < 8; j++) g_plg_params[i][j] = b.fx[i-LEGACY_FX_COUNT][j] & 127u;
        }
        copy_bytes(g_arp_ui, b.arp, sizeof(b.arp));
        copy_bytes(g_px, b.px, sizeof(b.px));
        copy_bytes(g_px_eng, b.pxe, sizeof(b.pxe));
        copy_bytes(g_pf, b.pf, sizeof(b.pf));
        copy_bytes(g_pa_over, b.pa_over, sizeof(b.pa_over));
        if (len >= V6_BYTES && poly_keyscale_import(b.keyscale, sizeof(b.keyscale)) != 0)
            poly_keyscale_reset();
        if (len >= V7_BYTES) {
            dst = &g_plfo[0][0][0]; src = &b.plfo[0][0][0];
            for (i = 0; i < sizeof(b.plfo); i++) dst[i] = src[i] & 127u;
        }
        g_host->fx_bus_send[0] = 127u;
        g_host->fx_bus_send[1] = 127u;
        g_host->fx_bus_send[2] = 127u;
        g_host->fx_bus_send[3] = 0u;
        if (len == sizeof(b))
            for (i = 0; i < sizeof(b.bus_send); i++) g_host->fx_bus_send[i] = b.bus_send[i] & (i == 3u ? 255u : 127u);
    }
    poly_ui_resync();
    start_full_resync();
    arp_ui_resync_start();
    g_ui_dirty = 1u;
    /* Load optional per-pattern sidecar (/mods/c2p_XXX.bin); legacy projects seed g_cur_pat. */
    {
        uint32_t p;
        int loaded_cur = 0;
        for (p = 0; p < 128u; p++) g_pat_used[p] = 0u;
        mk_pat_path(path, slot);
        if (fw_fs_open(path, "r", &hnd) == 0) {
            struct pat_file_hdr ph;
            hnd.pos = 0u;
            if (fw_fs_read(&ph, (uint32_t)sizeof(ph), &hnd) == (int32_t)sizeof(ph) &&
                ph.magic == PAT_MAGIC && ph.rec_bytes == (uint16_t)sizeof(struct pat_state) &&
                ph.count <= 128u) {
                uint32_t k, crc = 2166136261u;
                for (k = 0; k < ph.count; k++) {
                    uint8_t rec_hdr[2];
                    uint32_t j;
                    if (fw_fs_read(rec_hdr, 2u, &hnd) != 2) break;
                    if (rec_hdr[0] >= 128u) break;
                    if (fw_fs_read(&g_pat_bank[rec_hdr[0]], (uint32_t)sizeof(struct pat_state), &hnd)
                        != (int32_t)sizeof(struct pat_state)) break;
                    g_pat_used[rec_hdr[0]] = 1u;
                    crc ^= rec_hdr[0]; crc *= 16777619u;
                    {
                        const uint8_t *bp = (const uint8_t *)&g_pat_bank[rec_hdr[0]];
                        for (j = 0; j < sizeof(struct pat_state); j++) { crc ^= bp[j]; crc *= 16777619u; }
                    }
                }
                if (crc == ph.checksum && g_cur_pat < 128u && g_pat_used[g_cur_pat]) {
                    pat_apply(&g_pat_bank[g_cur_pat]);
                    poly_ui_resync();
                    start_full_resync();
                    arp_ui_resync_start();
                    loaded_cur = 1;
                } else if (crc != ph.checksum) {
                    for (p = 0; p < 128u; p++) g_pat_used[p] = 0u;
                }
            }
            fw_fs_close(&hnd);
        }
        if (!loaded_cur && g_cur_pat < 128u) {
            pat_capture(&g_pat_bank[g_cur_pat]);
            g_pat_used[g_cur_pat] = 1u;
        }
    }
}

/* ---- Core Event Entry Points ------------------------------------------- */
static void close_mute_mode(void *brain, void *orig_ev)
{
    uint32_t ev[8];
    int i;
    for (i = 0; i < 8; i++) ev[i] = ((uint32_t *)orig_ev)[i];
    ev[3] = KEY_NO;
    ev[4] = KF_DOWN;
    FW_KEYDISP(brain, ev);
    ev[4] = 0x10u;
    FW_KEYDISP(brain, ev);
}

static void toggle_chromatic_kb(void *brain, void *orig_ev)
{
    uint32_t ev[8];
    int i;
    for (i = 0; i < 8; i++) ev[i] = ((uint32_t *)orig_ev)[i];
    ev[3] = KEY_TRK;
    ev[4] = KF_DOWN | KF_FUNC;
    FW_KEYDISP(brain, ev);
    ev[4] = 0x10u | KF_FUNC;
    FW_KEYDISP(brain, ev);
}

static void scan_kb(void *ctrl);

/* 2-page 2x4 knob-matched 16-Track Mixer (MIDI + SAVE PROJ): 1/2 = T1-8, 2/2 = T9-16 */
static void draw_view_mixer(void *bmp, int page2)
{
    void *proj = page2 ? 0 : FW_GET_PROJECT();
    void *set  = proj ? FW_GET_SETTINGS(proj) : 0;
    uint16_t mutes = mg_get_mutes();
    int i, vols[8];

    ui_stock_sidebar(bmp, "MIX", page2 ? "9-16" : "1-8", page2 ? 2 : 1, 2, -1, 0);
    for (i = 0; i < 8; i++) {
        if (!page2) {
            int32_t raw = set ? (FW_GET_TRK_LVL(set, i) >> 8) : 0;
            vols[i] = clampi((int)raw, 0, 127);
        } else {
            vols[i] = (int)poly_ui_get_vol((uint8_t)i);
        }
    }

    if (g_fx_last_knob < 8u) {
        int tidx = (page2 ? 8 : 0) + (int)g_fx_last_knob;
        char vb[8];
        fmt_mix_num(vols[g_fx_last_knob], vb);
        fw_textf(bmp, fw_font5, 25, 57, 100, "TRACK %d %s: %s", tidx + 1,
                 g_trk_names[tidx][0] ? g_trk_names[tidx] : "VOL", vb);
        fw_fillrect(bmp, 22, 56, 127, 63, -1);
    } else {
        ui_fx_header(bmp, "MIX", page2 ? "T9-T16" : "T1-T8", page2 ? 2 : 1, 2, -1, 0, 0);
    }

    fw_fillrect(bmp, 22, 27, 127, 27, 1);
    for (i = 0; i < 8; i++) {
        int col = i & 3;
        int row = i >> 2;
        int x0 = 23 + col * 26;
        int y_base = row ? 0 : 28;
        int by = y_base + 11;
        int tidx = (page2 ? 8 : 0) + i;
        int muted = (mutes & (uint16_t)(1u << tidx)) != 0;
        int lv = vols[i];
        int fw = (lv * 19) / 127;
        char hd[8], vb[8];
        const char *tg = poly_trk_tag3((uint8_t)tidx);
        int o = 0, j = 0;
        if (tidx + 1 >= 10) hd[o++] = (char)('0' + (tidx + 1) / 10);
        hd[o++] = (char)('0' + (tidx + 1) % 10);
        hd[o++] = ' ';
        while (tg[j] && o < 7) hd[o++] = tg[j++];
        hd[o] = 0;
        if (muted) { vb[0] = 'M'; vb[1] = 0; }
        else       fmt_mix_num(lv, vb);

        if (col < 3) fw_fillrect(bmp, x0 + 25, y_base + 1, x0 + 25, y_base + 24, 1);
        ui_text_fit_center(bmp, x0 + 1, x0 + 23, y_base + 19, hd);
        fw_framerect(bmp, x0 + 2, by, x0 + 22, by + 5, 1);
        if (!muted && fw > 0) fw_fillrect(bmp, x0 + 3, by + 1, x0 + 2 + fw, by + 4, 1);
        ui_text_fit_center(bmp, x0 + 2, x0 + 22, y_base + 3, vb);
        if (g_fx_last_knob == (uint8_t)i) fw_fillrect(bmp, x0 + 2, y_base + 2, x0 + 22, y_base + 9, -1);
    }
}

static void ren_gen_auto(uint8_t trk, char out[6])
{
    const char *w = g_ren_words[1u + (((uint32_t)trk + (uint32_t)g_ren_auto_seq++) % 15u)];
    int i = 0;
    while (w[i] && i < 5) { out[i] = w[i]; i++; }
    out[i] = 0;
}

static void ch_sort_compact(uint8_t c[4])
{
    uint8_t tmp[4] = {0,0,0,0};
    int i, j, n = 0;
    for (i = 0; i < 4; i++) if (c[i]) tmp[n++] = c[i];
    for (i = 0; i < n; i++)
        for (j = i + 1; j < n; j++)
            if (tmp[j] < tmp[i]) { uint8_t t = tmp[i]; tmp[i] = tmp[j]; tmp[j] = t; }
    for (i = 0; i < 4; i++) c[i] = tmp[i];
}

static void ch_toggle_note(uint8_t c[4], uint8_t note_p1)
{
    int i;
    for (i = 0; i < 4; i++) {
        if (c[i] == note_p1) { c[i] = 0u; ch_sort_compact(c); return; }
    }
    for (i = 0; i < 4; i++) {
        if (!c[i]) { c[i] = note_p1; ch_sort_compact(c); return; }
    }
}

static void __attribute__((noinline)) draw_view_chord(void *bmp)
{
    static const char *const nm[12] = { "C","C#","D","D#","E","F","F#","G","G#","A","A#","B" };
    static const int8_t wpos[12] = { 0,-1,1,-1,2,3,-1,4,-1,5,-1,6 };
    static const int8_t bpos[12] = { -1,0,-1,1,-1,-1,3,-1,4,-1,5,-1 };
    const uint8_t *c = g_host->step_chords ? g_host->step_chords[g_ch_mt][g_ch_step] : g_ch_undo;
    int i, cnt = 0, base = (int)g_ch_oct * 12;
    uint16_t act = 0u;
    for (i = 0; i < 4; i++) {
        if (c[i]) {
            int n = (int)c[i] - 1;
            cnt++;
            if (n >= base && n < base + 12) act |= (uint16_t)(1u << (n - base));
        }
    }
    fw_textf(bmp, fw_font5, 3, 57, 122, "T%d S%d CHORD O%d %d/4",
             (int)g_ch_mt + 9, (int)g_ch_step + 1, (int)g_ch_oct - 1, cnt);
    fw_fillrect(bmp, 0, 56, 127, 63, -1);

    /* White keys */
    for (i = 0; i < 12; i++) if (wpos[i] >= 0) {
        int x0 = 8 + wpos[i] * 16;
        fw_framerect(bmp, x0, 22, x0 + 15, 51, 1);
        if (act & (1u << i)) fw_fillrect(bmp, x0 + 2, 24, x0 + 13, 33, 1);
    }
    /* Black keys */
    for (i = 0; i < 12; i++) if (bpos[i] >= 0) {
        int x0 = 19 + bpos[i] * 16;
        fw_fillrect(bmp, x0, 35, x0 + 9, 51, 0);
        fw_framerect(bmp, x0, 35, x0 + 9, 51, 1);
        if (act & (1u << i)) fw_fillrect(bmp, x0 + 2, 37, x0 + 7, 49, 1);
    }
    /* 4 chord slots */
    for (i = 0; i < 4; i++) {
        int x0 = 4 + i * 31;
        char nb[6];
        if (c[i]) {
            int n = (int)c[i] - 1, o = 0;
            const char *s = nm[n % 12];
            while (s[o]) { nb[o] = s[o]; o++; }
            nb[o++] = (char)('0' + (n / 12) - 1);
            nb[o] = 0;
        } else { nb[0] = '-'; nb[1] = '-'; nb[2] = 0; }
        fw_framerect(bmp, x0, 9, x0 + 28, 18, 1);
        ui_text_fit_center(bmp, x0 + 1, x0 + 27, 11, nb);
    }
    ui_text_fit_center(bmp, 0, 127, 1, "1-12:KEY 13/14:OCT 15:CLR");
}

static void __attribute__((noinline)) draw_view_rename(void *bmp)
{
    int i, r, c;
    fw_textf(bmp, fw_font5, 3, 57, 120, "NAME TRK %d  F+T:MUTE", (int)g_ren_trk + 1);
    fw_fillrect(bmp, 0, 56, 127, 63, -1);
    for (i = 0; i < 16; i++) {
        r = i >> 2;
        c = i & 3;
        int x0 = 4 + c * 30, y0 = 42 - r * 11;
        fw_framerect(bmp, x0, y0, x0 + 28, y0 + 9, 1);
        ui_text_fit_center(bmp, x0 + 1, x0 + 27, y0 + 2, g_ren_words[i]);
        if (i == (int)g_ren_pool) fw_fillrect(bmp, x0 + 1, y0 + 1, x0 + 27, y0 + 8, -1);
    }
    ui_text_fit_center(bmp, 0, 127, 1, "ARROWS:PICK YES:SET NO:EXIT");
}

void ext_ui_tick(void *ctrl)
{
    g_tick_cnt++;
    ui_enc_tick(g_enc_st, 8);
    scan_kb(ctrl);
    if (g_fx_last_knob_ttl > 0u) {
        if (--g_fx_last_knob_ttl == 0u) g_fx_last_knob = 0xFFu;
    }
    if (RACK_DIAG->status == 4u && !g_seen_cpu2_ready) {
        g_seen_cpu2_ready = 1u;
        start_full_resync();
    }
    pump_resync();

    if (g_arp_down && !g_arp_long) {
        if (++g_arp_ticks >= 12u) {
            g_arp_long = 1u;
            arp_ui_open();
            g_view = 4u;
            g_ui_dirty = 1u;
        }
    }
    if (g_tick_cnt == 60u || g_tick_cnt == 120u) {
        g_last_led21 = 0xFFu;
        g_last_led18 = 0xFFu;
        g_last_led41 = 0xFFu;
    }
    update_leds();
    {
        int mr = (g_view == 0u && FW_IS_KEY_DOWN(KEY_TRK) && !g_func_held && !mg_in_mute()) || (g_t14_mash_held != 0u);
        rack_leds_midi_retrig((uint8_t)mr, g_t14_mash_held);
    }
    mg_tick();
    poly_ui_tick();
    arp_ui_tick();
    pat_sync_active();
    {
        int32_t at = (*(volatile int32_t *)0x4197c6b4u);
        if (at >= 0 && at < 16) {
            if (g_prev_trk == 0xFFu) g_prev_trk = (uint8_t)at;
            else if ((uint8_t)at != g_prev_trk) {
                g_prev_trk = (uint8_t)at;
                if (g_view == 0u && g_trk_names[at][0]) {
                    g_flash_trk = (uint8_t)at;
                    g_flash_ttl = 14u; /* ~0.45s track-switch flash */
                    g_ui_dirty = 1u;
                }
            }
        }
        if (g_flash_ttl > 0u) {
            if (--g_flash_ttl == 0u || g_view == 0u) g_ui_dirty = 1u;
        }
    }
    if (g_ui_dirty || (g_view != 0 &&
        ((g_view == 1u || g_view == 4u) ? ((g_tick_cnt & 3u) == 0u) :
         (g_fx_last_knob_ttl &&
          (g_tick_cnt & 7u) == 0u)))) {
        g_ui_dirty = 0;
        *((unsigned char *)ctrl + 0x20) = 1;
    }
}

static void next_rack_page(const struct rack_fx_hdr *h, int forward)
{
    uint8_t pid = h->slot_fx[g_sel_slot & 3u];
    uint8_t last = (pid == FX_OFF) ? 1u : (pid >= FX_DJFILTER ? 2u : 3u);
    if (forward) g_view = g_view >= last ? 1u : (uint8_t)(g_view + 1u);
    else g_view = g_view <= 1u ? last : (uint8_t)(g_view - 1u);
    g_fx_last_knob = 0xFFu;
    g_fx_last_knob_ttl = 0u;
}

static void mash_exit(struct rack_fx_hdr *h)
{
    h->flags &= (uint8_t)~RK_F_MASHUP;
    h->mash_keys = 0u;
    rack_leds_mashup(0u, 0u); /* trig keys hand back to stock colors next frame */
    if (g_view == 7u) g_view = 0u;
    g_ui_dirty = 1u;
}

int32_t ext_ui_key(void *brain, void *event)
{
    struct rack_fx_hdr *h = g_host ? g_host->fx_hdr : 0;
    int kid   = *(int32_t *)((char *)event + 12);
    int flags = *(int32_t *)((char *)event + 16);
    int down  = (flags & KF_DOWN) != 0;
    int func  = g_func_held || ((flags & KF_FUNC) != 0);

    if (kid == KEY_FUNC) { g_func_held = (uint8_t)(down ? 1u : 0u); return 0; }
    if (!h) return 0;
    if (down && g_flash_ttl > 0u) { g_flash_ttl = 0u; g_ui_dirty = 1u; }
    if (kid >= KEY_TRIG1 && kid < KEY_TRIG1 + 16) {
        uint16_t bit = (uint16_t)(1u << (kid - KEY_TRIG1));
        if (g_mix_trig_held & bit) {
            if (!down) g_mix_trig_held &= (uint16_t)~bit;
            return 1;
        }
        if (g_ch_trig_held & bit) {
            if (!down) g_ch_trig_held &= (uint16_t)~bit;
            return 1;
        }
        if (g_mash_held & bit) {
            if (!down) {
                g_mash_held &= (uint16_t)~bit;
                h->mash_keys &= (uint16_t)~bit;
                g_ui_dirty = 1u;
            }
            return 1;
        }
        if (g_view == 7u) {
            if (!down || (flags & KF_REPEAT) || func) return 0;
            g_mash_held |= bit;
            h->mash_keys |= bit;
            g_ui_dirty = 1u;
            return 1;
        }
    }
    /* Track Rename entry: hold MIDI (TRK) + press SONG (...). Runs BEFORE auto-close. */
    if (kid == KEY_SONG && down && !(flags & KF_REPEAT)) {
        if (FW_IS_KEY_DOWN(KEY_TRK) && !g_kb_open && !mg_in_mute()) {
            int32_t at = (*(volatile int32_t *)0x4197c6b4u);
            g_ren_trk = (uint8_t)clampi((int)at, 0, 15);
            g_ren_pool = 0u;
            for (int wi = 1; wi < 16; wi++)
                if (eq_str(g_trk_names[g_ren_trk], g_ren_words[wi])) { g_ren_pool = (uint8_t)wi; break; }
            g_ren_swallow = 1u;
            g_view = 8u;
            g_ui_dirty = 1u;
            return 1;
        }
    }
    if (!down && kid == KEY_SONG && g_ren_swallow) {
        g_ren_swallow = 0u;
        return 1;
    }
    /* Mixer entry moved to MIDI + SAVE PROJ (KEY_GLOBAL = 6). Runs BEFORE auto-close. */
    if (kid == KEY_GLOBAL && down && !(flags & KF_REPEAT)) {
        if (FW_IS_KEY_DOWN(KEY_TRK) && !g_kb_open && !mg_in_mute()) {
            g_view = 5u;
            g_fx_last_knob = 0xFFu;
            g_global_swallow = 1u;
            g_ui_dirty = 1u;
            update_leds();
            return 1;
        }
    }
    if (!down && kid == KEY_GLOBAL && g_global_swallow) {
        g_global_swallow = 0u;
        return 1;
    }
    /* Quick Mashup Retrigger: MIDI held + T1..T4 (purple LEDs, configurable on MASHUP 2/2). */
    if (kid >= KEY_T1 && kid <= KEY_T1 + 3) {
        static const uint16_t lbits[7] = { 1u<<8, 1u<<9, 1u<<10, 1u<<11, 1u<<12, 1u<<13, 0u };
        static const uint16_t mbits[11] = { 0u, 1u<<0, 1u<<1, 1u<<2, 1u<<3, 1u<<4, 1u<<5, 1u<<6, 1u<<7, 1u<<14, 1u<<15 };
        uint8_t slot = (uint8_t)(kid - KEY_T1);
        uint8_t bit = (uint8_t)(1u << slot);
        if (!down && (g_t14_mash_held & bit)) {
            int j;
            uint16_t k = 0u;
            g_t14_mash_held &= (uint8_t)~bit;
            for (j = 0; j < 4; j++) if (g_t14_mash_held & (1u << j))
                k |= (uint16_t)(lbits[g_mash_t14_len[j] % 7u] | mbits[g_mash_t14_mod[j] % 11u]);
            h->mash_keys = k;
            if (!g_t14_mash_held && g_view != 7u) h->flags &= (uint8_t)~RK_F_MASHUP;
            rack_leds_midi_retrig((uint8_t)(g_t14_mash_held != 0u || FW_IS_KEY_DOWN(KEY_TRK)), g_t14_mash_held);
            g_ui_dirty = 1u;
            return 1;
        }
        if (down && !(flags & KF_REPEAT) && FW_IS_KEY_DOWN(KEY_TRK) && !func && !mg_in_mute()) {
            uint16_t m = (uint16_t)(lbits[g_mash_t14_len[slot] % 7u] | mbits[g_mash_t14_mod[slot] % 11u]);
            if (m) {
                g_t14_mash_held |= bit;
                h->flags |= RK_F_MASHUP;
                h->mash_keys |= m;
                rack_leds_midi_retrig(1u, g_t14_mash_held);
                g_ui_dirty = 1u;
                return 1;
            }
        }
    }
    /* MASHUP entry: hold MIDI (TRK) + press VOICE (SAMPLE). KEY_SAMPLE sits inside the
     * KEY_TRK..KEY_TEMPO auto-close range below, so this runs BEFORE g_view==0 handling. */
    if (kid == KEY_SAMPLE && down && !(flags & KF_REPEAT)) {
        if (g_view == 7u) return FW_IS_KEY_DOWN(KEY_TRK) ? 1 : 0; /* already live */
        if (FW_IS_KEY_DOWN(KEY_TRK) && !g_kb_open && !mg_in_mute()) {
            h->mash_keys = 0u;
            h->flags |= RK_F_MASHUP;
            rack_leds_mashup(1u, 0u); /* all 16 trig keys purple (mute_groups.c hook) */
            g_view = 7u;
            g_sample_swallow = 1u;
            g_ui_dirty = 1u;
            update_leds();
            return 1;
        }
    }
    if (!down && kid == KEY_SAMPLE && g_sample_swallow) {
        g_sample_swallow = 0u; /* symmetric release of the mashup entry press */
        return 1;
    }
    if (g_view == 7u) {
        if (!down || (flags & KF_REPEAT)) return 0;
        if (kid == KEY_NO) { mash_exit(h); update_leds(); return 1; }
        if (kid == KEY_LEFT || kid == KEY_RIGHT) { g_mash_page ^= 1u; g_ui_dirty = 1u; return 1; }
        if (kid == 11) { mash_exit(h); update_leds(); return 0; } /* STOP */
        if (kid != KEY_SYN2) return 0; /* Including REC and PLAY */
        mash_exit(h);
        update_leds();
    }
    if (g_view == 0u && mg_key(brain, event)) return 1;
    if (g_view == 0u && poly_ui_key(brain, event)) { g_ui_dirty = 1u; return 1; }

    if (kid == KEY_ARP) {
        if (flags & KF_REPEAT) return 1;
        if (!down && g_ch_arp_swallow) { g_ch_arp_swallow = 0u; return 1; }
        if (down) {
            if (g_view == 9u) { g_view = 0u; g_ch_arp_swallow = 1u; g_ui_dirty = 1u; return 1; }
            if (g_view == 0u && !g_kb_open && !mg_in_mute() && g_host->step_chords) {
                int32_t at = (*(volatile int32_t *)0x4197c6b4u);
                if (at >= 8 && at < 16) {
                    int t;
                    for (t = 0; t < 16; t++) {
                        if (FW_IS_KEY_DOWN(KEY_TRIG1 + t)) {
                            uint8_t *c;
                            int i;
                            g_ch_mt = (uint8_t)(at - 8);
                            g_ch_step = (uint8_t)(mg_last_pg_page() * 16 + t);
                            c = g_host->step_chords[g_ch_mt][g_ch_step];
                            for (i = 0; i < 4; i++) g_ch_undo[i] = c[i];
                            g_ch_arp_swallow = 1u;
                            g_view = 9u;
                            g_ui_dirty = 1u;
                            return 1;
                        }
                    }
                }
            }
            if (g_view >= 1u && g_view <= 3u) {
                uint8_t s = g_sel_slot & 3u;
                if (func) swap_slot_order(h, s, 1);
                else      h->slot_flags[s] ^= SL_F_HOLD;
                g_ui_dirty = 1u; update_leds();
                return 1;
            }
            if (func) {
                arp_ui_open();
                g_view = 4u;
                g_ui_dirty = 1u; update_leds();
                return 1;
            }
            g_arp_down = 1u; g_arp_long = 0u; g_arp_ticks = 0u;
            return 1;
        } else {
            if (g_arp_down) {
                int was_long = g_arp_long;
                g_arp_down = 0u; g_arp_long = 0u;
                if (!was_long) {
                    if (g_view == 4u) { g_view = 0u; g_ui_dirty = 1u; }
                    else {
                        if (mg_in_mute()) close_mute_mode(brain, event);
                        toggle_chromatic_kb(brain, event);
                    }
                }
                update_leds();
            }
            return 1;
        }
    }

    if (!down) {
        if (kid >= KEY_PUSH_A && kid <= KEY_PUSH_H) {
            int p = kid - KEY_PUSH_A;
            uint8_t bit = (uint8_t)(1u << p);
            if (g_fx_push_mask & bit) {
                int was_turned = (g_fx_push_turned & bit) != 0;
                g_fx_push_mask   &= (uint8_t)~bit;
                g_fx_push_turned &= (uint8_t)~bit;
                if (!was_turned && g_view == g_fx_push_view[p]) {
                    fx_apply_push_click(h, g_fx_push_view[p], p);
                    g_ui_dirty = 1u;
                    update_leds();
                }
                return 1;
            }
        }
        return 0;
    }
    if (flags & KF_REPEAT) return (g_view != 0 && (kid == KEY_SYN2 || kid == KEY_NO)) ? 1 : 0;

    if (kid == KEY_SYN2) {
        if (func) {
            *g_host->fx_global_byp ^= 1u;
        } else if (g_view == 5u || g_view == 6u) {
            g_view = (uint8_t)(g_view == 5u ? 6u : 5u); /* SYN2 flips T1-8 <-> T9-16 */
            g_fx_last_knob = 0xFFu;
        } else if (g_view == 0u || g_view == 4u) {
            g_view = 1u;
            g_fx_last_knob = 0xFFu;
            g_fx_last_knob_ttl = 0u;
        } else {
            next_rack_page(h, 1);
        }
        g_ui_dirty = 1u; update_leds();
        return 1;
    }

    if (g_view == 0u) return 0;
    if (kid >= 9 && kid <= 11) return 0; /* never swallow REC (9) / PLAY (10) / STOP (11) */
    if ((kid >= KEY_TRK && kid <= KEY_TEMPO) || (kid >= KEY_PAGE && kid <= KEY_LFO)) {
        g_view = 0u; g_ui_dirty = 1u; update_leds();
        return 0; /* auto-close & pass through to Digitakt */
    }
    if (g_view == 9u) {
        uint8_t *c = g_host->step_chords ? g_host->step_chords[g_ch_mt][g_ch_step] : 0;
        int i;
        if (kid == KEY_NO) {
            if (c) for (i = 0; i < 4; i++) c[i] = g_ch_undo[i];
            g_view = 0u; g_ui_dirty = 1u; return 1;
        }
        if (kid == KEY_YES) { g_view = 0u; g_ui_dirty = 1u; return 1; }
        if (kid == KEY_LEFT || kid == KEY_RIGHT) {
            g_ch_step = (uint8_t)((g_ch_step + (kid == KEY_LEFT ? 63u : 1u)) & 63u);
            if (g_host->step_chords) {
                c = g_host->step_chords[g_ch_mt][g_ch_step];
                for (i = 0; i < 4; i++) g_ch_undo[i] = c[i];
            }
            g_ui_dirty = 1u; return 1;
        }
        if (kid >= KEY_TRIG1 && kid < KEY_TRIG1 + 16 && !(flags & KF_REPEAT)) {
            int ti = kid - KEY_TRIG1;
            g_ch_trig_held |= (uint16_t)(1u << ti);
            if (ti < 12 && c) {
                int note = (int)g_ch_oct * 12 + ti;
                if (note >= 0 && note < 128) ch_toggle_note(c, (uint8_t)(note + 1));
            } else if (ti == 12 && g_ch_oct > 1u) g_ch_oct--;
            else if (ti == 13 && g_ch_oct < 8u)   g_ch_oct++;
            else if (ti == 14 && c)               { for (i = 0; i < 4; i++) c[i] = 0u; }
            else if (ti == 15)                    g_view = 0u;
            g_ui_dirty = 1u; return 1;
        }
        return 1;
    }
    if (g_view == 8u) {
        if (kid == KEY_NO) { g_view = 0u; g_ui_dirty = 1u; return 1; }
        if (kid == KEY_YES) {
            if (g_ren_pool == 0u) {
                ren_gen_auto(g_ren_trk, g_trk_names[g_ren_trk]);
            } else {
                const char *w = g_ren_words[g_ren_pool];
                int j = 0;
                while (w[j] && j < 5) { g_trk_names[g_ren_trk][j] = w[j]; j++; }
                g_trk_names[g_ren_trk][j] = 0;
            }
            g_pat_used[g_cur_pat & 127u] = 1u;
            g_flash_trk = g_ren_trk;
            g_flash_ttl = 14u;
            g_view = 0u;
            g_ui_dirty = 1u;
            return 1;
        }
        if (kid == KEY_LEFT || kid == KEY_RIGHT) {
            g_ren_pool = (uint8_t)((g_ren_pool + (kid == KEY_LEFT ? 15u : 1u)) & 15u);
            g_ui_dirty = 1u; return 1;
        }
        if (kid == KEY_UP || kid == KEY_DOWN) {
            g_ren_pool = (uint8_t)((g_ren_pool + (kid == KEY_UP ? 12u : 4u)) & 15u);
            g_ui_dirty = 1u; return 1;
        }
        if (func && kid >= KEY_TRIG1 && kid < KEY_TRIG1 + 16 && !(flags & KF_REPEAT)) {
            int ti = kid - KEY_TRIG1;
            g_mix_trig_held |= (uint16_t)(1u << ti);
            mg_toggle_mute((uint8_t)ti);
            g_ui_dirty = 1u; return 1;
        }
        return 1;
    }
    if (g_view == 5u || g_view == 6u) {
        if (kid == KEY_NO) { g_view = 0u; g_ui_dirty = 1u; update_leds(); return 1; }
        if (kid == KEY_LEFT || kid == KEY_RIGHT || kid == KEY_UP || kid == KEY_DOWN) {
            g_view = (uint8_t)(g_view == 5u ? 6u : 5u);
            g_fx_last_knob = 0xFFu;
            g_ui_dirty = 1u;
            return 1;
        }
        if (func && kid >= KEY_TRIG1 && kid < KEY_TRIG1 + 16 && !(flags & KF_REPEAT)) {
            int ti = kid - KEY_TRIG1;
            g_mix_trig_held |= (uint16_t)(1u << ti);
            mg_toggle_mute((uint8_t)ti);
            g_ui_dirty = 1u;
            return 1;
        }
        return 1;
    }
    if (g_view == 4u) {
        if (kid == KEY_NO) { g_view = 0u; g_ui_dirty = 1u; update_leds(); return 1; }
        {
            int r = arp_ui_key(brain, event);
            if (r == -1) { g_view = 0u; g_ui_dirty = 1u; update_leds(); return 1; }
            if (r == -2) { g_view = 0u; g_ui_dirty = 1u; update_leds(); return 0; }
            g_ui_dirty = 1u; update_leds();
            return r;
        }
    }

    /* SYN2 FX Rack UX:
     *   LEFT/RIGHT = select loaded FX slot (1..4)
     *   UP/DOWN    = cycle Rack / Slot Page A / Slot Page B
     *   NO         = bypass selected FX slot (draws X); FUNC+NO closes FX Rack
     *   YES        = re-enable selected FX slot */
    if (kid == KEY_NO) {
        if (func) {
            g_view = 0u;
        } else {
            h->slot_flags[g_sel_slot & 3u] &= (uint8_t)~SL_F_EN;
        }
        g_ui_dirty = 1u; update_leds();
        return 1;
    }
    if (kid == KEY_YES) {
        uint8_t s = g_sel_slot & 3u;
        if (h->slot_fx[s] != FX_OFF) h->slot_flags[s] |= SL_F_EN;
        g_ui_dirty = 1u; update_leds();
        return 1;
    }
    if (kid == KEY_LEFT || kid == KEY_RIGHT) {
        g_sel_slot = (uint8_t)((g_sel_slot + (kid == KEY_LEFT ? 3u : 1u)) & 3u);
        if (g_view == 3u && (h->slot_fx[g_sel_slot] == FX_OFF || h->slot_fx[g_sel_slot] >= FX_DJFILTER))
            g_view = 2u;
        g_fx_last_knob = 0xFFu;
        g_fx_last_knob_ttl = 0u;
        g_ui_dirty = 1u;
        return 1;
    }
    if (kid == KEY_UP || kid == KEY_DOWN) {
        next_rack_page(h, kid == KEY_UP);
        g_ui_dirty = 1u;
        return 1;
    }

    /* Track encoder push-down so push+turn adjusts coarsely without resetting/toggling on press;
     * a pure click executes its toggle/reset action on key-up above. */
    if (!func && !(flags & KF_REPEAT) && kid >= KEY_PUSH_A && kid <= KEY_PUSH_H) {
        int p = kid - KEY_PUSH_A;
        if ((g_view == 1u && (p == 0 || p == 1)) || g_view == 2u || g_view == 3u) {
            uint8_t bit = (uint8_t)(1u << p);
            g_fx_push_mask   |= bit;
            g_fx_push_turned &= (uint8_t)~bit;
            g_fx_push_view[p] = g_view;
            return 1;
        }
    }
    return 0;
}

int32_t ext_ui_enc(void *brain, void *event)
{
    int knob, raw, pushed, is_pushed, is_disc, d;
    (void)brain;
    if (!g_host) return 0;
    if (g_view == 7u) {
        int knob = *(int32_t *)((char *)event + 12);
        int raw  = *(int32_t *)((char *)event + 16);
        int pushed = (*(const uint8_t *)((const char *)event + 20)) != 0;
        if (g_mash_page == 1u && knob >= 1 && knob <= 8) {
            int d = ui_enc_step(&g_enc_st[knob - 1], raw, pushed, 8, 0);
            if (d != 0) {
                if (knob <= 4) {
                    int s = knob - 1;
                    g_mash_t14_len[s] = (uint8_t)clampi((int)g_mash_t14_len[s] + (d > 0 ? 1 : -1), 0, 6);
                } else {
                    int s = knob - 5;
                    g_mash_t14_mod[s] = (uint8_t)clampi((int)g_mash_t14_mod[s] + (d > 0 ? 1 : -1), 0, 10);
                }
                g_pat_used[g_cur_pat & 127u] = 1u;
                g_ui_dirty = 1u;
            }
        }
        return 1;
    }
    if (g_view == 8u) return 1;
    if (g_view == 0u) {
        int32_t r = poly_ui_enc(brain, event);
        if (r) { g_pat_used[g_cur_pat & 127u] = 1u; g_ui_dirty = 1u; }
        return r;
    }
    knob   = *(int32_t *)((char *)event + 12);
    raw    = *(int32_t *)((char *)event + 16);
    pushed = (*(const uint8_t *)((const char *)event + 20)) != 0;
    /* LEVEL/DATA knob (ev+12 == 0 or 9): slot MIX on SYN2 edit pages (2/3), active track volume elsewhere. */
    if (knob == 0 || knob == 9) {
        d = ui_enc_step(&g_enc_st[0], raw, pushed, 4, 1);
        if (d != 0) {
            if ((g_view == 2u || g_view == 3u) && g_host && g_host->fx_hdr) {
                uint8_t s = g_sel_slot & 3u;
                g_host->fx_hdr->slot_mix[s] = (uint8_t)clampi((int)g_host->fx_hdr->slot_mix[s] + d, 0, 127);
                g_pat_used[g_cur_pat & 127u] = 1u;
            } else {
                int32_t at = (*(volatile int32_t *)0x4197c6b4u);
                if (at >= 0 && at < 16) {
                    if (at < 8) {
                        void *proj = FW_GET_PROJECT();
                        void *set  = proj ? FW_GET_SETTINGS(proj) : 0;
                        if (set) FW_SET_TRK_LVL(set, at, clampi((int)(FW_GET_TRK_LVL(set, at) >> 8) + d, 0, 127) << 8);
                    } else {
                        uint8_t mt = (uint8_t)(at - 8);
                        poly_ui_set_vol(mt, (uint8_t)clampi((int)poly_ui_get_vol(mt) + d, 0, 127));
                    }
                }
            }
            g_ui_dirty = 1u;
        }
        return 1;
    }
    if (knob < 1 || knob > 8) return 0;
    if (g_view == 4u) {
        arp_ui_enc(brain, event);
        g_fx_last_knob = (uint8_t)(knob - 1);
        g_fx_last_knob_ttl = 30u;
        g_pat_used[g_cur_pat & 127u] = 1u;
        g_ui_dirty = 1u;
        update_leds();
        return 1;
    }
    is_pushed = pushed || ((g_fx_push_mask & (1u << (knob - 1))) != 0);
    is_disc   = fx_knob_is_disc(g_host->fx_hdr, g_view, knob);
    d = ui_enc_step(&g_enc_st[knob - 1], raw, is_pushed, is_disc ? 8 : 4, !is_disc);
    if (d == 0) return 1;
    if (is_pushed) g_fx_push_turned |= (uint8_t)(1u << (knob - 1));

    if (g_view == 9u && g_host->step_chords && knob >= 1 && knob <= 4) {
        uint8_t *c = g_host->step_chords[g_ch_mt][g_ch_step];
        int i = knob - 1;
        d = ui_enc_step(&g_enc_st[i], raw, pushed, 4, 0);
        if (d != 0) {
            int nv = clampi((int)c[i] + d, 0, 128);
            c[i] = (uint8_t)nv;
            ch_sort_compact(c);
            g_ui_dirty = 1u;
        }
        return 1;
    }
    if (g_view == 5u) {
        void *proj = FW_GET_PROJECT();
        void *set  = proj ? FW_GET_SETTINGS(proj) : 0;
        if (set) {
            int t = knob - 1;
            int32_t cur = FW_GET_TRK_LVL(set, t) >> 8;
            int nv = clampi((int)cur + d, 0, 127);
            FW_SET_TRK_LVL(set, t, nv << 8);
        }
    } else if (g_view == 6u) {
        uint8_t mt = (uint8_t)(knob - 1);
        int nv = clampi((int)poly_ui_get_vol(mt) + d, 0, 127);
        poly_ui_set_vol(mt, (uint8_t)nv);
    } else if (g_view == 1u) handle_rack_enc(knob, d);
    else if (g_view == 2u)   handle_slot_enc(0, knob, d);
    else if (g_view == 3u)   handle_slot_enc(1, knob, d);
    g_pat_used[g_cur_pat & 127u] = 1u;
    g_fx_last_knob = (uint8_t)(knob - 1);
    g_fx_last_knob_ttl = 30u;

    g_ui_dirty = 1u;
    update_leds();
    return 1;
}

static void scan_kb(void *ctrl)
{
    /* Exact OS 1.54 KeyboardView::isActive gate (0x40028e1a) — fixes LED 18 staying lit outside KB mode! */
    uint8_t *mv = FW_MAIN_VIEW_PP;
    void *kb = mv ? *(void **)(mv + 0xe4u) : 0;
    (void)ctrl;
    g_kb_open = (kb && FW_KB_IS_ACTIVE(kb)) ? 1u : 0u;
}

void ext_ui_draw(void *bmp, void *ctrl)
{
    scan_kb(ctrl);
    if (!g_host) return;
    if (g_view == 0u) {
        if (g_flash_ttl > 0u && g_trk_names[g_flash_trk][0]) {
            char hdr[20];
            fw_fillrect(bmp, 0, 0, 127, 63, 0);
            fw_framerect(bmp, 4, 9, 123, 54, 1);
            fw_framerect(bmp, 6, 11, 121, 52, 1);
            {
                int o = 0, j = 0;
                const char *pfx = "TRACK ";
                const char *tg = poly_trk_tag3(g_flash_trk);
                while (pfx[j]) hdr[o++] = pfx[j++];
                if (g_flash_trk + 1u >= 10u) hdr[o++] = (char)('0' + ((g_flash_trk + 1u) / 10u));
                hdr[o++] = (char)('0' + ((g_flash_trk + 1u) % 10u));
                hdr[o++] = ' '; hdr[o++] = '-'; hdr[o++] = ' ';
                j = 0; while (tg[j] && o < 19) hdr[o++] = tg[j++];
                hdr[o] = 0;
            }
            ui_text_fit_center(bmp, 8, 119, 41, hdr);
            ui_draw_text2x_center(bmp, 8, 119, 19, g_trk_names[g_flash_trk]);
            return;
        }
        poly_ui_draw(bmp, ctrl);
        return;
    }
    fw_fillrect(bmp, 0, 0, 127, 63, 0);
    if (g_view == 1u)      draw_view_rack(bmp);
    else if (g_view == 2u) draw_view_slot_edit(bmp, 0);
    else if (g_view == 3u) draw_view_slot_edit(bmp, 1);
    else if (g_view == 4u) arp_ui_draw(bmp);
    else if (g_view == 5u) draw_view_mixer(bmp, 0);
    else if (g_view == 6u) draw_view_mixer(bmp, 1);
    else if (g_view == 8u) draw_view_rename(bmp);
    else if (g_view == 9u) draw_view_chord(bmp);
    else if (g_view == 7u) {
        static const char *const len_nm[7] = { "1/2","1/4","1/8","1/16","1/32","1/8T","OFF" };
        static const char *const rep_nm[6] = { "1/2","1/4","1/8","16T","32T","8T" };
        static const char *const mod_nm[11] = { "NONE","SC1","SC2","SC3","SC4","ACC","DEC","ROL","SPN","REV","HLF" };
        uint16_t keys = g_host->fx_hdr->mash_keys;
        int i;
        if (g_mash_page == 0u) {
            fw_textf(bmp, fw_font5, 2, 57, 124, "MASHUP 1/2   L/R:MAP NO:X");
            fw_fillrect(bmp, 0, 56, 127, 63, -1);
            fw_framerect(bmp, 2, 46, 125, 53, 1);
            ui_text_fit_center(bmp, 0, 127, 38, "TRIG 1-8 MODS");
            ui_text_fit_center(bmp, 0, 127, 16, "TRIG 9-16 REPEAT");
            for (i = 0; i < 16; i++) {
                int x0 = (i & 7) * 16;
                int y0 = (i < 8) ? 26 : 4;
                const char *lbl = (i < 8) ? mod_nm[i + 1] : ((i < 14) ? rep_nm[i - 8] : mod_nm[i - 5]);
                if (i >= 8 && i < 14 && (keys & (uint16_t)(1u << i)))
                    fw_fillrect(bmp, 4 + (i - 8) * 20, 48, 22 + (i - 8) * 20, 51, 1);
                fw_framerect(bmp, x0, y0, x0 + 14, y0 + 10, 1);
                ui_text_fit_center(bmp, x0 + 1, x0 + 13, y0 + 2, lbl);
                if (keys & (uint16_t)(1u << i)) fw_fillrect(bmp, x0 + 1, y0 + 1, x0 + 13, y0 + 9, -1);
            }
        } else {
            fw_textf(bmp, fw_font5, 2, 57, 124, "MASHUP 2/2   T1-T4 MAP");
            fw_fillrect(bmp, 0, 56, 127, 63, -1);
            for (i = 0; i < 4; i++) {
                int x0 = 3 + i * 31;
                char tl[5];
                tl[0] = 'M'; tl[1] = '+'; tl[2] = 'T'; tl[3] = (char)('1' + i); tl[4] = 0;
                fw_framerect(bmp, x0, 12, x0 + 28, 51, 1);
                ui_text_fit_center(bmp, x0 + 1, x0 + 27, 44, tl);
                fw_fillrect(bmp, x0 + 1, 42, x0 + 27, 50, -1);
                ui_text_fit_center(bmp, x0 + 1, x0 + 27, 30, len_nm[g_mash_t14_len[i] % 7u]);
                ui_text_fit_center(bmp, x0 + 1, x0 + 27, 20, "MOD");
                ui_text_fit_center(bmp, x0 + 1, x0 + 27, 14, mod_nm[g_mash_t14_mod[i] % 11u]);
            }
            ui_text_fit_center(bmp, 0, 127, 2, "A-D:LEN E-H:MOD L/R:PG");
        }
    }
}
