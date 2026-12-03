#!/usr/bin/env bash
# A9 Task 10 validity review. Usage: scripts/lib/a9-docs/validity.sh SCRATCH_DIR (run from the repo root). Read-only.
set -u
SP="$1"; rm -rf "$SP/a9-re"; mkdir -p "$SP/a9-re"
R=$(ls -d results/raw/a9/a9-* | sort | tail -1)
echo "# A9 validity review, $(date -Iseconds); raw ${R}"
echo "## R1 summary recomputes identically from the captured outputs"
python3 scripts/a9-summary.py "$R" --out "$SP/a9-re" </dev/null | tail -1
for f in summary.json summary.md; do cmp -s "results/qnx/a9/$f" "$SP/a9-re/$f" && echo "$f IDENTICAL" || echo "$f DIFFERS"; done
scripts/make-raw-manifest.sh --verify results/qnx/a9/raw-manifest.sha256 </dev/null | tail -1
echo "## R2 independent re-reads of the raw captures (grep/awk)"
echo "uid column of every pidin uid capture: $(awk 'NR==2{print $3}' "$R"/*/pidin-uid.txt | sort -u | paste -sd,)  (summary: $(python3 -c "import json;print(sorted({c['b_inspection']['uid'] for c in json.load(open('results/qnx/a9/summary.json'))['cases']}))"))"
echo "worker thread lines (60f) per rc case: $(for d in "$R"/*rc*; do printf '%s=%s ' "$(basename "$d")" "$(grep -c ' 60f ' "$d/pidin-threads.txt")"; done)"
echo "rc2 0x2 busy_fraction_measured at 20 s: $(grep -o '"busy_fraction_measured":[0-9.]*' "$R"/4-rc2-m2/health-20.txt | cut -d: -f2)  (summary: $(python3 -c "import json;print([c['c_worker_self_reported']['busy_fraction_measured'] for c in json.load(open('results/qnx/a9/summary.json'))['cases'] if c['case']=='4-rc2-m2'])"))"
echo "FIFO 70 self-test lines in the container logs: $(grep -h 'ev=selftest_prio70' "$R"/*/logs.txt | sort | uniq -c | tr -s ' ')"
echo "## R3 generated doc blocks present verbatim"
python3 - <<'PY'
import re, subprocess
t = subprocess.run(['python3', 'scripts/lib/a9-docs/render.py'], capture_output=True, text=True, check=True).stdout
B, cur = {}, None
for l in t.split('\n'):
    m = re.match(r'^@@(\w+)@@$', l)
    if m: cur = m.group(1); B[cur] = []; continue
    if cur: B[cur].append(l)
D = {'PF': 'docs/PLATFORM_FACTS.md', 'PCP': 'docs/PLAN_CHANGE_PROPOSALS.md', 'INV': 'docs/STEP_A_INVENTORY.md', 'CAND': 'docs/CANDIDATES.md'}
print({k: '\n'.join(v).strip('\n') in open(D[k]).read() for k, v in B.items()})
PY
echo "## R4 host tests, plan, traces, earlier doc sets"
scripts/verify-diag.sh </dev/null 2>&1 | tail -1
python3 tests/scripts/test_candidate_configs.py | tail -1; python3 tests/scripts/test_a9_parse.py | tail -1
echo "plan $(sha256sum PROJECT_PLAN.md | cut -c1-64)"; for f in docs/PLAN_V13_3_TRACE.md docs/PLAN_V13_4_TRACE.md docs/PLAN_V13_5_TRACE.md docs/PLAN_V13_8_TRACE.md; do echo "$(sha256sum $f | cut -c1-8) $f"; done
for d in a8c a8d a8e; do echo "$d docs: $(python3 scripts/lib/$d-docs/v5.py | grep -E 'not found' | tr '\n' ' ')"; done
echo "## R5 target state (read-only)"
timeout 60 scripts/target.sh ssh root "qcmctl container list; qcmctl pod list; pidin -f an | awk '\$2 ~ /telematics_agent\$/' | grep . || echo 'no telematics_agent process'" </dev/null 2>&1
echo "## end"
