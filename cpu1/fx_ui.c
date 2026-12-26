/* SPDX-License-Identifier: GPL-2.0-or-later */
/* CPU 1 UI-only controller for the CPU 2 Stereo FX Rack (0% CPU 1 audio DSP):
 *   - FUNC + LFO stays 100% stock (NO core_mpages registration!)
 *   - SYN2 (key 53) opens 3-view FX Rack overlay:
 *       1/3 FX RACK     — visual chain diagram, CPU2%, L/R peak meters, quick mix/bypass/pedal selector
 *       2/3 TONE+FX     — graphical dials + subpage A/B + push-to-toggle sub-modules
 *       3/3 SLOT2 PEDAL — table-driven graphical dials for ALL 7 pedals (HALO, PRISM, SWARM, TIDE, TRIAD, REEL, HOARD)
 *     SYN2 repeats cycle 1/3 -> 2/3 -> 3/3 -> 1/3 without closing.
 *     LEFT/RIGHT also cycle views; UP/DOWN flip subpage A/B.
 *     NO closes (consumed); ANY other page/mode button closes AND passes through to Digitakt immediately!
 *     FUNC + SYN2 toggles global CPU 2 FX bypass from any screen.
 *   - ADD NOTES / ARP (key 54):
 *     SYN2 closed: short tap (<400ms) toggles Chromatic Keyboard (FUNC+TRK via KEYDISP);
 *                  long press (>=400ms) opens inline MIDI Arp quick-settings overlay (Encoders A-D -> midiarp 0.2);
 *                  FUNC + ARP quick-toggles midiarp ON/OFF.
 *     SYN2 open:   short tap toggles Slot 2 HOLD/FREEZE; FUNC + ARP flips FX chain order (1->2 <-> 2->1).
 *   - Direct physical Digitone LEDs via 0x400024C0 (mutex 0x421d2e24):
 *     LED 21 (SYN2): Green when FX active (Bright if open, Dim in bg), Red when bypassed (Bright/Dim), Fast blink Red on CPU 2 fault.
 *     LED 18 (ARP):  Off idle, Dim White when KB/Arp active, Bright White when Arp overlay open, Slow blink Cyan when FREEZE latched. */
#pragma GCC optimize("Os", "no-tree-loop-distribute-patterns")
#include <stdint.h>
#include "digitakt-mk1/core3.h"
#include "../common/protocol.h"

#define KEY_FUNC    1
#define KEY_TRK     2
#define KEY_TEMPO   8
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
#define KEY_SYN2    53
#define KEY_ARP     54

#define KF_DOWN     0x01
#define KF_FUNC     0x02
#define KF_REPEAT   0x08

#define FW_UART_LOCK()     (((void (*)(uint32_t))0x40001884u)(0x421d2e24u))
#define FW_UART_UNLOCK()   (((void (*)(uint32_t))0x400019b6u)(0x421d2e24u))
#define FW_UART_TX(n, b)   (((void (*)(uint32_t, const uint8_t *))0x400024c0u)((n), (b)))
#define FW_SEL_EMIT(g, s)  (((void (*)(uint32_t, uint32_t))0x400e6460u)((g), (s)))
#define FW_KEYDISP(b, e)   (((void (*)(void *, void *))0x400084feu)((b), (e)))
#define TAKTONE_SEL_STATE  ((volatile uint8_t *)0x47BE01D0u)
#define TAKTONE_LED_INITED (*(volatile uint8_t *)0x47BE01E2u)

#define PAL_OFF       0
#define PAL_RED_HI    3
#define PAL_RED_LO    4
#define PAL_GRN_HI    9
#define PAL_GRN_LO   11
#define PAL_WHT_HI   20
#define PAL_WHT_LO   22
#define PAL_CYN_HI   25

#define LED_ARP      18
#define LED_SYN2     21

extern void ma_track_change(void *ctx, int32_t dir);
extern void ma_mode_change(void *ctx, int32_t dir);
extern void ma_rate_change(void *ctx, int32_t dir);
extern void ma_oct_change(void *ctx, int32_t dir);
extern void ma_track_draw(void *ctx, void *bmp, int32_t x, int32_t y);
extern void ma_mode_draw(void *ctx, void *bmp, int32_t x, int32_t y);
extern void ma_rate_draw(void *ctx, void *bmp, int32_t x, int32_t y);
extern void ma_oct_draw(void *ctx, void *bmp, int32_t x, int32_t y);
extern const char core_zero[];

static uint8_t s_arp_dummy[128];
static void   *s_arp_ctx = s_arp_dummy;

static int has_sym(const void *fn) { return fn != 0 && (const char *)fn != core_zero; }

struct fx_ctrl g_ui_fx_ctrl = {
    CHAIN_TFX_LIM_EN,
    0,
    { 50, 20, 64, 64, 32, 64, 40, 64 },
    { 0, 0, 0, 64, 64, 64, 64, 127 },
    { 1, 1, 1, 0, 0, 0 },
    DH_F_BYPASS | DH_F_TRAILS,
    PED_HALO,
    14400,
    { 0, 0, 32 },
    { 0, 64, 64 },
    { 0, 0, 0 },
    { 0, 0, 0, 0 },
    { 0, 0, 0, 0, 32, 0, 64, 0 },
    1,
    127,
    64
};
struct fx_status g_ui_fx_status;
volatile uint8_t g_ui_fx_global_bypass = 0;

/* 0=closed, 1=FX RACK, 2=TONE+FX, 3=SLOT2 PEDAL, 4=MIDI ARP */
static uint8_t g_view, g_subpage, g_func_held, g_arp_down, g_arp_long, g_arp_ticks;
static uint8_t g_arp_toggled, g_kb_open, g_ui_dirty;
static uint32_t g_tick_cnt;
static int8_t  g_enc_acc[8];
static uint8_t g_last_led21 = 0xFF, g_last_led18 = 0xFF, g_seen_led_init = 0;

/* Table-driven Subpage B slot encoding:
 *   0x00..0x07 -> dh_sec[idx] (0..127 dial)
 *   0x10..0x15 -> dh_opt[idx] (0..b_max[i] discrete option)
 *   0x20       -> DH_F_TRAILS toggle */
#define BS(i)  ((uint8_t)(i))
#define BO(i)  ((uint8_t)(0x10u + (i)))
#define B_TRL  0x20u

