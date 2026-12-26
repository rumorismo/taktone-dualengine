/* SPDX-License-Identifier: MIT */
/* Tiny resident CPU 1 bridge (< 400 B in .run): delegates UI & project persistence to cpu1_ext @ 0x43500000. */
#pragma GCC optimize("Os", "no-tree-loop-distribute-patterns")
#include <stdint.h>
#include "digitakt-mk1/core3.h"
#include "digitakt-mk1/seq.h"
#include "../common/protocol.h"
#include "../common/ext_api.h"
#include "ext_syms.h"

extern struct rack_fx_hdr g_ui_fx_hdr;
extern struct fx_status   g_ui_fx_status;
extern volatile uint8_t   g_ui_fx_global_bypass;
extern volatile uint8_t   g_ui_bus_send[4];
extern volatile uint8_t   g_poly_ch_to_mt[16];
extern volatile uint8_t   g_poly_enabled_mask;
extern void keyscale_resident_set(uint8_t source_mt, const struct keyscale_cfg *cfg);
extern void keyscale_t18_resident_set(uint8_t targets, const int8_t tr[8]);
extern uint8_t g_step_chords[8][64][4];
extern void rack_push_delta(uint8_t op, uint8_t p1, uint8_t p2, uint8_t p3);

static struct ext_host_api g_host_api;
static uint8_t g_host_ready;

static void ensure_ext_init(void)
{
    if (g_host_ready) return;
    g_host_ready = 1u;
    g_host_api.fx_hdr          = &g_ui_fx_hdr;
    g_host_api.fx_status       = &g_ui_fx_status;
    g_host_api.fx_global_byp   = &g_ui_fx_global_bypass;
    g_host_api.fx_bus_send     = g_ui_bus_send;
    g_host_api.push_delta      = rack_push_delta;
    g_host_api.cm_src_shown    = cm_src_shown;
    g_host_api.cm_ui_v3_addr   = cm_ui_v3;
    g_host_api.cm_ui_v32_addr    = cm_ui_v32;
    g_host_api.sq_clock_ptr      = sq_clock;
    g_host_api.poly_ch_to_mt     = g_poly_ch_to_mt;
    g_host_api.poly_enabled_mask = &g_poly_enabled_mask;
    g_host_api.keyscale_set      = keyscale_resident_set;
    g_host_api.keyscale_t18_set  = keyscale_t18_resident_set;
    g_host_api.track_machines    = core_track_machine;
    g_host_api.step_chords       = g_step_chords;
    ((ext_init_fn)EXT_FN_UI_INIT)(&g_host_api);
}

void rack_ui_tick(void *ctrl)
{
    ensure_ext_init();
    ((ext_tick_fn)EXT_FN_UI_TICK)(ctrl);
}

int32_t rack_fx_key(void *brain, void *event)
{
    ensure_ext_init();
    return ((ext_key_fn)EXT_FN_UI_KEY)(brain, event);
}

int32_t rack_fx_enc(void *brain, void *event)
{
    ensure_ext_init();
    return ((ext_enc_fn)EXT_FN_UI_ENC)(brain, event);
}

void rack_fx_draw(void *bmp, void *ctrl)
{
    ensure_ext_init();
    ((ext_draw_fn)EXT_FN_UI_DRAW)(bmp, ctrl);
}

void rack_fs_ready(int32_t mounted)
{
    ensure_ext_init();
    ((ext_fs_ready_fn)EXT_FN_FS_READY)(mounted);
}

void rack_proj_saved(void *block, int32_t slot, int32_t ok)
{
    ensure_ext_init();
    ((ext_proj_saved_fn)EXT_FN_PROJ_SAVED)(block, slot, ok);
}

void rack_proj_loaded(int32_t slot, int32_t err)
{
    ensure_ext_init();
    ((ext_proj_loaded_fn)EXT_FN_PROJ_LOADED)(slot, err);
}

/* View updateLEDs trampolines (vtable "ptr" sites in mod.json). Stock ABI = (this, a1, a2).
 * *_thunk variants sit on the secondary vtable whose stock form adjusted this by -104. */
void rack_qm_update_leds(void *qm, uint32_t a1, uint32_t a2)
{
    ensure_ext_init();
    ((ext_view_leds_fn)EXT_FN_QM_LEDS)(qm, a1, a2);
}

void rack_qm_update_leds_thunk(void *sub, uint32_t a1, uint32_t a2)
{
    ensure_ext_init();
    ((ext_view_leds_fn)EXT_FN_QM_LEDS)((uint8_t *)sub - 104, a1, a2);
}

void rack_kb_update_leds(void *kb, uint32_t a1, uint32_t a2)
{
    ensure_ext_init();
    ((ext_view_leds_fn)EXT_FN_KB_LEDS)(kb, a1, a2);
}

void rack_kb_update_leds_thunk(void *sub, uint32_t a1, uint32_t a2)
{
    ensure_ext_init();
    ((ext_view_leds_fn)EXT_FN_KB_LEDS)((uint8_t *)sub - 104, a1, a2);
}

void rack_pg_update_leds(void *pg, uint32_t a1, uint32_t a2)
{
    ensure_ext_init();
    ((ext_view_leds_fn)EXT_FN_PG_LEDS)(pg, a1, a2);
}

void rack_pg_update_leds_thunk(void *sub, uint32_t a1, uint32_t a2)
{
    ensure_ext_init();
    ((ext_view_leds_fn)EXT_FN_PG_LEDS)((uint8_t *)sub - 104, a1, a2);
}
