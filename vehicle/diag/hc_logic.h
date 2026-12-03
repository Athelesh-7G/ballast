/* vehicle/diag/hc_logic.h: pure logic of the A8b hiccup detector (no clock, no I/O, no allocation).
 * Timebase: a ClockCycles() value c is placed on the CLOCK_MONOTONIC axis by
 *   conv(c) = anchor.mono_ns + (c - anchor.cycles) * 1e9 / cycles_per_sec
 * with a modular 64-bit delta (a wrapped counter gives the right small delta) and a 128-bit product. */
#ifndef HC_LOGIC_H
#define HC_LOGIC_H
#include <stddef.h>
#include <stdint.h>

typedef struct {
    int64_t mono_ns;  /* (t_a + t_b) / 2, rounded down */
    uint64_t cycles;  /* ClockCycles() read between t_a and t_b */
    int64_t err_ns;   /* (t_b - t_a) / 2, rounded up: bounds the placement error of this anchor */
} hc_anchor;

typedef struct { uint64_t c0, c1; } hc_gap; /* consecutive reads c_(i-1), c_i with c_i - c_(i-1) > threshold */

typedef struct {
    hc_gap *g;
    size_t cap, n;
    uint64_t drops;      /* gaps seen while the array was full (recording stopped) */
    uint64_t thr;        /* threshold in cycles; a gap is a delta strictly greater */
    uint64_t *hist;      /* histogram of normal deltas, 1-cycle bins [0, hist_n) */
    size_t hist_n;
    uint64_t hist_over;  /* normal deltas >= hist_n */
    uint64_t iters;      /* all deltas seen */
} hc_rec;

uint64_t hc_cyc_to_ns(uint64_t dc, uint64_t cps);         /* floor(dc * 1e9 / cps); saturates; 0 if cps == 0 */
uint64_t hc_us_to_cycles(uint32_t us, uint64_t cps);       /* floor(us * cps / 1e6) */
int hc_anchor_from(int64_t t_a, uint64_t c, int64_t t_b, hc_anchor *out); /* -1 if t_b < t_a */
int64_t hc_conv(uint64_t c, const hc_anchor *a, uint64_t cps);
/* 1 if |cps_measured / cps_sys - 1| <= tol (rel returned either way), 0 otherwise or if no time elapsed */
int hc_timebase_check(const hc_anchor *s, const hc_anchor *e, uint64_t cps_sys, double tol, double *rel);

void hc_rec_init(hc_rec *r, hc_gap *g, size_t cap, uint64_t *hist, size_t hist_n, uint64_t thr);
void hc_rec_step(hc_rec *r, uint64_t prev, uint64_t cur);
uint64_t hc_rec_iter_min(const hc_rec *r);    /* UINT64_MAX if no normal delta in the histogram */
uint64_t hc_rec_iter_median(const hc_rec *r); /* lower median over histogram bins; UINT64_MAX if none */
#endif
