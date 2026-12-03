# A8e Task 1: renders the decision-record texts (user decisions, 2026-12-03) with every number read from
# results/qnx/a8c/summary.json and results/qnx/a8d/summary.json. Prints blocks separated by "@@<NAME>@@" lines:
# P7 (P-A8-7 status + correction), P8 (P-A8-8 decision), P9 and P10 (new proposals), PF (PLATFORM_FACTS correction row),
# INV_A8E, INV_A14, INV_R (STEP_A_INVENTORY). Run from the repo root.
import json, sys
C8 = json.load(open('results/qnx/a8c/summary.json')); D = json.load(open('results/qnx/a8d/summary.json'))
dv = D['deviation_split_at_wrap']; DD = dv['datasets']; DC = dv['classification']; ru = dv['refit_unwrapped']
f8 = C8['exploratory']['floor_vs_guest_time']; ex8 = C8['exploratory']['excess_by_dataset']
a1 = C8['classification']['comparisons']['1000']['A1s vs A1n']
runs8 = [r for r in C8['runs'] if r['condition'] in ('A1s', 'A1n')]


def r(x):
    return f"{x['rate']:.2f} [{x['lo']:.2f}, {x['hi']:.2f}]"


def rr(x):
    return f"{x['ratio']:.3f} [{x['lo']:.3f}, {x['hi']:.3f}]" if x['estimable'] else x['note']


def rng(v):
    v = list(v)
    return f"{min(v)}" if min(v) == max(v) else f"{min(v)}–{max(v)}"


S = lambda n: DD[n]['stats']
q = lambda n: S(n)['rate_per_100k']['excess_500']
c = lambda t, v: DC[t][v]['classification'].split(' (')[0]
temps = lambda cond: [int(t) for x in D['runs'] if x['condition'] == cond for t in x['idle']['temp_max_c']]
ot = [int(t) for x in D['runs'] if x['condition'] != 'Q1' and x.get('idle') for t in x['idle']['temp_max_c']]
pre = D['stability']
EV = '`results/qnx/a8d/summary.json` → `deviation_split_at_wrap` (POST HOC split at the tick-phase wrap, user decision 2026-12-03; the pre-registered result is INCONCLUSIVE, session UNSTABLE: N0a ' + r(pre['N0a']) + ' vs N0b ' + r(pre['N0b']) + ' per 100k)'
A8D = (f"excess > 500 µs per 100k wakes (wakeprobe, guest CPU 1, 36000 wakes per dataset): N0 {r(q('N0'))}, excess p50/p99.9/max {S('N0')['excess_p50']}/{S('N0')['excess_p99.9']}/{S('N0')['excess_max']} µs; "
       f"K0 keep-hot {r(q('K0'))} ({c('500', 'K0')}), {S('K0')['excess_p50']}/{S('K0')['excess_p99.9']}/{S('K0')['excess_max']} µs; "
       f"Q1 host idle-state limit {r(q('Q1'))} ({c('500', 'Q1')}), {S('Q1')['excess_p50']}/{S('Q1')['excess_p99.9']}/{S('Q1')['excess_max']} µs, {rng(temps('Q1'))} °C against {rng(ot)} °C in the other runs; "
       f"P1 host frequency floor {r(q('P1'))} ({c('500', 'P1')}; > 250 µs {c('250', 'P1')}); S1 host sampler {r(q('S1'))} ({c('500', 'S1')})")
