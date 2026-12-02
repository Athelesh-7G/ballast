/* bv_model: the consequence twin and the LKA controller (plan §4A.3). Pure C11.
 * Illustrative consequence model; simplified kinematics; lane-assist contribution only; no driver model;
 * not validated vehicle dynamics. */
#ifndef BV_MODEL_H
#define BV_MODEL_H
#include <stdint.h>
#include "bv_params.h"

typedef struct {
    double e_y;   /* lateral offset from lane centre, m (left positive) */
    double e_psi; /* heading error relative to the road, rad */
    double s;     /* distance along the road, m */
} bv_xstate;

/* The one shared curvature function, used by the plant and the controller. */
double bv_kappa(const bv_params *p, double s);
/* Road-wheel angle clamp to +-delta_max. */
double bv_clamp_delta(const bv_params *p, double delta);
/* One explicit-Euler step of dt seconds at speed v with applied (already clamped) delta. */
void bv_euler(const bv_params *p, bv_xstate *x, double v, double delta, double dt_s);
/* Controller: delta = L*kappa(s) - k_y*e_y - k_psi*e_psi (not clamped here; the plant clamps). */
double bv_ctrl(const bv_params *p, double s, double e_y, double e_psi);
/* Lane departure: |e_y| > departure_m (strict). */
int bv_departed(const bv_params *p, double e_y);
/* Time to lane crossing in ms: (departure - |e_y|) / |e_y_dot| when |e_y_dot| > 0 and moving outward,
 * 0 when already departed, -1 when not approaching the line (infinite). */
double bv_tlc_ms(const bv_params *p, double e_y, double e_y_dot);

/* Plant integrator state. sim_us is the monotonic time the state corresponds to. */
typedef struct {
    int64_t sim_us;
    bv_xstate x;
    int lag;        /* 1 when the last advance needed the remainder step */
    int64_t lag_us; /* length of that remainder step */
    int64_t substeps_last;
} bv_plant;

void bv_plant_init(bv_plant *pl, int64_t now_us);
/* Advance to now_us: 1 ms (substep_us) explicit-Euler sub-steps, at most max_substeps; if more time is
 * left after them, ONE explicit-Euler step over the whole remainder, lag = 1, lag_us = remainder
 * ([ASSUMPTION]: the plan's "single analytic step" is realised as one Euler step; P-A8 proposal).
 * A remainder shorter than one sub-step is carried to the next wake. delta is clamped inside. */
void bv_plant_advance(bv_plant *pl, const bv_params *p, int64_t now_us, double v, double delta);

#endif
