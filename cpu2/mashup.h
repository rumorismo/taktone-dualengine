#ifndef CPU2_MASHUP_H
#define CPU2_MASHUP_H

#include <stdint.h>

/*
 * Define MASHUP_BUFFER to an int16_t *-compatible address for 262144
 * interleaved stereo frames (1 MiB) before including this header.
 */
#ifndef MASHUP_BUFFER
#define MASHUP_BUFFER ((int16_t *)0)
#endif

#define MASHUP_FRAMES 262144u
#define MASHUP_PHASE_ONE 4096u
#define MASHUP_FRAME_MASK (MASHUP_FRAMES - 1u)

static uint32_t mashup_write_pos;
static uint32_t mashup_valid;
static uint32_t mashup_repeat_start;
static uint32_t mashup_repeat_len;
static uint32_t mashup_play_len;
static uint32_t mashup_phase;
static uint32_t mashup_speed_q16;
static uint32_t mashup_speed_tick;
static uint32_t mashup_beat;
static uint32_t mashup_scramble_offset;
static uint32_t mashup_loops;
static uint32_t mashup_half_toggle;
static uint32_t mashup_playing;
static uint32_t mashup_releasing;
static uint32_t mashup_release_to_request;
static uint32_t mashup_release_left;
static uint32_t mashup_fade_in;
static uint32_t mashup_reverse;
static uint32_t mashup_half;
static uint32_t mashup_roll_elapsed;
static uint32_t mashup_backspin_left;
static uint32_t mashup_backspin;
static uint32_t mashup_backspin_step;
static uint16_t mashup_repeat_key;
static uint16_t mashup_effect_keys;

static int16_t *mashup_buffer(void)
{
    return (int16_t *)MASHUP_BUFFER;
}

static int32_t mashup_blend(int32_t dry, int32_t wet, uint32_t wet_weight)
{
    uint32_t dry_weight = 32u - wet_weight;
    int32_t dry_q = dry >> 5;
    int32_t wet_q = wet >> 5;
    uint32_t residual = ((uint32_t)dry & 31u) * dry_weight +
                        ((uint32_t)wet & 31u) * wet_weight;
    return dry_q * (int32_t)dry_weight +
           wet_q * (int32_t)wet_weight + (int32_t)(residual >> 5);
}

static void mashup_reset(void)
{
    mashup_write_pos = 0;
    mashup_valid = 0;
    mashup_repeat_start = 0;
    mashup_repeat_len = 0;
    mashup_play_len = 0;
    mashup_phase = 0;
    mashup_speed_q16 = MASHUP_PHASE_ONE;
    mashup_speed_tick = 0;
    mashup_beat = 24000u;
    mashup_scramble_offset = 0;
    mashup_loops = 0;
    mashup_half_toggle = 0;
    mashup_playing = 0;
    mashup_releasing = 0;
    mashup_release_to_request = 0;
    mashup_release_left = 0;
    mashup_fade_in = 0;
    mashup_reverse = 0;
    mashup_half = 0;
    mashup_roll_elapsed = 0;
    mashup_backspin_left = 0;
    mashup_backspin = 0;
    mashup_backspin_step = 0;
    mashup_repeat_key = 0;
    mashup_effect_keys = 0;
}

/* tempo_bpm120 is BPM * 120; retain its fractional BPM in this division. */
static uint32_t mashup_beat_frames(uint32_t tempo_bpm120)
{
    if (tempo_bpm120 < 2400u)
        tempo_bpm120 = 2400u;
    if (tempo_bpm120 > 36000u)
        tempo_bpm120 = 36000u;
    return 345600000u / tempo_bpm120;
}

static uint32_t mashup_selected_len(uint16_t keys, uint32_t beat)
{
    if (keys & (1u << 8))  return beat * 2u;
    if (keys & (1u << 9))  return beat;
    if (keys & (1u << 10)) return beat / 2u;
    if (keys & (1u << 11)) return beat / 4u;
    if (keys & (1u << 12)) return beat / 8u;
    if (keys & (1u << 13)) return beat / 3u;
    return 0;
}

