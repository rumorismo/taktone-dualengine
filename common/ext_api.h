/* SPDX-License-Identifier: MIT */
#ifndef CPU2_RACK_EXT_API_H
#define CPU2_RACK_EXT_API_H

#include <stdint.h>
#include "protocol.h"
#include "keyscale.h"

/* Host API table passed from resident CPU 1 .run (0x47BCxxxx) -> cpu1_ext (0x43500000).
 * Keeps cpu1_ext 100% decoupled from Elekloader link-time addresses of other mods! */
struct ext_host_api {
    struct rack_fx_hdr *fx_hdr;
    struct fx_status   *fx_status;
    volatile uint8_t   *fx_global_byp;
    volatile uint8_t   *fx_bus_send;
    void (*push_delta)(uint8_t op, uint8_t p1, uint8_t p2, uint8_t p3);
    int32_t (*cm_src_shown)(int32_t idx);
    const void *cm_ui_v3_addr;
    const void *cm_ui_v32_addr;
    /* seq-events step clock pointer (for bar-end quantized Mute Groups G1-G4) */
    const void *sq_clock_ptr;
    /* Phase 2: shared MIDI Track 9-16 -> CPU 2 Poly router channel map */
    volatile uint8_t *poly_ch_to_mt;
    volatile uint8_t *poly_enabled_mask;
    /* CPU1-resident callback; copies cfg synchronously (ext UI has separate link). */
    void (*keyscale_set)(uint8_t source_mt, const struct keyscale_cfg *cfg);
    /* T1-T8 CPU2 synth KeyScale target mask + signed transpose offsets (±48). */
    void (*keyscale_t18_set)(uint8_t targets, const int8_t tr[8]);
    /* T1-T8 live core_track_machine[8] table pointer (for 16-Track Mixer tags). */
    const uint8_t *track_machines;
    /* T9-T16 per-step 4-note chord table (0=empty, 1..128=MIDI note 0..127), read by ev_fire_notes. */
    uint8_t (*step_chords)[64][4];
};

/* Fixed-address entry points implemented in cpu1_ext (0x43500000) */
typedef void    (*ext_init_fn)(const struct ext_host_api *api);
typedef void    (*ext_tick_fn)(void *ctrl);
typedef int32_t (*ext_key_fn)(void *brain, void *event);
typedef int32_t (*ext_enc_fn)(void *brain, void *event);
typedef void    (*ext_draw_fn)(void *bmp, void *ctrl);
typedef void    (*ext_fs_ready_fn)(int32_t mounted);
typedef void    (*ext_proj_saved_fn)(void *block, int32_t slot, int32_t ok);
typedef void    (*ext_proj_loaded_fn)(int32_t slot, int32_t err);
/* Stock view updateLEDs ABI: (void *this, uint32_t a1, uint32_t a2) — a2 forwarded to 0x40144e62 */
typedef void    (*ext_view_leds_fn)(void *view, uint32_t a1, uint32_t a2);

#endif