struct pedal_desc {
    const char *short4;
    const char *a_lbl[8];
    const char *b_lbl[8];
    uint8_t     b_tgt[8];
    uint8_t     b_max[8];   /* max value for BO() slots, 0 for BS()/B_TRL */
    uint8_t     kdef[8];
    uint8_t     sdef[8];
    uint8_t     odef[6];
    uint8_t     mix_idx;
    uint8_t     mode_cnt;
    const char *const *modes;
    const char *const *opt1_names; /* optional names for b_tgt[1] */
};

static const char *const halo_modes[12] = {
    "ROOM","HALL","PLAT","SPRG","SWEL","SWRL","NEBU","VOWL","SHIM","TAPE","NLIN","REFL"
};
static const char *const prism_c_fx[5]  = { "DRIV","WARM","FUZZ","WAIL","SWEL" };
static const char *const prism_m_fx[5]  = { "DUBL","VIBR","PHAS","TREM","PTCH" };
static const char *const swarm_modes[11]= { "SHRD","SEQ","GLID","MIST","DRON","RAKE","CHOP","STUT","ARP","PATN","WARP" };
static const char *const tide_modes[3]  = { "REV","DLY","GRAB" };
static const char *const tide_loops[3]  = { "ENV","TAPE","STRC" };
static const char *const triad_modes[4] = { "PFB","SERI","DULX","DUAL" };
static const char *const triad_scl[7]   = { "MAJ","MIN","MEL","HARM","DBL","LYD","MPNT" };
static const char *const reel_modes[2]  = { "TAPE","STRC" };
static const char *const reel_dirs[3]   = { "FWD","REV","ALT" };
static const char *const hoard_banks[3] = { "BNKA","OFF","BNKB" };

static const char *const halo_p1[12] = {
    "SIZE","SIZE","SIZE","DWEL","RISE","LEN","DIFF","VOWL","SHF1","HEAD","SHAP","LOCX"
};
static const char *const halo_p2[12] = {
    "DIFF","MID","-","SPRS","MODE","FDBK","-","RESO","SHF2","SPAC","DIFF","LOCY"
};

static const struct pedal_desc g_pedals[PED_COUNT] = {
    { "OFF",  { "-","-","-","-","-","-","-","-" }, { "-","-","-","-","-","-","-","-" },
      { 0 }, { 0 }, { 0 }, { 0 }, { 0 }, 0, 0, 0, 0 },
    /* 1: HALO */
    { "HALO",
      { "DECY","PRE","MIX","TONE","P1","P2","MOD","LOW" },
      { "TYPE","BOST","DIFF","MRAT","WIDE","DRY","CAB","TRLS" },
      { BO(0), BS(3), BS(4), BS(5), BS(6), BS(7), BO(4), B_TRL },
      { 11, 0, 0, 0, 0, 0, 1, 1 },
      { 50, 20, 64, 64, 32, 64, 40, 64 }, { 0, 0, 0, 64, 64, 64, 64, 127 }, { 1, 1, 1, 0, 0, 0 },
      2, 12, halo_modes, 0 },
    /* 2: PRISM */
    { "PRSM",
      { "TILT","RATE","TIME","MIX","COLR","MOTN","AMBI","GRIT" },
      { "C.FX","M.FX","A.FX","G.FX","ORDR","SENS","DRFT","OUT" },
      { BO(0), BO(1), BO(2), BO(3), BO(4), BS(0), BS(1), BS(3) },
      { 4, 4, 4, 4, 23, 0, 0, 0 },
      { 64, 56, 56, 96, 48, 0, 48, 0 }, { 64, 32, 32, 64, 96, 96, 96, 96 }, { 0, 0, 0, 0, 0, 0 },
      3, 5, prism_c_fx, prism_m_fx },
    /* 3: SWARM */
    { "SWRM",
      { "ACT","REP","SHP","FLT","MIX","TIME","SPC","LOOP" },
      { "ENGN","VAR","REV","RESO","FXV","MDEP","VERB","FADE" },
      { BO(0), BO(1), BO(2), BS(3), BS(4), BS(1), BS(6), BS(7) },
      { 10, 3, 1, 0, 0, 0, 0, 0 },
      { 64, 64, 64, 96, 64, 64, 48, 0 }, { 64, 24, 40, 32, 96, 64, 48, 32 }, { 0, 0, 0, 0, 0, 0 },
      4, 11, swarm_modes, 0 },
    /* 4: TIDE */
    { "TIDE",
      { "TIME","MIX","LEN","BAL","WMOD","CLK","LMOD","TONE" },
      { "WET","LOOP","ROUT","SYNC","WIDE","DAMP","WOBL","OUT" },
      { BO(0), BO(1), BO(2), BO(3), BS(0), BS(5), BS(4), BS(3) },
      { 2, 2, 2, 2, 0, 0, 0, 0 },
      { 64, 64, 85, 64, 80, 115, 90, 127 }, { 96, 127, 0, 64, 24, 40, 24, 0 }, { 0, 1, 1, 0, 0, 0 },
      1, 3, tide_modes, tide_loops },
    /* 5: TRIAD */
    { "TRID",
      { "P1","P2","P3","MIX","TIME","FDBK","KEY","MTUN" },
      { "MODE","SCAL","TD1","TD2","GLID","HALF","LEV1","OUT" },
      { BO(0), BO(1), BS(0), BS(1), BS(3), BO(5), BS(4), BS(7) },
      { 3, 6, 0, 0, 0, 1, 0, 0 },
      { 97, 120, 8, 64, 82, 40, 127, 0 }, { 0, 64, 97, 0, 64, 64, 64, 64 }, { 1, 0, 0, 1, 1, 0 },
      3, 4, triad_modes, triad_scl },
    /* 6: REEL */
    { "REEL",
      { "SPD","PTCH","TIME","BLND","RAND","GLID","TONE","SLIC" },
      { "MODE","DIR","GRN","XFAD","RSPD","RPCH","WIDE","OUT" },
      { BO(0), BO(1), BS(0), BS(1), BS(2), BS(3), BS(6), BS(7) },
      { 1, 2, 0, 0, 0, 0, 0, 0 },
      { 96, 64, 64, 64, 40, 20, 64, 0 }, { 50, 40, 64, 64, 64, 64, 64, 64 }, { 1, 0, 0, 0, 0, 0 },
      3, 2, reel_modes, reel_dirs },
    /* 7: HOARD */
    { "HORD",
      { "VOL","RPTS","SIZE","MOD","SPRD","SCAN","RAMP","MIX" },
      { "BANK","MOD#","MODE","SCAN","WIDE","TONE","GLID","OUT" },
      { BO(0), BO(1), BO(2), BO(3), BS(0), BS(4), BS(5), BS(3) },
      { 2, 2, 2, 1, 0, 0, 0, 0 },
      { 64, 50, 64, 64, 0, 0, 40, 64 }, { 80, 100, 90, 64, 110, 40, 40, 64 }, { 1, 0, 1, 0, 0, 0 },
      7, 3, hoard_banks, 0 }
};

