/* mc_logic: pure logic of mirror_ctl (A10). See mc_logic.h. */
#include "mc_logic.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int num(const char *s, long long lo, long long hi, int64_t *v) {
    char *e;
    if (!s || !*s) return -1;
    errno = 0;
    long long x = strtoll(s, &e, 10);
    if (errno || *e || x < lo || x > hi) return -1;
    *v = x;
    return 0;
}

static int run_id_ok(const char *s) {
    size_t n = strlen(s);
    if (n < 1 || n > 40) return 0;
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return 0;
    }
    return 1;
}

int mc_parse_args(int argc, char **argv, mc_cfg *c, char *err, size_t errlen) {
    mc_cfg d = {-1, 50, 50000, 40000, 30000, 1000, 200000, -1, NULL, NULL, NULL, 1};
    int64_t v;
    for (int i = 1; i < argc; i += 2) {
        const char *k = argv[i];
        if (i + 1 >= argc) { snprintf(err, errlen, "option %s needs a value", k); return -1; }
        const char *s = argv[i + 1];
        if (!strcmp(k, "--cpu")) { if (num(s, 0, 31, &v)) goto bad; d.cpu = (int)v; }
        else if (!strcmp(k, "--prio")) { if (num(s, 1, 255, &v)) goto bad; d.prio = (int)v; }
        else if (!strcmp(k, "--period-us")) { if (num(s, 1000, 10000000, &v)) goto bad; d.period_us = v; }
        else if (!strcmp(k, "--deadline-us")) { if (num(s, 1, 10000000, &v)) goto bad; d.deadline_us = v; }
        else if (!strcmp(k, "--warn-us")) { if (num(s, 1, 10000000, &v)) goto bad; d.warn_us = v; }
        else if (!strcmp(k, "--work-us")) { if (num(s, 1, 10000000, &v)) goto bad; d.work_us = v; }
        else if (!strcmp(k, "--start-lead-us")) { if (num(s, 0, 10000000, &v)) goto bad; d.start_lead_us = v; }
        else if (!strcmp(k, "--duration-s")) { if (num(s, 1, 3600, &v)) goto bad; d.duration_s = v; }
        else if (!strcmp(k, "--run-id")) { if (!run_id_ok(s)) goto bad; d.run_id = s; }
        else if (!strcmp(k, "--out")) { d.out = s; }
        else if (!strcmp(k, "--params")) { if (!*s) goto bad; d.params = s; }
        else if (!strcmp(k, "--status")) { if (!strcmp(s, "on")) d.status = 1; else if (!strcmp(s, "off")) d.status = 0; else goto bad; }
        else { snprintf(err, errlen, "unknown option %s", k); return -1; }
        continue;
    bad:
        snprintf(err, errlen, "bad value for %s: %s", k, s);
        return -1;
    }
    if (d.cpu < 0) { snprintf(err, errlen, "--cpu is required"); return -1; }
    if (!d.run_id) { snprintf(err, errlen, "--run-id is required"); return -1; }
    if (d.duration_s < 1) { snprintf(err, errlen, "--duration-s is required"); return -1; }
    if (!(d.warn_us <= d.deadline_us && d.deadline_us <= d.period_us)) { snprintf(err, errlen, "need warn <= deadline <= period"); return -1; }
    if (d.work_us >= d.period_us) { snprintf(err, errlen, "need work < period"); return -1; }
    if (d.status && !d.params) { snprintf(err, errlen, "--params is required for the status section (or --status off)"); return -1; }
    *c = d;
    return 0;
}

int64_t mc_t0(int64_t now_us, int64_t lead_us, int64_t period_us) {
    int64_t t = now_us + lead_us;
    return ((t + period_us - 1) / period_us) * period_us;
}

int64_t mc_release(int64_t t0_us, int64_t period_us, int64_t k) { return t0_us + k * period_us; }

void mc_classify(int64_t response_us, int64_t deadline_us, int64_t warn_us, int *late, int *warn) {
    *late = response_us > deadline_us;
    *warn = response_us > warn_us;
}

void mc_counters_init(mc_counters *m, int samples, int budget) {
    memset(m, 0, sizeof *m);
    m->samples = samples;
    m->budget = budget;
}

void mc_counters_add(mc_counters *m, int late, int warn) {
    m->cycles++;
    m->late += late != 0;
    m->warn += warn != 0;
    m->win_late += late != 0;
    if (++m->win_n == m->samples) {
        m->windows++;
        if (m->win_late > m->max_win_late) m->max_win_late = m->win_late;
        if (m->win_late > m->budget) m->windows_over_budget++;
        m->win_late = 0;
        m->win_n = 0;
    }
}

double mc_mirror_period(double angle_deg, double rate_deg_s, int64_t period_us, double limit_deg, uint64_t substeps) {
    if (substeps < 1) substeps = 1;
    double dt = (double)period_us / 1e6 / (double)substeps, a = angle_deg;
    for (uint64_t i = 0; i < substeps; i++) {
        a += rate_deg_s * dt;
        if (a > limit_deg) a = limit_deg;
        if (a < -limit_deg) a = -limit_deg;
    }
    return a;
}

double mc_command_rate(int64_t k, double rate_deg_s) { return ((k / 40) % 2) ? -rate_deg_s : rate_deg_s; }

int64_t mc_median10(const int64_t v[10]) {
    int64_t s[10];
    memcpy(s, v, sizeof s);
    for (int i = 1; i < 10; i++)
        for (int j = i; j > 0 && s[j - 1] > s[j]; j--) { int64_t t = s[j]; s[j] = s[j - 1]; s[j - 1] = t; }
    return s[4];
}

uint64_t mc_rescale(uint64_t iters, int64_t target_us, int64_t median_us) {
    if (median_us <= 0 || target_us <= 0) return iters;
    return (uint64_t)((double)iters * (double)target_us / (double)median_us);
}
