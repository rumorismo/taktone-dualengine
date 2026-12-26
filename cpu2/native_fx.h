/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef CPU2_NATIVE_FX_H
#define CPU2_NATIVE_FX_H
#include <stdint.h>
#include "../common/protocol.h"

void native_fx_init(void);
void native_fx_reset(uint8_t id);
void native_fx_set_tempo(uint16_t tempo_bpm120);
/*
 * Native plugin knob map, each value 0..127:
 * DJ FILTER: sweep (0 full LP, 64 neutral, 127 full HP), resonance,
 * buzz, LFO rate, LFO depth, wave (0..31 triangle, 32..63 square,
 * 64..95 saw, 96..127 envelope), clock (0 free, nonzero tempo-sync),
 * reserved.
 * GEQ: HP cutoff (0 off), low shelf gain, low-mid gain, low-mid frequency,
 * high-mid gain, high-mid frequency, high shelf gain, proportional Q.
 * SONIC MAX: process (0 off), bass contour, presence, crossover, bass trim,
 * treble trim, wet, output. Gain controls are centered at 64.
 */
void native_fx_set(uint8_t id, uint8_t param, uint8_t value);
int native_fx_active(uint8_t id);
void native_fx_process(uint8_t id, int32_t *buf, int bypass);

#endif
