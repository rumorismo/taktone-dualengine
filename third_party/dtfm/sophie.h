/* SPDX-License-Identifier: MIT */
#ifndef DTFM_SOPHIE_H
#define DTFM_SOPHIE_H

#include <stdint.h>

#define DTFM_BLOCK_SIZE 32
#define DTFM_OPS 4
#define DTFM_RATIOS 32
/* Exact 0..127 to Q15 mapping without a ColdFire signed divide:
 * 32767 = 127*258 + 1. */
static inline int32_t dtfm_u7_q15(uint8_t x)
{ return ((int32_t)x << 8) + ((int32_t)x << 1) + (x == 127); }

/* RATIO steps (knob value >> 2) in hundredths, shared with the display. */
extern const uint16_t dtfm_ratio_centi[DTFM_RATIOS];

/* One operator's 0..127 controls; DECAY 127 holds. */
struct dtfm_op_params {
    uint8_t ratio;
    uint8_t level;
    uint8_t attack;
    uint8_t decay;
};

/* SRC values are decoded by the Digitakt adapter into these native domains. */
struct dtfm_params {
    uint16_t phase_inc;
    uint8_t algo;
    uint8_t feedback;
    uint8_t tone;
    uint8_t velocity;
    struct dtfm_op_params op[DTFM_OPS];
};

struct dtfm_voice {
    uint32_t phase[DTFM_OPS];
    uint32_t env[DTFM_OPS];
    int32_t ratio_s[DTFM_OPS], level_s[DTFM_OPS], amp[DTFM_OPS];
    int32_t fb_z1, fb_z2;
    int32_t feedback_s, tone_s, velocity_s;
    int32_t tone_z;
    int32_t last, tail;
    uint8_t rising, transition;
    uint8_t active, sleeping, quiet_blocks;
    uint8_t fade_left;
};

void dtfm_voice_init(struct dtfm_voice *voice);
void dtfm_voice_gate(struct dtfm_voice *voice, int32_t amp_level,
                   int32_t amp_phase);
void dtfm_voice_render(struct dtfm_voice *voice, const struct dtfm_params *params,
                     int trigger, int32_t *output, uint32_t size);

#endif
