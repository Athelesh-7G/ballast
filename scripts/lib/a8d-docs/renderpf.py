# A8d Task 7: renders the A8d rows of docs/PLATFORM_FACTS.md (stdout) from results/qnx/a8d/summary.json,
# config/wake-a8d.json, results/logs/a8d-host-facts.txt, a8d-tickset-functional.txt and a8d-task6-end.txt.
# Run from the repo root. Every number is read from those files.
import json, re, sys
S = json.load(open(sys.argv[1] if len(sys.argv) > 1 else 'results/qnx/a8d/summary.json'))
C = json.load(open('config/wake-a8d.json'))
HF = open('results/logs/a8d-host-facts.txt').read()
TS = open('results/logs/a8d-tickset-functional.txt').read()
dv = S['deviation_split_at_wrap']; DD = dv['datasets']; DC = dv['classification']; cl = S['classification']; st = S['stability']; dst = dv['stability']
runs = S['runs']


def g(pat, txt=HF):
    return re.search(pat, txt, re.M).group(1)


def r(x):
    return f"{x['rate']:.2f} [{x['lo']:.2f}, {x['hi']:.2f}]"


def rng(v):
    v = list(v)
    return f"{min(v)}" if min(v) == max(v) else f"{min(v)}–{max(v)}"


states = re.findall(r'^cpu0 state\d+ name=(\S+) latency_us=(\d+)', HF, re.M)
zones = re.findall(r'^thermal_zone\d+ type=', HF, re.M)
refused = re.findall(r'^tickset mode=(set|restore) requested_nsec=(\d+) .*set_errno=(\d+) \(([^)]*)\) verdict=REFUSED', TS, re.M)
shows = sorted(set(re.findall(r'^tickset mode=show clockperiod_rc=0 clockperiod_nsec=(\d+)', TS, re.M)))
split = [rid for rid, ps in dv['runs'].items() if len(ps) > 1]
allres = [p['residual_us'] for ps in dv['runs'].values() for p in ps]
ru = dv['refit_unwrapped']
byc = lambda c: [x for x in runs if x['condition'] == c]
q1 = byc('Q1'); p1 = byc('P1')
q1t = [t for x in q1 for t in x['idle']['temp_max_c']]
p1f = [f for x in p1 for k in ('0', '2', '4', '6') for f in x['idle']['freq_khz'][k]]
alltemps = [t for x in runs if x.get('idle') for t in x['idle']['temp_max_c']]
nvalid = sum(1 for x in runs if x['validity']['valid'])
SRC = '`results/qnx/a8d/summary.json` (+ `summary.md`, `scripts/analyze-wake.py --study a8d`); raw `results/raw/a8d/<RUN>/` (ignored; sha256 in `results/qnx/a8d/raw-manifest.sha256`); run logs `results/logs/a8d-run-*.txt`'
cls = lambda C_, t: "; ".join(f"{v} {C_[t][v]['classification'].split(' (')[0]}" for v in C['analysis']['comparisons'])
D = lambda n: DD[n]['stats']
R = []
H = dict(drv=g(r'^cpu0 driver=(\S+)'), status=g(r'^intel_pstate/status=(\S+)'), gov=g(r'^cpu0 driver=\S+ governor=(\S+)'), epp=g(r'epp=(\S+)'),
         minp=g(r'^intel_pstate/min_perf_pct=(\d+)'), maxp=g(r'^intel_pstate/max_perf_pct=(\d+)'), nt=g(r'^intel_pstate/no_turbo=(\d+)'),
         hdb=g(r'^intel_pstate/hwp_dynamic_boost=(\d+)'), fmin=g(r'cpuinfo_min=(\d+)'), fmax=g(r'cpuinfo_max=(\d+)'),
         idrv=g(r'^cpuidle driver=(\S+)'), igov=g(r'^cpuidle driver=\S+ governor=(\S+)'), dma=g(r'^(\S+) .*/dev/cpu_dma_latency'),
         ncpu=g(r'^CPU\(s\):\s+(\d+)'), model=g(r'^Model name:\s+(.+)$').strip())
