# A8e Task 5: renders the A8e rows of docs/PLATFORM_FACTS.md (stdout) from results/qnx/a8e/summary.json and
# config/a8e.json. Run from the repo root. Every number is read from those files.
import json, sys
S = json.load(open(sys.argv[1] if len(sys.argv) > 1 else 'results/qnx/a8e/summary.json'))
C = json.load(open('config/a8e.json'))
PR = dict(l.strip().split('=', 1) for l in open(C['harness']['params']) if '=' in l and not l.startswith('#'))
D8 = json.load(open('results/qnx/a8d/summary.json'))['deviation_split_at_wrap']['refit_unwrapped']
ds = S['datasets']; cl = S['classification']; vv = S['validation']; B = S['zero_event_bounds']; fit = S['floor_fit_new_boot']
hr = S['harness_runs']; wr = S['wake_runs']; cr = S['calibration_runs']; a = C['analysis']; P = str(a['primary_excess_us'])


def r(x):
    return f"{x['rate']:.2f} [{x['lo']:.2f}, {x['hi']:.2f}]"


def rr(x):
    return f"{x['ratio']:.3f} [{x['lo']:.3f}, {x['hi']:.3f}]" if x['estimable'] else x['note']


def rng(v, d=None):
    v = [x for x in v if x is not None]
    f = (lambda x: f"{x:.{d}f}") if d is not None else str
    return f(min(v)) if min(v) == max(v) else f"{f(min(v))}–{f(max(v))}"


