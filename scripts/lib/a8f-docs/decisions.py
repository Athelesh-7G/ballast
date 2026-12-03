# A8f Task 1: renders the A8f decision paragraphs (user decisions, 2026-12-03, Prompt 15) with every number read from
# results/qnx/a8c/summary.json, results/qnx/a8e/summary.json and config/a8e.json. Prints blocks separated by "@@<NAME>@@"
# lines: P6, P7, P8, P9, P10 (docs/PLAN_CHANGE_PROPOSALS.md) and VH (docs/VEHICLE_HARNESS.md §15 correction).
# Run from the repo root.
import json, sys
C8 = json.load(open('results/qnx/a8c/summary.json')); E = json.load(open('results/qnx/a8e/summary.json')); CE = json.load(open('config/a8e.json'))
a1 = C8['classification']['comparisons']['1000']['A1s vs A1n']
ex8 = C8['exploratory']['excess_by_dataset']
runs8 = {c: [r for r in C8['runs'] if r['condition'] == c] for c in ('A1s', 'A1n')}
gap = [abs(a - b) for a, b in zip(ex8['A1s']['floors_us'], ex8['A1n']['floors_us'])]
n1000 = {c: [r['stats']['above']['1000'] for r in runs8[c]] for c in runs8}
cv = E['calibration_runs'][0]['verdict']
p50 = [x['exec_p50_us'] for x in E['calibration_runs'][0]['reps']]
v1t = max(t for x in E['harness_runs'] if x['condition'] == 'V1' for t in x['host']['temp_max_c'])
lim = CE['host']['max_temp_c']


def rr(x):
    return f"{x['ratio']:.3f} [{x['lo']:.3f}, {x['hi']:.3f}]"


B = {}
B['P6'] = "- **A8f decision (user, 2026-12-03, Prompt 15):** status stays **OPEN**; decided with the A12/A13 scenarios (DEGRADED → ACTIVE is unreachable with the §4A.2 thresholds)."
B['P7'] = ("- **A8f decision (user, 2026-12-03, Prompt 15): status ACCEPTED (final).** Chosen options (c) + (f) exactly as written above: remove the cause through the platform configuration of P-A8-9; "
           f"the 0-warning budget per window is kept. Evidence: A8e VALIDATION CRITERION {E['validation']['verdict']} (`results/qnx/a8e/summary.json` → `validation`). "
           "Re-check obligations: re-validate under candidate load at A12, and with the supervisor running at step E.")
B['P9'] = ("- **A8f decision (user, 2026-12-03, Prompt 15): status ACCEPTED (final).** Keep-hot spinners (`spinhot`, FIFO 1) on guest CPUs "
           f"{', '.join(map(str, CE['keephot']['cpus']))} as validated in A8e; never on guest CPU 0. Corrections and additions: "
           "(i) `sshd` is not pinned to guest CPU 0 (runmask 0xf, R-A6-2); the text above already says so and makes no such claim, so nothing is removed. "
           f"(ii) Thermal rule: in A8e V1 the host reached {v1t:.0f} °C against the {lim} °C stop limit [ASSUMPTION] (`results/qnx/a8e/summary.json` → `harness_runs[].host.temp_max_c`); "
           "from A8f on, a run is INVALID if any host `thermal_throttle` counter (`core_throttle_count`, `package_throttle_count` of the snapshot CPUs) increases during it "
           "(`scripts/host-idle-snapshot.py`, `docs/VEHICLE_HARNESS.md` §16), and the laptop must be on AC power, on a hard surface, with the vents clear. "
           "Whether throttling happened during A8e cannot be checked afterwards: A8e snapshots did not record the counters [UNVERIFIED]. "
           "(iii) Public-statement obligation (extends R-A8-1): the README and the evidence documents state plainly that timing was measured with the host-idle-path keep-hot configuration, and why "
           "(the halted-vCPU wake path through host deep idle states produced the warning tail, P-A8-7). "
           "(iv) Re-validate keep-hot under candidate load (A12) and with the supervisor running (step E).")
B['P8'] = ("- **A8f decision (user, 2026-12-03, Prompt 15): REDUCED SCOPE.** Keep the in-run self-calibration of `lka_steer`; no change to `lka_steer`. "
           "Every timing result reports the work-part p50 and p99 and the within-run drift of the work part (first third vs last third of the run; `scripts/analyze-workdrift.py`). "
           f"The A8e CALIBRATION CRITERION is recorded as **NOT MET** (spread/median {cv['spread_rel_to_median']:.3f}; execution p50 {min(p50)}–{max(p50)} µs across the {len(p50)} C-hot repetitions; "
           "cause [UNVERIFIED], probably thermal or frequency). Option (a) (time-based work) stays REJECTED: it absorbs preemption delay and hides the interference being measured. "
           "Revisit direction (c) + (d) only if A12 shows a within-run drift of the work-part p50 above 20 % [ASSUMPTION].")
B['P10'] = ("- **A8f decision (user, 2026-12-03, Prompt 15):** status stays **OPEN**. Added: run the high-resolution-timer test (`TIMER_TOLERANCE`, `PROCMGR_AID_HIGH_RESOLUTION_TIMER`) "
            "for the supervisor-priority thread in A14. The two [VERIFY] items above stay open.")
B['VH'] = f'''
### 15.9 Correction (A8f, user decision 2026-12-03, Prompt 15)

The A8c ratio A1s/A1n at > 1000 µs ({rr(a1['rate_ratio'])}, `results/qnx/a8c/summary.json` → `classification.comparisons."1000"."A1s vs A1n"`) is **withdrawn as a causal claim**: it must not be read as the host sampler cutting the wake tail by the inverse of that ratio. (A8c classified it INCONCLUSIVE, underpowered; this note withdraws the reading, not a classification.)
- OBSERVED (E-Q, A8c raw, recorded in the A8e decision record): the paired A1s/A1n run floors differed by only {min(gap)}–{max(gap)} µs (A1s {', '.join(map(str, ex8['A1s']['floors_us']))}, A1n {', '.join(map(str, ex8['A1n']['floors_us']))} µs); events > 1000 µs per run A1s {', '.join(map(str, n1000['A1s']))}, A1n {', '.join(map(str, n1000['A1n']))}: one A1n run held {max(n1000['A1n'])} of the {sum(n1000['A1n'])} A1n events.
- SUPPORTED INFERENCE: the difference comes from between-run clustering (overdispersion), not from the sampler; pooled exact Poisson intervals, which assume independent events, may therefore be optimistic. Run-level intervals: `results/qnx/a8f/runlevel.md` (A8f Task 4).
'''
for k, v in B.items():
    sys.stdout.write(f"@@{k}@@\n{v}\n")