R.append(f"| **A8d host CPU power management (this laptop, read-only):** scaling driver `{H['drv']}` (status `{H['status']}`), governor `{H['gov']}`, EPP `{H['epp']}`, `min_perf_pct` {H['minp']}, `max_perf_pct` {H['maxp']}, `no_turbo` {H['nt']}, `hwp_dynamic_boost` {H['hdb']}, cpuinfo {H['fmin']}–{H['fmax']} kHz; cpuidle `{H['idrv']}`/`{H['igov']}`, CPU 0 states " + ", ".join(f"{n} ({l} µs)" for n, l in states) + f"; `/dev/cpu_dma_latency` present (`{H['dma']}` root); {len(zones)} thermal zones; {H['ncpu']} logical CPUs ({H['model']}). The values are host state at the time of reading, not fixed properties | [MEASURED] E-H | `results/logs/a8d-host-facts.txt`; `scripts/host-idle-snapshot.py` | 2026-12-03 |")
R.append(f"| **A8d guest system tick cannot be changed on this target:** `ClockPeriod(CLOCK_REALTIME, set)` returned -1 with " + "; ".join(f"errno {e} ({t}) for {n} ns ({m})" for m, n, e, t in refused) + f"; the period read back as {'/'.join(shows)} ns before and after. Plan or task steps that assume a finer guest tick (T1) cannot run on QNX 8.0.5 in this image | [MEASURED] E-Q | `results/logs/a8d-tickset-functional.txt`; `vehicle/diag/tickset.c`; end check `results/logs/a8d-task6-end.txt` | 2026-12-03 |")
R.append(f"| **A8d tick-phase wrap inside a run:** the floor (tick phase against the 10 ms grid) crossed 1000 µs during run `{split[0] if split else 'n/a'}`: the run minimum was {[x['floor_us'] for x in runs if x['run_id'] in split][0] if split else 'n/a'} µs while the part before the wrap sat at {dv['runs'][split[0]][0]['floor_us'] if split else 'n/a'} µs. Split at the wrap (POST HOC, user decision 2026-12-03), all {len(allres)} parts of all {nvalid} valid A8d runs lie within {max(abs(v) for v in allres)} µs of the A8c line once whole 1000 µs wraps are allowed; unwrapped refit with A8c: floor = {ru['intercept_us']} + {ru['slope_us_per_s']} × t µs ({ru['n_points']} points, max \\|residual\\| {ru['max_abs_residual_us']} µs, 1000 µs per {ru['seconds_per_1000us_of_drift']} s). Consequence: a run minimum is a valid floor only if no wrap happens inside the run. Cause of the drift `[UNVERIFIED]` | [MEASURED] E-Q (post hoc) | {SRC} → `deviation_split_at_wrap` | 2026-12-03 |")
R.append(f"| **A8d platform-noise variants (wakeprobe, FIFO 60, guest CPU 1, 10 ms absolute timer, 3 × 12000 wakes per dataset):** {nvalid} of {len(runs)} runs valid; T1 NOT RUN (tick refused, row above). Pre-registered (VEHICLE_HARNESS §14.1): N0a {r(st['N0a'])} vs N0b {r(st['N0b'])} excess > 500 µs per 100k, session {'STABLE' if st['stable'] else 'UNSTABLE'}, so the classification is: {cls(cl, '500')}. POST HOC (runs split at the wrap): N0a {r(dst['N0a'])} vs N0b {r(dst['N0b'])}, {'STABLE' if dst['stable'] else 'UNSTABLE'}; primary excess > 500 µs per 100k: N0 {r(D('N0')['rate_per_100k']['excess_500'])}, S1 {r(D('S1')['rate_per_100k']['excess_500'])}, K0 {r(D('K0')['rate_per_100k']['excess_500'])}, Q1 {r(D('Q1')['rate_per_100k']['excess_500'])}, P1 {r(D('P1')['rate_per_100k']['excess_500'])}; classification {cls(DC, '500')}; excess p50 N0 {D('N0')['excess_p50']}, K0 {D('K0')['excess_p50']}, Q1 {D('Q1')['excess_p50']}, P1 {D('P1')['excess_p50']}, S1 {D('S1')['excess_p50']} µs. SUPPORTED INFERENCE (post hoc): keep-hot and the host idle limit remove most of the above-floor wake cost; the frequency floor and the sampler do not reduce the primary rate. Causes `[UNVERIFIED]` | [MEASURED] E-Q / E-H; causes [UNVERIFIED] | {SRC}; `docs/VEHICLE_HARNESS.md` §14 | 2026-12-03 |")
R.append(f"| **A8d host settings under the variants:** Q1 (`/dev/cpu_dma_latency` held at 0 by the user): deep-state entries of CPUs 0-7 during each run {', '.join(str(x['idle']['deep_usage_total']) for x in q1)}, max zone temperature {rng(int(t) for t in q1t)} °C (all A8d runs {rng(int(t) for t in alltemps)} °C; stop limit {C['host']['max_temp_c']} °C [ASSUMPTION]). P1 (`min_perf_pct` set to 100 by the user): read back {', '.join(sorted({x['host_meta']['min_perf_pct'] for x in p1}))} before every run, but `scaling_cur_freq` of CPUs 0,2,4,6 at the start/end snapshots ranged {rng(p1f)} kHz; whether the floor held while the vCPU ran is `[UNVERIFIED]` (snapshot readings only). Both settings were restored and read back (`results/logs/a8d-progress.txt` Q1 RELEASE VERIFY, P1 RESTORE VERIFY) | [MEASURED] E-H; effect of P1 [UNVERIFIED] | {SRC} → `runs[].idle`, `runs[].host_meta`; `results/raw/a8d/q1-verify/` (ignored; in the manifest) | 2026-12-03 |")
sys.stdout.write("\n".join(R) + "\n")
