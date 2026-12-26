/* SPDX-License-Identifier: MIT */
#ifndef CPU2_RACK_PROTOCOL_H
#define CPU2_RACK_PROTOCOL_H

#include <stdint.h>

#define RACK_TRACKS      8u
#define RACK_FX_SLOTS    4u
#define RACK_DELTA_MAX   16u
#define RACK_TAG         0x524B3232u /* "RK22" (Mailbox Split + 4-Slot FX) */
#define RACK_SHARED_MAIN 0x10000000u

/* Shared SRAM offsets (relative to 0x10000000 on CPU 1, 0x00000000 on CPU 2) */
#define SH_OFF_TAG       0x008u
#define SH_OFF_REQ_SEQ   0x100u
#define SH_OFF_DONE_SEQ  0x104u
#define SH_OFF_REQ_DATA  0x108u /* 134 uint32_t words = 536 bytes (0x108..0x31F) */
#define SH_OFF_REQ_SUM   0x320u /* 1 uint32_t XOR checksum (tracks + fx_hdr + deltas; NOT fx_in) */
#define SH_OFF_BUS_SEND  0x324u
#define SH_OFF_VOICE_OUT 0x3A0u /* 8 * 32 * int16_t = 512 bytes (128 uint32_t words) */
#define SH_OFF_FX_OUT    0x5A0u /* 64 * int32_t = 256 bytes (64 uint32_t words) */
#define SH_OFF_STATUS    0x6A0u /* 32 bytes (8 uint32_t words) */

enum cpu2_engine {
    ENG_OFF        = 0,
    ENG_SOPHIE     = 1,
    ENG_MONO_SIN   = 2,
    ENG_MONO_NOIS  = 3,
    ENG_MONO_SAW   = 4,
    ENG_MONO_PULS  = 5,
    ENG_MONO_ENS   = 6,
    ENG_MONO_VO    = 7,
    ENG_MONO_PSIN  = 8,
    ENG_MONO_CHORD = 9,
    ENG_OB1        = 10,
    ENG_MACRO      = 11,
    ENG_SH101      = 12,
    ENG_STRING     = 13,
    ENG_DTFM       = 14,
    ENG_DIGIWAVE   = 15,
    ENG_ZIBENS     = 16,
    ENG_UNDERTONE  = 17,
    ENG_VILNIS     = 18,
    ENG_LYRA       = 19,
    ENG_COUNT      = 20
};

/* Uniform FX Plugin IDs across all 4 concurrent rack slots */
enum fx_plugin_id {
    FX_OFF    = 0,
    FX_TONEFX = 1,
    FX_HALO   = 2,
    FX_PRISM  = 3,
    FX_SWARM  = 4,
    FX_TIDE   = 5,
    FX_TRIAD  = 6,
    FX_REEL   = 7,
    FX_HOARD  = 8,
    FX_DJFILTER = 9,
    FX_GEQ = 10,
    FX_SONIC_MAX = 11,
    FX_COUNT = 12
};

#define TRK_F_TRIG        (1u << 0)
#define TRK_F_AMP_AWAKE   (1u << 1)
#define TRK_F_AMP_NONZERO (1u << 2)
#define TRK_F_RESET       (1u << 3)
#define TRK_F_ECO         (1u << 4)

/* 24-byte per-track fast 1,500 Hz control block (Tracks 1-8) */
struct track_ctrl {
    uint8_t  engine;
    uint8_t  flags;
    uint8_t  p[14];
    uint32_t inc1;
    union {
        uint32_t inc2;
        uint8_t  ext[4];
    } u;
};

/* Global rack header flags */
#define RK_F_FX_ACTIVE  (1u << 0) /* CPU 1 sent fx_in[64]; run FX chain and return fx_out[64] */
#define RK_F_GLOBAL_BYP (1u << 1) /* Global FX rack bypass */
#define RK_F_TRAILS     (1u << 2) /* Keep tails ringing when slot is bypassed */
#define RK_F_LIM_EN     (1u << 3) /* Tone-FX / master soft limiter */
#define RK_F_MONO       (1u << 4) /* Mono FX processing mode */
#define RK_F_MASHUP     (1u << 5) /* Live performance mode; never persisted */

/* Per-slot flags (slot_flags[0..3]) */
#define SL_F_EN         (1u << 0) /* Slot enabled (0 = bypassed, trails if RK_F_TRAILS) */
#define SL_F_PARALLEL   (1u << 1) /* 0 = Series in chain, 1 = Parallel branch from dry bus */
#define SL_F_HOLD       (1u << 2) /* HOLD / FREEZE latch */
#define SL_F_SWELL      (1u << 3) /* SWELL trigger */
#define SL_F_RESET_TOG  (1u << 4) /* Toggle bit: reset slot DSP state on edge */

