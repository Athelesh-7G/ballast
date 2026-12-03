#include "wp_logic.h"

int64_t wp_t0(int64_t now_us, int64_t lead_us, int64_t period_us) {
    int64_t t = now_us + lead_us;
    return ((t + period_us - 1) / period_us) * period_us; /* same rounding as bv_lka_t0 (vehicle/common/bv_lka.c) */
}
int64_t wp_target(int64_t t0_us, int64_t period_us, int64_t c) { return t0_us + c * period_us; }
int64_t wp_lateness(int64_t woke_us, int64_t target_us) { return woke_us - target_us; }
void wp_rec_init(wp_rec *r, int64_t *buf, size_t cap) { r->lat = buf; r->cap = buf ? cap : 0; r->n = 0; r->drops = 0; }
int wp_rec_add(wp_rec *r, int64_t lateness_us) {
    if (r->n >= r->cap) { r->drops++; return -1; }
    r->lat[r->n++] = lateness_us;
    return 0;
}
uint64_t wp_count_above(const wp_rec *r, int64_t thr_us) {
    uint64_t k = 0;
    for (size_t i = 0; i < r->n; i++) if (r->lat[i] > thr_us) k++;
    return k;
}
int64_t wp_max(const wp_rec *r) {
    int64_t m = INT64_MIN;
    for (size_t i = 0; i < r->n; i++) if (r->lat[i] > m) m = r->lat[i];
    return m;
}
int64_t wp_min(const wp_rec *r) {
    int64_t m = INT64_MAX;
    for (size_t i = 0; i < r->n; i++) if (r->lat[i] < m) m = r->lat[i];
    return m;
}
