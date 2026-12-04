/* bv_status: the mirror_ctl timing + heartbeat status (plan §5.1, §483; the evidence source for F-05b), published in
 * section 6 of the shared region with the existing bv_sec seqlock mechanism (the one lka_steer uses for section 1).
 * Pure C11: no clock, no OS calls; host-tested (tests/vehicle/test_status.c). All times in µs. */
#ifndef BV_STATUS_H
#define BV_STATUS_H
#include <stdint.h>
#include "bv_shm.h"

enum { BV_MS_STARTING = 0, BV_MS_RUNNING = 1, BV_MS_DONE = 2 };

void bv_mirror_status_init(bv_mirror_status *s, int64_t t0_us, int64_t period_us);
/* One completed cycle: heartbeat +1, the cycle's release/completion/response, cumulative late and warn, RUNNING. */
void bv_mirror_status_update(bv_mirror_status *s, int64_t cycle, int64_t release_us, int64_t completion_us, int late, int warn);
/* Orderly end: state DONE (not a cycle: the heartbeat does not change). */
void bv_mirror_status_finish(bv_mirror_status *s);
/* Reader: a consistent copy of section 6 (bounded: BV_SEQ_RETRIES attempts). BV_READ_OK / INVALID (never written) /
 * UNAVAILABLE (no consistent copy; a write was in progress every time). Loads only: works on a PROT_READ mapping. */
int bv_mirror_status_read(const bv_region *r, bv_mirror_status *out, uint64_t *gen_out);
/* Age of the last heartbeat (its completion stamp) at now; -1 if never published (last_us < 0). */
int64_t bv_status_age_us(int64_t now_us, int64_t last_us);
/* Plan §5.3 staleness, boundary inclusive: 1 if never published or now - last >= max_age; 0 otherwise (also when the
 * reader's clock is before the stamp, age < 0). */
int bv_status_stale(int64_t now_us, int64_t last_us, int64_t max_age_us);
#endif
