/* vehicle/diag/p0_logic.c: pure logic of the P0 reaction-probe stub (see p0_logic.h). */
#include "p0_logic.h"

int64_t p0_t0(int64_t now_us, int64_t lead_us, int64_t period_us) {
    int64_t t = now_us + lead_us;
    int64_t r = t % period_us;
    return r ? t + (period_us - r) : t;
}

int64_t p0_release(int64_t t0_us, int64_t period_us, int64_t k) { return t0_us + k * period_us; }

void p0_rec_init(p0_rec *r, int64_t *rel, int64_t *wake, size_t cap) {
    r->rel = rel;
    r->wake = wake;
    r->cap = cap;
    r->n = 0;
    r->drops = 0;
    r->skipped = 0;
}

int p0_rec_add(p0_rec *r, int64_t rel_us, int64_t wake_us) {
    if (r->n >= r->cap) {
        r->drops++;
        return -1;
    }
    r->rel[r->n] = rel_us;
    r->wake[r->n] = wake_us;
    r->n++;
    return 0;
}

int64_t p0_next(p0_rec *r, int64_t t0_us, int64_t period_us, int64_t k, int64_t now_us, int64_t limit) {
    int64_t j = k + 1;
    if (j < limit && p0_release(t0_us, period_us, j) < now_us) {
        /* smallest j with t0 + j * period >= now: ceil((now - t0) / period) */
        int64_t need = (now_us - t0_us + period_us - 1) / period_us;
        j = need > j ? need : j;
        if (j > limit) j = limit;
        r->skipped += (uint64_t)(j - k - 1);
    }
    return j;
}