static void mashup_arm(uint32_t length, uint32_t beat,
                       uint16_t effects, uint16_t keys)
{
    uint32_t play_len = length;
    uint32_t scramble = 0;
    if (effects & (1u << 6)) { /* ROLL starts at a quarter of a bar. */
        play_len = beat;
        if (play_len < 32u)
            play_len = 32u;
        if (play_len > length)
            play_len = length;
    }

    /* Four independent, bounded phase rotations form the scramble variations. */
    if (effects & (1u << 0)) scramble += play_len / 8u;
    if (effects & (1u << 1)) scramble += play_len / 4u;
    if (effects & (1u << 2)) scramble += (play_len * 3u) / 8u;
    if (effects & (1u << 3)) scramble += play_len / 2u;

    mashup_repeat_len = length;
    mashup_play_len = play_len;
    mashup_repeat_start = (mashup_write_pos + MASHUP_FRAMES - length) &
                          MASHUP_FRAME_MASK;
    if (play_len < length)
        mashup_repeat_start = (mashup_repeat_start + length - play_len) &
                              MASHUP_FRAME_MASK;
    mashup_phase = 0;
    mashup_speed_q16 = (effects & (1u << 5)) ? 4u * MASHUP_PHASE_ONE :
                                                MASHUP_PHASE_ONE;
    mashup_speed_tick = 0;
    mashup_beat = beat;
    mashup_scramble_offset = scramble;
    mashup_loops = 0;
    mashup_half_toggle = 0;
    mashup_repeat_key = keys & 0xff00u;
    mashup_effect_keys = effects;
    mashup_reverse = (keys & (1u << 14)) != 0;
    mashup_half = (keys & (1u << 15)) != 0;
    mashup_roll_elapsed = 0;
    mashup_backspin = 0;
    mashup_backspin_left = 0;
    mashup_backspin_step = 0;
    mashup_playing = 1;
    mashup_releasing = 0;
    mashup_release_to_request = 0;
    mashup_release_left = 0;
    mashup_fade_in = 32u;
}

static int32_t mashup_read_q31(uint32_t frame, uint32_t channel)
{
    return (int32_t)mashup_buffer()[frame * 2u + channel] * 65536;
}

