/* SPDX-License-Identifier: MIT */
/* QA gate: freestanding ColdFire test of the cpu2/kernel.c three-bus (1-8 / 9-16 / IN L/R)
 * AUX/INSERT mixing law. Built with -DHOST_TEST, linked WITHOUT libc (-nostdlib) and run
 * under Unicorn as real big-endian CFv4e code — same endianness and integer semantics the
 * hardware uses. Verifies: identity => zero delta (dry preserved 100%), scaled send-bus
 * composition, gain wet-delta, zero-send chain skip, TRAILS on zeroed input, legacy INSERT
 * at all-127, MASHUP-forced INSERT, mode-change sweep, saturation boundaries.
 * Runner: tests/test_bus_mix.py (compiles via WSL m68k-linux-gnu-gcc). */
#include <stdint.h>
#include "../common/protocol.h"

extern void init_c(void);
extern void render_c(void);
extern uint32_t host_shared_sram[512];

/* ---- freestanding support: log + libc bits the HOST_TEST kernel expects ---- */
char qa_log[4096];
uint32_t qa_logpos;
volatile int32_t qa_fails;
volatile uint32_t qa_halt;

static void putc_(int c)
{
    if (qa_logpos < sizeof(qa_log) - 1u) qa_log[qa_logpos++] = (char)c;
}
static void puts_(const char *s)
{
    while (*s) putc_(*s++);
}
static void puthex(uint32_t v)
{
    int i;
    for (i = 28; i >= 0; i -= 4) {
        unsigned n = (v >> i) & 0xFu;
        putc_((char)(n < 10u ? '0' + n : 'a' + n - 10u));
    }
}
static void fail_at(int test, int slot, uint32_t got, uint32_t want)
{
    qa_fails++;
    puts_("F");
    putc_('0' + (test / 10) % 10);
    putc_('0' + test % 10);
    puts_(" slot ");
    puthex((uint32_t)slot);
    puts_(" got ");
    puthex(got);
    puts_(" want ");
    puthex(want);
    putc_('\n');
}

void *memcpy(void *dst, const void *src, unsigned long n)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    while (n--) *d++ = *s++;
    return dst;
}
void *memset(void *dst, int v, unsigned long n)
{
    uint8_t *d = (uint8_t *)dst;
    while (n--) *d++ = (uint8_t)v;
    return dst;
}

/* ---- controllable stubs for poly render + FX chain ---- */
static int g_chain_calls;
static int g_chain_mode;             /* 0 identity, 1 gain2 (wrap), 2 set-active-mask */
static int32_t g_chain_in[64];
static uint8_t g_set_active_mask;
static uint16_t g_pmask = 0x00FFu;   /* poly voices active -> FX_OUT always written */
static int32_t g_pf[64], g_pd[64];

void extra_synths_init(void) {}
void poly_init(void) {}
void poly_arp_init(void) {}
void poly_arp_tick(uint16_t t, struct fx_status *st) { (void)t; (void)st; }
int  poly_arp_feed_note(uint8_t mt, uint8_t n, uint8_t v, int on)
{ (void)mt; (void)n; (void)v; (void)on; return 0; }
void poly_arp_set_cfg(uint8_t mt, uint8_t p, uint8_t v) { (void)mt; (void)p; (void)v; }
void poly_arp_set_step(uint8_t mt, uint8_t s, int8_t o, uint8_t on)
{ (void)mt; (void)s; (void)o; (void)on; }
void poly_arp_set_disp_trk(uint8_t mt) { (void)mt; }
void poly_note_on(uint8_t t, uint8_t n, uint8_t v) { (void)t; (void)n; (void)v; }
void poly_note_off(uint8_t t, uint8_t n) { (void)t; (void)n; }
void poly_set_param(uint8_t t, uint8_t p, uint8_t v) { (void)t; (void)p; (void)v; }

uint16_t poly_render_stereo(int32_t *fx, int32_t *dry, uint16_t tempo)
{
    int i;
    (void)tempo;
    for (i = 0; i < 64; i++) { fx[i] = g_pf[i]; dry[i] = g_pd[i]; }
    return g_pmask;
}

