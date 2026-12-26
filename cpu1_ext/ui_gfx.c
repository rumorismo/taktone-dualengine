/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Native Digitakt OS 1.54 stock knob renderer + pixel-audited drawing kit (linked in cpu1_ext @ 0x43700000 -> 0 B top-RAM!).
 * Coordinate system on 128x64 OLED: x=0..127 (L->R), y=0 (bottom) .. y=63 (top). */
#pragma GCC optimize("Os", "no-tree-loop-distribute-patterns")
#include <stdint.h>
#include "digitakt-mk1/core3.h"
#include "ui_gfx.h"

/* Directly callable OS 1.54 pre-rendered 73-frame stock knob drawers (standard m68k C ABI) */
typedef void (*fw_knob_gfx_fn)(void *unused_functor, int32_t val_88,
                               void *bmp, int32_t x, int32_t y, int32_t flag);
#define FW_DRAW_KNOB_UNI(v88, bmp, x, y)   (((fw_knob_gfx_fn)0x4005ffd4u)(0, (v88), (bmp), (x), (y), 0))
#define FW_DRAW_KNOB_ENV(v88, bmp, x, y)   (((fw_knob_gfx_fn)0x400609ceu)(0, (v88), (bmp), (x), (y), 0))
#define FW_DRAW_KNOB_OVER(v88, bmp, x, y)  (((fw_knob_gfx_fn)0x4006003cu)(0, (v88), (bmp), (x), (y), 0))
#define FW_DRAW_KNOB_SEND(v88, bmp, x, y)  (((fw_knob_gfx_fn)0x400603e0u)(0, (v88), (bmp), (x), (y), 0))
#define FW_DRAW_KNOB_PAN(v88, bmp, x, y)   (((fw_knob_gfx_fn)0x400608acu)(0, (v88), (bmp), (x), (y), 0))
#define FW_DRAW_KNOB_VOL(v88, bmp, x, y)   (((fw_knob_gfx_fn)0x40060392u)(0, (v88), (bmp), (x), (y), 0))
#define FW_DRAW_KNOB_FTYPE(v88, bmp, x, y)   (((fw_knob_gfx_fn)0x40060740u)(0, (v88), (bmp), (x), (y), 0))
#define FW_DRAW_KNOB_PAN_ALT(v88, bmp, x, y) (((fw_knob_gfx_fn)0x40060932u)(0, (v88), (bmp), (x), (y), 0))
#define FW_DRAW_KNOB_VSLIDE(v88, bmp, x, y)  (((fw_knob_gfx_fn)0x40060ad2u)(0, (v88), (bmp), (x), (y), 0))

/* Directly callable OS 1.54 stock 2-col HPF/LPF bandpass box (0x40032200).
 * Verified ABI from disassembly: (0, bmp, col, row, hpf_q15, width_q15).
 * Touches x=20 when col==0, so draw BEFORE ui_stock_sidebar(). */
typedef void (*fw_draw_bandpass_fn)(void *unused_view, void *bmp,
                                    int32_t col, int32_t row,
                                    int32_t hpf_q15, int32_t width_q15);
#define FW_DRAW_BANDPASS(bmp, col, row, hpf_q15, width_q15) \
    (((fw_draw_bandpass_fn)0x40032200u)(0, (bmp), (col), (row), (hpf_q15), (width_q15)))

/* Directly callable OS 1.54 stock Filter ADSR (0x4003197e) & Filter Response Curve (0x40031ef6):
 * Both touch x=20, so draw BEFORE ui_stock_sidebar() so the x=21 border stays intact. */
typedef void (*fw_draw_flt_adsr_fn)(void *unused_view, void *bmp,
                                    int32_t col, int32_t row, int32_t mode,
                                    int32_t a88, int32_t d88, int32_t s88, int32_t r88);
#define FW_DRAW_FLT_ADSR(bmp, a88, d88, s88, r88) \
    (((fw_draw_flt_adsr_fn)0x4003197eu)(0, (bmp), 0, 0, 0, (a88), (d88), (s88), (r88)))

typedef void (*fw_draw_flt_curve_fn)(void *unused_view, void *bmp,
                                     int32_t col, int32_t row,
                                     int32_t freq88, int32_t reso88, int32_t ftype);
#define FW_DRAW_FLT_CURVE(bmp, f88, r88, ft) \
    (((fw_draw_flt_curve_fn)0x40031ef6u)(0, (bmp), 0, 1, (f88), (r88), (ft)))
/* Directly callable OS 1.54 stock LFO waveform renderer (0x4009700a):
 * Draws exact OEM waveform + phase dot + mode shading at x=20..72, y=6..24 (bottom cols 0..1). */
typedef void (*fw_draw_lfo_wave_fn)(void *unused_view, void *bmp,
                                    int32_t col, int32_t row,
                                    int32_t wave, int32_t sph, int32_t mode,
                                    int32_t spd, int32_t dep);
#define FW_DRAW_LFO_WAVE(bmp, w, sp, md, spd, dep) \
    (((fw_draw_lfo_wave_fn)0x4009700au)(0, (bmp), 0, 1, (w), (sp), (md), (spd), (dep)))

static int ui_char_w(uint8_t c)
{
    const int8_t *wtab = *(const int8_t *const *)((const uint8_t *)fw_font5 + 8);
    if (!wtab) return 3;
    return wtab[c] < 0 ? 3 : (int)wtab[c];
}

static int ui_str_w(const char *s, int n)
{
    int i, w;
    if (!s || n <= 0) return 0;
    w = n - 1;
    for (i = 0; i < n && s[i]; i++) w += ui_char_w((uint8_t)s[i]);
    if (i < n) return i > 0 ? (w - (n - i)) : 0;
    return w;
}

void ui_text_fit_center(void *bmp, int x_l, int x_r, int y, const char *s)
{
    char tmp[24];
    const char *p = s;
    int max_w = x_r - x_l + 1;
    int len = 0, w, n, tx;
    if (!s || max_w <= 0) return;
    while (s[len] && len < 23) len++;
    w = ui_str_w(p, len);
    if (w > max_w) {
        int i, j = 0, tw;
        for (i = 0; i < len && j < 23; i++) {
            if (s[i] != ' ') tmp[j++] = s[i];
        }
        tmp[j] = 0;
        tw = ui_str_w(tmp, j);
        if (tw < w) {
            p = tmp;
            len = j;
            w = tw;
        }
    }
    n = len;
    while (n > 0 && ui_str_w(p, n) > max_w) n--;
    if (n <= 0) return;
    w = ui_str_w(p, n);
    tx = x_l + (max_w - w) / 2;
    if (tx < 0) tx = 0;
    fw_textf(bmp, fw_font5, tx, y, n, "%s", p);
}

