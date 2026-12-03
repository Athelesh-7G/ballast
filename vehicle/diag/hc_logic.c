/* vehicle/diag/hc_logic.c: pure logic of the A8b hiccup detector (see hc_logic.h). */
#include "hc_logic.h"
#include <string.h>

uint64_t hc_cyc_to_ns(uint64_t dc, uint64_t cps) {
    if (cps == 0) return 0;
    unsigned __int128 v = ((unsigned __int128)dc * 1000000000u) / cps;
    return v > UINT64_MAX ? UINT64_MAX : (uint64_t)v;
}

uint64_t hc_us_to_cycles(uint32_t us, uint64_t cps) {
    return (uint64_t)(((unsigned __int128)us * cps) / 1000000u);
}

int hc_anchor_from(int64_t t_a, uint64_t c, int64_t t_b, hc_anchor *out) {
    if (t_b < t_a) return -1;
    int64_t w = t_b - t_a;
    out->mono_ns = t_a + w / 2;
    out->cycles = c;
    out->err_ns = (w + 1) / 2;
    return 0;
}

int64_t hc_conv(uint64_t c, const hc_anchor *a, uint64_t cps) {
    return a->mono_ns + (int64_t)hc_cyc_to_ns(c - a->cycles, cps);
}

int hc_timebase_check(const hc_anchor *s, const hc_anchor *e, uint64_t cps_sys, double tol, double *rel) {
    int64_t dt = e->mono_ns - s->mono_ns;
    if (dt <= 0 || cps_sys == 0) { if (rel) *rel = 0; return 0; }
    double meas = (double)(e->cycles - s->cycles) * 1e9 / (double)dt;
    double r = meas / (double)cps_sys - 1.0;
    if (rel) *rel = r;
    return (r <= tol && r >= -tol) ? 1 : 0;
}

void hc_rec_init(hc_rec *r, hc_gap *g, size_t cap, uint64_t *hist, size_t hist_n, uint64_t thr) {
    memset(r, 0, sizeof *r);
    r->g = g; r->cap = cap; r->hist = hist; r->hist_n = hist_n; r->thr = thr;
    memset(hist, 0, hist_n * sizeof *hist);
}

void hc_rec_step(hc_rec *r, uint64_t prev, uint64_t cur) {
    uint64_t d = cur - prev;
    r->iters++;
    if (d > r->thr) {
        if (r->n < r->cap) { r->g[r->n].c0 = prev; r->g[r->n].c1 = cur; r->n++; }
        else r->drops++;
    } else if (d < r->hist_n) r->hist[d]++;
    else r->hist_over++;
}

uint64_t hc_rec_iter_min(const hc_rec *r) {
    for (size_t i = 0; i < r->hist_n; i++) if (r->hist[i]) return i;
    return UINT64_MAX;
}

uint64_t hc_rec_iter_median(const hc_rec *r) {
    uint64_t total = r->hist_over;
    for (size_t i = 0; i < r->hist_n; i++) total += r->hist[i];
    if (total == 0) return UINT64_MAX;
    uint64_t want = (total + 1) / 2, seen = 0; /* lower median: element number ceil(total/2) */
    for (size_t i = 0; i < r->hist_n; i++) { seen += r->hist[i]; if (seen >= want) return i; }
    return UINT64_MAX; /* median lies in the overflow bin: not resolvable */
}
