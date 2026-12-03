/* vehicle/diag/wp_logic.h: pure logic of the A8c wake probe (no clock, no I/O). Lateness has lka_steer's definition:
 * woke_us - target_us, both CLOCK_MONOTONIC in integer µs (bvq_now_us), target = t0 + c * period with t0 aligned up
 * to a period multiple after a lead (bv_lka_t0). */
#ifndef WP_LOGIC_H
#define WP_LOGIC_H
#include <stddef.h>
#include <stdint.h>

typedef struct {
    int64_t *lat; /* preallocated */
    size_t cap, n;
    uint64_t drops; /* wakes not stored because the array was full */
} wp_rec;

int64_t wp_t0(int64_t now_us, int64_t lead_us, int64_t period_us);
int64_t wp_target(int64_t t0_us, int64_t period_us, int64_t c);
int64_t wp_lateness(int64_t woke_us, int64_t target_us);
void wp_rec_init(wp_rec *r, int64_t *buf, size_t cap);
int wp_rec_add(wp_rec *r, int64_t lateness_us); /* 0 stored; -1 full (counted in drops) */
uint64_t wp_count_above(const wp_rec *r, int64_t thr_us); /* strictly greater */
int64_t wp_max(const wp_rec *r);
int64_t wp_min(const wp_rec *r);
#endif
