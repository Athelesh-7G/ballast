/* mc_logic: pure logic of mirror_ctl, the comfort function (A10; plan §4A.1: 50 ms period, 40 ms deadline, warn 30 ms,
 * FIFO 50, CPU 3, budget <= 2 misses per 20 samples). No OS calls; host-tested (tests/vehicle/test_mirror.c). */
#ifndef MC_LOGIC_H
#define MC_LOGIC_H
#include <stddef.h>
#include <stdint.h>

typedef struct {
    int cpu, prio;
    int64_t period_us, deadline_us, warn_us, work_us, start_lead_us, duration_s;
    const char *run_id, *out;
    const char *params; /* A11: a8.params of the harness (region identity for the status section) */
    int status;         /* A11: 1 = publish the timing + heartbeat status section (default), 0 = --status off */
} mc_cfg;

/* --cpu N (required, 0..31), --prio P (default 50), --period-us (default 50000), --deadline-us (default 40000),
 * --warn-us (default 30000), --work-us (default 1000), --start-lead-us (default 200000), --duration-s N (required,
 * 1..3600), --run-id ID (required, [A-Za-z0-9_-]{1,40}), --out PATH (default: none -> caller's default),
 * --status on|off (default on: publish section 6 of the shared region; on requires --params FILE, the harness's
 * a8.params, for the region identity check), --params FILE.
 * Requires warn_us <= deadline_us <= period_us and work_us < period_us. 0 ok, -1 with a message. */
int mc_parse_args(int argc, char **argv, mc_cfg *c, char *err, size_t errlen);

/* First period boundary (multiple of period) at or after now + lead. */
int64_t mc_t0(int64_t now_us, int64_t lead_us, int64_t period_us);
int64_t mc_release(int64_t t0_us, int64_t period_us, int64_t k);

/* late = response > deadline; warn = response > warn (strict, as lka's warning boundary). */
void mc_classify(int64_t response_us, int64_t deadline_us, int64_t warn_us, int *late, int *warn);

/* Per-window counters (window = `samples` consecutive cycles; plan: 20 samples = 1 s at 50 ms). */
typedef struct {
    int samples, budget;           /* budget: max misses per window (2) */
    int64_t cycles, late, warn;
    int64_t win_late, win_n, max_win_late, windows, windows_over_budget;
} mc_counters;
void mc_counters_init(mc_counters *m, int samples, int budget);
void mc_counters_add(mc_counters *m, int late, int warn);

/* One-axis mirror model (plan §4A.3): angle follows the commanded rate within +-limit; one period integrated in
 * `substeps` equal steps (the deterministic work part; substeps set by the self-calibration). */
double mc_mirror_period(double angle_deg, double rate_deg_s, int64_t period_us, double limit_deg, uint64_t substeps);
/* Commanded rate for cycle k: +rate for 40 cycles, then -rate for 40 cycles (a fold/unfold sweep). */
double mc_command_rate(int64_t k, double rate_deg_s);

/* Calibration arithmetic (lka_steer style: rounds of 10 periods, median, rescale). */
int64_t mc_median10(const int64_t v[10]);
uint64_t mc_rescale(uint64_t iters, int64_t target_us, int64_t median_us);

#endif
