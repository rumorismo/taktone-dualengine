/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef CPU2_RACK_KEYSCALE_H
#define CPU2_RACK_KEYSCALE_H

#include <stdint.h>

/* Stable CPU1-resident/UI ABI and 16-byte project record. */
struct keyscale_cfg {
    uint8_t enabled;
    uint8_t source_ch;
    uint8_t targets;
    uint8_t root;
    uint16_t scale_mask;
    int8_t transpose[8];
    uint8_t reserved[2];
};

static inline uint8_t keyscale_note(uint8_t note, int shift,
                                    uint8_t root, uint16_t scale)
{
    int wanted = (int)note + shift;
    int best = wanted, best_dist = 128, n;
    if (!scale) scale = 0x0AB5u; /* C major */
    if (wanted < 0) wanted = 0;
    if (wanted > 127) wanted = 127;
    for (n = wanted - 12; n <= wanted + 12; ++n) {
        int pc, d;
        if (n < 0 || n > 127) continue;
        pc = (n - (int)(root % 12u) + 120) % 12;
        if (!(scale & (uint16_t)(1u << pc))) continue;
        d = n - wanted;
        if (d < 0) d = -d;
        if (d < best_dist || (d == best_dist && n < best)) {
            best = n;
            best_dist = d;
        }
    }
    return (uint8_t)best;
}

#endif