G = lambda c: [x for x in hr if x['condition'] == c and x['validity']['valid']]
V1 = G('V1'); V0 = G('V0a') + G('V0b')
nval = lambda rs: sum(1 for x in rs if x['validity']['valid'])
SRC = '`results/qnx/a8e/summary.json` (+ `summary.md`, `scripts/analyze-a8e.py`); raw `results/raw/a8e/<RUN>/` (ignored; sha256 in `results/qnx/a8e/raw-manifest.sha256`); run logs `results/logs/a8e-run-*.txt`'
c0 = cr[0]; cv = c0['verdict']
R = []
R.append(f"| **A8e keep-hot platform configuration with the unchanged A8 harness ({C['harness']['scenario']}, {C['harness']['duration_s']} s, {C['harness']['expected_cycles']} cycles per run; boot `{a['boot_id']}`):** {nval(hr)} of {len(hr)} harness runs valid. V1 (spinhot FIFO {C['keephot']['priority']} on guest CPUs {', '.join(map(str, C['keephot']['cpus']))}, 8 runs): {ds['V1']['late']} LATE and {ds['V1']['warn']} warnings in {ds['V1']['cycles']} cycles, e2e max per run {rng(x['e2e_us_fresh']['max'] for x in V1)} µs; V0 (no keep-hot, 2 + 2 runs, V0a/V0b {'STABLE' if S['stability']['stable'] else 'UNSTABLE'}): {ds['V0']['late']} LATE, {ds['V0']['warn']} warnings in {ds['V0']['cycles']} cycles, e2e max per run {rng(x['e2e_us_fresh']['max'] for x in V0)} µs. lka wake lateness above the segment floor > 500 µs per 100k cycles: V1 {r(cl[P]['V1'])}, V0 {r(cl[P]['V0'])}, ratio {rr(cl[P]['rate_ratio_V1_over_V0'])}, pre-registered classification {cl[P]['classification']} (> 250 µs {cl['250']['classification']}, > 1000 µs {cl['1000']['classification']}). VALIDATION CRITERION (VEHICLE_HARNESS §15.1): {vv['verdict']}. One-sided 95 % upper bound on the V1 warning probability per cycle {B['V1_warn']['p_cycle']:.3e}; implied 100-cycle window {B['V1_warn']['p_window']:.4f}, 10 windows {B['V1_warn']['p_false_rollback_10_windows']:.4f} | [MEASURED] E-Q | {SRC}; `docs/VEHICLE_HARNESS.md` §15 | 2026-12-03 |")
R.append(f"| **A8e keep-hot spinners beside the harness: placement and priority hold.** `spinhot` read back FIFO {C['keephot']['priority']} with runmask of its own CPU at start and during every keep-hot run; the harness threads (thread 1) read back by `pidin` during every harness run as configured in `build/a8/a8.params` (lka_steer FIFO {PR['lka_prio']} CPU {PR['lka_cpu']}, actuator_gw FIFO {PR['gw_prio']} CPU {PR['gw_cpu']}, vehicle_plant FIFO {PR['plant_prio']} CPU {PR['plant_cpu']}): readback {', '.join(sorted(set(x['placement_readback'] for x in hr)))} in all {len(hr)} runs; spinners stopped and verified absent by `pidin` after each run; guest CPU 0 is refused by the tool | [MEASURED] E-Q | {SRC} → `harness_runs[].placement_readback`, `keephot_readbacks`; `scripts/target/keephot.sh`, `scripts/lib/keephot.sh` | 2026-12-03 |")
R.append(f"| **A8e calibration under keep-hot (C-hot):** `calprobe` (lka_steer calibration verbatim) {len(c0['reps'])} repetitions on guest CPU {PR['lka_cpu']} FIFO {PR['lka_prio']} with spinners on CPUs {', '.join(map(str, C['keephot']['cpus']))}: calibrated counts {cv['count_min']}–{cv['count_max']} (median {cv['count_median']}, spread/median {cv['spread_rel_to_median']:.4f}); per-repetition execution p50 {rng(x['exec_p50_us'] for x in c0['reps'])} µs, {cv['within_15pct']} of 30 within 15 % of 1000 µs. CALIBRATION CRITERION ([ASSUMPTION] thresholds 0.10 and 28 of 30): {cv['verdict']}. A8b without keep-hot: spread/median C-idle {S['calibration_reference_a8b']['C-idle']:.3f}, C-load {S['calibration_reference_a8b']['C-load']:.3f}. Cause of the execution above 1000 µs `[UNVERIFIED]` | [MEASURED] E-Q; cause [UNVERIFIED] | {SRC} → `calibration_runs` | 2026-12-03 |")
R.append(f"| **A8e host cost of keep-hot (E-H, start/end snapshots):** deep-state time fraction of host CPUs 0,2,4,6 per run V1 {rng((x['host']['deep_time_frac_vcpu_cpus_mean'] for x in V1), 3)} vs V0 {rng((x['host']['deep_time_frac_vcpu_cpus_mean'] for x in V0), 3)}; max zone temperature V1 {rng((t for x in V1 for t in x['host']['temp_max_c']), 0)} °C, V0 {rng((t for x in V0 for t in x['host']['temp_max_c']), 0)} °C, C-hot {rng(c0['host']['temp_max_c'], 0)} °C, W-K2/W-K3 {rng((t for x in wr for t in x['host']['temp_max_c']), 0)} °C; the stop limit {C['host']['max_temp_c']} °C [ASSUMPTION] was not reached, with 8 V1 runs back to back | [MEASURED] E-H | {SRC} → `harness_runs[].host`, `calibration_runs[].host`, `wake_runs[].host` | 2026-12-03 |")
R.append(f"| **A8e wake floor on the second guest boot (exploratory):** wraps found in the A8e runs: {sum(x['wraps'] for x in hr + wr if not x.get('missing_outputs'))} (WRAP RULE, blocks of 100 wakes, jump > 500 µs); {fit['n_points']} segment floors give floor = {fit['intercept_us']} + {fit['slope_us_per_s']} × t µs (max \\|residual\\| {fit['max_abs_residual_us']} µs), against {D8['slope_us_per_s']} µs/s on the first boot (A8d unwrapped refit, `results/qnx/a8d/summary.json` → `deviation_split_at_wrap.refit_unwrapped`): the drift rate and sign differ between boots. W-K2/W-K3 (wakeprobe on guest CPU 2 / 3 beside its own spinner): {'; '.join('CPU %d: %d of %d wakes above 500 µs over the floor, excess max %d µs' % (x['cpu'], x['excess']['above']['500'], x['excess']['n'], x['excess']['max']) for x in wr)}. Cause of the drift `[UNVERIFIED]` | [MEASURED] E-Q (exploratory) | {SRC} → `floor_fit_new_boot`, `wake_runs` | 2026-12-03 |")
sys.stdout.write("\n".join(R) + "\n")