static int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

static void load_pedal_defaults(uint8_t pid)
{
    int i;
    if (pid >= PED_COUNT) pid = PED_OFF;
    g_ui_fx_ctrl.slot2_pedal_id = pid;
    if (pid == PED_OFF) {
        g_ui_fx_ctrl.chain_flags &= (uint8_t)~CHAIN_DHALO_EN;
        g_ui_fx_ctrl.dh_flags    |= DH_F_BYPASS;
        g_ui_fx_ctrl.dh_flags    &= (uint8_t)~DH_F_HOLD;
    } else {
        const struct pedal_desc *pd = &g_pedals[pid];
        for (i = 0; i < 8; i++) {
            g_ui_fx_ctrl.dh_knob[i] = pd->kdef[i];
            g_ui_fx_ctrl.dh_sec[i]  = pd->sdef[i];
        }
        for (i = 0; i < 6; i++) g_ui_fx_ctrl.dh_opt[i] = pd->odef[i];
        g_ui_fx_ctrl.dh_flags &= (uint8_t)~(DH_F_HOLD | DH_F_BYPASS);
        g_ui_fx_ctrl.chain_flags |= CHAIN_DHALO_EN;
    }
    g_ui_fx_ctrl.ctrl_seq++;
}

static void set_phys_led(uint8_t led, uint8_t pal, uint8_t *cache)
{
    uint8_t pkt[6];
    uint32_t grp = led >> 2;
    uint8_t shift = (uint8_t)((led & 3u) * 2u);
    uint8_t sel;
    if (*cache == pal) return;
    *cache = pal;
    /* Set ALL 4 slots via B4 id v0 v1 v2 v3 so color holds regardless of slot selector */
    pkt[0] = 0xB4u; pkt[1] = led; pkt[2] = pal; pkt[3] = pal; pkt[4] = pal; pkt[5] = pal;
    FW_UART_LOCK();
    FW_UART_TX(6u, pkt);
    FW_UART_UNLOCK();
    /* Immediately emit group's 2-byte selector (2g ss) so the panel MCU latches the new color NOW */
    sel = TAKTONE_SEL_STATE[grp];
    sel &= (uint8_t)~(3u << shift);
    TAKTONE_SEL_STATE[grp] = sel;
    FW_SEL_EMIT(grp, sel);
}

static void update_leds(void)
{
    uint8_t p21, p18;
    int fx_on = !g_ui_fx_global_bypass && ((g_ui_fx_ctrl.chain_flags & (CHAIN_TFX_EN | CHAIN_DHALO_EN)) != 0);
    int syn2_open = (g_view >= 1u && g_view <= 3u);

    /* Wait until Taktone's boot LED-zeroing packet has run, then invalidate cache once so it can't wipe us */
    if (!TAKTONE_LED_INITED) return;
    if (!g_seen_led_init) {
        g_seen_led_init = 1u;
        g_last_led21 = 0xFFu;
        g_last_led18 = 0xFFu;
    }

    /* LED 21 (SYN2): GREEN when FX active, WHITE when bypassed, fast blink RED on CPU 2 fault */
    if (RACK_DIAG->status == 5u)      p21 = (g_tick_cnt & 4u) ? PAL_RED_HI : PAL_OFF;
    else if (!fx_on)                  p21 = syn2_open ? PAL_WHT_HI : PAL_WHT_LO;
    else                              p21 = syn2_open ? PAL_GRN_HI : PAL_GRN_LO;

    /* LED 18 (ADD NOTES / ARP): Slow blink Cyan = FREEZE, Bright White = Arp overlay, Dim White = KB/Arp active */
    if ((g_ui_fx_ctrl.dh_flags & DH_F_HOLD) && (g_ui_fx_ctrl.chain_flags & CHAIN_DHALO_EN))
        p18 = (g_tick_cnt & 16u) ? PAL_CYN_HI : PAL_OFF;
    else if (g_view == 4u)            p18 = PAL_WHT_HI;
    else if (g_kb_open || g_arp_toggled) p18 = PAL_WHT_LO;
    else                              p18 = PAL_OFF;

    set_phys_led(LED_SYN2, p21, &g_last_led21);
    set_phys_led(LED_ARP,  p18, &g_last_led18);
}

/* ---- Compact Elektron-style rotary dial + UI drawing ------------------- */
static void px(void *bmp, int x, int y, int c) { fw_fillrect(bmp, x, y, x, y, c); }

