/* SPDX-License-Identifier: MIT */
/* Host unit test for CPU 2 kernel: exercises SOPHIE, all 8 MNM machines, OB-1, Tone-FX, and DigiHalo. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "../common/protocol.h"

uint8_t host_dhalo_bulk[0x120000];
extern uint32_t host_shared_sram[512];
extern void init_c(void);
extern void render_c(void);

static uint32_t g_seq = 0;

static void send_and_render(const struct rack_req *req0, int16_t voice_out[8][32], int32_t fx_out[64], struct fx_status *st)
{
    struct rack_req req = *req0;
    uint32_t seq = ++g_seq;
    const uint32_t *w;
    uint32_t sum = seq;
    uint32_t i;
    req.fx.chain_flags |= CHAIN_FX_ACTIVE;
    w = (const uint32_t *)&req;
    for (i = 0; i < RACK_REQ_WORDS; i++) {
        host_shared_sram[(SH_OFF_REQ_DATA / 4u) + i] = w[i];
        if (i < REQ_W_FXIN || i >= REQ_W_FX) sum ^= w[i];
    }
    host_shared_sram[SH_OFF_REQ_SUM / 4u] = sum;
    host_shared_sram[SH_OFF_REQ_SEQ / 4u] = seq;
    render_c();
    if (host_shared_sram[SH_OFF_DONE_SEQ / 4u] != seq) {
        fprintf(stderr, "FAIL: render_c did not complete seq %u\n", seq);
        exit(1);
    }
    memcpy(voice_out, (const uint8_t *)host_shared_sram + SH_OFF_VOICE_OUT, sizeof(int16_t) * 8 * 32);
    memcpy(fx_out,    (const uint8_t *)host_shared_sram + SH_OFF_FX_OUT,    sizeof(int32_t) * 64);
    memcpy(st,        (const uint8_t *)host_shared_sram + SH_OFF_STATUS,    sizeof(struct fx_status));
}

static int peak16(const int16_t *b, int n)
{
    int p = 0;
    for (int i = 0; i < n; i++) {
        int a = b[i] < 0 ? -b[i] : b[i];
        if (a > p) p = a;
    }
    return p;
}

static int32_t peak32(const int32_t *b, int n)
{
    int32_t p = 0;
    for (int i = 0; i < n; i++) {
        int32_t a = b[i] < 0 ? -b[i] : b[i];
        if (a > p) p = a;
    }
    return p;
}

int main(void)
{
    struct rack_req req;
    int16_t vout[8][32];
    int32_t fout[64];
    struct fx_status st;

    init_c();
    memset(&req, 0, sizeof(req));

    /* 1. Test all 10 synth engines: SOPHIE, 8 MNM machines, OB-1 */
    const uint8_t engines[] = {
        ENG_SOPHIE, ENG_MONO_SIN, ENG_MONO_NOIS, ENG_MONO_SAW,
        ENG_MONO_PULS, ENG_MONO_ENS, ENG_MONO_VO, ENG_MONO_PSIN,
        ENG_MONO_CHORD, ENG_OB1
    };
    const char *names[] = {
        "SOPHIE", "MNM_SIN", "MNM_NOIS", "MNM_SAW",
        "MNM_PULS", "MNM_ENS", "MNM_VO", "MNM_PSIN",
        "MNM_CHORD", "OB-1"
    };

    for (unsigned e = 0; e < 10; e++) {
        memset(&req, 0, sizeof(req));
        req.tracks[0].engine = engines[e];
        req.tracks[0].flags  = TRK_F_TRIG | TRK_F_AMP_AWAKE | TRK_F_AMP_NONZERO | TRK_F_RESET;
        if (engines[e] == ENG_SOPHIE) {
            req.tracks[0].inc1 = 440;
            req.tracks[0].p[0] = 0; req.tracks[0].p[1] = 20; req.tracks[0].p[2] = 64;
            req.tracks[0].p[3] = 40; req.tracks[0].p[4] = 32; req.tracks[0].p[5] = 64;
            req.tracks[0].u.ext[0] = 100;
        } else if (engines[e] == ENG_OB1) {
            req.tracks[0].inc1   = 7680u; /* ~440 Hz */
            req.tracks[0].u.inc2 = 7700u;
            req.tracks[0].p[0] = 63; req.tracks[0].p[1] = 96;
            req.tracks[0].p[2] = 8;  req.tracks[0].p[3] = 8;
            req.tracks[0].p[4] = 0;  req.tracks[0].p[5] = 0;
        } else {
            req.tracks[0].inc1 = 7680u;
            req.tracks[0].p[0] = 43; req.tracks[0].p[1] = 64; req.tracks[0].p[2] = 64;
            req.tracks[0].p[3] = 32; req.tracks[0].p[4] = 64; req.tracks[0].p[5] = 40;
            req.tracks[0].u.ext[0] = 100;
        }

        int maxp = 0;
        for (int b = 0; b < 8; b++) {
            send_and_render(&req, vout, fout, &st);
            int p = peak16(vout[0], 32);
            if (p > maxp) maxp = p;
            req.tracks[0].flags = TRK_F_AMP_AWAKE | TRK_F_AMP_NONZERO;
        }
        if (maxp < 100) {
            fprintf(stderr, "FAIL: engine %s produced near-silence (peak=%d)\n", names[e], maxp);
            return 1;
        }
        printf("PASS synth %-10s peak=%d\n", names[e], maxp);
    }

    /* 2. Test FX bypass passthrough (bit-exact) */
    memset(&req, 0, sizeof(req));
    req.fx.dh_flags = DH_F_BYPASS; req.fx.master_mix = 127; req.fx.out_boost = 64;
    for (int i = 0; i < 64; i++) req.fx_in[i] = (i & 1 ? -1 : 1) * (0x12345600 + i * 1000);
    send_and_render(&req, vout, fout, &st);
    for (int i = 0; i < 64; i++) {
        if (fout[i] != req.fx_in[i]) {
            fprintf(stderr, "FAIL: bypass not bit-exact at %d: got 0x%08x want 0x%08x\n", i, fout[i], req.fx_in[i]);
            return 1;
        }
    }
    printf("PASS FX bypass bit-exact\n");

    /* 3. Test Tone-FX -> DigiHalo and DigiHalo -> Tone-FX with impulse */
    for (int order = 0; order < 2; order++) {
        memset(&req, 0, sizeof(req));
        req.fx.slot2_pedal_id = PED_HALO; req.fx.master_mix = 127; req.fx.out_boost = 64;
        req.fx.chain_flags = CHAIN_TFX_EN | CHAIN_DHALO_EN | CHAIN_TFX_LIM_EN | (order ? CHAIN_ORDER_DHALO_FIRST : 0);
        req.fx.dh_knob[0] = 70; req.fx.dh_knob[1] = 10; req.fx.dh_knob[2] = 90; req.fx.dh_knob[3] = 80;
        req.fx.dh_knob[4] = 32; req.fx.dh_knob[5] = 64; req.fx.dh_knob[6] = 40; req.fx.dh_knob[7] = 64;
        req.fx.dh_sec[3] = 64;  req.fx.dh_sec[4] = 64;  req.fx.dh_sec[6] = 64;  req.fx.dh_sec[7] = 127;
        req.fx.dh_opt[0] = 1; /* HALL */
        req.fx.dh_flags  = DH_F_TRAILS;
        req.fx.tfx_fold[0] = 1; req.fx.tfx_fold[1] = 64; req.fx.tfx_fold[2] = 32;
        req.fx.tfx_meter_on = 1;

        int32_t tail_peak = 0;
        for (int b = 0; b < 80; b++) {
            for (int i = 0; i < 64; i++) {
                req.fx_in[i] = (b == 0 && i < 16) ? (0x30000000) : 0;
            }
            send_and_render(&req, vout, fout, &st);
            if (b > 20) {
                int32_t p = peak32(fout, 64);
                if (p > tail_peak) tail_peak = p;
            }
        }
        if (tail_peak < 0x00100000) {
            fprintf(stderr, "FAIL: FX chain order %d reverb tail too quiet (0x%08x)\n", order, tail_peak);
            return 1;
        }
        printf("PASS FX chain order=%d tail_peak=0x%08x blocks=%u\n", order, tail_peak, st.blocks);
    }

    printf("ALL HOST DSP TESTS PASSED!\n");
    return 0;
}
