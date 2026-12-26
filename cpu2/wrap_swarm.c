/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdint.h>
#include "../common/protocol.h"
#include "../third_party/digiswarm/dswarm.h"

void wrap_swarm_init(void)
{
    int i;
    static const uint8_t kdef[8] = { 64, 64, 64, 96, 64, 64, 48, 0 };
    static const uint8_t sdef[8] = { 64, 24, 40, 32, 96, 64, 48, 32 };
    for (i = 0; i < 8; i++) {
        dswarm.knob[i]  = kdef[i];
        dswarm.shift[i] = sdef[i];
    }
    dswarm.engine  = 0;
    dswarm.var     = 0;
    dswarm.reverse = 0;
    dswarm.hold    = 0;
    dswarm.bypass  = 1;
}

void wrap_swarm_reset(void)
{
    dswarm_dsp_reset();
}

void wrap_swarm_set_param(uint8_t pid, uint8_t val)
{
    if (pid < 8u)       dswarm.knob[pid]       = val & 127u;
    else if (pid < 16u) dswarm.shift[pid - 8u] = val & 127u;
    else if (pid == 16u) dswarm.engine  = (uint8_t)(val % E_COUNT);
    else if (pid == 17u) dswarm.var     = (uint8_t)(val & 3u);
    else if (pid == 18u) dswarm.reverse = (uint8_t)(val & 1u);
}

int wrap_swarm_active(void)
{
    return !dswarm.bypass;
}

void wrap_swarm_process(int32_t *buf, int bypass, int trails, int hold, int mono)
{
    (void)trails;
    dswarm.bypass      = (uint8_t)(bypass ? 1u : 0u);
    dswarm.hold        = (uint8_t)(hold   ? 1u : 0u);
    dswarm.cfg[G_MONO] = (uint8_t)(mono   ? 1u : 0u);
    if (!dswarm.bypass) {
        dswarm_render(buf, buf);
    }
    dswarm.meter[0] = 0;
    dswarm.meter[1] = 0;
}
