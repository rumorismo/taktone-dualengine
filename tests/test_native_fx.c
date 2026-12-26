/* SPDX-License-Identifier: MIT */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../cpu2/native_fx.h"

static int differs(const int32_t *a, const int32_t *b)
{
    unsigned i;
    for (i=0;i<64;i++) if (a[i] != b[i]) return 1;
    return 0;
}
static void set8(uint8_t id, const uint8_t v[8])
{
    unsigned i;
    for (i=0;i<8;i++) native_fx_set(id,(uint8_t)i,v[i]);
}
int main(void)
{
    static const uint8_t dj0[8]={64,16,0,32,0,0,0,64};
    static const uint8_t eq0[8]={0,64,64,48,64,80,64,64};
    static const uint8_t sm0[8]={0,64,64,64,64,64,127,64};
    int32_t in[64], out[64];
    unsigned i;
    native_fx_init();
    for (i=0;i<64;i++) in[i]=(i&1u ? -1 : 1) * (int32_t)(0x10000000u + i*0x0012345u);

    /* All three factory settings must be transparent; bypass is bit-exact. */
    set8(FX_DJFILTER,dj0); set8(FX_GEQ,eq0); set8(FX_SONIC_MAX,sm0);
    for (uint8_t id=FX_DJFILTER;id<=FX_SONIC_MAX;id++) {
        memcpy(out,in,sizeof in); native_fx_process(id,out,0);
        if (memcmp(out,in,sizeof in)) { fprintf(stderr,"FAIL default transparency id=%u\n",id); return 1; }
        if (native_fx_active(id)) { fprintf(stderr,"FAIL no-tail active id=%u\n",id); return 2; }
        memcpy(out,in,sizeof in); native_fx_process(id,out,1);
        if (memcmp(out,in,sizeof in)) { fprintf(stderr,"FAIL bypass id=%u\n",id); return 3; }
    }
    for (i=0;i<64;i++) in[i]=(i&1u) ? INT32_MIN : INT32_MAX;
    for (uint8_t id=FX_DJFILTER;id<=FX_SONIC_MAX;id++) {
        memcpy(out,in,sizeof in); native_fx_process(id,out,0);
        if (memcmp(out,in,sizeof in)) { fprintf(stderr,"FAIL extreme default transparency id=%u\n",id); return 4; }
    }
    for (i=0;i<64;i++) in[i]=(i&1u ? -1 : 1) * (int32_t)(0x10000000u + i*0x0012345u);

    /* DJ sweep changes the signal; tempo sync and each LFO family stay bounded. */
    native_fx_set(FX_DJFILTER,0,16); native_fx_set(FX_DJFILTER,1,48);
    native_fx_set(FX_DJFILTER,4,80); native_fx_set(FX_DJFILTER,5,0);
    native_fx_set_tempo(18000);
    memcpy(out,in,sizeof in); native_fx_process(FX_DJFILTER,out,1);
    if (memcmp(out,in,sizeof in)) return 5;
    memcpy(out,in,sizeof in); native_fx_process(FX_DJFILTER,out,0);
    if (!differs(in,out)) return 6;
    native_fx_set(FX_DJFILTER,0,64); native_fx_set(FX_DJFILTER,4,96);
    native_fx_set(FX_DJFILTER,5,110); native_fx_set(FX_DJFILTER,6,1);
    memcpy(out,in,sizeof in); native_fx_process(FX_DJFILTER,out,0);
    if (!differs(in,out)) return 7;
    for (uint8_t wave=48;wave<=80;wave=(uint8_t)(wave+32)) {
        native_fx_reset(FX_DJFILTER);
        native_fx_set(FX_DJFILTER,4,127);
        native_fx_set(FX_DJFILTER,5,wave);
        memcpy(out,in,sizeof in); native_fx_process(FX_DJFILTER,out,0);
        if (!differs(in,out)) return 8;
    }

    /* HP and a shelf boost coexist rather than cancelling/erasing the EQ. */
    native_fx_reset(FX_GEQ);
    native_fx_set(FX_GEQ,0,90); native_fx_set(FX_GEQ,1,127);
    native_fx_set(FX_GEQ,2,100); native_fx_set(FX_GEQ,7,110);
    memcpy(out,in,sizeof in); native_fx_process(FX_GEQ,out,1);
    if (memcmp(out,in,sizeof in)) return 9;
    memcpy(out,in,sizeof in); native_fx_process(FX_GEQ,out,0);
    if (!differs(in,out)) return 10;
    {
        int nonzero=0;
        for (i=0;i<64;i++) if (out[i] != 0) nonzero=1;
        if (!nonzero) return 11;
    }

    /* SONIC MAX has real dynamic HF lift and independently controlled trims. */
    native_fx_set(FX_SONIC_MAX,0,100); native_fx_set(FX_SONIC_MAX,1,105);
    native_fx_set(FX_SONIC_MAX,2,110); native_fx_set(FX_SONIC_MAX,3,80);
    memcpy(out,in,sizeof in); native_fx_process(FX_SONIC_MAX,out,1);
    if (memcmp(out,in,sizeof in)) return 12;
    memcpy(out,in,sizeof in); native_fx_process(FX_SONIC_MAX,out,0);
    if (!differs(in,out)) return 13;

    /* Alternating INT extremes exercise bounded arithmetic and stereo state. */
    for (i=0;i<64;i++) in[i]=(i&1u) ? INT32_MIN : INT32_MAX;
    native_fx_set(FX_DJFILTER,0,0); native_fx_set(FX_DJFILTER,1,127);
    native_fx_set(FX_DJFILTER,2,127); native_fx_set(FX_DJFILTER,4,127);
    native_fx_set(FX_DJFILTER,5,127); native_fx_set(FX_DJFILTER,6,127);
    memcpy(out,in,sizeof in); native_fx_process(FX_DJFILTER,out,0);
    for (i=0;i<64;i++) if (out[i] > 0x3fffffff || out[i] < -0x3fffffff) return 9;
    native_fx_set(FX_SONIC_MAX,0,127); native_fx_set(FX_SONIC_MAX,4,127);
    native_fx_set(FX_SONIC_MAX,5,0); native_fx_set(FX_SONIC_MAX,7,127);
    memcpy(out,in,sizeof in); native_fx_process(FX_SONIC_MAX,out,0);
    for (i=0;i<64;i++) if (out[i] > 0x3fffffff || out[i] < -0x3fffffff) return 14;
    native_fx_set(FX_GEQ,0,127); native_fx_set(FX_GEQ,1,127);
    native_fx_set(FX_GEQ,2,127); native_fx_set(FX_GEQ,4,127);
    native_fx_set(FX_GEQ,6,127); native_fx_set(FX_GEQ,7,127);
    memcpy(out,in,sizeof in); native_fx_process(FX_GEQ,out,0);
    for (i=0;i<64;i++) if (out[i] > 0x3fffffff || out[i] < -0x3fffffff) return 15;
    puts("PASS native FX transparent/default, processing, bypass, stereo/extremes");
    return 0;
}