/* Compact 24-byte fast rack routing/state header (sent every block) */
struct rack_fx_hdr {
    uint8_t  flags;
    uint8_t  master_mix;             /* 0..127 wet blend of whole rack */
    uint8_t  out_boost;              /* 64 = unity, 0..127 */
    uint8_t  delta_cnt;              /* 0..RACK_DELTA_MAX events in req.deltas[] */
    uint16_t tempo_bpm120;           /* BPM * 120 (e.g. 14400 = 120.0 BPM) */
    uint16_t mash_keys;             /* Reuses the two old padding bytes, bit 0 = TRIG 1 */
    uint8_t  slot_fx[RACK_FX_SLOTS];    /* enum fx_plugin_id loaded in slot 0..3 */
    uint8_t  slot_flags[RACK_FX_SLOTS]; /* SL_F_* per slot */
    uint8_t  slot_mix[RACK_FX_SLOTS];   /* 0..127 per-slot dry/wet or parallel send */
    uint8_t  order[RACK_FX_SLOTS];      /* execution order permutation of 0..3 */
};

/* 4-byte tagged Control Delta Plane event (up to 16/block = 24,000 events/sec!) */
#define DELTA_OP_MASK   0xF0u
#define DELTA_CH_MASK   0x0Fu
#define D_OP_NOP        0x00u
#define D_OP_NOTE       0x10u /* Phase 2: ch=track(0..7), p1=note, p2=vel, p3=flags(bit0=on) */
#define D_OP_FX_PARAM   0x20u /* ch=plugin_id(1..11), p1=param_id(0..21), p2=val, p3=0 */
#define D_OP_POLY_PARAM 0x30u /* Phase 2: ch=track(0..7), p1=param_id, p2=val, p3=flags */
#define D_OP_SYS_CMD    0x40u /* ch=subcmd (1=fx reset, 2=arp disp trk), p1=a, p2=b, p3=c */
#define D_OP_ARP_CFG    0x50u /* Phase 3: ch=mt(0..7), p1=param(0..5), p2=val, p3=0 */
#define D_OP_ARP_STEP   0x60u /* Phase 3: ch=mt(0..7), p1=step(0..15), p2=(int8_t)ofs, p3=on(0/1) */

struct ctrl_delta {
    uint8_t op;  /* D_OP_* | (slot/plugin/track 0..15) */
    uint8_t p1;
    uint8_t p2;
    uint8_t p3;
};

struct rack_req {
    struct track_ctrl  tracks[RACK_TRACKS];   /* 192 B (words   0.. 47) */
    int32_t            fx_in[64];             /* 256 B (words  48..111) */
    struct rack_fx_hdr fx_hdr;                /*  24 B (words 112..117) */
    struct ctrl_delta  deltas[RACK_DELTA_MAX];/*  64 B (words 118..133) */
};

struct fx_bus_send {
    uint8_t send_1_8;
    uint8_t send_9_16;
    uint8_t send_in;
    uint8_t flags;
};

/* 32-byte CPU 2 -> CPU 1 live telemetry & status block */
struct fx_status {
    uint32_t blocks;
    uint16_t cpu2_permille;              /* Total CPU 2 block load (0..1000) */
    uint8_t  slot_cpu_pct[RACK_FX_SLOTS];/* Per-slot CPU 2 % (0..100) */
    uint8_t  meter_l;                    /* Master L peak (0..60) */
    uint8_t  meter_r;                    /* Master R peak (0..60) */
    uint8_t  slot_active_mask;           /* Bits 0..3: slot active or tail ringing */
    uint8_t  slot_overload_mask;         /* Bits 0..3: slot skipped by overload guard */
    uint8_t  arp_step;                   /* Phase 3: live 16-step arp playhead (0..15) */
    uint8_t  arp_flags;                  /* Phase 3: bit 0 = arp running */
    uint16_t poly_active_mask;           /* Phase 2: active poly voices bitmask */
    uint16_t bank_ready_mask;            /* Bit pid: pedal SDRAM bank zeroed & ready */
    uint8_t  arp_on_mask;                /* Bits 0..7: MIDI track mt has ARP enabled */
    uint8_t  arp_disp_trk;               /* Track index currently reported in arp_step */
    uint16_t reserved[5];
};

