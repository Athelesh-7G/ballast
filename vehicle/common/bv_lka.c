#include "bv_lka.h"

#include "bv_model.h"

void bv_lka_decide(const bv_params *p, int read_rc, const bv_plant_state *ps, int64_t now_us, double last_delta, bv_lka_out *o) {
    o->flags = 0;
    if (read_rc != BV_READ_OK) {
        o->delta = last_delta;
        o->flags = BV_CMDF_STALE_PLANT;
        o->plant_age_us = -1;
        return;
    }
    o->plant_age_us = now_us - ps->plant_ts_us;
    if (o->plant_age_us > p->max_plant_age_us) {
        o->delta = last_delta;
        o->flags = BV_CMDF_STALE_PLANT;
        return;
    }
    if (ps->mode == BV_MODE_PARKED) {
        o->delta = 0.0;
        o->flags = BV_CMDF_INACTIVE;
        return;
    }
    o->delta = bv_ctrl(p, ps->s, ps->e_y, ps->e_psi);
}

int64_t bv_lka_t0(int64_t now_us, int64_t lead_us, int64_t period_us) {
    int64_t t = now_us + lead_us;
    return ((t + period_us - 1) / period_us) * period_us;
}
