/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Stackable OR-Mask Mute Groups (G1-G4) inside Mute Mode (FUNC + BANK), without modifying taktone-scenes.
 * Lives in cpu1_ext @ 0x43700000 (0 B of CPU 1 top-RAM!).
 *
 * Verified Digitakt OS 1.54 addresses:
 *   MainScreenView*        : *(uint8_t *volatile *)0x421fab50; QuickMuteMenuView* at +0x184
 *   FW_IS_VIEW_ACTIVE(v)   : 0x400c9b1c
 *   QuickMuteMenuView+0x8c : submode (0 = Global Mute, 1 = Pattern / Song Row Mute)
 *   Bit polarity           : bit t = 1 => MUTED, bit t = 0 => UNMUTED (tracks 0..15)
 *   Transport playing      : *(volatile uint32_t *)0x4199ec2c == 1
 *   taktone-scenes LED_CACHE: 0x431b8100[0..3] (write 0xFFFFFFFF on Mute Mode exit to restore green LEDs!)
 *   QuickMuteMenuView::updateLEDs vtable slot: 0x40184114 (stock 0x40036078)
 *   KeyboardView::updateLEDs    vtable slot: 0x40182494 (stock 0x4002949c, thunk 0x40182508/0x4002986c)
 *   PatternGridView::updateLEDs vtable slot: 0x40183f5c (stock 0x40035734, thunk 0x40183fd0/0x40035c8a)
 *   ALL updateLEDs take 3 args (void *this, uint32_t a1, uint32_t a2); stock forwards a2 to 0x40144e62!
 *   Thunks adjust this by -104 (verified: moveq #-104 / addl %d0,%sp@(4) / braw primary). */
#pragma GCC optimize("Os", "no-tree-loop-distribute-patterns")
#include <stdint.h>
#include "digitakt-mk1/core3.h"
#include "digitakt-mk1/seq.h"
#include "../common/protocol.h"
#include "../common/ext_api.h"

#define KEY_FUNC     1
#define KEY_PLAY     10
#define KEY_YES      12
#define KEY_PAGE     18
#define KEY_TRIG1    24
#define KEY_TRIG16   39
#define KEY_T1       49
#define KEY_T4       52

#define KF_DOWN      0x01
#define KF_FUNC      0x02
#define KF_REPEAT    0x08

/* Verified OS 1.54 Mute Mode & Model API */
#define FW_MAIN_VIEW_PP        (*(uint8_t *volatile *)0x421fab50u)
#define FW_IS_VIEW_ACTIVE(v)   (((uint8_t  (*)(void *))0x400c9b1cu)(v))
#define FW_IS_KEY_DOWN(k)      (((int32_t  (*)(int32_t))0x400d399cu)(k))
#define FW_TRANSPORT_PLAYING() (*(volatile uint32_t *)0x4199ec2cu == 1u)
#define FW_GET_PROJECT()       ((void *)(uintptr_t)(((uint32_t (*)(void))0x40138882u)()))
#define FW_GET_SETTINGS(p)     ((void *)(uintptr_t)(((uint32_t (*)(void *))0x40014d86u)(p)))
#define FW_GET_SONG(p)         ((void *)(uintptr_t)(((uint32_t (*)(void *))0x40014e70u)(p)))
#define FW_GET_PATSLOT(p)      ((void *)(uintptr_t)(((uint32_t (*)(void *))0x40015786u)(p)))
#define FW_GET_PAT(ps)         ((void *)(uintptr_t)(((uint32_t (*)(void *))0x40012b12u)(ps)))
#define FW_IS_SONG_MODE(s)     (((uint32_t (*)(void *))0x4001d8a8u)(s))
#define FW_CUR_SONG_ROW()      (((int32_t  (*)(void))0x400eb542u)())

#define FW_GLOBAL_GET_MUTE(s, t)         (((uint8_t (*)(void *, int32_t))0x4001d5f2u)((s), (t)))
#define FW_GLOBAL_SET_MUTE(s, t, m, tx)  (((void    (*)(void *, int32_t, uint32_t, uint32_t))0x40020008u)((s), (t), (m), (tx)))
#define FW_PAT_GET_MUTE(p, t)            (((uint8_t (*)(void *, int32_t))0x4001289cu)((p), (t)))
#define FW_PAT_SET_MUTE(p, t, m, tx, a5) (((void    (*)(void *, int32_t, uint32_t, uint32_t, uint32_t))0x400130c4u)((p), (t), (m), (tx), (a5)))
#define FW_SONG_GET_MUTES(sg, r)         (((uint16_t(*)(void *, int32_t))0x40020da6u)((sg), (r)))
#define FW_SONG_SET_MUTES(sg, r, m)      (((void    (*)(void *, int32_t, uint32_t))0x40020de2u)((sg), (r), (m)))

#define FW_GET_LED_MGR()                 ((void *)(uintptr_t)(((uint32_t (*)(void))0x40138e1cu)()))
#define FW_TRIG_TO_LED(t)                (((int32_t (*)(int32_t))0x400084b6u)(t))
#define FW_LED_SET(mgr, id, mode, col)   (((void    (*)(void *, int32_t, int32_t, int32_t))0x400083a0u)((mgr), (id), (mode), (col)))
/* ALL stock updateLEDs take 3 args (this, a1, a2) and forward a2 to 0x40144e62! */
#define FW_QM_UPDATE_LEDS_STOCK(qm, a1, a2) (((void (*)(void *, uint32_t, uint32_t))0x40036078u)((qm), (a1), (a2)))
#define FW_KB_UPDATE_LEDS_STOCK(kb, a1, a2) (((void (*)(void *, uint32_t, uint32_t))0x4002949cu)((kb), (a1), (a2)))
#define FW_PG_UPDATE_LEDS_STOCK(pg, a1, a2) (((void (*)(void *, uint32_t, uint32_t))0x40035734u)((pg), (a1), (a2)))

/* PatternGridView internals (verified OS 1.54 disasm):
 *   track = 0x4001d24e(*(pg+0x80))   page = 0x4001d422(*(pg+0x80))   (controller obj fields +8 / +16)
 *   patslot obj = 0x40015786(*(pg+0x74));  track obj = 0x40012a02(patslot, trk) = patslot+70+trk*88
 *   trig present at step s: 0x400240ea(track_obj, s) != 0 */
#define FW_ACTIVE_TRK        (*(volatile int32_t *)0x4197c6b4u)
#define FW_PG_TRACK(pg)      (((int32_t (*)(void *))0x4001d24eu)(*(void **)((uint8_t *)(pg) + 0x80)))
#define FW_PG_PAGE(pg)       (((int32_t (*)(void *))0x4001d422u)(*(void **)((uint8_t *)(pg) + 0x80)))
#define FW_TRACK_OBJ(ps, t)  ((void *)(uintptr_t)(((uint32_t (*)(void *, int32_t))0x40012a02u)((ps), (t))))
#define FW_STEP_HAS_TRIG(to, s) (((uint32_t (*)(void *, int32_t))0x400240eau)((to), (s)))

#define TAKTONE_SCENES_LED_CACHE         (*(volatile uint32_t *)0x431b8100u)
#define TAKTONE_SCENES_LED_BYTES         ((volatile uint8_t   *)0x431b8100u)
#define TAKTONE_LED_INITED               (*(volatile uint8_t  *)0x47be01e2u)

/* taktone-scenes 1.0.1 OS 1.54 fixed DDR2 state for PAGE+T1..T4 scene mute/unmute */
#define SC_PAT                           (*(volatile int32_t  *)0x431b800cu)
#define SC_DIRTY                         (*(volatile uint32_t *)0x431b8030u)
#define SC_UI_DIRTY                      (*(volatile uint32_t *)0x431b8040u)
#define SC_AUDIO_DIRTY                   (*(volatile uint32_t *)0x431b8060u)
#define SC_EDIT_SEQ                      (*(volatile uint32_t *)0x431b806cu)
#define SC_RAM_READY                     (*(volatile uint32_t *)0x431b8078u)
#define SC_ROW_DIRTY_MAP                 ((volatile uint8_t   *)0x431b8140u)
#define SC_TABLE_BASE                    ((volatile uint8_t   *)0x431c0000u)
#define SC_MAGIC                         0x53434e33u

static void sc_toggle_enabled(int s)
{
    int32_t pat = SC_PAT;
    volatile uint8_t *sc;
    uint32_t i;
    if (SC_RAM_READY != 1u || pat < 0 || pat >= 128 || s < 0 || s > 3) return;
    sc = SC_TABLE_BASE + ((uint32_t)pat << 12) + ((uint32_t)s << 10);
    if (*(volatile uint32_t *)(sc + 4) != SC_MAGIC) {
        for (i = 0; i < 1024u; i++) sc[i] = 0u;
        sc[0] = 1u;
    }
    SC_EDIT_SEQ++;
    sc[0] ^= 1u;
    *(volatile uint32_t *)(sc + 4) = SC_MAGIC;
    SC_ROW_DIRTY_MAP[pat >> 3] |= (uint8_t)(1u << (pat & 7));
    SC_EDIT_SEQ++;
    SC_DIRTY = 1u;
    SC_AUDIO_DIRTY = 1u;
    SC_UI_DIRTY = 1u;
}

#define PAL_OFF       0
#define PAL_RED_HI    3
#define PAL_GRN_HI    9
#define PAL_GRN_LO   11
#define PAL_CYN_LO   18 /* Verified OS 1.54 ROM 0x401ba941: rgb(3,10,10) */
#define PAL_YLW_HI   23 /* Verified OS 1.54 ROM 0x401ba941: rgb(15,15,0) */
#define PAL_YLW_LO   24 /* Verified OS 1.54 ROM 0x401ba941: rgb(8,8,0) */
#define PAL_CYN_HI   25
#define PAL_PRP_HI   26
#define PAL_PRP_MD   28
#define PAL_PRP_LO   29

extern void ext_set_phys_led(uint8_t led, uint8_t pal, uint8_t *cache);
extern int  poly_keyscale_armed(int32_t trk); /* 1 if track 0..15 is an armed keyscale source MT */

/* Persistent 4-slot mute group membership masks (exported for project save/load) */
uint16_t g_mg_masks[4];

static uint8_t  g_mg_active;      /* bits 0..3: group currently ON */
static uint8_t  g_mg_queued;      /* bits 0..3: bar-end toggle queued */
static uint8_t  g_mg_disabled;    /* bits 0..3: explicitly unlit via FUNC+T until tapped/edited */
static uint16_t g_mg_manual[2];   /* baseline manual mute mask (0=Global, 1=Pattern/Song) */
static uint8_t  g_mg_manual_init[2];
static uint8_t  g_mg_in_mute;
static uint8_t  g_mg_submode;     /* 0=Global, 1=Pattern/Song */
static uint8_t  g_mg_yes_held;
static int8_t   g_mg_held_g = -1; /* 0..3 while T1..T4 is held down */
static uint8_t  g_mg_play_swallow;
static uint8_t  g_mg_t_swallow;   /* bitmask 0..3 of T1..T4 presses we consumed (symmetric release!) */
static uint8_t  g_mg_led_cache[4] = { 0xFF, 0xFF, 0xFF, 0xFF };
static int8_t   g_mg_locked = -1;  /* 0..3 = locked group (solid red, held ON), -1 = none */
static uint8_t  g_midi_retrig_on, g_midi_retrig_held;

void rack_leds_midi_retrig(uint8_t on, uint8_t held)
{
    uint8_t next = on ? 1u : 0u;
    if (g_midi_retrig_on != next) {
        int i;
        for (i = 0; i < 4; i++) g_mg_led_cache[i] = 0xFFu;
        if (!next) TAKTONE_SCENES_LED_CACHE = 0xFFFFFFFFu;
    }
    g_midi_retrig_on = next;
    g_midi_retrig_held = (uint8_t)(held & 0x0Fu);
}
static uint8_t  g_mg_func_preview;
static uint8_t  g_sc_seen_cache[4];

int mg_in_mute(void) { return g_mg_in_mute; }
static uint32_t g_mg_prev_parity;
static uint32_t g_mg_prev_step = SQ_CLOCK_NONE;
static uint32_t g_mg_ticks;
static const struct sq_clock *g_mg_clock;

void mg_init(const void *sq_clock_ptr)
{
    int i;
    g_mg_clock = (const struct sq_clock *)sq_clock_ptr;
    g_mg_held_g = -1;
    g_mg_prev_step = SQ_CLOCK_NONE;
    for (i = 0; i < 4; i++) g_mg_led_cache[i] = 0xFFu;
}

static void *qm_active_view(uint8_t *submode_out)
{
    uint8_t *mv = FW_MAIN_VIEW_PP;
    void *qm;
    if (!mv) return 0;
    qm = *(void **)(mv + 0x184);
    if (!qm || !FW_IS_VIEW_ACTIVE(qm)) return 0;
    if (submode_out) *submode_out = (uint8_t)((*(volatile uint32_t *)((uint8_t *)qm + 0x8c)) ? 1u : 0u);
    return qm;
}

static uint16_t read_live_mutes(uint8_t submode)
{
    void *proj = FW_GET_PROJECT();
    uint16_t mask = 0u;
    int t;
    if (!proj) return 0u;
    if (submode == 0u) {
        void *set = FW_GET_SETTINGS(proj);
        if (!set) return 0u;
        for (t = 0; t < 16; t++) {
            if (FW_GLOBAL_GET_MUTE(set, t)) mask |= (uint16_t)(1u << t);
        }
        return mask;
    } else {
        void *set = FW_GET_SETTINGS(proj);
        if (set && FW_IS_SONG_MODE(set) == 1u) {
            void *song = FW_GET_SONG(proj);
            return song ? FW_SONG_GET_MUTES(song, FW_CUR_SONG_ROW()) : 0u;
        } else {
            void *ps = FW_GET_PATSLOT(proj);
            void *pat = ps ? FW_GET_PAT(ps) : 0;
            if (!pat) return 0u;
            for (t = 0; t < 16; t++) {
                if (FW_PAT_GET_MUTE(pat, t)) mask |= (uint16_t)(1u << t);
            }
            return mask;
        }
    }
}

static void write_live_mutes(uint8_t submode, uint16_t target)
{
    void *proj = FW_GET_PROJECT();
    uint16_t cur, diff;
    int t;
    if (!proj) return;
    cur  = read_live_mutes(submode);
    diff = (uint16_t)(cur ^ target);
    if (!diff) return;
    if (submode == 0u) {
        void *set = FW_GET_SETTINGS(proj);
        if (!set) return;
        for (t = 0; t < 16; t++) {
            if (diff & (1u << t)) FW_GLOBAL_SET_MUTE(set, t, (target >> t) & 1u, 1u);
        }
    } else {
        void *set = FW_GET_SETTINGS(proj);
        if (set && FW_IS_SONG_MODE(set) == 1u) {
            void *song = FW_GET_SONG(proj);
            if (song) FW_SONG_SET_MUTES(song, FW_CUR_SONG_ROW(), target);
        } else {
            void *ps = FW_GET_PATSLOT(proj);
            void *pat = ps ? FW_GET_PAT(ps) : 0;
            if (!pat) return;
            for (t = 0; t < 16; t++) {
                if (diff & (1u << t)) FW_PAT_SET_MUTE(pat, t, (target >> t) & 1u, 1u, 1u);
            }
        }
    }
}

uint16_t mg_get_mutes(void)
{
    uint8_t sub = 0u;
    if (qm_active_view(&sub)) return read_live_mutes(sub);
    return (uint16_t)(read_live_mutes(0u) | read_live_mutes(1u));
}

void mg_toggle_mute(uint8_t trk)
{
    uint8_t sub = g_mg_submode & 1u;
    uint16_t m;
    if (trk >= 16u) return;
    qm_active_view(&sub);
    m = read_live_mutes(sub);
    write_live_mutes(sub, (uint16_t)(m ^ (uint16_t)(1u << trk)));
}

static uint16_t active_group_or(void)
{
    uint16_t m = 0u;
    int g;
    for (g = 0; g < 4; g++) {
        if (g_mg_active & (1u << g)) m |= g_mg_masks[g];
    }
    return m;
}

static void apply_effective_mutes(uint8_t submode)
{
    uint16_t eff;
    if (!g_mg_manual_init[submode]) {
        g_mg_manual[submode] = (uint16_t)(read_live_mutes(submode) & ~active_group_or());
        g_mg_manual_init[submode] = 1u;
    }
    eff = (uint16_t)(g_mg_manual[submode] | active_group_or());
    write_live_mutes(submode, eff);
}

static void sync_manual_from_live(uint8_t submode)
{
    /* Tracks NOT held muted by any active group reflect the user's manual mute state */
    uint16_t live = read_live_mutes(submode);
    uint16_t grp  = active_group_or();
    if (!g_mg_manual_init[submode]) {
        g_mg_manual[submode] = (uint16_t)(live & ~grp);
        g_mg_manual_init[submode] = 1u;
    } else {
        g_mg_manual[submode] = (uint16_t)((g_mg_manual[submode] & grp) | (live & ~grp));
    }
}

static void commit_queued_groups(void)
{
    if (!g_mg_queued) return;
    g_mg_active ^= g_mg_queued;
    g_mg_disabled &= (uint8_t)~g_mg_queued;
    g_mg_queued = 0u;
    apply_effective_mutes(g_mg_submode);
}

static void update_t1_t4_leds(void)
{
    int g;
    if (!TAKTONE_LED_INITED || (!g_mg_in_mute && !g_mg_func_preview && !g_midi_retrig_on)) return;
    if (g_midi_retrig_on && !g_mg_in_mute && !g_mg_func_preview) {
        for (g = 0; g < 4; g++) {
            uint8_t pal = (g_midi_retrig_held & (1u << g)) ? PAL_PRP_HI : PAL_PRP_MD;
            ext_set_phys_led((uint8_t)(46u + g), pal, &g_mg_led_cache[g]);
        }
        return;
    }
    for (g = 0; g < 4; g++) {
        uint8_t pal;
        if (g_mg_locked == g) {
            pal = PAL_RED_HI;                                          /* LOCKED: solid bright red */
        } else if (g_mg_queued & (1u << g)) {
            pal = (g_mg_ticks & 4u) ? PAL_CYN_HI : PAL_CYN_LO;        /* bar-end toggle queued */
        } else if (g_mg_active & (1u << g)) {
            pal = PAL_CYN_HI;                                          /* ACTIVE: bright cyan */
        } else if (g_mg_held_g == g || g_mg_masks[g] != 0u) {
            pal = PAL_CYN_LO;                                          /* saved / being edited: dim cyan */
        } else {
            pal = PAL_OFF;                                             /* empty: off */
        }
        ext_set_phys_led((uint8_t)(46u + g), pal, &g_mg_led_cache[g]);
    }
}

/* Toggle/switch the single global red-locked mute group (direct switch, no unlock-first required) */
static void mg_toggle_lock(int g, uint8_t sub)
{
    sync_manual_from_live(sub);
    if (g_mg_locked == g) {
        g_mg_locked = -1;
        g_mg_active &= (uint8_t)~(1u << g);
        g_mg_queued &= (uint8_t)~(1u << g);
        g_mg_led_cache[g] = 0xFFu;
    } else {
        int prev = g_mg_locked;
        if (prev >= 0) {
            g_mg_active &= (uint8_t)~(1u << prev);
            g_mg_queued &= (uint8_t)~(1u << prev);
            g_mg_led_cache[prev] = 0xFFu;
        }
        g_mg_locked = (int8_t)g;
        g_mg_queued &= (uint8_t)~(1u << g);
        g_mg_active |= (uint8_t)(1u << g);
        g_mg_led_cache[g] = 0xFFu;
    }
    apply_effective_mutes(sub);
    TAKTONE_SCENES_LED_CACHE = 0xFFFFFFFFu;
}

void mg_tick(void)
{
    uint8_t sub = 0u;
    void *qm = qm_active_view(&sub);
    int was_in = g_mg_in_mute;
    g_mg_ticks++;

    if (qm) {
        g_mg_in_mute = 1u;
        if (!was_in || sub != g_mg_submode) {
            int i;
            g_mg_submode = sub;
            sync_manual_from_live(sub);
            for (i = 0; i < 4; i++) g_mg_led_cache[i] = 0xFFu;
        }
    } else {
        if (was_in) {
            g_mg_in_mute = 0u;
            if (g_mg_held_g >= 0 && g_mg_locked != g_mg_held_g) {
                g_mg_active &= (uint8_t)~(1u << g_mg_held_g);
                apply_effective_mutes(g_mg_submode);
            }
            g_mg_held_g  = -1;
            /* Clean hand-back: invalidate taktone-scenes LED_CACHE so it repaints green LEDs next frame! */
            TAKTONE_SCENES_LED_CACHE = 0xFFFFFFFFu;
        }
    }

    /* Bar-end quantized toggle via seq-events sq_clock[0] */
    if (g_mg_queued) {
        if (!FW_TRANSPORT_PLAYING() || !g_mg_clock) {
            commit_queued_groups();
            g_mg_prev_step = SQ_CLOCK_NONE;
        } else {
            uint32_t p = g_mg_clock[0].parity;
            uint32_t s = g_mg_clock[0].last;
            if (s != SQ_CLOCK_NONE) {
                if (g_mg_prev_step != SQ_CLOCK_NONE &&
                    (p != g_mg_prev_parity || s < g_mg_prev_step || (s >> 4) != (g_mg_prev_step >> 4))) {
                    commit_queued_groups();
                }
                g_mg_prev_parity = p;
                g_mg_prev_step   = s;
            }
        }
    } else if (g_mg_clock && FW_TRANSPORT_PLAYING()) {
        g_mg_prev_parity = g_mg_clock[0].parity;
        g_mg_prev_step   = g_mg_clock[0].last;
    } else {
        g_mg_prev_step = SQ_CLOCK_NONE;
    }

    {
        int i;
        for (i = 0; i < 4; i++) {
            uint8_t sc = TAKTONE_SCENES_LED_BYTES[i];
            if (sc != g_sc_seen_cache[i]) {
                g_sc_seen_cache[i] = sc;
                g_mg_led_cache[i]  = 0xFFu;
            }
        }
    }

    if (g_mg_in_mute) {
        g_mg_func_preview = 0u;
        update_t1_t4_leds();
    } else if (g_midi_retrig_on) {
        g_mg_func_preview = 0u;
        update_t1_t4_leds();
    } else {
        int func_down = (FW_IS_KEY_DOWN(KEY_FUNC) != 0);
        if (func_down) {
            if (!g_mg_func_preview) {
                int i;
                g_mg_func_preview = 1u;
                for (i = 0; i < 4; i++) g_mg_led_cache[i] = 0xFFu;
            }
            update_t1_t4_leds();
        } else {
            if (g_mg_func_preview) {
                g_mg_func_preview = 0u;
                TAKTONE_SCENES_LED_CACHE = 0xFFFFFFFFu;
                if (g_mg_locked >= 0) g_mg_led_cache[g_mg_locked] = 0xFFu;
            }
            if (g_mg_locked >= 0 && TAKTONE_LED_INITED) {
                ext_set_phys_led((uint8_t)(46u + g_mg_locked), PAL_RED_HI, &g_mg_led_cache[g_mg_locked]);
            }
        }
    }
}

int32_t mg_key(void *brain, void *event)
{
    int kid   = *(int32_t *)((char *)event + 12);
    int flags = *(int32_t *)((char *)event + 16);
    int down  = (flags & KF_DOWN) != 0;
    int func  = (flags & KF_FUNC) != 0;
    uint8_t sub = 0u;
    void *qm;
    (void)brain;

    if (kid == KEY_FUNC) return 0;
    if (kid == KEY_YES)  { g_mg_yes_held  = (uint8_t)(down ? 1u : 0u); return 0; }

    /* Symmetric release for PLAY if we swallowed PLAY-down to clear a group */
    if (kid == KEY_PLAY && !down && g_mg_play_swallow) {
        g_mg_play_swallow = 0u;
        return 1;
    }

    /* Symmetric release for T1..T4 if we swallowed their press in Mute Mode */
    if (kid >= KEY_T1 && kid <= KEY_T4 && !down) {
        int g = kid - KEY_T1;
        if (g_mg_t_swallow & (1u << g)) {
            g_mg_t_swallow &= (uint8_t)~(1u << g);
            if (g_mg_held_g == g) {
                g_mg_held_g = -1;
                if (g_mg_locked != g) {
                    g_mg_active &= (uint8_t)~(1u << g);
                    apply_effective_mutes(g_mg_submode);
                }
            }
            update_t1_t4_leds();
            return 1;
        }
        return 0;
    }

    qm = qm_active_view(&sub);
    if (!qm) {
        /* Outside Mute Mode:
         *   FUNC + T1..T4 -> toggle lock/hold on Mute Group G1..G4 (blinks purple; frees FUNC+T globally)
         *   PAGE + T1..T4 -> toggle taktone-scenes enable/disable for scene 1..4 */
        if (kid >= KEY_T1 && kid <= KEY_T4 && down) {
            int g = kid - KEY_T1;
            if (func) {
                if (flags & KF_REPEAT) return 1;
                g_mg_t_swallow |= (uint8_t)(1u << g);
                mg_toggle_lock(g, g_mg_submode);
                return 1;
            }
            if (FW_IS_KEY_DOWN(KEY_PAGE)) {
                if (flags & KF_REPEAT) return 1;
                g_mg_t_swallow |= (uint8_t)(1u << g);
                sc_toggle_enabled(g);
                return 1;
            }
        }
        return 0;
    }
    g_mg_submode = sub;

    /* While holding T1..T4: TRIG 1..16 toggles group membership; PLAY clears group! */
    if (g_mg_held_g >= 0) {
        int g = g_mg_held_g;
        if (kid >= KEY_TRIG1 && kid <= KEY_TRIG16) {
            if (down && !(flags & KF_REPEAT)) {
                uint16_t bit = (uint16_t)(1u << (kid - KEY_TRIG1));
                g_mg_masks[g] ^= bit;
                g_mg_disabled &= (uint8_t)~(1u << g);
                if (g_mg_active & (1u << g)) apply_effective_mutes(sub);
            }
            return 1;
        }
        if (kid == KEY_PLAY && down && !(flags & KF_REPEAT)) {
            g_mg_masks[g] = 0u;
            if (g_mg_locked == g) g_mg_locked = -1;
            g_mg_active   &= (uint8_t)~(1u << g);
            g_mg_queued   &= (uint8_t)~(1u << g);
            g_mg_disabled &= (uint8_t)~(1u << g);
            g_mg_play_swallow = 1u;
            apply_effective_mutes(sub);
            update_t1_t4_leds();
            return 1;
        }
    } else if (kid >= KEY_TRIG1 && kid <= KEY_TRIG16 && down && !(flags & KF_REPEAT)) {
        /* Normal manual TRIG tap in Mute Mode: keep manual_mute in sync with user's manual toggle! */
        uint16_t bit = (uint16_t)(1u << (kid - KEY_TRIG1));
        sync_manual_from_live(sub);
        g_mg_manual[sub] ^= bit;
        return 0; /* pass through to stock QuickMuteMenuView */
    }

    /* T1..T4 press inside Mute Mode (intercepted at order 30, ahead of taktone-scenes order 80!) */
    if (kid >= KEY_T1 && kid <= KEY_T4 && down) {
        int g = kid - KEY_T1;
        if (flags & KF_REPEAT) return 1;
        g_mg_t_swallow |= (uint8_t)(1u << g);
        sync_manual_from_live(sub);

        if (func) {
            /* FUNC + T1..T4: LOCK this group ON (solid red); directly switches lock to another group. */
            mg_toggle_lock(g, sub);
            g_mg_held_g = -1;
            update_t1_t4_leds();
            return 1;
        }
        if (g_mg_yes_held) {
            /* YES + T1..T4: capture currently muted tracks into group G1..G4 */
            g_mg_masks[g] = read_live_mutes(sub);
            g_mg_disabled &= (uint8_t)~(1u << g);
            g_mg_held_g = -1;
            update_t1_t4_leds();
            return 1;
        }

        /* Momentary press-activate / release-deactivate (TRIG 1..16 while held = edit; PLAY = clear) */
        g_mg_held_g = (int8_t)g;
        g_mg_active |= (uint8_t)(1u << g);
        apply_effective_mutes(sub);
        update_t1_t4_leds();
        return 1;
    }

    return 0;
}

/* Zero-flicker vtable hooks for view updateLEDs (primary slots + secondary -104 thunks).
 * FW_LED_SET (0x400083a0) is first-writer-wins per frame (mode 1 claims OFF, mode 2 claims color),
 * so we claim TRIG 1..16 BEFORE calling stock updateLEDs. ALL stock updateLEDs take (this, a1, a2). */

/* ---- MASHUP purple trig-key renderer ---------------------------------------
 * Shared CPU1 hdr carries authoritative state written by fx_ui_ext.c today:
 * flags RK_F_MASHUP set on entry / cleared on every exit; mash_keys bit i = TRIG i+1 held.
 * rack_leds_mashup() is the clean helper for fx_ui_ext to drive us directly (next phase). */
static const struct rack_fx_hdr *g_leds_hdr;
static uint8_t  g_mash_force;       /* explicit override from fx_ui_ext helper */
static uint16_t g_mash_held_ovr;

void rack_leds_set_hdr(const struct rack_fx_hdr *h) { g_leds_hdr = h; }
void rack_leds_mashup(uint8_t on, uint16_t held)
{
    g_mash_force = on ? 1u : 0u;
    g_mash_held_ovr = on ? held : 0u;
}

static int mash_active(uint16_t *held_out)
{
    if (g_leds_hdr && (g_leds_hdr->flags & RK_F_MASHUP)) {
        *held_out = g_leds_hdr->mash_keys;
        return 1;
    }
    if (g_mash_force) {
        *held_out = g_mash_held_ovr;
        return 1;
    }
    return 0;
}

/* All 16 trig keys purple: held mashup keys bright, unheld dim. */
static void claim_mashup_purple(void *mgr, uint16_t held)
{
    int t;
    for (t = 0; t < 16; t++)
        FW_LED_SET(mgr, FW_TRIG_TO_LED(t), 2, ((held >> t) & 1u) ? PAL_PRP_HI : PAL_PRP_MD);
}

void ext_qm_update_leds(void *qm, uint32_t a1, uint32_t a2)
{
    if (g_mg_held_g >= 0) {
        void *mgr = FW_GET_LED_MGR();
        uint16_t m = g_mg_masks[g_mg_held_g];
        int t;
        if (mgr) {
            for (t = 0; t < 16; t++) {
                int muted = (m >> t) & 1u;
                FW_LED_SET(mgr, FW_TRIG_TO_LED(t), muted ? 1 : 2, PAL_CYN_HI);
            }
        }
    }
    FW_QM_UPDATE_LEDS_STOCK(qm, a1, a2);
}

/* KeyboardView::updateLEDs (0x40182494 -> stock 0x4002949c): MASHUP purple, else
 * green wash on all keys while the active track is an armed KEYSCALE source MT. */
void ext_kb_update_leds(void *kb, uint32_t a1, uint32_t a2)
{
    void *mgr = FW_GET_LED_MGR();
    if (mgr) {
        uint16_t held;
        int t;
        if (mash_active(&held)) {
            claim_mashup_purple(mgr, held);
        } else if (poly_keyscale_armed(FW_ACTIVE_TRK)) {
            for (t = 0; t < 16; t++)
                FW_LED_SET(mgr, FW_TRIG_TO_LED(t), 2, PAL_YLW_LO);
        }
    }
    FW_KB_UPDATE_LEDS_STOCK(kb, a1, a2);
}

static void *g_last_pg_obj;

int32_t mg_last_pg_page(void)
{
    int32_t p;
    if (!g_last_pg_obj) return 0;
    p = FW_PG_PAGE(g_last_pg_obj);
    return (p >= 0 && p < 4) ? p : 0;
}

/* PatternGridView::updateLEDs (0x40183f5c -> stock 0x40035734): MASHUP purple, else
 * bright yellow on trigs while selected track is an armed KEYSCALE MT. */
void ext_pg_update_leds(void *pg, uint32_t a1, uint32_t a2)
{
    void *mgr = FW_GET_LED_MGR();
    if (pg) g_last_pg_obj = pg;
    if (mgr) {
        uint16_t held;
        int t;
        if (mash_active(&held)) {
            claim_mashup_purple(mgr, held);
        } else {
            int32_t trk = FW_PG_TRACK(pg);
            if (poly_keyscale_armed(trk)) {
                void *ps = FW_GET_PATSLOT(*(void **)((uint8_t *)pg + 0x74));
                int32_t page = FW_PG_PAGE(pg);
                if (page < 0 || page > 15) page = 0;
                if (ps) {
                    void *to = FW_TRACK_OBJ(ps, trk);
                    for (t = 0; t < 16; t++) {
                        if (FW_STEP_HAS_TRIG(to, (page << 4) + t))
                            FW_LED_SET(mgr, FW_TRIG_TO_LED(t), 2, PAL_YLW_HI);
                    }
                }
            }
        }
    }
    FW_PG_UPDATE_LEDS_STOCK(pg, a1, a2);
}
