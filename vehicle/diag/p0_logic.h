/* vehicle/diag/p0_logic.h: pure logic of the P0 reaction-probe stub (PROMPT 24 E2; plan §5.2, §13 A). No clock, no
 * I/O. Releases lie on an absolute grid release(k) = t0 + k * period (integer µs, CLOCK_MONOTONIC); t0 is aligned up
 * to a period multiple after a lead, as lka_steer's bv_lka_t0 and the A8c wake probe. Latency = wake - release. If
 * the stub falls behind, every release whose time has already passed when it is ready for the next one is SKIPPED
 * (counted, never slept on); the grid itself never shifts. */
#ifndef P0_LOGIC_H
#define P0_LOGIC_H
#include <stddef.h>
#include <stdint.h>

typedef struct {
    int64_t *rel, *wake; /* preallocated, cap entries each */
    size_t cap, n;
    uint64_t drops;   /* cycles not stored because the arrays were full */
    uint64_t skipped; /* releases skipped because they had passed (p0_next) */
} p0_rec;

int64_t p0_t0(int64_t now_us, int64_t lead_us, int64_t period_us);
int64_t p0_release(int64_t t0_us, int64_t period_us, int64_t k);
void p0_rec_init(p0_rec *r, int64_t *rel, int64_t *wake, size_t cap);
int p0_rec_add(p0_rec *r, int64_t rel_us, int64_t wake_us); /* 0 stored; -1 full (counted in drops) */
/* The index of the next release to sleep on after release k was handled and the clock reads now_us: the smallest
 * j > k with release(j) >= now_us, capped at limit (the number of releases of the run). Every index in (k, j) is a
 * skipped release and is added to r->skipped. */
int64_t p0_next(p0_rec *r, int64_t t0_us, int64_t period_us, int64_t k, int64_t now_us, int64_t limit);
#endif
