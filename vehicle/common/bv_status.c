/* bv_status: see bv_status.h. */
#include "bv_status.h"
#include <string.h>

void bv_mirror_status_init(bv_mirror_status *s, int64_t t0_us, int64_t period_us) {
    memset(s, 0, sizeof *s);
    s->t0_us = t0_us;
    s->period_us = period_us;
    s->cycle = -1;
    s->release_us = s->completion_us = s->response_us = -1;
    s->state = BV_MS_STARTING;
}

void bv_mirror_status_update(bv_mirror_status *s, int64_t cycle, int64_t release_us, int64_t completion_us, int late, int warn) {
    s->cycle = cycle;
    s->heartbeat++;
    s->release_us = release_us;
    s->completion_us = completion_us;
    s->response_us = completion_us - release_us;
    s->late_total += late ? 1 : 0;
    s->warn_total += warn ? 1 : 0;
    s->state = BV_MS_RUNNING;
}

void bv_mirror_status_finish(bv_mirror_status *s) { s->state = BV_MS_DONE; }

int bv_mirror_status_read(const bv_region *r, bv_mirror_status *out, uint64_t *gen_out) {
    return bv_sec_read(&r->mirror, out, sizeof *out, BV_SEQ_RETRIES, gen_out);
}

int64_t bv_status_age_us(int64_t now_us, int64_t last_us) { return last_us < 0 ? -1 : now_us - last_us; }

int bv_status_stale(int64_t now_us, int64_t last_us, int64_t max_age_us) {
    if (last_us < 0) return 1;
    return now_us - last_us >= max_age_us;
}
