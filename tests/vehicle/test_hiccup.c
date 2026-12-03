/* Host tests of the A8b hiccup-detector logic (vehicle/diag/hc_logic.c): timebase conversion, anchors,
 * timebase validation, gap recording with a preallocated array, iteration-cost statistics. */
#include <stdint.h>
#include <string.h>
#include "../../vehicle/diag/hc_logic.h"
#include "bvtest.h"

#define CPS 2496423461ULL /* the guest's syspage value (PLATFORM_FACTS A8 (e)(f)); any value works */

TEST(cyc_to_ns_basic_and_zero) {
    CHECK(hc_cyc_to_ns(0, CPS) == 0);                       /* zero delta */
    CHECK(hc_cyc_to_ns(CPS, CPS) == 1000000000ULL);         /* one second */
    CHECK(hc_cyc_to_ns(CPS / 1000, CPS) == 999999);         /* truncation, never rounds up */
    CHECK(hc_cyc_to_ns(1000, 1000000000ULL) == 1000);       /* 1 GHz: cycles == ns */
    CHECK(hc_cyc_to_ns(5, 0) == 0);                         /* negative: cps 0 is not divided by */
}

TEST(cyc_to_ns_no_overflow_for_large_deltas) {
    /* a 64-bit multiply would overflow here (dc * 1e9 > 2^64); 128-bit arithmetic must not */
    uint64_t dc = 1ULL << 62;
    uint64_t want = (uint64_t)(((unsigned __int128)dc * 1000000000u) / CPS);
    CHECK(hc_cyc_to_ns(dc, CPS) == want);
    CHECK(hc_cyc_to_ns(dc, CPS) > (uint64_t)1e18); /* about 1.85e18 ns */
    CHECK(hc_cyc_to_ns(UINT64_MAX, 1000000000ULL) == UINT64_MAX);
}

TEST(conv_uses_anchor_and_handles_wrap) {
    hc_anchor a;
    hc_anchor_from(1000000, 500, 1000040, &a);
    CHECK(a.mono_ns == 1000020 && a.err_ns == 20 && a.cycles == 500);
    CHECK(hc_conv(500, &a, CPS) == 1000020);                         /* zero delta -> the anchor itself */
    CHECK(hc_conv(500 + CPS, &a, CPS) == 1000020 + 1000000000LL);
    /* wrapped counter: anchor at 2^64 - 10, value 19 after the wrap: modular delta 10 + 19 = 29 cycles */
    hc_anchor w;
    hc_anchor_from(0, UINT64_MAX - 9, 0, &w);
    CHECK(hc_conv(19, &w, 1000000000ULL) == 29);
    CHECK(hc_conv(UINT64_MAX, &w, 1000000000ULL) == 9); /* before the wrap */
    /* odd bracket: the error is rounded up (conservative), the midpoint rounded down */
    hc_anchor o;
    hc_anchor_from(100, 7, 103, &o);
    CHECK(o.mono_ns == 101 && o.err_ns == 2);
    /* negative: a reversed bracket (clock went backwards) is flagged invalid */
    hc_anchor r;
    CHECK(hc_anchor_from(200, 7, 100, &r) != 0);
}

TEST(timebase_validation) {
    hc_anchor s, e;
    hc_anchor_from(0, 0, 0, &s);
    hc_anchor_from(10000000000LL, 10 * CPS, 10000000000LL, &e); /* exactly CPS */
    double rel = -1;
    CHECK(hc_timebase_check(&s, &e, CPS, 1e-4, &rel) == 1 && fabs(rel) < 1e-12);
    hc_anchor_from(10000000000LL, 10 * CPS + 10 * CPS / 20000, 10000000000LL, &e); /* +5e-5: inside */
    CHECK(hc_timebase_check(&s, &e, CPS, 1e-4, &rel) == 1);
    CHECK_NEAR(rel, 5e-5, 1e-9);
    hc_anchor_from(10000000000LL, 10 * CPS + 10 * CPS / 5000, 10000000000LL, &e); /* +2e-4: outside */
    CHECK(hc_timebase_check(&s, &e, CPS, 1e-4, &rel) == 0);
    CHECK_NEAR(rel, 2e-4, 1e-9);
    hc_anchor_from(10000000000LL, 10 * CPS - 10 * CPS / 5000, 10000000000LL, &e); /* -2e-4: outside */
    CHECK(hc_timebase_check(&s, &e, CPS, 1e-4, &rel) == 0);
    hc_anchor_from(0, 5, 0, &e); /* no elapsed time: invalid, never a division by zero */
    CHECK(hc_timebase_check(&s, &e, CPS, 1e-4, &rel) == 0);
}