static void draw_line(void *bmp, int x0, int y0, int x1, int y1)
{
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, sx = x0 < x1 ? 1 : -1;
    int dy = y1 > y0 ? y0 - y1 : y1 - y0, sy = y0 < y1 ? 1 : -1;
    int err = dx + dy, e2;
    for (;;) {
        px(bmp, x0, y0, 1);
        if (x0 == x1 && y0 == y1) break;
        e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static const int8_t dial_nd[17][2] = {
    {-4,-4},{-5,-2},{-5,0},{-5,2},{-4,4},{-3,5},{-1,5},{0,5},{0,5},
    {1,5},{3,5},{4,4},{5,2},{5,0},{5,-2},{4,-4},{4,-4}
};

static void draw_dial(void *bmp, int cx, int cy, int v, int active)
{
    int k = (clampi(v, 0, 127) * 16 + 63) / 127;
    if (active) {
        fw_fillrect(bmp, cx - 2, cy + 6, cx + 2, cy + 6, 1);
        fw_fillrect(bmp, cx - 2, cy - 6, cx + 2, cy - 6, 1);
        fw_fillrect(bmp, cx - 6, cy - 2, cx - 6, cy + 2, 1);
        fw_fillrect(bmp, cx + 6, cy - 2, cx + 6, cy + 2, 1);
        px(bmp, cx - 4, cy + 5, 1); px(bmp, cx + 4, cy + 5, 1);
        px(bmp, cx - 5, cy + 4, 1); px(bmp, cx + 5, cy + 4, 1);
        px(bmp, cx - 4, cy - 5, 1); px(bmp, cx + 4, cy - 5, 1);
        px(bmp, cx - 5, cy - 4, 1); px(bmp, cx + 5, cy - 4, 1);
    } else {
        px(bmp, cx, cy + 6, 1); px(bmp, cx, cy - 6, 1);
        px(bmp, cx - 6, cy, 1); px(bmp, cx + 6, cy, 1);
    }
    draw_line(bmp, cx, cy, cx + dial_nd[k][0], cy + dial_nd[k][1]);
}

static void draw_cell(void *bmp, int idx, const char *lbl, const char *txt, int num, int dial_v, int active)
{
    int cx = 16 + (idx & 3) * 32;
    int cy = (idx < 4) ? 41 : 14;
    if (dial_v >= 0) {
        draw_dial(bmp, cx, cy + 2, dial_v, active);
        if (txt) fw_textf(bmp, fw_font5, cx - 13, cy - 11, 28, "%s:%s", lbl, txt);
        else     fw_textf(bmp, fw_font5, cx - 13, cy - 11, 28, "%s %d", lbl, num);
    } else {
        fw_framerect(bmp, cx - 13, cy - 4, cx + 13, cy + 8, 1);
        if (txt) fw_textf(bmp, fw_font5, cx - 10, cy, 22, "%s", txt);
        else     fw_textf(bmp, fw_font5, cx - 10, cy, 22, "%d", num);
        if (active) fw_fillrect(bmp, cx - 12, cy - 3, cx + 12, cy + 7, -1);
        fw_textf(bmp, fw_font5, cx - 12, cy - 11, 26, "%s", lbl);
    }
}

static void draw_header(void *bmp, const char *title, int page_idx, int show_byp)
{
    int cpu = (int)(g_ui_fx_status.cpu2_permille / 10u);
    fw_fillrect(bmp, 0, 54, 127, 63, 0);
    fw_textf(bmp, fw_font5, 2, 56, 86, "%s (%d/3)", title, page_idx);
    if (RACK_DIAG->status == 5u) fw_textf(bmp, fw_font5, 92, 56, 34, "FAULT");
    else if (show_byp)           fw_textf(bmp, fw_font5, 96, 56, 30, "BYP");
    else                         fw_textf(bmp, fw_font5, 92, 56, 34, "C2:%d%%", cpu > 99 ? 99 : cpu);
    fw_fillrect(bmp, 0, 54, 127, 63, -1);
}

static void draw_chain_box(void *bmp, int x0, int x1, const char *txt, int on)
{
    fw_framerect(bmp, x0, 39, x1, 51, 1);
    fw_textf(bmp, fw_font5, x0 + 3, 42, x1 - x0 - 4, "%s", txt);
    if (on) {
        fw_fillrect(bmp, x0 + 1, 40, x1 - 1, 50, -1);
    } else {
        fw_fillrect(bmp, (x0 + x1) / 2 - 2, 39, (x0 + x1) / 2 + 2, 39, 0);
        fw_fillrect(bmp, (x0 + x1) / 2 - 2, 51, (x0 + x1) / 2 + 2, 51, 0);
    }
}

static void draw_view_rack(void *bmp)
{
    struct fx_ctrl *c = &g_ui_fx_ctrl;
    uint8_t pid = c->slot2_pedal_id < PED_COUNT ? c->slot2_pedal_id : PED_OFF;
    int tfx_on = !g_ui_fx_global_bypass && ((c->chain_flags & CHAIN_TFX_EN) != 0);
    int sl2_on = !g_ui_fx_global_bypass && ((c->chain_flags & CHAIN_DHALO_EN) != 0) && pid != PED_OFF;
    int rev = (c->chain_flags & CHAIN_ORDER_DHALO_FIRST) != 0;
    int ml = (g_ui_fx_status.tfx_meter[0] * 32) / 60;
    int mr = (g_ui_fx_status.tfx_meter[1] * 32) / 60;
    char b2[8];
    const char *s = g_pedals[pid].short4;
    int i = 0;

    draw_header(bmp, "FX RACK", 1, g_ui_fx_global_bypass);
    b2[0] = '2'; b2[1] = ':';
    while (s[i] && i < 4) { b2[2 + i] = s[i]; i++; }
    b2[2 + i] = 0;

    draw_chain_box(bmp, 2,  39, rev ? b2 : "1:TONE", rev ? sl2_on : tfx_on);
    draw_chain_box(bmp, 49, 86, rev ? "1:TONE" : b2, rev ? tfx_on : sl2_on);
    fw_fillrect(bmp, 40, 45, 47, 45, 1);
    px(bmp, 46, 46, 1); px(bmp, 46, 44, 1);
    if ((c->dh_flags & DH_F_HOLD) && sl2_on) fw_textf(bmp, fw_font5, 89, 47, 20, "FRZ");

    fw_framerect(bmp, 92, 43, 126, 46, 1);
    fw_framerect(bmp, 92, 39, 126, 42, 1);
    if (ml > 0) fw_fillrect(bmp, 93, 44, 93 + (ml > 32 ? 32 : ml), 45, 1);
    if (mr > 0) fw_fillrect(bmp, 93, 40, 93 + (mr > 32 ? 32 : mr), 41, 1);

    {
        static const char *const rl[8] = { "A:TFX","B:SL2","C:ORD","D:WET","E:LIM","F:TRL","G:PED","H:OUT" };
        for (i = 0; i < 8; i++) {
            int x = 1 + (i & 3) * 32, y = (i < 4) ? 19 : 1;
            fw_framerect(bmp, x, y, x + 30, y + 16, 1);
            fw_textf(bmp, fw_font5, x + 2, y + 9, 26, "%s", rl[i]);
            switch (i) {
            case 0: fw_textf(bmp, fw_font5, x + 2, y + 2, 26, "%s", tfx_on ? "ON" : "BYP"); break;
            case 1: fw_textf(bmp, fw_font5, x + 2, y + 2, 26, sl2_on ? "%d" : "BYP", pid ? (int)c->dh_knob[g_pedals[pid].mix_idx] : 0); break;
            case 2: fw_textf(bmp, fw_font5, x + 2, y + 2, 26, "%s", rev ? "2>1" : "1>2"); break;
            case 3: fw_textf(bmp, fw_font5, x + 2, y + 2, 26, "%d%%", ((int)c->master_mix * 100) / 127); break;
            case 4: fw_textf(bmp, fw_font5, x + 2, y + 2, 26, "%s", (c->chain_flags & CHAIN_TFX_LIM_EN) ? "ON" : "OFF"); break;
            case 5: fw_textf(bmp, fw_font5, x + 2, y + 2, 26, "%s", (c->dh_flags & DH_F_TRAILS) ? "ON" : "OFF"); break;
            case 6: fw_textf(bmp, fw_font5, x + 2, y + 2, 26, "%s", s); break;
            case 7: fw_textf(bmp, fw_font5, x + 2, y + 2, 26, "%+ddB", ((int)c->out_boost - 64) * 6 / 63); break;
            }
        }
    }
}

static void draw_view_tonefx(void *bmp)
{
    struct fx_ctrl *c = &g_ui_fx_ctrl;
    static const char *const fm[4] = { "CLN","MUD","DST","TRS" };
    static const char *const cm[3] = { "BIT","SR","CRN" };
    static const char *const wm[5] = { "WOB","SHF","FLN","PAN","WID" };
    int byp = g_ui_fx_global_bypass || !(c->chain_flags & CHAIN_TFX_EN);

    draw_header(bmp, g_subpage ? "TONE+FX B" : "TONE+FX A", 2, byp);
    if (!g_subpage) {
        draw_cell(bmp, 0, "RNG", 0, c->tfx_ring[1],  c->tfx_ring[1],  c->tfx_ring[0]);
        draw_cell(bmp, 1, "FRQ", 0, c->tfx_ring[2],  c->tfx_ring[2],  c->tfx_ring[0]);
        draw_cell(bmp, 2, "LO",  0, (int)c->tfx_eq[1] - 64, c->tfx_eq[1], c->tfx_eq[0]);
        draw_cell(bmp, 3, "HI",  0, (int)c->tfx_eq[2] - 64, c->tfx_eq[2], c->tfx_eq[0]);
        draw_cell(bmp, 4, "FLD", 0, c->tfx_fold[1],  c->tfx_fold[1],  c->tfx_fold[0]);
        draw_cell(bmp, 5, "FMD", fm[(c->tfx_fold[2] >> 5) & 3u], 0, c->tfx_fold[2], c->tfx_fold[0]);
        draw_cell(bmp, 6, "CRS", 0, c->tfx_crush[2], c->tfx_crush[2], c->tfx_crush[0]);
        draw_cell(bmp, 7, "CMD", cm[(c->tfx_crush[1] * 3) >> 7], 0, c->tfx_crush[1], c->tfx_crush[0]);
    } else {
        int wi = c->tfx_wave[3] ? (2 + ((c->tfx_wave[2] * 3) >> 7)) : ((c->tfx_wave[1] * 2) >> 7);
        if (wi > 4) wi = 4;
        draw_cell(bmp, 0, "WAV", c->tfx_wave[0] ? "ON" : "OFF", 0, -1, c->tfx_wave[0]);
        draw_cell(bmp, 1, "WMD", wm[wi], 0, -1, c->tfx_wave[0]);
        draw_cell(bmp, 2, "SPD", 0, c->tfx_wave[4], c->tfx_wave[4], c->tfx_wave[0]);
        draw_cell(bmp, 3, "DEP", 0, c->tfx_wave[5], c->tfx_wave[5], c->tfx_wave[0]);
        draw_cell(bmp, 4, "MIX", 0, c->tfx_wave[6], c->tfx_wave[6], c->tfx_wave[0]);
        draw_cell(bmp, 5, "FBK", 0, c->tfx_wave[7], c->tfx_wave[7], c->tfx_wave[0]);
        draw_cell(bmp, 6, "LIM", (c->chain_flags & CHAIN_TFX_LIM_EN) ? "ON" : "OFF", 0, -1, (c->chain_flags & CHAIN_TFX_LIM_EN) != 0);
        draw_cell(bmp, 7, "TFX", (c->chain_flags & CHAIN_TFX_EN) ? "ON" : "BYP", 0, -1, (c->chain_flags & CHAIN_TFX_EN) != 0);
    }
}

static void draw_view_pedal(void *bmp)
{
    struct fx_ctrl *c = &g_ui_fx_ctrl;
    uint8_t pid = c->slot2_pedal_id < PED_COUNT ? c->slot2_pedal_id : PED_OFF;
    const struct pedal_desc *pd = &g_pedals[pid];
    int byp = g_ui_fx_global_bypass || !(c->chain_flags & CHAIN_DHALO_EN) || pid == PED_OFF;
    char hdr[16];
    int i;

    if (pid == PED_OFF) {
        draw_header(bmp, "SLOT 2 OFF", 3, 1);
        fw_textf(bmp, fw_font5, 14, 28, 104, "RACK G: SELECT PEDAL");
        return;
    }

    {
        const char *mstr = (pd->modes && pd->mode_cnt) ? pd->modes[c->dh_opt[0] % pd->mode_cnt] : "";
        const char *s = pd->short4;
        int p = 0;
        while (*s && p < 4) hdr[p++] = *s++;
        if (*mstr) { hdr[p++] = ' '; while (*mstr && p < 10) hdr[p++] = *mstr++; }
        hdr[p++] = ' '; hdr[p++] = g_subpage ? 'B' : 'A'; hdr[p] = 0;
    }
    draw_header(bmp, hdr, 3, byp);

    if (!g_subpage) {
        for (i = 0; i < 8; i++) {
            const char *lbl = pd->a_lbl[i];
            if (pid == PED_HALO) {
                uint8_t mc = c->dh_opt[0] % 12u;
                if (i == 0 && (mc == 9 || mc == 10)) lbl = "TIME";
                else if (i == 1 && (mc == 9 || mc == 10)) lbl = "FDBK";
                else if (i == 4) lbl = halo_p1[mc];
                else if (i == 5) lbl = halo_p2[mc];
            }
            draw_cell(bmp, i, lbl, 0, c->dh_knob[i], c->dh_knob[i], !byp);
        }
    } else {
        for (i = 0; i < 8; i++) {
            uint8_t tgt = pd->b_tgt[i];
            const char *txt = 0;
            int val = 0, dial = -1, act = !byp;
            if (tgt == B_TRL) {
                act = (c->dh_flags & DH_F_TRAILS) != 0;
                txt = act ? "ON" : "OFF";
            } else if (tgt >= 0x10u) {
                uint8_t oi = (uint8_t)(tgt - 0x10u);
                uint8_t v = c->dh_opt[oi];
                val = v;
                if (i == 0 && pd->modes && pd->mode_cnt) txt = pd->modes[v % pd->mode_cnt];
                else if (i == 1 && pd->opt1_names)       txt = pd->opt1_names[v % (pd->b_max[1] + 1u)];
                else if (pd->b_max[i] == 1u)           { txt = v ? "ON" : "OFF"; act = v != 0; }
            } else {
                val = c->dh_sec[tgt];
                dial = val;
            }
            draw_cell(bmp, i, pd->b_lbl[i], txt, val, dial, act);
        }
    }
}

static void draw_view_midiarp(void *bmp)
{
    static const char *const ml[4] = { "A:TRACK","B:MODE","C:RATE","D:OCT" };
    int i;
    fw_fillrect(bmp, 0, 54, 127, 63, 0);
    fw_textf(bmp, fw_font5, 2, 56, 124, "MIDI ARP (A-D)  NO:EXIT");
    fw_fillrect(bmp, 0, 54, 127, 63, -1);
    for (i = 0; i < 4; i++) {
        int x = (i & 1) ? 65 : 2, y = (i < 2) ? 28 : 3;
        fw_framerect(bmp, x, y, x + 60, y + 22, 1);
        fw_textf(bmp, fw_font5, x + 3, y + 14, 54, "%s", ml[i]);
    }
    if (has_sym((const void *)ma_track_draw)) ma_track_draw(&s_arp_ctx, bmp, 56, 32);
    if (has_sym((const void *)ma_mode_draw))  ma_mode_draw(&s_arp_ctx,  bmp, 119, 32);
    if (has_sym((const void *)ma_rate_draw))  ma_rate_draw(&s_arp_ctx,  bmp, 56, 7);
    if (has_sym((const void *)ma_oct_draw))   ma_oct_draw(&s_arp_ctx,   bmp, 119, 7);
}

static int enc_step(int knob1_8, int raw_delta)
{
    int i = knob1_8 - 1, st;
    if ((raw_delta > 0 && g_enc_acc[i] < 0) || (raw_delta < 0 && g_enc_acc[i] > 0)) g_enc_acc[i] = 0;
    g_enc_acc[i] += (int8_t)clampi(raw_delta, -64, 64);
    st = g_enc_acc[i] / 16;
    g_enc_acc[i] -= (int8_t)(st * 16);
    if (st == 0 && (raw_delta >= 16 || raw_delta <= -16)) st = raw_delta > 0 ? 1 : -1;
    return st;
}

static void handle_rack_enc(int k, int d)
{
    struct fx_ctrl *c = &g_ui_fx_ctrl;
    uint8_t pid = c->slot2_pedal_id < PED_COUNT ? c->slot2_pedal_id : PED_OFF;
    switch (k) {
    case 1: if (d > 0) c->chain_flags |= CHAIN_TFX_EN; else c->chain_flags &= (uint8_t)~CHAIN_TFX_EN; break;
    case 2:
        if (pid != PED_OFF) {
            int mi = g_pedals[pid].mix_idx;
            c->dh_knob[mi] = (uint8_t)clampi((int)c->dh_knob[mi] + d, 0, 127);
            if (c->dh_knob[mi] > 0) { c->chain_flags |= CHAIN_DHALO_EN; c->dh_flags &= (uint8_t)~DH_F_BYPASS; }
        }
        break;
    case 3: if (d > 0) c->chain_flags |= CHAIN_ORDER_DHALO_FIRST; else c->chain_flags &= (uint8_t)~CHAIN_ORDER_DHALO_FIRST; break;
    case 4: c->master_mix = (uint8_t)clampi((int)c->master_mix + d, 0, 127); break;
    case 5: if (d > 0) c->chain_flags |= CHAIN_TFX_LIM_EN; else c->chain_flags &= (uint8_t)~CHAIN_TFX_LIM_EN; break;
    case 6: if (d > 0) c->dh_flags |= DH_F_TRAILS; else c->dh_flags &= (uint8_t)~DH_F_TRAILS; break;
    case 7: load_pedal_defaults((uint8_t)clampi((int)pid + (d > 0 ? 1 : -1), 0, PED_COUNT - 1)); return;
    case 8: c->out_boost = (uint8_t)clampi((int)c->out_boost + d, 0, 127); break;
    }
    c->ctrl_seq++;
}

static void handle_tonefx_enc(int k, int d)
{
    struct fx_ctrl *c = &g_ui_fx_ctrl;
    if (!g_subpage) {
        switch (k) {
        case 1: c->tfx_ring[1]  = (uint8_t)clampi((int)c->tfx_ring[1] + d, 0, 127);  c->tfx_ring[0]  = c->tfx_ring[1] > 0; break;
        case 2: c->tfx_ring[2]  = (uint8_t)clampi((int)c->tfx_ring[2] + d, 0, 127);  break;
        case 3: c->tfx_eq[1]    = (uint8_t)clampi((int)c->tfx_eq[1] + d, 0, 127);    c->tfx_eq[0]    = (c->tfx_eq[1] != 64 || c->tfx_eq[2] != 64); break;
        case 4: c->tfx_eq[2]    = (uint8_t)clampi((int)c->tfx_eq[2] + d, 0, 127);    c->tfx_eq[0]    = (c->tfx_eq[1] != 64 || c->tfx_eq[2] != 64); break;
        case 5: c->tfx_fold[1]  = (uint8_t)clampi((int)c->tfx_fold[1] + d, 0, 127);  c->tfx_fold[0]  = c->tfx_fold[1] > 0; break;
        case 6: c->tfx_fold[2]  = (uint8_t)clampi((int)c->tfx_fold[2] + d, 0, 127);  break;
        case 7: c->tfx_crush[2] = (uint8_t)clampi((int)c->tfx_crush[2] + d, 0, 127); c->tfx_crush[0] = c->tfx_crush[2] > 0; break;
        case 8: c->tfx_crush[1] = (uint8_t)clampi((int)c->tfx_crush[1] + d * 16, 0, 127); break;
        }
        if (c->tfx_ring[0] || c->tfx_eq[0] || c->tfx_fold[0] || c->tfx_crush[0] || c->tfx_wave[0])
            c->chain_flags |= CHAIN_TFX_EN;
    } else {
        switch (k) {
        case 1: c->tfx_wave[0] = d > 0 ? 1u : 0u; if (c->tfx_wave[0]) c->chain_flags |= CHAIN_TFX_EN; break;
        case 2: {
            int wm = c->tfx_wave[3] ? (2 + ((c->tfx_wave[2] * 3) >> 7)) : ((c->tfx_wave[1] * 2) >> 7);
            wm = clampi(wm + (d > 0 ? 1 : -1), 0, 4);
            if (wm < 2) { c->tfx_wave[3] = 0; c->tfx_wave[1] = (uint8_t)(wm * 64 + 32); }
            else        { c->tfx_wave[3] = 1; c->tfx_wave[2] = (uint8_t)((wm - 2) * 43 + 21); }
            break;
        }
        case 3: c->tfx_wave[4] = (uint8_t)clampi((int)c->tfx_wave[4] + d, 0, 127); break;
        case 4: c->tfx_wave[5] = (uint8_t)clampi((int)c->tfx_wave[5] + d, 0, 127); break;
        case 5: c->tfx_wave[6] = (uint8_t)clampi((int)c->tfx_wave[6] + d, 0, 127); break;
        case 6: c->tfx_wave[7] = (uint8_t)clampi((int)c->tfx_wave[7] + d, 0, 127); break;
        case 7: if (d > 0) c->chain_flags |= CHAIN_TFX_LIM_EN; else c->chain_flags &= (uint8_t)~CHAIN_TFX_LIM_EN; break;
        case 8: if (d > 0) c->chain_flags |= CHAIN_TFX_EN; else c->chain_flags &= (uint8_t)~CHAIN_TFX_EN; break;
        }
    }
    c->ctrl_seq++;
}

static void handle_pedal_enc(int k, int d)
{
    struct fx_ctrl *c = &g_ui_fx_ctrl;
    uint8_t pid = c->slot2_pedal_id < PED_COUNT ? c->slot2_pedal_id : PED_OFF;
    const struct pedal_desc *pd = &g_pedals[pid];
    int i = k - 1;
    if (pid == PED_OFF) return;

    if (!g_subpage) {
        c->dh_knob[i] = (uint8_t)clampi((int)c->dh_knob[i] + d, 0, 127);
    } else {
        uint8_t tgt = pd->b_tgt[i];
        if (tgt == B_TRL) {
            if (d > 0) c->dh_flags |= DH_F_TRAILS; else c->dh_flags &= (uint8_t)~DH_F_TRAILS;
        } else if (tgt >= 0x10u) {
            uint8_t oi = (uint8_t)(tgt - 0x10u);
            c->dh_opt[oi] = (uint8_t)clampi((int)c->dh_opt[oi] + (d > 0 ? 1 : -1), 0, (int)pd->b_max[i]);
        } else {
            c->dh_sec[tgt] = (uint8_t)clampi((int)c->dh_sec[tgt] + d, 0, 127);
        }
    }
    c->ctrl_seq++;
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

void rack_ui_tick(void *ctrl)
{
    g_tick_cnt++;
    if (g_arp_down && !g_arp_long) {
        if (++g_arp_ticks >= 12u) {
            g_arp_long = 1u;
            g_view = 4u;
            g_ui_dirty = 1u;
        }
    }
    update_leds();
    if (g_view != 0 && (g_ui_dirty || (g_tick_cnt & 3u) == 0)) {
        g_ui_dirty = 0;
        *((unsigned char *)ctrl + 0x20) = 1;
    }
}

int32_t rack_fx_key(void *brain, void *event)
{
    int kid   = *(int32_t *)((char *)event + 12);
    int flags = *(int32_t *)((char *)event + 16);
    int down  = (flags & KF_DOWN) != 0;
    int func  = g_func_held || ((flags & KF_FUNC) != 0);

    if (kid == KEY_FUNC) { g_func_held = (uint8_t)(down ? 1u : 0u); return 0; }

    if (kid == KEY_ARP) {
        if (flags & KF_REPEAT) return 1;
        if (down) {
            if (g_view >= 1u && g_view <= 3u) {
                if (func) g_ui_fx_ctrl.chain_flags ^= CHAIN_ORDER_DHALO_FIRST;
                else      g_ui_fx_ctrl.dh_flags    ^= DH_F_HOLD;
                g_ui_fx_ctrl.ctrl_seq++; g_ui_dirty = 1u;
                update_leds();
                return 1;
            }
            if (func) {
                if (has_sym((const void *)ma_mode_change)) {
                    ma_mode_change(&s_arp_ctx, g_arp_toggled ? -4 : 1);
                    g_arp_toggled ^= 1u;
                }
                g_ui_dirty = 1u;
                update_leds();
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
                    else              toggle_chromatic_kb(brain, event);
                }
                update_leds();
            }
            return 1;
        }
    }

    if (!down) return 0;
    if (flags & KF_REPEAT) return (g_view != 0 && (kid == KEY_SYN2 || kid == KEY_NO)) ? 1 : 0;

    if (kid == KEY_SYN2) {
        if (func) {
            g_ui_fx_global_bypass ^= 1u;
        } else if (g_view == 0u || g_view == 4u) {
            g_view = 1u; g_subpage = 0u;
        } else {
            g_view = (uint8_t)((g_view % 3u) + 1u);
            g_subpage = 0u;
        }
        g_ui_dirty = 1u;
        update_leds();
        return 1;
    }

    if (g_view == 0u) return 0;

    if (kid == KEY_NO) { g_view = 0u; g_ui_dirty = 1u; update_leds(); return 1; }
    if ((kid >= KEY_TRK && kid <= KEY_TEMPO) || (kid >= KEY_PAGE && kid <= KEY_LFO)) {
        g_view = 0u; g_ui_dirty = 1u; update_leds();
        return 0; /* auto-close & pass through directly to Digitakt */
    }
    if (g_view == 4u) return 0;

    if (kid == KEY_LEFT)  { g_view = (uint8_t)(g_view == 1u ? 3u : g_view - 1u); g_subpage = 0u; g_ui_dirty = 1u; return 1; }
    if (kid == KEY_RIGHT) { g_view = (uint8_t)((g_view % 3u) + 1u); g_subpage = 0u; g_ui_dirty = 1u; return 1; }
    if (kid == KEY_UP || kid == KEY_DOWN) { if (g_view >= 2u) { g_subpage ^= 1u; g_ui_dirty = 1u; } return 1; }

    if (g_view == 1u) {
        if (kid == KEY_TRIG1 || kid == KEY_PUSH_A) {
            g_ui_fx_ctrl.chain_flags ^= CHAIN_TFX_EN; g_ui_fx_ctrl.ctrl_seq++; g_ui_dirty = 1u; update_leds(); return 1;
        }
        if (kid == KEY_TRIG1 + 1 || kid == KEY_PUSH_A + 1) {
            if (g_ui_fx_ctrl.slot2_pedal_id != PED_OFF) {
                g_ui_fx_ctrl.chain_flags ^= CHAIN_DHALO_EN;
                if (g_ui_fx_ctrl.chain_flags & CHAIN_DHALO_EN) g_ui_fx_ctrl.dh_flags &= (uint8_t)~DH_F_BYPASS;
                else                                           g_ui_fx_ctrl.dh_flags |= DH_F_BYPASS;
                g_ui_fx_ctrl.ctrl_seq++; g_ui_dirty = 1u; update_leds();
            }
            return 1;
        }
        if (kid == KEY_TRIG1 + 2) { g_ui_fx_ctrl.chain_flags ^= CHAIN_ORDER_DHALO_FIRST; g_ui_fx_ctrl.ctrl_seq++; g_ui_dirty = 1u; return 1; }
        if (kid == KEY_TRIG1 + 3) { g_ui_fx_ctrl.dh_flags ^= DH_F_HOLD; g_ui_fx_ctrl.ctrl_seq++; g_ui_dirty = 1u; update_leds(); return 1; }
        if (kid == KEY_TRIG1 + 4) { g_ui_fx_global_bypass ^= 1u; g_ui_dirty = 1u; update_leds(); return 1; }
    }

    if (g_view == 2u && kid >= KEY_PUSH_A && kid <= KEY_PUSH_H) {
        int p = kid - KEY_PUSH_A;
        if (!g_subpage) {
            if (p <= 1) g_ui_fx_ctrl.tfx_ring[0] ^= 1u;
            else if (p <= 3) g_ui_fx_ctrl.tfx_eq[0] ^= 1u;
            else if (p <= 5) g_ui_fx_ctrl.tfx_fold[0] ^= 1u;
            else g_ui_fx_ctrl.tfx_crush[0] ^= 1u;
        } else {
            if (p == 0) g_ui_fx_ctrl.tfx_wave[0] ^= 1u;
            else if (p == 6) g_ui_fx_ctrl.chain_flags ^= CHAIN_TFX_LIM_EN;
            else if (p == 7) g_ui_fx_ctrl.chain_flags ^= CHAIN_TFX_EN;
        }
        g_ui_fx_ctrl.ctrl_seq++; g_ui_dirty = 1u;
        return 1;
    }

    if (g_view == 3u && !g_subpage && kid >= KEY_PUSH_A && kid <= KEY_PUSH_H) {
        uint8_t pid = g_ui_fx_ctrl.slot2_pedal_id;
        if (pid < PED_COUNT) {
            g_ui_fx_ctrl.dh_knob[kid - KEY_PUSH_A] = g_pedals[pid].kdef[kid - KEY_PUSH_A];
            g_ui_fx_ctrl.ctrl_seq++; g_ui_dirty = 1u;
            return 1;
        }
    }
    return 0;
}

int32_t rack_fx_enc(void *brain, void *event)
{
    int knob, raw, d;
    (void)brain;
    if (g_view == 0u) return 0;
    knob = *(int32_t *)((char *)event + 12);
    raw  = *(int32_t *)((char *)event + 16);
    if (knob < 1 || knob > 8) return 0;
    d = enc_step(knob, raw);
    if (d == 0) return 1;

    if (g_view == 4u) {
        if (knob == 1 && has_sym((const void *)ma_track_change)) ma_track_change(&s_arp_ctx, d);
        if (knob == 2 && has_sym((const void *)ma_mode_change))  ma_mode_change(&s_arp_ctx,  d);
        if (knob == 3 && has_sym((const void *)ma_rate_change))  ma_rate_change(&s_arp_ctx,  d);
        if (knob == 4 && has_sym((const void *)ma_oct_change))   ma_oct_change(&s_arp_ctx,   d);
    } else if (g_view == 1u) handle_rack_enc(knob, d);
    else if (g_view == 2u)   handle_tonefx_enc(knob, d);
    else if (g_view == 3u)   handle_pedal_enc(knob, d);
    g_ui_dirty = 1u;
    update_leds();
    return 1;
}

static int view_is_named(const void *view, const char *expected)
{
    void *const *vt = *(void *const *const *)view;
    const char *nm = ((const char *const *)vt[-1])[1];
    while (*expected && *nm == *expected) { nm++; expected++; }
    return !*expected && !*nm;
}

void rack_fx_draw(void *bmp, void *ctrl)
{
    if (ctrl) {
        void *end  = (uint8_t *)ctrl + 20;
        void *node = *(void *const *)((const uint8_t *)ctrl + 28);
        int kb = 0, n;
        for (n = 0; node != end && n < 24; n++, node = *(void *const *)node) {
            void *cand = *(void *const *)((const uint8_t *)node + 8);
            if (((const uint8_t *)cand)[21] && view_is_named(cand, "12KeyboardView")) { kb = 1; break; }
        }
        g_kb_open = (uint8_t)kb;
    }

    if (g_view == 0u) return;
    fw_fillrect(bmp, 0, 0, 127, 63, 0);
    if (g_view == 1u)      draw_view_rack(bmp);
    else if (g_view == 2u) draw_view_tonefx(bmp);
    else if (g_view == 3u) draw_view_pedal(bmp);
    else if (g_view == 4u) draw_view_midiarp(bmp);
}