static void mashup_process(int32_t *stereo, uint16_t keys,
                           uint32_t tempo_bpm120)
{
    uint32_t beat = mashup_beat_frames(tempo_bpm120);
    uint32_t wanted_len = mashup_selected_len(keys, beat);
    uint16_t repeat_key = keys & 0xff00u;
    uint16_t effects = keys & 0x00ffu;
    uint32_t requested = wanted_len != 0;
    uint32_t i;
    int16_t *buffer = mashup_buffer();

    if (wanted_len > MASHUP_FRAMES - 32u)
        wanted_len = MASHUP_FRAMES - 32u;
    if (wanted_len != 0 && wanted_len < 32u)
        wanted_len = 32u;

    if (requested && mashup_playing && !mashup_releasing &&
        (repeat_key != mashup_repeat_key || effects != mashup_effect_keys)) {
        mashup_releasing = 1;
        mashup_release_to_request = 1;
        mashup_release_left = 32u;
    }
    if (!requested && mashup_playing && !mashup_releasing) {
        mashup_releasing = 1;
        mashup_release_to_request = 0;
        mashup_release_left = 32u;
    } else if (requested && mashup_releasing && !mashup_release_to_request) {
        mashup_releasing = 0;
        mashup_release_left = 0;
    }

    for (i = 0; i < 32u; ++i) {
        int32_t dry_l = stereo[i * 2u];
        int32_t dry_r = stereo[i * 2u + 1u];
        int32_t wet_l = dry_l;
        int32_t wet_r = dry_r;
        uint32_t just_armed = 0;

        if (mashup_valid < MASHUP_FRAMES || !mashup_playing ||
            (((mashup_write_pos + MASHUP_FRAMES - mashup_repeat_start) &
              MASHUP_FRAME_MASK) >= mashup_repeat_len)) {
            uint32_t pos = mashup_write_pos;
            uint32_t source_distance = (pos + MASHUP_FRAMES -
                                        mashup_repeat_start) & MASHUP_FRAME_MASK;
            if (!mashup_playing || source_distance >= mashup_repeat_len) {
                buffer[pos * 2u] = (int16_t)(dry_l / 65536);
                buffer[pos * 2u + 1u] = (int16_t)(dry_r / 65536);
                mashup_write_pos = (pos + 1u) & MASHUP_FRAME_MASK;
                if (mashup_valid < MASHUP_FRAMES) ++mashup_valid;
                if (!mashup_playing && requested && mashup_valid >= wanted_len) {
                    mashup_arm(wanted_len, beat, effects, keys);
                    just_armed = 1;
                }
            }
        }

        if (mashup_playing || mashup_releasing) {
            uint32_t phase = mashup_phase >> 12;
            uint32_t offset;
            uint32_t reverse = mashup_reverse;
            uint32_t source;
            if (mashup_backspin) {
                if (mashup_backspin_left == 0) {
                    mashup_backspin = 0;
                    mashup_playing = 0;
                    wet_l = wet_r = 0;
                } else {
                    reverse = 1;
                }
            }
            offset = phase + mashup_scramble_offset;
            if (offset >= mashup_play_len)
                offset -= mashup_play_len;
            if (offset >= mashup_play_len)
                offset -= mashup_play_len;
            if (reverse)
                offset = mashup_play_len - 1u - offset;
            source = (mashup_repeat_start + offset) & MASHUP_FRAME_MASK;
            if (!mashup_backspin || mashup_backspin_left)
            {
                wet_l = mashup_read_q31(source, 0);
                wet_r = mashup_read_q31(source, 1);
            }

            if (!just_armed) {
                uint32_t advance = mashup_speed_q16;
                if (mashup_half) {
                    advance >>= 1;
                }
                if (mashup_effect_keys & (1u << 6)) {
                    ++mashup_roll_elapsed;
                    if (mashup_roll_elapsed >= mashup_beat) {
                        mashup_roll_elapsed = 0;
                        if (mashup_play_len > mashup_beat / 8u)
                            mashup_play_len /= 2u;
                    }
                }
                if (mashup_backspin && mashup_backspin_left) {
                    --mashup_backspin_left;
                    if (mashup_speed_q16 > mashup_backspin_step)
                        mashup_speed_q16 -= mashup_backspin_step;
                    else
                        mashup_speed_q16 = 0;
                }
                mashup_phase += advance;
                while (mashup_phase >= mashup_play_len * MASHUP_PHASE_ONE) {
                    mashup_phase -= mashup_play_len * MASHUP_PHASE_ONE;
                    ++mashup_loops;
                    if (mashup_effect_keys & (1u << 4)) {
                        mashup_speed_q16 = (mashup_speed_q16 * 84u) / 100u;
                        if (mashup_speed_q16 < MASHUP_PHASE_ONE / 8u)
                            mashup_speed_q16 = MASHUP_PHASE_ONE / 8u;
                    } else if (mashup_effect_keys & (1u << 5)) {
                        mashup_speed_q16 =
                            (mashup_speed_q16 * 119u + 99u) / 100u;
                        if (mashup_speed_q16 > 4u * MASHUP_PHASE_ONE)
                            mashup_speed_q16 = 4u * MASHUP_PHASE_ONE;
                    }
                    mashup_speed_tick = 0;
                    if (mashup_effect_keys & (1u << 7)) {
                        mashup_backspin = 1;
                        mashup_backspin_left = mashup_beat;
                        mashup_speed_q16 = 4u * MASHUP_PHASE_ONE;
                        mashup_backspin_step =
                            (4u * MASHUP_PHASE_ONE) / mashup_beat;
                    }
                }
            }
        }

        if (mashup_releasing) {
            uint32_t weight = mashup_release_left - 1u;
            stereo[i * 2u] = mashup_blend(dry_l, wet_l, weight);
            stereo[i * 2u + 1u] = mashup_blend(dry_r, wet_r, weight);
            if (--mashup_release_left == 0) {
                mashup_releasing = 0;
                mashup_playing = 0;
                mashup_release_to_request = 0;
            }
        } else if (mashup_playing && mashup_fade_in != 0) {
            uint32_t weight = 33u - mashup_fade_in;
            stereo[i * 2u] = mashup_blend(dry_l, wet_l, weight);
            stereo[i * 2u + 1u] = mashup_blend(dry_r, wet_r, weight);
            --mashup_fade_in;
        } else if (mashup_playing) {
            stereo[i * 2u] = wet_l;
            stereo[i * 2u + 1u] = wet_r;
        } else {
            stereo[i * 2u] = dry_l;
            stereo[i * 2u + 1u] = dry_r;
        }
    }
}

#endif
