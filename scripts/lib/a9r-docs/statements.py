# A9r Task 2.3: every A8e document statement that changes when e2e is taken over ALL cycles. Builds a corrected copy
# of results/qnx/a8e/summary.json in SCRATCH (each harness run's e2e statistics replaced by the all-cycles values of
# results/qnx/a8f/e2e-all.json; dataset e2e lists rebuilt), runs the unchanged A8e renderers on both, and prints the
# lines that differ as JSON lines {doc, old, new}. A8/A8b are unchanged (no differing value). Run from the repo root.
#   python3 scripts/lib/a9r-docs/statements.py SCRATCH_DIR
import copy, json, os, subprocess, sys
sp = sys.argv[1]; os.makedirs(sp, exist_ok=True)
S = json.load(open('results/qnx/a8e/summary.json')); E = json.load(open('results/qnx/a8f/e2e-all.json'))
allr = {rid: s['all'] for g in E['groups'].values() for rid, s in g['runs'].items()}
C = copy.deepcopy(S)
for r in C['harness_runs']:
    if r['run_id'] in allr:
        r['e2e_us_fresh'] = {k: allr[r['run_id']][k] for k in ('n', 'p50', 'p99', 'p99.9', 'max')}
for name, d in C['datasets'].items():
    if d:
        runs = [r for r in C['harness_runs'] if r['run_id'] in d['runs']]
        d['e2e_max_per_run'] = [r['e2e_us_fresh']['max'] for r in runs]; d['e2e_p99_9_per_run'] = [r['e2e_us_fresh']['p99.9'] for r in runs]
cp = os.path.join(sp, 'a8e-summary-all-cycles.json'); json.dump(C, open(cp, 'w'))
for doc, script in (('VEHICLE_HARNESS §15.2-15.8', 'render15.py'), ('PLATFORM_FACTS A8e rows', 'renderpf.py'), ('PLAN_CHANGE_PROPOSALS A8e evidence', 'renderpcp.py')):
    old = subprocess.run(['python3', f'scripts/lib/a8e-docs/{script}', 'results/qnx/a8e/summary.json'], capture_output=True, text=True, check=True).stdout.split('\n')
    new = subprocess.run(['python3', f'scripts/lib/a8e-docs/{script}', cp], capture_output=True, text=True, check=True).stdout.split('\n')
    for o, n in zip(old, new):
        if o != n:
            print(json.dumps({"doc": doc, "old": o, "new": n}, ensure_ascii=False))
