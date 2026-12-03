#include "bv_params.h"
#include "bv_limits.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef enum { K_I64, K_F64, K_MODE } kind_t;
typedef struct {
    const char *name;
    kind_t kind;
    size_t off;
} key_t_;

#define I(f) {#f, K_I64, offsetof(bv_params, f)}
#define F(f) {#f, K_F64, offsetof(bv_params, f)}
static const key_t_ KEYS[] = {
    I(period_us), I(deadline_us), I(warn_us), I(work_us), I(start_lead_us), I(max_plant_age_us), F(k_y), F(k_psi),
    I(ring_capacity), I(degrade_window), I(degrade_late), I(unavail_window), I(unavail_late), I(degraded_max_us),
    I(recover_window), I(unavail_recover_window), I(ramp_us), I(wake_us), I(substep_us), I(max_substeps), F(v_mps),
    F(wheelbase_m), F(bend_start_m), F(bend_kappa), F(delta_max), F(departure_m), {"initial_mode", K_MODE, offsetof(bv_params, initial_mode)},
    I(lka_cpu), I(lka_prio), I(gw_cpu), I(gw_prio), I(plant_cpu), I(plant_prio), I(timer_pulse_prio), I(max_duration_s),
    I(attach_timeout_us), I(end_grace_us), I(lka_rec_cap), I(gw_rec_cap), I(plant_rec_cap), I(region_attach_timeout_us),
};
#undef I
#undef F
enum { NKEYS = (int)(sizeof KEYS / sizeof KEYS[0]) };

int bv_params_key_count(void) { return NKEYS; }

static int fail(char *err, size_t errn, const char *msg, const char *detail) {
    if (err && errn) snprintf(err, errn, "%s%s%s", msg, detail ? ": " : "", detail ? detail : "");
    return -1;
}

static int parse_value(const key_t_ *k, const char *v, bv_params *out) {
    char *end = NULL;
    errno = 0;
    if (k->kind == K_I64) {
        long long x = strtoll(v, &end, 10);
        if (errno || end == v || *end) return -1;
        *(int64_t *)((char *)out + k->off) = (int64_t)x;
    } else if (k->kind == K_F64) {
        double x = strtod(v, &end);
        if (errno || end == v || *end || !isfinite(x)) return -1;
        *(double *)((char *)out + k->off) = x;
    } else {
        if (!strcmp(v, "DRIVE")) *(int64_t *)((char *)out + k->off) = BV_MODE_DRIVE;
        else if (!strcmp(v, "PARKED")) *(int64_t *)((char *)out + k->off) = BV_MODE_PARKED;
        else return -1;
    }
    return 0;
}

int bv_params_parse(const char *text, size_t len, bv_params *out, char *err, size_t errn) {
    unsigned char seen[NKEYS];
    memset(seen, 0, sizeof seen);
    memset(out, 0, sizeof *out);
    size_t i = 0;
    while (i < len) {
        size_t j = i;
        while (j < len && text[j] != '\n') j++;
        char line[160];
        size_t n = j - i;
        if (n >= sizeof line) return fail(err, errn, "line too long", NULL);
        memcpy(line, text + i, n);
        line[n] = 0;
        if (n && line[n - 1] == '\r') line[--n] = 0;
        i = j + 1;
        if (n == 0 || line[0] == '#') continue;
        char *eq = strchr(line, '=');
        if (!eq) return fail(err, errn, "line without '='", line);
        *eq = 0;
        const char *key = line, *val = eq + 1;
        int idx = -1;
        for (int k = 0; k < NKEYS; k++)
            if (!strcmp(KEYS[k].name, key)) { idx = k; break; }
        if (idx < 0) return fail(err, errn, "unknown key", key);
        if (seen[idx]) return fail(err, errn, "duplicate key", key);
        if (parse_value(&KEYS[idx], val, out)) return fail(err, errn, "bad value for key", key);
        seen[idx] = 1;
    }
    for (int k = 0; k < NKEYS; k++)
        if (!seen[k]) return fail(err, errn, "missing key", KEYS[k].name);
    return bv_params_validate(out, err, errn);
}

#define REQ(cond, msg) \
    do { if (!(cond)) return fail(err, errn, "invalid parameters", msg); } while (0)

int bv_params_validate(const bv_params *p, char *err, size_t errn) {
    REQ(p->period_us > 0 && p->deadline_us > 0 && p->deadline_us <= p->period_us, "need 0 < deadline_us <= period_us");
    REQ(p->warn_us > 0 && p->warn_us < p->deadline_us, "need 0 < warn_us < deadline_us");
    REQ(p->work_us >= 0 && p->work_us < p->deadline_us, "need 0 <= work_us < deadline_us");
    REQ(p->start_lead_us > 0, "start_lead_us > 0");
    REQ(p->max_plant_age_us > 0, "max_plant_age_us > 0");
    REQ(p->ring_capacity >= 1 && p->ring_capacity <= BV_RING_MAX, "ring_capacity in [1, BV_RING_MAX]");
    REQ(p->degrade_window >= 1 && p->degrade_window <= BV_HIST_MAX, "degrade_window in [1, BV_HIST_MAX]");
    REQ(p->unavail_window >= 1 && p->unavail_window <= BV_HIST_MAX, "unavail_window in [1, BV_HIST_MAX]");
    REQ(p->recover_window >= 1 && p->recover_window <= BV_HIST_MAX, "recover_window in [1, BV_HIST_MAX]");
    REQ(p->unavail_recover_window >= 1 && p->unavail_recover_window <= BV_HIST_MAX, "unavail_recover_window in [1, BV_HIST_MAX]");
    REQ(p->degrade_late >= 1 && p->degrade_late <= p->degrade_window, "degrade_late in [1, degrade_window]");
    REQ(p->unavail_late >= 1 && p->unavail_late <= p->unavail_window, "unavail_late in [1, unavail_window]");
    REQ(p->degraded_max_us > 0, "degraded_max_us > 0");
    REQ(p->ramp_us >= p->period_us && p->ramp_us % p->period_us == 0, "ramp_us a positive multiple of period_us");
    REQ(p->wake_us > 0 && p->substep_us > 0 && p->max_substeps >= 1, "plant wake/substep/max_substeps");
    REQ(p->v_mps >= 0 && p->wheelbase_m > 0 && p->bend_start_m >= 0 && p->delta_max > 0 && p->departure_m > 0, "plant model values");
    REQ(p->lka_cpu >= 0 && p->lka_cpu < 32 && p->gw_cpu >= 0 && p->gw_cpu < 32 && p->plant_cpu >= 0 && p->plant_cpu < 32, "cpu in [0, 31]");
    REQ(p->lka_prio >= 1 && p->lka_prio <= 255 && p->gw_prio >= 1 && p->gw_prio <= 255 && p->plant_prio >= 1 && p->plant_prio <= 255 &&
            p->timer_pulse_prio >= 1 && p->timer_pulse_prio <= 255,
        "priority in [1, 255]");
    REQ(p->max_duration_s >= 1 && p->attach_timeout_us > 0 && p->end_grace_us >= 0 && p->region_attach_timeout_us > 0, "run values");
    REQ(p->lka_rec_cap >= 1 && p->gw_rec_cap >= 1 && p->plant_rec_cap >= 1, "record capacities >= 1");
    return 0;
}
