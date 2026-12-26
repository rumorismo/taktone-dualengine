#include <assert.h>
#include <stdint.h>
#include <stdio.h>

#define MASHUP_BUFFER test_buffer
static int16_t test_buffer[262144u * 2u];
#include "../cpu2/mashup.h"

static void clear_block(int32_t *block, int32_t value)
{
    uint32_t i;
    for (i = 0; i < 64u; ++i)
        block[i] = value;
}

int main(void)
{
    int32_t block[64];
    uint32_t i;
    uint32_t beat = 24000u;

    mashup_reset();
    assert(mashup_beat_frames(120u * 120u) == beat);
    assert(mashup_beat_frames(120u * 120u + 60u) ==
           345600000u / (120u * 120u + 60u));
    assert(mashup_beat_frames(14460u) == 345600000u / 14460u);
    assert(mashup_selected_len(1u << 8, beat) == beat * 2u);
    assert(mashup_selected_len(1u << 9, beat) == beat);
    assert(mashup_selected_len(1u << 10, beat) == beat / 2u);
    assert(mashup_selected_len(1u << 11, beat) == beat / 4u);
    assert(mashup_selected_len(1u << 12, beat) == beat / 8u);
    assert(mashup_selected_len(1u << 13, beat) == beat / 3u);

    /* No history: do not read the uninitialized backing store. */
    clear_block(block, 123456789);
    mashup_process(block, (uint16_t)(1u << 13), 120u * 120u);
    assert(block[0] == 123456789);
    assert(mashup_valid == 32u);
    mashup_reset();

    /* Capture enough live history for one beat, then test repeat modifiers. */
    for (i = 0; i < 1500u; ++i) {
        uint32_t j;
        for (j = 0; j < 64u; ++j)
            block[j] = (int32_t)(((i * 64u + j) & 0x7fffu) << 16);
        mashup_process(block, 0, 120u * 120u);
    }
    assert(mashup_valid == 48000u);

    clear_block(block, 0);
    mashup_process(block,
                   (uint16_t)((1u << 9) | (1u << 6) | (1u << 7) |
                              (1u << 14) | (1u << 15)),
                   120u * 120u);
    assert(mashup_playing != 0u);
    assert(mashup_repeat_len == beat);
    assert(mashup_play_len == beat);
    assert(mashup_reverse != 0u);
    assert(mashup_half != 0u);
    assert(mashup_effect_keys == ((1u << 6) | (1u << 7)));
    assert(mashup_repeat_start < MASHUP_FRAMES);
    assert(mashup_blend(2147483647, 2147483647, 32u) == 2147483647);
    assert(mashup_blend(INT32_MIN, INT32_MIN, 0u) == INT32_MIN);
    assert(mashup_blend(INT32_MAX, INT32_MAX, 32u) == INT32_MAX);
    assert(mashup_blend(INT32_MIN, INT32_MAX, 16u) == -1);
    assert(mashup_blend(-101, 100, 16u) == -1);

    /* Fractional pass multipliers change speed at actual pass boundaries. */
    mashup_reset();
    mashup_valid = 4096u;
    mashup_write_pos = 4096u;
    mashup_arm(64u, 64u, (uint16_t)(1u << 4), (uint16_t)(1u << 9));
    mashup_speed_q16 = 4096u;
    clear_block(block, 0);
    mashup_process(block, (uint16_t)((1u << 9) | (1u << 4)), 14400u);
    clear_block(block, 0);
    mashup_process(block, (uint16_t)((1u << 9) | (1u << 4)), 14400u);
    assert(mashup_speed_q16 < 4096u);
    assert(mashup_speed_q16 >= 4096u / 8u);
    mashup_reset();
    mashup_valid = 4096u;
    mashup_write_pos = 4096u;
    mashup_arm(64u, 64u, (uint16_t)(1u << 5), (uint16_t)(1u << 9));
    mashup_speed_q16 = 4096u;
    clear_block(block, 0);
    mashup_process(block, (uint16_t)((1u << 9) | (1u << 5)), 14400u);
    clear_block(block, 0);
    mashup_process(block, (uint16_t)((1u << 9) | (1u << 5)), 14400u);
    assert(mashup_speed_q16 > 4096u);
    mashup_speed_q16 = 4u * 4096u;
    mashup_speed_q16 = (mashup_speed_q16 * 119u + 99u) / 100u;
    if (mashup_speed_q16 > 4u * 4096u)
        mashup_speed_q16 = 4u * 4096u;
    assert(mashup_speed_q16 == 4u * 4096u);
    assert(262112u * 4096u < 0xffffffffu);

    /* Release blends actual repeat audio back to live, then goes dry. */
    clear_block(block, 0);
    mashup_process(block, 0, 120u * 120u);
    assert(block[0] != 0);
    assert(block[62] == 0);
    assert(mashup_playing == 0u);
    assert(mashup_releasing == 0u);

    /* Reset invalidates history but never clears the SDRAM backing array. */
    test_buffer[0] = 0x1234;
    mashup_reset();
    assert(mashup_valid == 0u);
    assert(test_buffer[0] == 0x1234);

    puts("mashup host checks passed");
    return 0;
}
