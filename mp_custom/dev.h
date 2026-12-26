/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The SDK alpha's device layer for the Digitakt mk1 (OS 1.54): what the shared part
 * (../sdk-alpha/machine.c) needs of machine-pages and the firmware. sdk_alpha_build contributes each
 * machine to the table sdk_alpha_machines, and its struct cm_machine, which names no page, to core_machines. */
#ifndef SDK_ALPHA_DEV_H
#define SDK_ALPHA_DEV_H

#include "src.h"
#include "../sdk-alpha/machine.h"

/* RK54 uses core_machines, not the SDK alpha registry. Keep a single spare
 * alpha descriptor instead of allocating 32 unused ones in resident RAM.
 * The native machine-pages PAGES limit remains 32. */
#define SDK_ALPHA_MACHINES 1
#define SDK_ALPHA_VOICES 8              /* one a track */
#define SDK_ALPHA_TRACKS 8              /* the audio tracks: their CCs, and mono machines */
#define dev_fillrect fw_fillrect
/* mono machines, on core 4.2's ev_live_note */
#define dev_note_on(t, n, v, source) fw_note_on(t, n, v, source, 0, -1, -1)
#define dev_note_off fw_note_off

extern const struct elek_machine *const sdk_alpha_machines[];   /* the table, ending in 0 */

static inline int32_t dev_track_machine(int32_t track)
{
    const uint8_t *kit = fw_kit;
    return kit ? FW_SOUND(kit, track)[FW_SOUND_MACHINE] : -1;
}

static inline int dev_candidate(uint32_t i, const struct elek_machine **m)
{
    *m = sdk_alpha_machines[i];
    return *m != 0;
}
#endif