static int g_clamp(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

static void int_to_str(int v, char *buf)
{
    char d[12];
    int i = 0;
    char *o = buf;
    if (v < 0) { *o++ = '-'; v = -v; }
    do { d[i++] = (char)('0' + (v % 10)); v /= 10; } while (v);
    while (i) *o++ = d[--i];
    *o = 0;
}

void ui_px(void *bmp, int x, int y, int c)
{
    if (x < 0 || x > 127 || y < 0 || y > 63) return;
    fw_fillrect(bmp, x, y, x, y, c);
}

void ui_line(void *bmp, int x0, int y0, int x1, int y1)
{
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, sx = x0 < x1 ? 1 : -1;
    int dy = y1 > y0 ? y0 - y1 : y1 - y0, sy = y0 < y1 ? 1 : -1;
    int err = dx + dy, e2;
    for (;;) {
        ui_px(bmp, x0, y0, 1);
        if (x0 == x1 && y0 == y1) break;
        e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

/* Compact 3x5 digit font (3 bytes/glyph? packed as 5 3-bit rows -> 15 nibbles -> 5 bytes/digit? no, uint16_t = 20 B total!) */
static const uint16_t g_dig3x5[10] = {
    0x7B6Fu, /* 0: 111 101 101 101 111 */
    0x2C97u, /* 1: 010 110 010 010 111 */
    0x73E7u, /* 2: 111 001 111 100 111 */
    0x73CFu, /* 3: 111 001 111 001 111 */
    0x5BC9u, /* 4: 101 101 111 001 001 */
    0x79CFu, /* 5: 111 100 111 001 111 */
    0x79EFu, /* 6: 111 100 111 101 111 */
    0x7249u, /* 7: 111 001 010 010 010 */
    0x7BEFu, /* 8: 111 101 111 101 111 */
    0x7BCFu  /* 9: 111 101 111 001 111 */
};

static void ui_draw_dig2x(void *bmp, int x, int y, int d)
{
    uint16_t g = g_dig3x5[d % 10];
    int r, c;
    for (r = 0; r < 5; r++) {
        int py = y + (4 - r) * 2;
        for (c = 0; c < 3; c++) {
            if (g & (1u << ((4 - r) * 3 + (2 - c)))) {
                fw_fillrect(bmp, x + c * 2, py, x + c * 2 + 1, py + 1, 1);
            }
        }
    }
}

/* Unified 1 Elektron left sidebar (x = 0..21, vertical divider at x = 21):
 *   y=56..63: inverted track/slot pill (aligned with top ribbon!)
 *   y=30..53: framed box containing short tag (y=46) + 2x big trailing digit(s) (y=33..42)
 *   y=24..26: centered page dots (if page_cnt > 1)
 *   y= 9..21: centered ticked vertical bar (when val >= 0)
 *   y= 2.. 6: centered numeric value (0..val_max) */
void ui_stock_sidebar_ex(void *bmp, const char *trk_lbl, const char *tag,
                         int page_idx, int page_cnt, int val, int val_max, const void *icon)
{
    char nb[8];
    int dlen = 0, d0 = -1, d1 = -1;
    (void)icon;
    fw_fillrect(bmp, 0, 0, 21, 63, 0);
    fw_fillrect(bmp, 21, 0, 21, 63, 1);

    if (trk_lbl) {
        int i = 0;
        fw_fillrect(bmp, 0, 56, 20, 63, 0);
        ui_text_fit_center(bmp, 1, 19, 57, trk_lbl);
        fw_fillrect(bmp, 0, 56, 20, 63, -1);
        while (trk_lbl[i]) i++;
        if (i >= 1 && trk_lbl[i - 1] >= '0' && trk_lbl[i - 1] <= '9') {
            if (i >= 2 && trk_lbl[i - 2] >= '0' && trk_lbl[i - 2] <= '9') {
                d0 = trk_lbl[i - 2] - '0';
                d1 = trk_lbl[i - 1] - '0';
                dlen = 2;
            } else {
                d0 = trk_lbl[i - 1] - '0';
                dlen = 1;
            }
        }
    }

    fw_framerect(bmp, 2, 30, 18, 53, 1);
    if (dlen > 0) {
        if (tag) ui_text_fit_center(bmp, 3, 17, 46, tag);
        if (dlen == 1) {
            ui_draw_dig2x(bmp, 7, 33, d0);
        } else {
            ui_draw_dig2x(bmp, 3, 33, d0);
            ui_draw_dig2x(bmp, 11, 33, d1);
        }
    } else if (tag) {
        ui_text_fit_center(bmp, 3, 17, 39, tag);
    }

    if (page_cnt > 1) {
        int pc = page_cnt > 4 ? 4 : page_cnt;
        int span = pc * 4 - 1;
        int sx = (21 - span) / 2;
        int i;
        for (i = 0; i < pc; i++) {
            int dx = sx + i * 4;
            if (i + 1 == page_idx) fw_fillrect(bmp, dx, 24, dx + 2, 26, 1);
            else                   fw_framerect(bmp, dx, 24, dx + 2, 26, 1);
        }
    }

    if (val >= 0 && val_max > 0) {
        int cv = g_clamp(val, 0, val_max);
        int ty;
        int bx = 8, by0 = 9, by1 = 21, fh;
        fw_framerect(bmp, bx, by0, bx + 4, by1, 1);
        fh = (cv * (by1 - by0 - 2)) / val_max;
        if (fh > 0) fw_fillrect(bmp, bx + 1, by0 + 1, bx + 3, by0 + fh, 1);
        for (ty = by0; ty <= by1; ty += 3) {
            fw_fillrect(bmp, bx - 3, ty, bx - 2, ty, 1);
            fw_fillrect(bmp, bx + 6, ty, bx + 7, ty, 1);
        }
        int_to_str(cv, nb);
        ui_text_fit_center(bmp, 1, 19, 2, nb);
    }
}

void ui_stock_sidebar(void *bmp, const char *trk_lbl, const char *tag,
                      int page_idx, int page_cnt, int vol_0_127, const void *icon)
{
    ui_stock_sidebar_ex(bmp, trk_lbl, tag, page_idx, page_cnt, vol_0_127, 127, icon);
}

void ui_hl_label(void *bmp, int idx)
{
    int col, x, y_txt;
    if (idx < 0 || idx > 7) return;
    col   = idx & 3;
    x     = 24 + 26 * col;
    y_txt = (idx < 4) ? 27 : 0;
    fw_fillrect(bmp, x - 2, y_txt > 0 ? y_txt - 1 : 0, x + 20, y_txt + 6, -1);
}

/* 16-point clockwise unit vector table (Q5 scaled for radius 5 inside radius-7 circle) */
static const int8_t g_clk_dx[16] = { 0, 2, 4, 5, 5, 5, 4, 2, 0,-2,-4,-5,-5,-5,-4,-2 };
static const int8_t g_clk_dy[16] = { 5, 5, 4, 2, 0,-2,-4,-5,-5,-5,-4,-2, 0, 2, 4, 5 };

static void ui_circle(void *bmp, int cx, int cy, int r)
{
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        ui_px(bmp, cx + x, cy + y, 1);
        ui_px(bmp, cx + y, cy + x, 1);
        ui_px(bmp, cx - y, cy + x, 1);
        ui_px(bmp, cx - x, cy + y, 1);
        ui_px(bmp, cx - x, cy - y, 1);
        ui_px(bmp, cx - y, cy - x, 1);
        ui_px(bmp, cx + y, cy - x, 1);
        ui_px(bmp, cx + x, cy - y, 1);
        y++;
        if (err < 0) err += 2 * y + 1;
        else { x--; err += 2 * (y - x + 1); }
    }
}

static void ui_draw_clock_dial(void *bmp, int x, int y, int v0_127)
{
    int cx = x + 9, cy = y + 8;
    int idx = (g_clamp(v0_127, 0, 127) * 15 + 63) / 127;
    ui_circle(bmp, cx, cy, 7);
    ui_px(bmp, cx, cy + 6, 1);
    ui_px(bmp, cx + 6, cy, 1);
    ui_px(bmp, cx, cy - 6, 1);
    ui_px(bmp, cx - 6, cy, 1);
    ui_line(bmp, cx, cy, cx + g_clk_dx[idx], cy + g_clk_dy[idx]);
}

static void ui_draw_bipolar_dial(void *bmp, int x, int y, int v0_127)
{
    int cx = x + 9, cy = y + 8;
    int v = g_clamp(v0_127, 0, 127);
    /* Sweep -135 deg (idx 10) .. 0 deg (idx 0) .. +135 deg (idx 6) clockwise */
    int idx = (10 + (v * 12 + 63) / 127) & 15;
    int i;
    ui_circle(bmp, cx, cy, 7);
    for (i = cy - 5; i <= cy + 5; i += 2) ui_px(bmp, cx, i, 1);
    ui_line(bmp, cx, cy, cx + g_clk_dx[idx], cy + g_clk_dy[idx]);
    /* Tiny '-' bottom-left and '+' bottom-right markers inside 23px slot [x-2..x+20] */
    fw_fillrect(bmp, x - 1, y + 1, x + 1, y + 1, 1);
    fw_fillrect(bmp, x + 17, y + 1, x + 19, y + 1, 1);
    ui_px(bmp, x + 18, y, 1);
    ui_px(bmp, x + 18, y + 2, 1);
}

static void ui_draw_toggle_pill(void *bmp, int x, int y, int on)
{
    int x0 = x, x1 = x + 18, y0 = y + 4, y1 = y + 12;
    fw_fillrect(bmp, x0 + 1, y0, x1 - 1, y0, 1);
    fw_fillrect(bmp, x0 + 1, y1, x1 - 1, y1, 1);
    fw_fillrect(bmp, x0, y0 + 1, x0, y1 - 1, 1);
    fw_fillrect(bmp, x1, y0 + 1, x1, y1 - 1, 1);
    if (on) {
        fw_fillrect(bmp, x0 + 10, y0 + 2, x1 - 2, y1 - 2, 1);
        ui_px(bmp, x0 + 13, y0 + 4, 0);
        ui_px(bmp, x0 + 5, y0 + 4, 1);
    } else {
        fw_fillrect(bmp, x0 + 2, y0 + 2, x0 + 8, y1 - 2, 1);
        ui_px(bmp, x0 + 5, y0 + 4, 0);
        ui_px(bmp, x0 + 13, y0 + 4, 1);
    }
}

static void ui_draw_meter_bar(void *bmp, int x, int y, int v0_127, int dotted)
{
    int bx0 = x + 6, bx1 = x + 12, by0 = y + 1, by1 = y + 15;
    int inner_h = by1 - by0 - 1; /* 13 px */
    int fill = (g_clamp(v0_127, 0, 127) * inner_h) / 127;
    fw_framerect(bmp, bx0, by0, bx1, by1, 1);
    if (fill <= 0) return;
    if (dotted) {
        int yy;
        for (yy = by0 + 1; yy <= by0 + fill && yy < by1; yy += 2) {
            ui_px(bmp, bx0 + 2, yy, 1);
            ui_px(bmp, bx0 + 4, yy, 1);
        }
    } else {
        fw_fillrect(bmp, bx0 + 1, by0 + 1, bx1 - 1, by0 + fill, 1);
    }
}

/* Exact OS 1.54 ParameterPageView 2x4 knob grid (x = 24,50,76,102; y_gfx = 34/7; y_txt = 27/0) */
void ui_stock_knob(void *bmp, int idx, const char *lbl, const char *val_txt,
                   int v0_127, int style, int show_val, int locked)
{
    int col   = idx & 3;
    int x     = 24 + 26 * col;
    int y_gfx = (idx < 4) ? 34 : 7;
    int y_txt = (idx < 4) ? 27 : 0;
    int v     = g_clamp(v0_127, 0, 127);
    int32_t v88 = (int32_t)v << 8;

    switch (style) {
    case KN_ENV:       FW_DRAW_KNOB_ENV(v88, bmp, x, y_gfx);     break;
    case KN_OVER:      FW_DRAW_KNOB_OVER(v88, bmp, x, y_gfx);    break;
    case KN_SEND:      FW_DRAW_KNOB_SEND(v88, bmp, x, y_gfx);    break;
    case KN_PAN:       FW_DRAW_KNOB_PAN(v88, bmp, x, y_gfx);     break;
    case KN_VOL:       FW_DRAW_KNOB_VOL(v88, bmp, x, y_gfx);     break;
    case KN_FTYPE:     FW_DRAW_KNOB_FTYPE(v88, bmp, x, y_gfx);   break;
    case KN_PAN_ALT:   FW_DRAW_KNOB_PAN_ALT(v88, bmp, x, y_gfx); break;
    case KN_VSLIDE:    FW_DRAW_KNOB_VSLIDE(v88, bmp, x, y_gfx);  break;
    case KN_CLOCK:     ui_draw_clock_dial(bmp, x, y_gfx, v);     break;
    case KN_BIPOLAR:   ui_draw_bipolar_dial(bmp, x, y_gfx, v);   break;
    case KN_TOGGLE:    ui_draw_toggle_pill(bmp, x, y_gfx, v >= 64); break;
    case KN_METER_DOT: ui_draw_meter_bar(bmp, x, y_gfx, v, 1);   break;
    case KN_METER_SOL: ui_draw_meter_bar(bmp, x, y_gfx, v, 0);   break;
    default:           FW_DRAW_KNOB_UNI(v88, bmp, x, y_gfx);     break;
    }

    if (show_val && val_txt) {
        ui_text_fit_center(bmp, x - 2, x + 20, y_txt, val_txt);
    } else if (lbl) {
        ui_text_fit_center(bmp, x - 2, x + 20, y_txt, lbl);
    }

    if (locked) {
        /* 23 px wide (col 0 = 22..44) clears sidebar divider at x=21 & inverts knob + label cleanly */
        int y_lo = y_txt > 0 ? y_txt - 1 : 0;
        fw_fillrect(bmp, x - 2, y_lo, x + 20, y_txt + 24, -1);
    }
}

void ui_stock_label(void *bmp, int idx, const char *lbl, const char *val_txt, int show_val, int locked)
{
    int col   = idx & 3;
    int x     = 24 + 26 * col;
    int y_txt = (idx < 4) ? 27 : 0;
    const char *t = (show_val && val_txt) ? val_txt : lbl;
    if (t) ui_text_fit_center(bmp, x - 2, x + 20, y_txt, t);
    if (locked) fw_fillrect(bmp, x - 2, y_txt > 0 ? y_txt - 1 : 0, x + 20, y_txt + 6, -1);
}

/* Compact 1-col mode/enum pill box clearing x=21 sidebar divider (x0=23..x1=45 for col 0) */
void ui_stock_pill(void *bmp, int idx, const char *lbl, const char *val_txt,
                   int active, int show_val, int locked)
{
    int col   = idx & 3;
    int x     = 24 + 26 * col;
    int y_gfx = (idx < 4) ? 34 : 7;
    int y_txt = (idx < 4) ? 27 : 0;
    fw_fillrect(bmp, x - 1, y_gfx + 2, x + 21, y_gfx + 14, 0);
    fw_framerect(bmp, x - 1, y_gfx + 2, x + 21, y_gfx + 14, 1);
    if (val_txt) ui_text_fit_center(bmp, x + 1, x + 19, y_gfx + 6, val_txt);
    if (active) fw_fillrect(bmp, x, y_gfx + 3, x + 20, y_gfx + 13, -1);
    if (lbl) ui_text_fit_center(bmp, x - 2, x + 20, y_txt, lbl);
    if (show_val && lbl) {
        int y_lo = y_txt > 0 ? y_txt - 1 : 0;
        fw_fillrect(bmp, x - 2, y_lo, x + 20, y_txt + 6, -1);
    }
    if (locked) {
        int y_lo = y_txt > 0 ? y_txt - 1 : 0;
        fw_fillrect(bmp, x - 2, y_lo, x + 20, y_txt + 22, -1);
    }
}

/* Legacy 2x4 knob grid (kept for test_ui_boxes_and_enc.py & transition until fx_ui_ext migrates) */
void ui_knob_cell(void *bmp, int idx, const char *lbl, const char *txt, int num, int dial_v, int active, int show_val)
{
    int col = idx & 3;
    int x   = 7 + 31 * col;          /* 7, 38, 69, 100 -> cx = 16, 47, 78, 109 */
    int y_g = (idx < 4) ? 34 : 7;
    int y_t = (idx < 4) ? 27 : 0;
    char nb[12];
    const char *val = txt;
    if (!val) { int_to_str(num, nb); val = nb; }

    if (dial_v >= 0) {
        FW_DRAW_KNOB_UNI((int32_t)g_clamp(dial_v, 0, 127) << 8, bmp, x, y_g);
        ui_text_fit_center(bmp, x - 5, x + 23, y_t, show_val ? val : lbl);
        if (active && show_val) {
            fw_fillrect(bmp, x - 3, y_t > 0 ? y_t - 1 : 0, x + 21, y_t > 0 ? y_t + 5 : 5, -1);
        }
    } else {
        /* Wide 27 px mode/toggle box (25 px inner) so 4-char mode names like ROOM/SHIM/STRC never clip */
        fw_framerect(bmp, x - 4, y_g + 2, x + 22, y_g + 15, 1);
        ui_text_fit_center(bmp, x - 2, x + 20, y_g + 6, val);
        if (active) fw_fillrect(bmp, x - 3, y_g + 3, x + 21, y_g + 14, -1);
        ui_text_fit_center(bmp, x - 5, x + 23, y_t, lbl);
    }
}

void ui_bar_h(void *bmp, int x, int y, int w, int h, int val, int max_v)
{
    int fill;
    fw_framerect(bmp, x, y, x + w - 1, y + h - 1, 1);
    if (max_v <= 0 || val <= 0) return;
    fill = (val * (w - 2)) / max_v;
    if (fill > w - 2) fill = w - 2;
    if (fill > 0) fw_fillrect(bmp, x + 1, y + 1, x + fill, y + h - 2, 1);
}

void ui_bar_v(void *bmp, int x, int y, int w, int h, int val, int max_v)
{
    int fill;
    fw_framerect(bmp, x, y, x + w - 1, y + h - 1, 1);
    if (max_v <= 0 || val <= 0) return;
    fill = (val * (h - 2)) / max_v;
    if (fill > h - 2) fill = h - 2;
    if (fill > 0) fw_fillrect(bmp, x + 1, y + 1, x + w - 2, y + fill, 1);
}

/* Native Digitakt / AMP+ curve shaper (0=STK, 1=LIN, 2=EXP, 3=LOG, 4=PNCH) */
static int crv_shape_q7(int curve, int t0_127, int is_atk)
{
    int p = g_clamp(t0_127, 0, 127);
    int q = 127 - p;
    if (is_atk) {
        if (curve == 2) return (p * p) / 127;                         /* EXP */
        if (curve == 3) return 127 - (q * q) / 127;                   /* LOG */
        if (curve == 4) { int q2 = (q * q) / 127; return 127 - (q2 * q2) / 127; } /* PNCH */
        return p;                                                     /* STK / LIN */
    }
    if (curve == 0) return (q * q) / 127;                             /* STK */
    if (curve == 2) { int q2 = (q * q) / 127; return (q2 * q2) / 127; } /* EXP */
    if (curve == 3) return 127 - (p * p) / 127;                       /* LOG */
    if (curve == 4) { int p2 = (p * p) / 127; return 127 - (p2 * p2) / 127; } /* PNCH */
    return q;                                                         /* LIN */
}

static void ui_oem_node(void *bmp, int x, int y)
{
    fw_fillrect(bmp, x - 1, y - 1, x + 1, y + 1, 1);
    ui_px(bmp, x, y, 0);
}

/* OEM Digitakt OS 1.54 AmpPageView-style ADSR graphic (no circular knobs on top row):
 *   - Spans top row x=24..123, y=35..51 above ATK/DEC/SUS/REL labels
 *   - Vertical drop guides at breakpoint boundaries (matches 0x40037188..0x400371b0)
 *   - Iconic 3x3 hollow square Elektron vertex handles (matches 0x400371b6..0x40037238) */
void ui_draw_oem_amp_adsr(void *bmp, int x0, int y0, int w, int h, int a, int d, int s, int r, int curve)
{
    int wa, wd, ws, wr, xa, xd, xs, xr, i, ytop, sus_y, xend, py;
    if (w < 24 || h < 8) return;
    xend = x0 + w - 1;
    ytop = y0 + h;
    wa = (g_clamp(a, 0, 127) * 26 + 63) / 127;
    wd = (g_clamp(d, 0, 127) * 26 + 63) / 127;
    wr = (g_clamp(r, 0, 127) * 26 + 63) / 127;
    ws = 18;
    xa = x0 + wa;
    xd = xa + wd;
    xs = xd + ws;
    xr = xs + wr;
    if (xr > xend) xr = xend;
    sus_y = y0 + (g_clamp(s, 0, 127) * h + 63) / 127;

    /* Baseline tail from release end to right edge */
    fw_fillrect(bmp, xr, y0, xend, y0, 1);

    /* Attack */
    if (wa <= 0) {
        fw_fillrect(bmp, x0, y0, x0, ytop, 1);
    } else {
        py = y0;
        for (i = 1; i <= wa; i++) {
            int t = (i * 127) / wa;
            int y = y0 + (crv_shape_q7(curve, t, 1) * h) / 127;
            ui_line(bmp, x0 + i - 1, py, x0 + i, y);
            py = y;
        }
    }
    /* Decay */
    if (wd <= 0) {
        fw_fillrect(bmp, xa, sus_y, xa, ytop, 1);
    } else {
        py = ytop;
        for (i = 1; i <= wd; i++) {
            int t = (i * 127) / wd;
            int sh = crv_shape_q7(curve, t, 0);
            int y = sus_y + (((ytop - sus_y) * sh) / 127);
            ui_line(bmp, xa + i - 1, py, xa + i, y);
            py = y;
        }
    }
    /* Sustain plateau */
    fw_fillrect(bmp, xd, sus_y, xs, sus_y, 1);
    /* Release */
    if (xr > xs) {
        int rw = xr - xs;
        py = sus_y;
        for (i = 1; i <= rw; i++) {
            int t = (i * 127) / rw;
            int sh = crv_shape_q7(curve, t, 0);
            int y = y0 + (((sus_y - y0) * sh) / 127);
            ui_line(bmp, xs + i - 1, py, xs + i, y);
            py = y;
        }
    } else if (sus_y > y0) {
        fw_fillrect(bmp, xs, y0, xs, sus_y, 1);
    }

    /* OEM vertical drop guides at A/D/S breakpoints (dotted for readability) */
    for (i = y0 + 2; i < ytop; i += 2) ui_px(bmp, xa, i, 1);
    for (i = y0 + 2; i < sus_y; i += 2) { ui_px(bmp, xd, i, 1); ui_px(bmp, xs, i, 1); }

    /* OEM 3x3 hollow square vertex handles */
    ui_oem_node(bmp, x0, y0);
    ui_oem_node(bmp, xa, ytop);
    ui_oem_node(bmp, xd, sus_y);
    ui_oem_node(bmp, xs, sus_y);
}

void ui_draw_oem_flt_adsr(void *bmp, int a, int d, int s, int r)
{
    FW_DRAW_FLT_ADSR(bmp,
                     (int32_t)g_clamp(a, 0, 127) << 8,
                     (int32_t)g_clamp(d, 0, 127) << 8,
                     (int32_t)g_clamp(s, 0, 127) << 8,
                     (int32_t)g_clamp(r, 0, 127) << 8);
}

void ui_draw_oem_bandpass(void *bmp, int col, int row, int hpf0_127, int lpf0_127)
{
    int hpf = g_clamp(hpf0_127, 0, 127);
    int lpf = g_clamp(lpf0_127, hpf, 127);
    int32_t hpf_q15 = (hpf * 32767) / 127;
    int32_t wid_q15 = ((lpf - hpf) * 32767) / 127;
    FW_DRAW_BANDPASS(bmp, g_clamp(col, 0, 2), row ? 1 : 0, hpf_q15, wid_q15);
}

static void ui_dither_under(void *bmp, int x, int y0, int y_top, int y1)
{
    int yy;
    int yt = y_top < y1 ? y_top : y1;
    for (yy = y0; yy <= yt; yy++) {
        if (((x + yy) & 1) == 0) ui_px(bmp, x, yy, 1);
    }
}

/* Native 2-column framed curve / envelope / bandpass / mod visualization box:
 *   x = 23 + 26*col .. 71 + 26*col (49 px wide, clears x=21 sidebar divider with 1px gap!)
 *   y = 34..50 (row=0) or 7..23 (row=1) */
void ui_draw_curve2_box(void *bmp, int col, int row, int p0_127, int p1_127, int mode)
{
    int c  = g_clamp(col, 0, 2);
    int x0 = 23 + 26 * c;
    int x1 = x0 + 48;
    int y0 = row ? 7 : 34;
    int y1 = y0 + 16;
    int ix0 = x0 + 1, ix1 = x1 - 1, iy0 = y0 + 1, iy1 = y1 - 1;
    int iw = ix1 - ix0;   /* 46 px */
    int ih = iy1 - iy0;   /* 14 px */
    int p0 = g_clamp(p0_127, 0, 127);
    int p1 = g_clamp(p1_127, 0, 127);
    int x, py;

    fw_fillrect(bmp, x0, y0, x1, y1, 0);
    fw_framerect(bmp, x0, y0, x1, y1, 1);

    if (mode == CRV2_HP_LP) {
        int lo = p0, hi = p1 < lo ? lo : p1;
        int xa = ix0 + 4 + (lo * (iw - 10)) / 127;
        int xb = ix0 + 6 + (hi * (iw - 10)) / 127;
        int xal = xa - 5 < ix0 ? ix0 : xa - 5;
        int xbr = xb + 5 > ix1 ? ix1 : xb + 5;
        int yp = iy1 - 2;
        if (xb < xa) xb = xa;
        /* Sloped HPF ramp + dotted fill under slope */
        for (x = xal; x <= xa; x++) {
            int y = (xa > xal) ? (iy0 + ((yp - iy0) * (x - xal)) / (xa - xal)) : yp;
            ui_dither_under(bmp, x, iy0, y - 1, yp);
            ui_px(bmp, x, y, 1);
        }
        /* Flat passband plateau */
        if (xb > xa) fw_fillrect(bmp, xa, yp, xb, yp, 1);
        /* Vertical dotted drop guides at corner frequencies */
        for (x = iy0; x < yp; x += 2) { ui_px(bmp, xa, x, 1); ui_px(bmp, xb, x, 1); }
        /* Sloped LPF ramp + dotted fill under slope */
        for (x = xb; x <= xbr; x++) {
            int y = (xbr > xb) ? (yp - ((yp - iy0) * (x - xb)) / (xbr - xb)) : yp;
            ui_dither_under(bmp, x, iy0, y - 1, yp);
            ui_px(bmp, x, y, 1);
        }
    } else if (mode == CRV2_ENV_DR) {
        /* p0 = attack/pre-delay (0..127), p1 = decay/length (0..127) */
        int xa = ix0 + 1 + (p0 * (iw / 3)) / 127;
        int xd = xa + 4 + (p1 * (iw - (xa - ix0) - 5)) / 127;
        int yp = iy1 - 2;
        if (xd > ix1) xd = ix1;
        py = iy0;
        for (x = ix0; x <= xa; x++) {
            int y = (xa > ix0) ? (iy0 + ((yp - iy0) * (x - ix0)) / (xa - ix0)) : yp;
            ui_dither_under(bmp, x, iy0, y - 1, yp);
            ui_line(bmp, x > ix0 ? x - 1 : x, py, x, y);
            py = y;
        }
        py = yp;
        for (x = xa + 1; x <= xd; x++) {
            int q = xd > xa ? ((xd - x) * 127) / (xd - xa) : 0;
            int sh = (q * q) / 127;
            int y = iy0 + ((yp - iy0) * sh) / 127;
            ui_dither_under(bmp, x, iy0, y - 1, yp);
            ui_line(bmp, x - 1, py, x, y);
            py = y;
        }
        ui_oem_node(bmp, xa, yp);
    } else if (mode == CRV2_TILT_EQ) {
        /* Bipolar low (p0) / high (p1) tilt shelf with center dashed 0 dB line */
        int ymid = iy0 + ih / 2;
        int ylo = ymid + ((p0 - 64) * (ih / 2 - 1)) / 64;
        int yhi = ymid + ((p1 - 64) * (ih / 2 - 1)) / 64;
        for (x = ix0; x <= ix1; x += 2) ui_px(bmp, x, ymid, 1);
        py = ylo;
        for (x = ix0; x <= ix1; x++) {
            int t = x - ix0;
            int y;
            if (t < iw / 3)      y = ylo;
            else if (t > (iw * 2) / 3) y = yhi;
            else                 y = ylo + ((yhi - ylo) * (t - iw / 3)) / ((iw * 2) / 3 - iw / 3);
            if (y > ymid)      ui_dither_under(bmp, x, ymid + 1, y - 1, iy1);
            else if (y < ymid) ui_dither_under(bmp, x, y + 1, ymid - 1, iy1);
            ui_line(bmp, x > ix0 ? x - 1 : x, py, x, y);
            py = y;
        }
    } else if (mode == CRV2_RESO_FLT) {
        /* Cutoff p0 + resonance bump p1 with dotted fill */
        int xc = ix0 + 3 + (p0 * (iw - 8)) / 127;
        int ypass = iy0 + ih / 2;
        int ypk = ypass + (p1 * (ih / 2 - 1)) / 127;
        py = ypass;
        for (x = ix0; x <= ix1; x++) {
            int y;
            if (x < xc - 5)      y = ypass;
            else if (x <= xc)    y = ypass + ((ypk - ypass) * (x - (xc - 5))) / 5;
            else if (x <= xc + 7) y = ypk - ((ypk - iy0) * (x - xc)) / 7;
            else                 y = iy0;
            if (y > iy0) ui_dither_under(bmp, x, iy0, y - 1, iy1);
            ui_line(bmp, x > ix0 ? x - 1 : x, py, x, y);
            py = y;
        }
    } else {
        /* CRV2_WAVE: compact triangle/sine-like mod wave preview (p0=rate, p1=depth) */
        int ymid = iy0 + ih / 2;
        int amp = (p1 * (ih / 2 - 1)) / 127;
        int cyc = 1 + (p0 * 3) / 127; /* 1..4 cycles across box */
        int span = iw / cyc;
        if (span < 4) span = 4;
        for (x = ix0; x <= ix1; x += 2) ui_px(bmp, x, ymid, 1);
        py = ymid;
        for (x = ix0; x <= ix1; x++) {
            int ph = ((x - ix0) % span) * 16 / span; /* 0..15 */
            int s = (ph < 4) ? ph : (ph < 12 ? 8 - ph : ph - 16); /* -4..+4 */
            int y = ymid + (s * amp) / 4;
            ui_line(bmp, x > ix0 ? x - 1 : x, py, x, y);
            py = y;
        }
    }
}

/* Compact 2-column 4-band EQ curve box (e.g. G-EQ LOW/LMG/HMG/HIGH) clearing x=21 */
void ui_draw_eq4_box(void *bmp, int col, int row, int p0_127, int p1_127, int p2_127, int p3_127)
{
    int c  = g_clamp(col, 0, 2);
    int x0 = 23 + 26 * c;
    int x1 = x0 + 48;
    int y0 = row ? 7 : 34;
    int y1 = y0 + 16;
    int ymid = y0 + 8;
    int bx[4], by[4], i, x;
    int vals[4];
    vals[0] = g_clamp(p0_127, 0, 127);
    vals[1] = g_clamp(p1_127, 0, 127);
    vals[2] = g_clamp(p2_127, 0, 127);
    vals[3] = g_clamp(p3_127, 0, 127);
    fw_fillrect(bmp, x0, y0, x1, y1, 0);
    fw_framerect(bmp, x0, y0, x1, y1, 1);
    for (x = x0 + 1; x < x1; x += 2) ui_px(bmp, x, ymid, 1);
    for (i = 0; i < 4; i++) {
        bx[i] = x0 + 6 + i * 12;
        by[i] = ymid + ((vals[i] - 64) * 6) / 64;
    }
    ui_line(bmp, x0 + 1, by[0], bx[0], by[0]);
    for (i = 0; i < 3; i++) ui_line(bmp, bx[i], by[i], bx[i + 1], by[i + 1]);
    ui_line(bmp, bx[3], by[3], x1 - 1, by[3]);
    for (i = 0; i < 4; i++) ui_oem_node(bmp, bx[i], by[i]);
}

void ui_draw_oem_flt_curve(void *bmp, int ftype, int freq, int res)
{
    int re = g_clamp(res, 0, 127);
    int ftype_oem, reso_oem;
    if (ftype == 0)      { ftype_oem = 1; reso_oem = re; }
    else if (ftype == 1) { ftype_oem = 5; reso_oem = 64 + (re >> 1); }
    else if (ftype == 2) { ftype_oem = 2; reso_oem = re; }
    else                 { ftype_oem = 4; reso_oem = 63 - (re >> 1); }
    FW_DRAW_FLT_CURVE(bmp,
                      (int32_t)g_clamp(freq, 0, 127) << 8,
                      (int32_t)reso_oem << 8,
                      ftype_oem);
}

/* Widened OEM-style enum / LFO DEST box (x-1..x+21 = 23 px outer, 21 px inner, 19 px padded text) */
void ui_draw_oem_dest_box(void *bmp, int idx, const char *grp, const char *nm, int locked)
{
    int col   = idx & 3;
    int x     = 24 + 26 * col;
    int y_gfx = (idx < 4) ? 34 : 7;
    fw_fillrect(bmp, x - 1, y_gfx, x + 21, y_gfx + 16, 0);
    fw_framerect(bmp, x - 1, y_gfx, x + 21, y_gfx + 16, 1);
    if (grp) ui_text_fit_center(bmp, x + 1, x + 19, y_gfx + 10, grp);
    if (nm)  ui_text_fit_center(bmp, x + 1, x + 19, y_gfx + 2, nm);
    if (locked) fw_fillrect(bmp, x - 1, y_gfx, x + 21, y_gfx + 16, -1);
}

void ui_draw_oem_lfo_wave(void *bmp, int wave, int sph, int mode, int spd, int dep)
{
    FW_DRAW_LFO_WAVE(bmp, g_clamp(wave, 0, 6), g_clamp(sph, 0, 127),
                     g_clamp(mode, 0, 4), g_clamp(spd, 0, 127), g_clamp(dep, 0, 127));
}

/* Sidebar-safe Elektron FX header (x=22..127, y=54..63; NEVER touches sidebar x=0..21!).
 * Matches stock Delay screen: inverted slot pill + title + framed CPU bar + inverted right badge. */
void ui_fx_header(void *bmp, const char *slot_lbl, const char *title,
                  int page_idx, int page_cnt, int cpu_pct, int fault, int byp)
{
    int tx = 24, tw = 0, bx0, bw, bar_l, bar_r;
    char badge[12];
    int blen = 0;

    fw_fillrect(bmp, 22, 54, 127, 63, 0);
    fw_fillrect(bmp, 22, 54, 127, 54, 1);

    if (slot_lbl && slot_lbl[0]) {
        int slen = 0, sw;
        while (slot_lbl[slen] && slen < 6) slen++;
        sw = ui_str_w(slot_lbl, slen);
        fw_fillrect(bmp, tx, 56, tx + sw + 3, 62, 0);
        fw_textf(bmp, fw_font5, tx + 2, 57, slen, "%s", slot_lbl);
        fw_fillrect(bmp, tx, 56, tx + sw + 3, 62, -1);
        tx += sw + 6;
    }

    if (page_cnt <= 0 && cpu_pct < 0 && !fault && !byp) {
        if (title && title[0]) {
            int tlen = 0;
            while (title[tlen] && tlen < 24) tlen++;
            while (tlen > 0 && tx + ui_str_w(title, tlen) > 125) tlen--;
            if (tlen > 0) fw_textf(bmp, fw_font5, tx, 57, tlen, "%s", title);
        }
        return;
    }

    if (fault) {
        badge[0]='F'; badge[1]='A'; badge[2]='U'; badge[3]='L'; badge[4]='T'; badge[5]=0; blen=5;
    } else if (byp) {
        badge[0]='B'; badge[1]='Y'; badge[2]='P'; badge[3]=0; blen=3;
    } else {
        badge[0] = (char)('0' + g_clamp(page_idx, 0, 9));
        badge[1] = '/';
        badge[2] = (char)('0' + g_clamp(page_cnt, 0, 9));
        badge[3] = 0;
        blen = 3;
    }
    bw = ui_str_w(badge, blen);
    bx0 = 127 - (bw + 4);
    if (bx0 < 90) bx0 = 90;
    fw_fillrect(bmp, bx0, 56, 126, 62, 0);
    fw_textf(bmp, fw_font5, bx0 + 2, 57, blen, "%s", badge);
    fw_fillrect(bmp, bx0, 56, 126, 62, -1);

    if (title && title[0]) {
        int tlen = 0;
        while (title[tlen] && tlen < 16) tlen++;
        while (tlen > 0 && tx + ui_str_w(title, tlen) > bx0 - 3) tlen--;
        if (tlen > 0) {
            fw_textf(bmp, fw_font5, tx, 57, tlen, "%s", title);
            tw = ui_str_w(title, tlen);
            tx += tw + 3;
        }
    }

    bar_l = tx;
    bar_r = bx0 - 3;
    if (cpu_pct >= 0 && bar_r - bar_l >= 10) {
        ui_bar_h(bmp, bar_l, 56, bar_r - bar_l + 1, 7, g_clamp(cpu_pct, 0, 100), 100);
    }
}

/* Crisp 8 px top header bar (y = 56..63, text y = 57) with optional single mono VU bar */
void ui_header_vu(void *bmp, const char *title, int page_idx, int page_cnt,
                  int cpu_pct, int vu_0_60, int fault, int byp)
{
    int c = cpu_pct > 99 ? 99 : cpu_pct;
    fw_fillrect(bmp, 0, 56, 127, 63, 0);
    if (page_cnt <= 0 && vu_0_60 < 0 && cpu_pct < 0 && !fault && !byp) {
        fw_textf(bmp, fw_font5, 2, 57, 122, "%s", title);
        fw_fillrect(bmp, 0, 56, 127, 63, -1);
        return;
    }
    if (page_cnt > 0) fw_textf(bmp, fw_font5, 2, 57, 72, "%s %d/%d", title, page_idx, page_cnt);
    else              fw_textf(bmp, fw_font5, 2, 57, 72, "%s", title);
    if (vu_0_60 >= 0) {
        ui_bar_h(bmp, 76, 57, 23, 5, g_clamp(vu_0_60, 0, 60), 60);
    }
    if (fault)     fw_textf(bmp, fw_font5, 107, 57, 32, "FAULT");
    else if (byp)  fw_textf(bmp, fw_font5, 115, 57, 24, "BYP");
    else           fw_textf(bmp, fw_font5, c >= 10 ? 105 : 109, 57, 32, "C2:%d%%", c);
    fw_fillrect(bmp, 0, 56, 127, 63, -1);
}

void ui_header(void *bmp, const char *title, int page_idx, int page_cnt, int cpu_pct, int fault, int byp)
{
    ui_header_vu(bmp, title, page_idx, page_cnt, cpu_pct, -1, fault, byp);
}

/* Visual 4-slot FX Rack node (taller y0..y1 supported; freeze dot separated above top border):
 *   ON  = solid inverted white pill
 *   BYP = hollow dashed box (no slash across text -> 100% legible!)
 *   SEL = crisp 1 px underline bar at y0-2
 *   PAR = dashed parallel bypass rail at y0-5 (ticks up to y0-4)
 *   FRZ = 3x1 dot at y1+2, centered, completely clear of selection underline */
void ui_chain_node(void *bmp, int x0, int x1, int y0, int y1, const char *txt,
                   int on, int selected, int parallel, int freeze, int ovl)
{
    int ty = y0 + ((y1 - y0 - 5) >> 1);
    int xm = (x0 + x1) >> 1;
    fw_framerect(bmp, x0, y0, x1, y1, 1);
    ui_text_fit_center(bmp, x0 + 2, ovl ? x1 - 6 : x1 - 2, ty, txt);
    if (ovl) {
        fw_textf(bmp, fw_font5, x1 - 4, ty, 1, "!");
    }
    if (on) {
        fw_fillrect(bmp, x0 + 1, y0 + 1, x1 - 1, y1 - 1, -1);
    } else {
        fw_fillrect(bmp, xm - 4, y0, xm - 2, y0, 0);
        fw_fillrect(bmp, xm + 2, y0, xm + 4, y0, 0);
        fw_fillrect(bmp, xm - 4, y1, xm - 2, y1, 0);
        fw_fillrect(bmp, xm + 2, y1, xm + 4, y1, 0);
    }
    if (selected) {
        fw_fillrect(bmp, x0 + 3, y0 - 2, x1 - 3, y0 - 2, 1);
    }
    if (parallel) {
        int yr = y0 - 5, rx;
        if (yr >= 33) {
            for (rx = x0 - 1; rx <= x1 + 1; rx += 2) ui_px(bmp, rx, yr, 1);
            ui_px(bmp, x0 - 1, yr + 1, 1);
            ui_px(bmp, x1 + 1, yr + 1, 1);
        }
    }
    if (freeze) {
        fw_fillrect(bmp, xm - 1, y1 + 2, xm + 1, y1 + 2, 1);
    }
}

/* Time-decayed turn-velocity decay (~37.5% per 33 ms tick, clears after ~400 ms idle).
 * st->vel packs speed (low byte 0..255) and fractional ramp phase (high byte 0..255). */
void ui_enc_tick(struct ui_enc_state *st, int count)
{
    int i;
    if (!st) return;
    for (i = 0; i < count; i++) {
        uint16_t spd = (uint16_t)(((uint32_t)(st[i].vel & 0xFFu) * 5u) >> 3);
        uint16_t ph  = (uint16_t)(st[i].vel & 0xFF00u);
        if (st[i].idle < 255u) st[i].idle++;
        if (st[i].idle >= 12u) {
            st[i].acc = 0;
            st[i].vel = 0;
            st[i].dir = 0;
        } else {
            st[i].vel = (uint16_t)(ph | spd);
        }
    }
}

/* Very gentle encoder acceleration:
 *   - Slow clicks & normal turns up to ~24 det/s: strict 1:1 (+1/detent)
 *   - Fast spins (30..72 det/s): smooth Bresenham ramp from 1x up to hard cap 2x
 *   - Push-to-turn: fixed x8
 *   - Direction reversal: immediately clears acc, velocity, and fractional phase */
int ui_enc_step(struct ui_enc_state *st, int raw, int pushed, int div, int accel)
{
    int d, mag, steps, mult, spd, ph;
    if (!st || raw == 0 || div <= 0) return 0;
    d = raw > 0 ? 1 : -1;
    if (st->dir != d) {
        st->acc = 0;
        st->vel = 0;
        st->dir = (int8_t)d;
    }
    st->idle = 0;
    spd = (int)(st->vel & 0xFFu);
    ph  = (int)((st->vel >> 8) & 0xFFu);
    mag = raw > 0 ? raw : -raw;
    if (pushed) {
        spd = 0;
        ph  = 0;
    } else if (accel) {
        int nv = spd + mag * 6;
        spd = nv > 255 ? 255 : nv;
    }
    st->acc = (int16_t)(st->acc + g_clamp(raw, -512, 512));
    steps = st->acc / div;
    st->acc = (int16_t)(st->acc - steps * div);
    if (steps == 0) {
        st->vel = (uint16_t)((ph << 8) | spd);
        return 0;
    }
    if (!accel) {
        st->vel = (uint16_t)((ph << 8) | spd);
        return steps > 0 ? 1 : -1;
    }
    if (pushed) {
        st->vel = 0;
        return g_clamp(steps * 8, -64, 64);
    }
    if (spd <= 56) {
        mult = 1;
        ph = 0;
    } else if (spd >= 88) {
        mult = 2;
        ph = 0;
    } else {
        int nph = ph + ((spd - 56) << 3);
        if (nph >= 256) {
            mult = 2;
            ph = nph - 256;
        } else {
            mult = 1;
            ph = nph;
        }
    }
    st->vel = (uint16_t)((ph << 8) | spd);
    return g_clamp(steps * mult, -64, 64);
}
