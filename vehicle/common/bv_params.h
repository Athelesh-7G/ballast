/* bv_params: the A8 runtime parameter set (pure C11; no I/O).
 * Every field has exactly one source: config/functions.json, rendered to key=value text by
 * scripts/lib/a8-params.py. There are no defaults here: a missing, duplicate or unknown key is an error.
 * Origins of the values: docs/VEHICLE_HARNESS.md section 1. */
#ifndef BV_PARAMS_H
#define BV_PARAMS_H
#include <stddef.h>
#include <stdint.h>

enum { BV_MODE_PARKED = 0, BV_MODE_DRIVE = 1 };

typedef struct {
    /* lka_steer profile and controller (plan §4A.1, §4A.3) */
    int64_t period_us, deadline_us, warn_us;
    int64_t work_us;          /* synthetic computation load per cycle (gate crit: ~1 ms) [ASSUMPTION] */
    int64_t start_lead_us;    /* t0 = now + lead, rounded up to a multiple of the period */
    int64_t max_plant_age_us; /* plant input older than this is stale (plan §4A.3: 20 ms) */
    double k_y, k_psi;
    /* actuator_gw: command ring and state machine (plan §4A.2) */
    int64_t ring_capacity;
    int64_t degrade_window, degrade_late;
    int64_t unavail_window, unavail_late, degraded_max_us;
    int64_t recover_window, unavail_recover_window;
    int64_t ramp_us;
    /* vehicle_plant (plan §4A.3) */
    int64_t wake_us, substep_us, max_substeps;
    double v_mps, wheelbase_m, bend_start_m, bend_kappa, delta_max, departure_m;
    int64_t initial_mode;
    /* placement (plan §5.2) */
    int64_t lka_cpu, lka_prio, gw_cpu, gw_prio, plant_cpu, plant_prio, timer_pulse_prio;
    /* run */
    int64_t max_duration_s, attach_timeout_us, end_grace_us;
    int64_t region_attach_timeout_us; /* A8c: bounded wait of the region attach (bv_region_attach_wait) */
    int64_t lka_rec_cap, gw_rec_cap, plant_rec_cap;
} bv_params;

/* Parses key=value lines ('#' starts a comment line; blank lines ignored). Returns 0 on success; on error
 * returns -1 and writes a one-line reason into err. Every key must appear exactly once. */
int bv_params_parse(const char *text, size_t len, bv_params *out, char *err, size_t errn);

/* Range and consistency checks; 0 if valid, else -1 with a reason. Called by bv_params_parse. */
int bv_params_validate(const bv_params *p, char *err, size_t errn);

/* Number of keys a complete parameter file must contain. */
int bv_params_key_count(void);

#endif