void fx_chain_init(void) {}
void fx_chain_apply_delta(const struct ctrl_delta *d) { (void)d; }

void fx_chain_process(int32_t *buf, const struct rack_fx_hdr *hdr, struct fx_status *st,
                      uint32_t t0, uint32_t per)
{
    int i;
    (void)hdr; (void)t0; (void)per;
    g_chain_calls++;
    for (i = 0; i < 64; i++) g_chain_in[i] = buf[i];
    if (g_chain_mode == 1)
        for (i = 0; i < 64; i++) buf[i] = (int32_t)((uint32_t)buf[i] * 2u); /* wrap model */
    st->slot_active_mask = g_set_active_mask;
}

/* ---- reference mirrors of kernel helpers (kernel.c bus_add/bus_sub/bus_scale) ---- */
static int32_t radd(int32_t a, int32_t b)
{
    int32_t s = (int32_t)((uint32_t)a + (uint32_t)b);
    if (((a ^ s) & (b ^ s)) < 0) return a < 0 ? (int32_t)0x80000000 : 0x7fffffff;
    return s;
}
static int32_t rsub(int32_t a, int32_t b)
{
    int32_t s = (int32_t)((uint32_t)a - (uint32_t)b);
    if (((a ^ b) & (a ^ s)) < 0) return a < 0 ? (int32_t)0x80000000 : 0x7fffffff;
    return s;
}
static int32_t rscale(int32_t v, unsigned s)
{
    if (s >= 127u) return v;
    return (v / 127) * (int32_t)s + ((v % 127) * (int32_t)s) / 127;
}

/* ---- block submit mirroring cpu1/audio.c rack_render_master wire format ---- */
static uint32_t g_seq;
static void submit(const uint8_t sends[4], uint8_t hdr_flags, int with_fx,
                   const int32_t fx_in[64])
{
    struct rack_req req;
    uint32_t seq = ++g_seq, sum = seq, i;
    const uint32_t *w;
    memset(&req, 0, sizeof(req));
    req.fx_hdr.flags = hdr_flags;
    if (with_fx) req.fx_hdr.flags |= RK_F_FX_ACTIVE;
    else         req.fx_hdr.flags &= (uint8_t)~RK_F_FX_ACTIVE;
    req.fx_hdr.master_mix = 127;
    req.fx_hdr.out_boost  = 64;      /* unity */
    req.fx_hdr.tempo_bpm120 = 14400; /* 120 BPM: mashup_beat_frames() must never see 0 */
    if (with_fx) for (i = 0; i < 64; i++) req.fx_in[i] = fx_in[i];
    w = (const uint32_t *)&req;
    for (i = 0; i < RACK_REQ_WORDS; i++) {
        host_shared_sram[SH_OFF_REQ_DATA / 4u + i] = w[i];
        if (i < REQ_W_FXIN || i >= REQ_W_FXIN + REQ_W_FXIN_N) sum ^= w[i];
    }
    host_shared_sram[SH_OFF_REQ_SUM / 4u] = sum;
    host_shared_sram[SH_OFF_BUS_SEND / 4u] =
        ((uint32_t)sends[0] << 24) | ((uint32_t)sends[1] << 16) |
        ((uint32_t)sends[2] << 8) | sends[3];
    host_shared_sram[SH_OFF_REQ_SEQ / 4u] = seq;
    render_c();
    if (host_shared_sram[SH_OFF_DONE_SEQ / 4u] != seq) {
        qa_fails++;
        puts_("submit did not complete seq ");
        puthex(seq);
        putc_('\n');
    }
}

static void check(const int32_t *want, const char *tag, int test)
{
    int i;
    (void)tag;
    for (i = 0; i < 64; i++) {
        uint32_t got = host_shared_sram[SH_OFF_FX_OUT / 4u + i];
        if (got != (uint32_t)want[i]) fail_at(test, i, got, (uint32_t)want[i]);
    }
}

void _start_entry(void);