B = {}
B['P7'] = f'''- **Status (user, 2026-12-03; supersedes the OPEN status above): ACCEPTED (CONDITIONAL).** Chosen: option (c) remove the cause, through option (f) a platform configuration (keep-hot idle spinners, P-A8-9). The plan's warning budget (0 warnings per window, §4A.1) is kept. Option (g) (judge by lateness above the floor) stays a fallback. Condition: the pre-registered VALIDATION CRITERION of A8e (`docs/VEHICLE_HARNESS.md` §15.1) is met; until then the acceptance is conditional. Evidence: {EV}; {A8D}.
- **Correction note (2026-12-03, user):** the A8c ratio A1s/A1n at > 1000 µs ({rr(a1['rate_ratio'])}, `results/qnx/a8c/summary.json` → `classification.comparisons."1000"."A1s vs A1n"`) compared datasets with different floors on an ABSOLUTE threshold (run floors A1s {', '.join(map(str, ex8['A1s']['floors_us']))} µs, A1n {', '.join(map(str, ex8['A1n']['floors_us']))} µs; per-run events > 1000 µs A1s {', '.join(str(x['stats']['above']['1000']) for x in runs8 if x['condition'] == 'A1s')}, A1n {', '.join(str(x['stats']['above']['1000']) for x in runs8 if x['condition'] == 'A1n')}). SUPPORTED INFERENCE: on the floor-adjusted metric of A8d the host sampler shows no detectable difference (S1 vs N0 ratio {rr(DC['500']['S1']['rate_ratio'])}, {c('500', 'S1')}; POST HOC split at the wrap).'''
B['P8'] = '''- **Decision (user, 2026-12-03, A8e):** status stays **OPEN**. Direction: (c) a count fixed in configuration, measured once on the stabilised platform state, plus (d) removing the cost variation at its source; option (a) stays REJECTED. The decision follows the A8e calibration re-measurement under keep-hot (dataset C-hot, CALIBRATION CRITERION in `docs/VEHICLE_HARNESS.md` §15.1).'''
B['P9'] = f'''## P-A8-9: Platform timing configuration: keep-hot idle spinners on the real-time guest CPUs (plan §5.2 placement, §10 measurement protocol, §4A.1)

- **Evidence (A8d, E-Q/E-H):** {EV}. {A8D}. Raw runs `results/raw/a8d/` (ignored; `results/qnx/a8d/raw-manifest.sha256`); interpretation `docs/VEHICLE_HARNESS.md` §14.
- **Plan text affected:** §5.2 placement: a new thread class "keep-hot idle spinner" (`spinhot`, FIFO 1) on guest CPUs 1, 2 and 3, never on guest CPU 0 (where `ham` and its Guardian are pinned, runmask 0x1, R-A4-4; system daemons including `sshd` have runmask 0xf, R-A6-2, so CPU 0 keeps unspun idle capacity for them); §10 protocol: every measured run states the platform configuration (keep-hot on or off, and on which CPUs); §4A.1: the LKA budget is judged under this configuration.
- **Decision (user, 2026-12-03): ACCEPTED (CONDITIONAL)** on the A8e validation with the real harness (VALIDATION CRITERION, `docs/VEHICLE_HARNESS.md` §15.1). No sudo and no host setting is needed.
- **Rejected alternatives (user, 2026-12-03):** host idle-state limit (Q1): needs a root process holding `/dev/cpu_dma_latency` on the host, affects the whole machine, ran hotter ({rng(temps('Q1'))} °C) and left events up to {S('Q1')['excess_max']} µs above the floor; host frequency floor (P1): no reduction ({c('500', 'P1')} at > 500 µs); guest tick change (T1): not possible on QNX 8, `ClockPeriod()` set returns ENOTSUP (errno 48, `results/logs/a8d-tickset-functional.txt`).
- **Obligation:** every public description of measured numbers (README, Devpost text, `CLAIMS.md`, Cockpit labels) states the keep-hot configuration and that the spinners occupy the idle time of guest CPUs 1, 2 and 3.
- **Status:** ACCEPTED (CONDITIONAL) (user, 2026-12-03); final status after the A8e review.'''
B['P10'] = f'''## P-A8-10: Default timers are tick-aligned; supervisor timers and `lka_steer` wakes carry up to 1 ms alignment unless high-resolution timers are used (plan §4A.1, §5.2 supervisor threads, P0 reaction probe and R1–R4 reaction budgets)

- **Evidence (E-Q):** the wake-lateness floor of an absolute 10 ms `clock_nanosleep` is the 1 ms tick phase against the release grid and drifts with guest time: A8c line floor = {f8['fit_intercept_us']} + {f8['fit_slope_us_per_s']} × t µs ({f8['n_points']} runs, max \\|residual\\| {f8['fit_max_abs_residual_us']} µs, `results/qnx/a8c/summary.json` → `exploratory.floor_vs_guest_time`); A8d unwrapped refit (POST HOC) floor = {ru['intercept_us']} + {ru['slope_us_per_s']} × t µs modulo 1000 µs ({ru['n_points']} points, max \\|residual\\| {ru['max_abs_residual_us']} µs, `results/qnx/a8d/summary.json` → `deviation_split_at_wrap.refit_unwrapped`). `ClockPeriod(CLOCK_REALTIME, set)` returns -1 errno 48 (ENOTSUP) on this image (`results/logs/a8d-tickset-functional.txt`, [MEASURED]).
- **QNX 8 documentation facts (recorded by the user, 2026-12-03):** `ClockPeriod()` set returns ENOTSUP in QNX 8; the system tick (default 1 ms) is configured by `procnto -C` and system timer expiry is aligned to it [VERIFY]; a high-resolution timer is requested with the `TIMER_TOLERANCE` flag (a value between zero and the tick size) in `timer_settime()`, needs the `PROCMGR_AID_HIGH_RESOLUTION_TIMER` ability and may cause extra hardware interrupts; `procmgr_timer_tolerance()` does nothing in 8.0 [VERIFY]. Present in the SDP 8.0.5 headers (`$QNX_TARGET/usr/include`): `TIMER_TOLERANCE` (`time.h:107`), `PROCMGR_AID_HIGH_RESOLUTION_TIMER` (`sys/procmgr.h:172`), `procmgr_timer_tolerance()` declared (`sys/procmgr.h:286`).
- **Impact:** the P0 reaction probe (1 ms wake), the supervisor threads' timers and the R1–R4 reaction budgets can carry up to 1 ms of tick alignment.
- **Options (none applied):** (a) accept and budget it; (b) high-resolution timers for the supervisor threads and the protected loops; (c) a boot-time tick via `procnto -C`.
- **Status:** OPEN (user, 2026-12-03); to be decided with the P0 data in A14.'''
B['PF'] = f"| **Correction (A8e decision record, user 2026-12-03) to the A8c sampler reading (rows above):** the A8c ratio A1s/A1n at > 1000 µs ({rr(a1['rate_ratio'])}) compared datasets with different floors on an ABSOLUTE threshold (run floors A1s {', '.join(map(str, ex8['A1s']['floors_us']))} µs, A1n {', '.join(map(str, ex8['A1n']['floors_us']))} µs). SUPPORTED INFERENCE: on the floor-adjusted metric of A8d the host sampler shows no detectable difference (S1 vs N0 ratio {rr(DC['500']['S1']['rate_ratio'])}, {c('500', 'S1')}; POST HOC split at the tick-phase wrap) | [MEASURED] E-Q (both ratios); reading: SUPPORTED INFERENCE | `results/qnx/a8c/summary.json` → `classification.comparisons.\"1000\".\"A1s vs A1n\"`, `exploratory.excess_by_dataset`; `results/qnx/a8d/summary.json` → `deviation_split_at_wrap.classification.\"500\".S1`; `docs/PLAN_CHANGE_PROPOSALS.md` P-A8-7 correction note | 2026-12-03 |"
B['INV_A8E'] = " **A8e in progress (Prompt 14):** validation of the keep-hot platform configuration with the real harness and the calibration under keep-hot; decisions recorded (user, 2026-12-03): P-A8-7 ACCEPTED (CONDITIONAL), P-A8-9 ACCEPTED (CONDITIONAL), P-A8-8 OPEN (direction (c)+(d)), P-A8-10 OPEN (decided with the P0 data in A14)."
B['INV_A14'] = " **Must also test high-resolution timers (`TIMER_TOLERANCE`, `PROCMGR_AID_HIGH_RESOLUTION_TIMER`) for the supervisor-priority thread (P-A8-10).**"
B['INV_R'] = "- **R-A8-1 (obligation, P-A8-9).** Every public description of measured numbers (README, Devpost text, `CLAIMS.md`, Cockpit labels) states the platform configuration (keep-hot idle spinners at FIFO 1 on guest CPUs 1, 2 and 3, or none) and that the spinners occupy those CPUs' idle time. Evidence and decision: `docs/PLAN_CHANGE_PROPOSALS.md` P-A8-9."
for k, v in B.items():
    sys.stdout.write(f"@@{k}@@\n{v}\n")