#define RACK_REQ_WORDS    134u
#define REQ_W_TRACKS_N     48u   /* words   0.. 47 (192 B) */
#define REQ_W_FXIN         48u   /* words  48..111 (256 B) */
#define REQ_W_FXIN_N       64u
#define REQ_W_FXHDR       112u   /* words 112..117 ( 24 B) */
#define REQ_W_FXHDR_N       6u
#define REQ_W_DELTAS      118u   /* words 118..133 ( 64 B) */
#define REQ_W_DELTAS_N     16u
#define RACK_VOICE_WORDS  128u
#define RACK_FX_OUT_WORDS  64u
#define RACK_STATUS_WORDS   8u

_Static_assert(sizeof(struct track_ctrl) == 24, "track_ctrl must be 24 B");
_Static_assert(sizeof(struct rack_fx_hdr) == 24, "rack_fx_hdr must be 24 B");
_Static_assert(sizeof(struct ctrl_delta) == 4, "ctrl_delta must be 4 B");
_Static_assert(sizeof(struct rack_req) == 536, "rack_req must be 536 B");
_Static_assert(sizeof(struct fx_bus_send) == 4, "fx_bus_send must be 4 B");
_Static_assert(SH_OFF_BUS_SEND + 4u <= SH_OFF_VOICE_OUT, "bus send must not overlap voice_out");
_Static_assert(sizeof(struct rack_req) == RACK_REQ_WORDS * 4u, "rack_req word count");
_Static_assert(SH_OFF_REQ_DATA + sizeof(struct rack_req) == SH_OFF_REQ_SUM, "checksum offset");
_Static_assert(SH_OFF_REQ_SUM + 4u <= SH_OFF_VOICE_OUT, "req must not overlap voice_out");
_Static_assert(sizeof(struct fx_status) == 32, "fx_status must be 32 B");
_Static_assert(SH_OFF_STATUS + sizeof(struct fx_status) <= 0x7A0u, "fits verified shared SRAM");

/* Plugin parameter IDs sent via D_OP_FX_PARAM:
 *   Pedals (FX_HALO..FX_HOARD): 0..7 = knob[0..7], 8..15 = sec[0..7], 16..21 = opt[0..5]
 *   Tone-FX (FX_TONEFX):
 *     0..2   = ring[on, depth, freq]
 *     3..5   = eq[on, lo, hi]
 *     6..8   = fold[on, amount, mode]
 *     9..12  = crush[on, mode, amount, tune]
 *     13..20 = wave[on, pmode, smode, page, speed, depth, mix, fb]
 *     21     = meter_on */
#define FX_PARAMS_PER_PLUGIN 22u

/* Main CPU uncached diagnostic/driver state block (0x4B584000, matches TT2D) */
struct rack_diag {
    volatile uint32_t status;      /* +0x00: 0=init,1=s6,6=rel,2=s7/wait,4=ready,5=fail */
    volatile uint32_t boot_ticks;  /* +0x04 */
    volatile uint32_t seq;         /* +0x08 */
    volatile uint32_t pending;     /* +0x0C */
    volatile uint32_t completed;   /* +0x10 */
    volatile uint32_t misses;      /* +0x14 */
    volatile uint32_t miss_run;    /* +0x18 */
    volatile uint32_t pa4;         /* +0x1C */
    volatile uint32_t fail_stage;  /* +0x20 */
    volatile uint32_t hello;       /* +0x24 */
    volatile uint32_t ack;         /* +0x28 */
    volatile uint32_t selected;    /* +0x2C */
    volatile uint32_t submitted;   /* +0x30 */
    volatile uint32_t late_irq;    /* +0x34 */
    volatile uint32_t trig_word;   /* +0x38 */
    volatile uint32_t req_dtcn;    /* +0x3C */
    volatile uint32_t last_delta;  /* +0x40 */
    volatile uint32_t max_delta;   /* +0x44 */
    volatile uint32_t notify_cnt;  /* +0x48 */
    volatile uint32_t init_dtmr;   /* +0x4C */
    volatile uint32_t fail_off;    /* +0x50 */
    volatile uint32_t fail_want;   /* +0x54 */
    volatile uint32_t fail_got;    /* +0x58 */
};

#define RACK_DIAG_ADDR 0x4B584000u
#define RACK_DIAG      ((struct rack_diag *)RACK_DIAG_ADDR)
#define RACK_REG32(a)  (*(volatile uint32_t *)(uintptr_t)(a))
#define RACK_REG8(a)   (*(volatile uint8_t *)(uintptr_t)(a))

/* Permanently reserved CPU 1 cached DDR2 base for UI code & static tables (0x43700000..0x43780000) */
#define CPU1_EXT_BASE  0x43700000u
#define CPU1_EXT_MAGIC 0x55494558u /* "UIEX" */

#endif
