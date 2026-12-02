#include "bv_mode.h"

#include <string.h>

#include "bv_params.h"

int bv_mode_parse(const char *s) {
    if (!strcmp(s, "PARKED")) return BV_MODE_PARKED;
    if (!strcmp(s, "DRIVE")) return BV_MODE_DRIVE;
    return -1;
}

const char *bv_mode_name(int64_t m) { return m == BV_MODE_PARKED ? "PARKED" : m == BV_MODE_DRIVE ? "DRIVE" : "?"; }

void bv_mode_init(bv_mode_state *m, int64_t initial_mode) {
    memset(m, 0, sizeof *m);
    m->mode = initial_mode;
}

int bv_mode_apply(bv_mode_state *m, int read_rc, uint64_t gen, const bv_mode_req *req) {
    if (read_rc != BV_READ_OK || gen <= m->last_req_gen) return 0;
    m->last_req_gen = gen;
    if (req->mode != BV_MODE_PARKED && req->mode != BV_MODE_DRIVE) { m->rejected++; return 0; }
    if (req->mode == m->mode) return 0;
    m->mode = req->mode;
    m->mode_seq++;
    return 1;
}