static void test_main(void)
{
    int32_t fx_in[64], want[64];
    uint8_t sends[4];
    int i;

    init_c();
    /* Distinct per-slot patterns: even=L parity, odd=R parity (both stereo covered). */
    for (i = 0; i < 64; i++) {
        fx_in[i] = ((i & 1) ? -1 : 1) * (0x01234500 + i * 0x101);
        g_pf[i]  = ((i & 1) ? -1 : 1) * (0x07654300 - i * 0x83);
        g_pd[i]  = ((i & 1) ?  1 : -1) * (0x00C0FF00 + i * 0x2F);
    }

    /* T1 AUX identity FX: zero delta; output = FULL poly_fx+poly_dry; bus composition. */
    g_chain_mode = 0; g_set_active_mask = 0; g_chain_calls = 0;
    sends[0] = 64; sends[1] = 90; sends[2] = 32; sends[3] = 0;
    submit(sends, 0, 1, fx_in);
    if (g_chain_calls != 1) { qa_fails++; puts_("T1 calls\n"); }
    for (i = 0; i < 64; i++) {
        int32_t exp_in = radd(fx_in[i], rscale(g_pf[i], sends[1]));
        if (g_chain_in[i] != exp_in) fail_at(1, i, (uint32_t)g_chain_in[i], (uint32_t)exp_in);
    }
    for (i = 0; i < 64; i++) want[i] = radd(g_pf[i], g_pd[i]);
    check(want, "aux identity", 1);
    puts_("T1 done\n");

    /* T2 AUX gain-2 FX: out = poly total + wet(= exactly the same bus input). */
    g_chain_mode = 1; g_chain_calls = 0;
    submit(sends, 0, 1, fx_in);
    for (i = 0; i < 64; i++) {
        int32_t in = radd(fx_in[i], rscale(g_pf[i], sends[1]));
        want[i] = radd(radd(g_pf[i], g_pd[i]), rsub((int32_t)((uint32_t)in * 2u), in));
    }
    check(want, "aux gain2", 2);
    puts_("T2 done\n");

    /* T3 Zero sends, no trails: chain skipped, full poly dry returned (stock master intact). */
    g_chain_mode = 0; g_chain_calls = 0; g_set_active_mask = 0;
    sends[0] = 0; sends[1] = 0; sends[2] = 0;
    submit(sends, 0, 1, fx_in);
    if (g_chain_calls != 0) { qa_fails++; puts_("T3 chain ran\n"); }
    for (i = 0; i < 64; i++) want[i] = radd(g_pf[i], g_pd[i]);
    check(want, "zero-send", 3);
    puts_("T3 done\n");

    /* T4 TRAILS: prime with active block (mask becomes 0x05), then zero sends + TRAILS ->
     * chain keeps ringing on ZEROED input; gain2(0)=0 so output stays full poly dry. */
    g_set_active_mask = 0x05; g_chain_calls = 0;
    sends[0] = 64; sends[1] = 64; sends[2] = 64;         /* prime: chain runs, sets mask */
    submit(sends, RK_F_TRAILS, 1, fx_in);
    g_chain_mode = 1;                                     /* gain model makes tail visible */
    sends[0] = 0; sends[1] = 0; sends[2] = 0;
    submit(sends, RK_F_TRAILS, 1, fx_in);
    if (g_chain_calls != 2) { qa_fails++; puts_("T4 calls\n"); }
    for (i = 0; i < 64; i++)
        if (g_chain_in[i] != 0) fail_at(4, i, (uint32_t)g_chain_in[i], 0u);
    for (i = 0; i < 64; i++) want[i] = radd(g_pf[i], g_pd[i]);
    check(want, "trails", 4);
    puts_("T4 done\n");

    /* T5 Legacy INSERT (all sends 127): exact legacy replace-pair avg path + poly_dry. */
    g_chain_mode = 1; g_chain_calls = 0; g_set_active_mask = 0;
    sends[0] = 127; sends[1] = 127; sends[2] = 127;
    submit(sends, 0, 1, fx_in);
    if (g_chain_calls != 1) { qa_fails++; puts_("T5 calls\n"); }
    for (i = 0; i < 64; i++) {
        int32_t s = (fx_in[i] >> 1) + (g_pf[i] >> 1);
        int32_t chain_out, d;
        if (s > 0x3FFFFFFF) s = 0x3FFFFFFF; else if (s < -0x3FFFFFFF) s = -0x3FFFFFFF;
        chain_out = (int32_t)((uint32_t)(s << 1) * 2u);   /* gain stub doubles, wrap */
        d = (chain_out >> 1) + (g_pd[i] >> 1);
        if (d > 0x3FFFFFFF) d = 0x3FFFFFFF; else if (d < -0x3FFFFFFF) d = -0x3FFFFFFF;
        want[i] = d << 1;
    }
    check(want, "insert legacy", 5);
    puts_("T5 done\n");

    /* T6 MASHUP forces INSERT law even with sends < 127 (identity chain, keys=0 passthrough). */
    g_chain_mode = 0; g_chain_calls = 0;
    sends[0] = 40; sends[1] = 40; sends[2] = 40;
    submit(sends, RK_F_MASHUP, 1, fx_in);
    for (i = 0; i < 64; i++) {
        int32_t s = (fx_in[i] >> 1) + (g_pf[i] >> 1);
        int32_t d;
        if (s > 0x3FFFFFFF) s = 0x3FFFFFFF; else if (s < -0x3FFFFFFF) s = -0x3FFFFFFF;
        d = ((s << 1) >> 1) + (g_pd[i] >> 1);             /* identity chain: out=s<<1 */
        if (d > 0x3FFFFFFF) d = 0x3FFFFFFF; else if (d < -0x3FFFFFFF) d = -0x3FFFFFFF;
        want[i] = d << 1;
    }
    check(want, "mashup insert", 6);
    puts_("T6 done\n");

    /* T7 Mode-change sweep insert -> aux -> zero -> aux: no crash, laws re-evalued per block. */
    g_chain_mode = 0;
    {
        static const uint8_t sw[4][4] = {
            {127, 127, 127, 0}, {64, 64, 64, 0}, {0, 0, 0, 0}, {10, 127, 127, 0}
        };
        int b;
        for (b = 0; b < 4; b++) submit(sw[b], 0, 1, fx_in);
    }
    /* last block: aux active, identity -> full poly dry */
    for (i = 0; i < 64; i++) want[i] = radd(g_pf[i], g_pd[i]);
    check(want, "sweep end", 7);
    puts_("T7 done\n");

    /* T8a Saturation INSERT: big same-sign pair must clamp, never wrap negative. */
    g_chain_mode = 0; g_set_active_mask = 0;
    for (i = 0; i < 64; i++) { fx_in[i] = 0x7FFFFFF0; g_pf[i] = 0x00000020; g_pd[i] = 0; }
    sends[0] = 127; sends[1] = 127; sends[2] = 127;
    submit(sends, 0, 1, fx_in);
    for (i = 0; i < 64; i++) {
        int32_t got = (int32_t)host_shared_sram[SH_OFF_FX_OUT / 4u + i];
        if (got < 0) fail_at(8, i, (uint32_t)got, 0x7FFFFFFFu);
    }
    /* T8b Saturation AUX: saturated bus input cancels exactly; dry clamps at max. */
    for (i = 0; i < 64; i++) g_pf[i] = 0x7FFFFFFF;
    sends[1] = 63;                                        /* aux path, s9=63 */
    submit(sends, 0, 1, fx_in);
    for (i = 0; i < 64; i++) {
        uint32_t got = host_shared_sram[SH_OFF_FX_OUT / 4u + i];
        if (got != 0x7FFFFFFFu) fail_at(9, i, got, 0x7FFFFFFFu);
    }
    puts_("T8 done\n");

    puts_(qa_fails == 0 ? "ALL BUS MIX-LAW TESTS PASSED\n" : "BUS MIX-LAW FAILURES:\n");
    if (qa_fails) { putc_('0' + qa_fails % 10); putc_('\n'); }
    qa_halt = 1;
}

void _start_entry(void)
{
    test_main();
    for (;;) {}
}
