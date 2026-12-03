#!/usr/bin/env bash
# A9r validity review (commit 1 of Prompt 16). Usage: scripts/lib/a9r-docs/validity.sh SCRATCH_DIR. Read-only.
set -u
SP="$1"; rm -rf "$SP/a9r"; mkdir -p "$SP/a9r"
echo "# A9r validity review, $(date -Iseconds)"
echo "## R1 generated outputs recompute identically"
python3 scripts/analyze-e2e.py --out "$SP/a9r" </dev/null | tail -1
for f in e2e-all.json e2e-all.md; do cmp -s results/qnx/a8f/$f "$SP/a9r/$f" && echo "$f IDENTICAL" || echo "$f DIFFERS"; done
python3 scripts/lib/a9r-docs/statements.py "$SP/a9r/stm" > "$SP/a9r/e2e-changed-statements.jsonl"; cmp -s results/qnx/a8f/e2e-changed-statements.jsonl "$SP/a9r/e2e-changed-statements.jsonl" && echo "e2e-changed-statements.jsonl IDENTICAL" || echo "e2e-changed-statements.jsonl DIFFERS"
echo "## R2 legacy reproduction of the committed summaries (--e2e-mode fresh)"
R=$(python3 -c "import json;S=json.load(open('results/qnx/a8/summary.json'));print(' '.join(r['run_id'] for r in S['runs']))"); X=$(python3 -c "import json;print(' '.join(json.load(open('results/qnx/a8/summary.json'))['excluded_runs']))")
python3 scripts/analyze-harness.py $R --exclude $X --e2e-mode fresh --out "$SP/a9r/a8" > /dev/null; for f in summary.json summary.md; do cmp -s results/qnx/a8/$f "$SP/a9r/a8/$f" && echo "a8 $f IDENTICAL" || echo "a8 $f DIFFERS"; done
python3 scripts/analyze-a8e.py --e2e-mode fresh --out "$SP/a9r/a8e" > /dev/null; for f in summary.json summary.md; do cmp -s results/qnx/a8e/$f "$SP/a9r/a8e/$f" && echo "a8e $f IDENTICAL" || echo "a8e $f DIFFERS"; done
echo "## R3 independent re-read (awk) of the changed value"
f=results/raw/a8e/a8e-V0a-20261203T192622/harness/actuator_gw.csv
echo "V0a 192622 max e2e_us over all rows with e2e >= 0: $(awk -F, 'NR==1{for(i=1;i<=NF;i++) if($i=="e2e_us") c=i; next} $c>=0{print $c}' $f | sort -n | tail -1); over fresh rows: $(awk -F, 'NR==1{for(i=1;i<=NF;i++){if($i=="e2e_us")c=i;if($i=="fresh")q=i}; next} $q==1{print $c}' $f | sort -n | tail -1)"
echo "A8 RB rows with e2e_us -1 (no e2e): $(for g in $(python3 -c "import json;S=json.load(open('results/qnx/a8/summary.json'));print(' '.join(r['run_id'] for r in S['runs'] if '-RB-' in r['run_id']))"); do awk -F, 'NR==1{for(i=1;i<=NF;i++) if($i=="e2e_us") c=i; next} $c<0' results/raw/a8/$g/actuator_gw.csv; done | wc -l)  (e2e-all.json: $(python3 -c "import json;print(json.load(open('results/qnx/a8f/e2e-all.json'))['groups']['A8 RB']['pooled']['no_e2e'])"))"
echo "## R4 doc blocks present verbatim"
python3 - <<'PY'
import re, subprocess
t = subprocess.run(['python3', 'scripts/lib/a9r-docs/decisions.py'], capture_output=True, text=True, check=True).stdout
B, cur = {}, None
for l in t.split('\n'):
    m = re.match(r'^@@(\w+)@@$', l)
    if m: cur = m.group(1); B[cur] = []; continue
    if cur: B[cur].append(l)
pc = open('docs/PLAN_CHANGE_PROPOSALS.md').read(); vh = open('docs/VEHICLE_HARNESS.md').read()
print({k: '\n'.join(v).strip('\n') in (vh if k == 'VH' else pc) for k, v in B.items()})
PY
for d in a8c a8d a8e; do echo "$d docs: $(python3 scripts/lib/$d-docs/v5.py | grep -E 'not found' | tr '\n' ' ')"; done
python3 - <<'PY'
import re, subprocess
t = subprocess.run(['python3', 'scripts/lib/a8f-docs/decisions.py'], capture_output=True, text=True, check=True).stdout
B, cur = {}, None
for l in t.split('\n'):
    m = re.match(r'^@@(\w+)@@$', l)
    if m: cur = m.group(1); B[cur] = []; continue
    if cur: B[cur].append(l)
pc = open('docs/PLAN_CHANGE_PROPOSALS.md').read(); vh = open('docs/VEHICLE_HARNESS.md').read()
print("a8f blocks:", {k: '\n'.join(v).strip('\n') in (vh if k == 'VH' else pc) for k, v in B.items()})
PY
echo "## R5 host tests, plan, traces"
scripts/verify-diag.sh </dev/null 2>&1 | tail -1
echo "plan $(sha256sum PROJECT_PLAN.md | cut -c1-64)"; for f in docs/PLAN_V13_3_TRACE.md docs/PLAN_V13_4_TRACE.md docs/PLAN_V13_5_TRACE.md docs/PLAN_V13_8_TRACE.md; do echo "$(sha256sum $f | cut -c1-8) $f"; done
echo "## end"