TEST(us_to_cycles) {
    CHECK(hc_us_to_cycles(50, 1000000000ULL) == 50000);
    CHECK(hc_us_to_cycles(50, CPS) == (uint64_t)(((unsigned __int128)50 * CPS) / 1000000));
    CHECK(hc_us_to_cycles(0, CPS) == 0);
}

TEST(recorder_records_gaps_above_threshold_only) {
    static hc_gap g[4];
    static uint64_t hist[64];
    hc_rec r;
    hc_rec_init(&r, g, 4, hist, 64, 100);
    hc_rec_step(&r, 1000, 1020);  /* 20: normal */
    hc_rec_step(&r, 1020, 1120);  /* 100: == threshold, normal (strictly greater records) */
    hc_rec_step(&r, 1120, 1221);  /* 101: gap */
    hc_rec_step(&r, 1221, 1300);  /* 79: normal but >= hist size -> overflow bin */
    CHECK(r.n == 1 && g[0].c0 == 1120 && g[0].c1 == 1221);
    CHECK(r.iters == 4 && r.drops == 0);
    CHECK(hist[20] == 1 && r.hist_over == 2); /* 100 and 79 are >= 64 */
}

TEST(recorder_overflow_counts_drops_and_never_writes_past_capacity) {
    static hc_gap g[3];
    static uint64_t hist[8];
    hc_rec r;
    memset(g, 0xAB, sizeof g);
    hc_rec_init(&r, g, 2, hist, 8, 10); /* capacity 2 of a 3-element array */
    for (uint64_t i = 0; i < 5; i++) hc_rec_step(&r, i * 100, i * 100 + 50);
    CHECK(r.n == 2 && r.drops == 3);
    uint8_t sentinel[sizeof g[2]];
    memset(sentinel, 0xAB, sizeof sentinel);
    CHECK(memcmp(&g[2], sentinel, sizeof sentinel) == 0); /* element beyond capacity untouched */
}

TEST(iteration_cost_min_and_median) {
    static hc_gap g[1];
    static uint64_t hist[100];
    hc_rec r;
    hc_rec_init(&r, g, 1, hist, 100, 1000);
    uint64_t c = 0;
    uint64_t steps[] = {30, 25, 25, 40, 25, 31, 99};
    for (size_t i = 0; i < sizeof steps / sizeof steps[0]; i++) { hc_rec_step(&r, c, c + steps[i]); c += steps[i]; }
    CHECK(hc_rec_iter_min(&r) == 25);
    CHECK(hc_rec_iter_median(&r) == 30); /* sorted 25 25 25 30 31 40 99: 4th of 7 */
    hc_rec e;
    hc_rec_init(&e, g, 1, hist, 100, 1000);
    CHECK(hc_rec_iter_min(&e) == UINT64_MAX && hc_rec_iter_median(&e) == UINT64_MAX); /* no data */
}

int main(void) {
    RUN(cyc_to_ns_basic_and_zero);
    RUN(cyc_to_ns_no_overflow_for_large_deltas);
    RUN(conv_uses_anchor_and_handles_wrap);
    RUN(timebase_validation);
    RUN(us_to_cycles);
    RUN(recorder_records_gaps_above_threshold_only);
    RUN(recorder_overflow_counts_drops_and_never_writes_past_capacity);
    RUN(iteration_cost_min_and_median);
    DONE();
}
