/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdint.h>
#include "../common/protocol.h"
#include "../third_party/digiprism/dprism.h"

void wrap_prism_init(void)
{
    int i;
    static const uint8_t kdef[8] = { 64, 56, 56, 96, 48, 0, 48, 0 };
    static const uint8_t sdef[8] = { 64, 32, 32, 64, 96, 96, 96, 96 };
    dprism_on = 1;
    dprism_owner.flags = 0; /* Full HQ stereo on CPU 2 */
    for (i = 0; i < 8; i++) {
        dprism.knob[i] = kdef[i];
        dprism.sec[i]  = sdef[i];
    }
    for (i = 0; i < 4; i++) {
        dprism.fx[i] = 0;
        dprism.on[i] = (dprism.knob[4 + i] > 0u) ? 1u : 0u;
    }
    dprism.order    = 0;
    dprism.style    = 0;
    dprism.level    = 1;
    dprism.bypass   = 1;
    dprism.trails   = 1;
    dprism.mono     = 0;
    dprism.clock    = CL_TEMPO;
    dprism.overload = 0;
}

void wrap_prism_reset(void)
{
    dprism_dsp_reset();
}

void wrap_prism_set_param(uint8_t pid, uint8_t val)
{
    if (pid < 8u) {
        dprism.knob[pid] = val & 127u;
        if (pid >= 4u) dprism.on[pid - 4u] = (dprism.knob[pid] > 0u) ? 1u : 0u;
    } else if (pid < 16u) {
        dprism.sec[pid - 8u] = val & 127u;
    } else if (pid < 20u) {
        dprism.fx[pid - 16u] = (uint8_t)(val % 5u);
    } else if (pid == 20u) {
        dprism.order = (uint8_t)(val % 24u);
    } else if (pid == 21u) {
        dprism.style = (uint8_t)(val % 3u);
    }
}

int wrap_prism_active(void)
{
    return dprism.active != 0;
}

void wrap_prism_process(int32_t *buf, int bypass, int trails, int hold, int mono)
{
    (void)hold;
    dprism.bypass   = (uint8_t)(bypass ? 1u : 0u);
    dprism.trails   = (uint8_t)(trails ? 1u : 0u);
    dprism.mono     = (uint8_t)(mono   ? 1u : 0u);
    dprism.clock    = CL_TEMPO;
    dprism.overload = 0;
    if (!dprism.bypass || dprism.active) {
        dprism_render(buf, buf);
    }
    dprism.meter[0] = 0;
    dprism.meter[1] = 0;
}
