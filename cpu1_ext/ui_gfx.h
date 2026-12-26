/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Shared native Elektron OS drawing helpers for FX Rack, Tracks 9-16 SYN1/FLTR/AMP/MIX, and 16-step ARP. */
#ifndef CPU1_EXT_UI_GFX_H
#define CPU1_EXT_UI_GFX_H

#include <stdint.h>

enum ui_knob_style {
    KN_UNI       = 0,  /* 0x4005ffd4 standard P_BR=134 rotary knob */
    KN_ENV       = 1,  /* 0x400609ce bipolar Filter ENV knob */
    KN_OVER      = 2,  /* 0x4006003c Amp Overdrive knob */
    KN_SEND      = 3,  /* 0x400603e0 Amp FX/DEL Send dotted vertical bar */
    KN_PAN       = 4,  /* 0x400608ac Amp PAN bipolar knob w/ center tick */
    KN_VOL       = 5,  /* 0x40060392 Amp VOL solid vertical bar */
    KN_FTYPE     = 6,  /* 0x40060740 Filter Type icon sprite */
    KN_PAN_ALT   = 7,  /* 0x40060932 OS 1.54 bipolar alt sprite */
    KN_VSLIDE    = 8,  /* 0x40060ad2 OS 1.54 bipolar vertical slider */
    KN_CLOCK     = 9,  /* native clock/dial knob (TIME/rate/SPD) */
    KN_BIPOLAR   = 10, /* native bipolar -/+ circle w/ dotted center line */
    KN_TOGGLE    = 11, /* native horizontal rounded pill toggle switch */
    KN_METER_DOT = 12, /* native framed vertical dotted send bar */
    KN_METER_SOL = 13  /* native framed vertical solid level bar */
};

enum ui_curve2_mode {
    CRV2_ENV_DR   = 0, /* attack/decay-release envelope w/ dotted fill */
    CRV2_HP_LP    = 1, /* dual-slope HPF/LPF bandpass w/ dotted fill */
    CRV2_TILT_EQ  = 2, /* bipolar low/high tilt or shelf w/ 0dB line */
    CRV2_RESO_FLT = 3, /* filter cutoff + resonance peak w/ dotted fill */
    CRV2_WAVE     = 4  /* compact LFO/mod wave preview (p0=rate, p1=depth) */
};

struct ui_enc_state {
    int16_t  acc;
    uint16_t vel;      /* low byte: speed 0..255; high byte: fractional ramp phase 0..255 */
    uint8_t  idle;
    int8_t   dir;
};

void ui_px(void *bmp, int x, int y, int c);
void ui_line(void *bmp, int x0, int y0, int x1, int y1);
void ui_text_fit_center(void *bmp, int x_l, int x_r, int y, const char *s);
void ui_stock_sidebar_ex(void *bmp, const char *trk_lbl, const char *tag, int page_idx, int page_cnt, int val, int val_max, const void *icon);
void ui_stock_sidebar(void *bmp, const char *trk_lbl, const char *tag, int page_idx, int page_cnt, int vol_0_127, const void *icon);
void ui_hl_label(void *bmp, int idx);
void ui_stock_knob(void *bmp, int idx, const char *lbl, const char *val_txt, int v0_127, int style, int show_val, int locked);
void ui_stock_label(void *bmp, int idx, const char *lbl, const char *val_txt, int show_val, int locked);
void ui_stock_pill(void *bmp, int idx, const char *lbl, const char *val_txt, int active, int show_val, int locked);
void ui_knob_cell(void *bmp, int idx, const char *lbl, const char *txt, int num, int dial_v, int active, int show_val);
void ui_bar_h(void *bmp, int x, int y, int w, int h, int val, int max_v);
void ui_bar_v(void *bmp, int x, int y, int w, int h, int val, int max_v);
void ui_draw_oem_amp_adsr(void *bmp, int x0, int y0, int w, int h, int a, int d, int s, int r, int curve);
void ui_draw_oem_flt_adsr(void *bmp, int a, int d, int s, int r);
void ui_draw_oem_flt_curve(void *bmp, int ftype, int freq, int res);
void ui_draw_oem_bandpass(void *bmp, int col, int row, int hpf0_127, int lpf0_127);
void ui_draw_curve2_box(void *bmp, int col, int row, int p0_127, int p1_127, int mode);
void ui_draw_eq4_box(void *bmp, int col, int row, int p0_127, int p1_127, int p2_127, int p3_127);
void ui_draw_oem_dest_box(void *bmp, int idx, const char *grp, const char *nm, int locked);
void ui_draw_oem_lfo_wave(void *bmp, int wave, int sph, int mode, int spd, int dep);
void ui_header_vu(void *bmp, const char *title, int page_idx, int page_cnt, int cpu_pct, int vu_0_60, int fault, int byp);
void ui_header(void *bmp, const char *title, int page_idx, int page_cnt, int cpu_pct, int fault, int byp);
void ui_fx_header(void *bmp, const char *slot_lbl, const char *title, int page_idx, int page_cnt, int cpu_pct, int fault, int byp);
void ui_chain_node(void *bmp, int x0, int x1, int y0, int y1, const char *txt, int on, int selected, int parallel, int freeze, int ovl);
void ui_enc_tick(struct ui_enc_state *st, int count);
int  ui_enc_step(struct ui_enc_state *st, int raw, int pushed, int div, int accel);

#endif
