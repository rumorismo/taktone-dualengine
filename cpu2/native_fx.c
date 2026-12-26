/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "native_fx.h"

/* All processing is bounded fixed-point; the rack buffer is 32 stereo frames. */
typedef struct { int32_t z[2]; } pole_state;
static uint8_t p[3][8];
static pole_state st[3][8];
static uint32_t lfo_phase;
static uint16_t tempo120 = 14400u;
static uint8_t initialized;
static uint8_t dj_env;

static int32_t sat(int32_t x)
{
    if (x > 0x3fffffff) return 0x3fffffff;
    if (x < -0x3fffffff) return -0x3fffffff;
    return x;
}
static int32_t add_sat(int32_t a, int32_t b)
{
    if (b > 0 && a > 0x3fffffff - b) return 0x3fffffff;
    if (b < 0 && a < -0x3fffffff - b) return -0x3fffffff;
    return a + b;
}
static int32_t q7(int32_t x, uint32_t g)
{
    return (x >> 7) * (int32_t)g;
}
static int32_t gain_delta(int32_t x, uint8_t knob)
{
    return (x >> 7) * ((int32_t)knob - 64);
}
static uint32_t coeff(uint8_t v)
{
    /* Q16 pole coefficient, bounded below one to keep state stable. */
    return 256u + (uint32_t)(v & 127u) * 510u;
}
static int32_t pole(pole_state *s, unsigned ch, int32_t x, uint32_t a)
{
    int32_t d = x - s->z[ch];
    /* (d * a) >> 16, split shifts to avoid 64-bit multiply helpers. */
    int32_t step = (d >> 12) * (int32_t)(a >> 4);
    s->z[ch] = sat(s->z[ch] + step);
    return s->z[ch];
}
static int32_t abs_sat(int32_t x) { return x < 0 ? -x : x; }
static uint8_t clamp7(int32_t x)
{
    if (x < 0) return 0;
    if (x > 127) return 127;
    return (uint8_t)x;
}
static void reset_states(unsigned ix)
{
    unsigned j;
    for (j=0;j<8;j++) st[ix][j].z[0]=st[ix][j].z[1]=0;
    if (ix == 0) { lfo_phase=0; dj_env=0; }
}

void native_fx_init(void)
{
    static const uint8_t defs[3][8] = {
        {64,16,0,32,0,0,0,64},     /* sweep neutral, res 16, buzz/depth 0, rate 32 */
        {0,64,64,48,64,80,64,64},  /* HP off, four gains flat, Q 64 */
        {0,64,64,64,64,64,127,64}  /* process off; centered gains, full wet */
    };
    unsigned i,j;
    if (initialized) return;
    for (i=0;i<3;i++) {
        for (j=0;j<8;j++) p[i][j]=defs[i][j];
        reset_states(i);
    }
    initialized=1;
}
void native_fx_reset(uint8_t id)
{
    if (id >= FX_DJFILTER && id <= FX_SONIC_MAX) reset_states(id-FX_DJFILTER);
}
void native_fx_set_tempo(uint16_t t)
{
    tempo120=(t >= 2400u && t <= 48000u) ? t : 14400u;
}
void native_fx_set(uint8_t id, uint8_t param, uint8_t value)
{
    if (id >= FX_DJFILTER && id <= FX_SONIC_MAX && param < 8)
        p[id-FX_DJFILTER][param]=value & 127u;
}
int native_fx_active(uint8_t id)
{
    (void)id;
    /* These processors have no tails; never keep a bypassed slot artificially active. */
    return 0;
}

/* DJ LFO values are bipolar -64..63; phase advances once per stereo pair. */
static int32_t dj_lfo(uint8_t wave, uint8_t rate, uint8_t clock, int32_t level)
{
    uint32_t phase=lfo_phase;
    int32_t v;
    if (wave >= 96u) {
        dj_env=(uint8_t)(((uint32_t)dj_env*31u + (uint32_t)(level >> 23)) >> 5);
        return (int32_t)dj_env-64;
    }
    if (wave >= 64u) v=(int32_t)(phase >> 26)-32; /* saw */
    else if (wave >= 32u) v=(phase & 0x80000000u) ? -32 : 32; /* square */
    else {
        uint32_t tri=(phase >> 25) & 127u;
        v=(tri < 64u) ? (int32_t)tri-32 : 96-(int32_t)tri;
    }
    if (clock) {
        uint32_t bpm=(uint32_t)tempo120/120u;
        uint32_t beats8=(uint32_t)rate+1u;
        /* 2^32 / (60*48k) ~= 1491; duration is beats8/8 beats. */
        uint32_t inc=(bpm * 1491u * 8u) / beats8;
        lfo_phase += inc;
    } else {
        lfo_phase += ((uint32_t)rate + 1u) << 18;
    }
    return v;
}

