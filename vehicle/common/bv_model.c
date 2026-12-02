#include "bv_model.h"

#include <math.h>

double bv_kappa(const bv_params *p, double s) { return s < p->bend_start_m ? 0.0 : p->bend_kappa; }

double bv_clamp_delta(const bv_params *p, double delta) {
    if (delta > p->delta_max) return p->delta_max;
    if (delta < -p->delta_max) return -p->delta_max;
    return delta;
}

void bv_euler(const bv_params *p, bv_xstate *x, double v, double delta, double dt_s) {
    double kappa = bv_kappa(p, x->s);
    double dey = v * sin(x->e_psi);
    double depsi = (v / p->wheelbase_m) * tan(delta) - v * kappa;
    x->e_y += dey * dt_s;
    x->e_psi += depsi * dt_s;
    x->s += v * dt_s;
}

double bv_ctrl(const bv_params *p, double s, double e_y, double e_psi) {
    return p->wheelbase_m * bv_kappa(p, s) - p->k_y * e_y - p->k_psi * e_psi;
}

int bv_departed(const bv_params *p, double e_y) { return fabs(e_y) > p->departure_m; }

double bv_tlc_ms(const bv_params *p, double e_y, double e_y_dot) {
    if (bv_departed(p, e_y)) return 0.0;
    /* approaching the nearer line only if moving away from the centre */
    if (e_y_dot == 0.0 || (e_y > 0 && e_y_dot < 0) || (e_y < 0 && e_y_dot > 0)) return -1.0;
    if (e_y == 0.0 && e_y_dot == 0.0) return -1.0;
    return (p->departure_m - fabs(e_y)) / fabs(e_y_dot) * 1000.0;
}

void bv_plant_init(bv_plant *pl, int64_t now_us) {
    pl->sim_us = now_us;
    pl->x.e_y = pl->x.e_psi = pl->x.s = 0.0;
    pl->lag = 0;
    pl->lag_us = 0;
    pl->substeps_last = 0;
}

void bv_plant_advance(bv_plant *pl, const bv_params *p, int64_t now_us, double v, double delta) {
    double d = bv_clamp_delta(p, delta);
    int64_t n = 0;
    pl->lag = 0;
    pl->lag_us = 0;
    while (n < p->max_substeps && now_us - pl->sim_us >= p->substep_us) {
        bv_euler(p, &pl->x, v, d, (double)p->substep_us * 1e-6);
        pl->sim_us += p->substep_us;
        n++;
    }
    int64_t rem = now_us - pl->sim_us;
    if (n == p->max_substeps && rem >= p->substep_us) {
        bv_euler(p, &pl->x, v, d, (double)rem * 1e-6);
        pl->sim_us = now_us;
        pl->lag = 1;
        pl->lag_us = rem;
    }
    pl->substeps_last = n;
}