void native_fx_process(uint8_t id, int32_t *buf, int bypass)
{
    unsigned f;
    uint8_t *q;
    if (id < FX_DJFILTER || id > FX_SONIC_MAX || bypass) return;
    q=p[id-FX_DJFILTER];
    if (id == FX_DJFILTER && q[0] == 64u && q[2] == 0u && q[4] == 0u) return;
    if (id == FX_GEQ && q[0] == 0u && q[1] == 64u && q[2] == 64u &&
        q[4] == 64u && q[6] == 64u) return;
    if (id == FX_SONIC_MAX && q[0] == 0u) return;
    for (f=0;f<32;f++) {
        int32_t x[2]={sat(buf[f*2]),sat(buf[f*2+1])};
        unsigned ch;
        int32_t y[2];
        if (id == FX_DJFILTER) {
            int32_t sweep=(int32_t)q[0]-64;
            if (q[4]) {
                int32_t level=abs_sat(x[0]);
                int32_t rlevel=abs_sat(x[1]);
                if (rlevel>level) level=rlevel;
                int32_t mod=dj_lfo(q[5],q[3],q[6],level);
                sweep += ((mod * q[4]) >> 6);
            }
            if (sweep < -64) sweep=-64;
            if (sweep > 63) sweep=63;
            for (ch=0;ch<2;ch++) {
                int32_t z, wet=x[ch];
                uint32_t cut=sweep < 0
                    ? coeff((uint8_t)(64+sweep))
                    : coeff((uint8_t)(127-2*sweep));
                if (sweep < 0) {
                    int32_t fb=q7(st[0][0].z[ch],q[1]);
                    z=pole(&st[0][0],ch,sat(x[ch]-fb),cut);
                    wet=z;
                } else if (sweep > 0) {
                    z=pole(&st[0][1],ch,x[ch],cut);
                    wet=x[ch]-z;
                }
                wet=add_sat(wet,q7(wet,q[2]));
                y[ch]=wet;
            }
        } else if (id == FX_GEQ) {
            for (ch=0;ch<2;ch++) {
                int32_t hp=x[ch], l0,l1,l2, bands[4];
                int32_t qscale=32+(int32_t)q[7];
                int32_t fq0=64+(((int32_t)q[3]-64)*qscale)/96;
                int32_t fq1=64+(((int32_t)q[5]-64)*qscale)/96;
                uint32_t a0=coeff(clamp7(fq0)), a1=coeff(clamp7(fq1));
                /* HP is an independent series stage. 0 is bypass. */
                if (q[0]) hp=x[ch]-pole(&st[1][0],ch,x[ch],coeff(q[0]));
                l0=pole(&st[1][1],ch,hp,coeff(28));   /* low shelf split */
                l1=pole(&st[1][2],ch,hp,a0);
                l2=pole(&st[1][3],ch,hp,a1);
                bands[0]=l0;
                bands[1]=l1-l0;
                bands[2]=l2-l1;
                bands[3]=hp-l2;
                /* Proportional Q expands/contracts the adjacent bell splits. */
                y[ch]=hp;
                y[ch]=add_sat(y[ch],gain_delta(bands[0],q[1]));
                y[ch]=add_sat(y[ch],gain_delta(bands[1],q[2]));
                y[ch]=add_sat(y[ch],gain_delta(bands[2],q[4]));
                y[ch]=add_sat(y[ch],gain_delta(bands[3],q[6]));
            }
        } else {
            for (ch=0;ch<2;ch++) {
                int32_t low=pole(&st[2][0],ch,x[ch],coeff(q[3]));
                int32_t high=x[ch]-low;
                int32_t level=abs_sat(high) >> 23;
                int32_t lift=127-level;
                int32_t hf=q7(q7(high,q[2]),(uint32_t)lift);
                int32_t enhancement=add_sat(gain_delta(low,q[1]),hf);
                /* Independent frequency-split trims; process scales enhancer only. */
                y[ch]=add_sat(q7(low,(uint32_t)(127+(int32_t)q[4]-64)),
                              q7(high,(uint32_t)(127+(int32_t)q[5]-64)));
                y[ch]=add_sat(y[ch],q7(enhancement,q[0]));
                y[ch]=add_sat(x[ch],q7(y[ch]-x[ch],q[6]));
                y[ch]=q7(y[ch],(uint32_t)(127+(int32_t)q[7]-64));
                y[ch]=sat(y[ch]);
            }
        }
        for (ch=0;ch<2;ch++) buf[f*2+ch]=y[ch];
    }
}
