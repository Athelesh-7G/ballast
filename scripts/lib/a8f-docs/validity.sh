#!/usr/bin/env bash
# A8f Task 5 validity review. Usage: scripts/lib/a8f-docs/validity.sh SCRATCH_DIR (run from the repo root). Read-only.
set -u
SP="$1"; rm -rf "$SP/a8f-re"; mkdir -p "$SP/a8f-re"
echo "# A8f validity review, $(date -Iseconds)"
echo "## R1 generated outputs recompute identically"
python3 scripts/analyze-workdrift.py --out "$SP/a8f-re" </dev/null | tail -1
python3 scripts/analyze-runlevel.py --out "$SP/a8f-re" </dev/null | tail -1
python3 scripts/explain-late.py results/raw/a8e/a8e-V0a-* results/raw/a8e/a8e-V0b-* results/raw/a8e/a8e-V1-* > "$SP/a8f-re/late-cycles.jsonl"
for f in workdrift.json workdrift.md runlevel.json runlevel.md late-cycles.jsonl; do cmp -s "results/qnx/a8f/$f" "$SP/a8f-re/$f" && echo "$f IDENTICAL" || echo "$f DIFFERS"; done
echo "## R2 independent recomputations (awk/sort on raw CSVs)"
f=results/raw/a8e/a8e-V0a-20261203T192622/harness/actuator_gw.csv
echo "V0a 192622 gw LATE cycles (column late): $(awk -F, 'NR==1{for(i=1;i<=NF;i++){if($i=="late")a=i;if($i=="cycle")c=i};next} $a==1{print $c}' $f | paste -sd,)  (late-cycles.jsonl: $(python3 -c "import json;print([c['cycle'] for l in open('results/qnx/a8f/late-cycles.jsonl') for c in json.loads(l)['late_cycles']])"))"
f=results/raw/a8e/a8e-V0a-20261203T192622/harness/lka_steer.csv
echo "lka cycle 5035 visible_us - release_us: $(awk -F, 'NR==1{for(i=1;i<=NF;i++){if($i=="cycle")c=i;if($i=="visible_us")v=i;if($i=="release_us")r=i};next} $c==5035{print $v-$r}' $f)  (jsonl: $(python3 -c "import json;print([c['lka_visible_minus_release_us'] for l in open('results/qnx/a8f/late-cycles.jsonl') for c in json.loads(l)['late_cycles']])"))"
c=$(ls results/raw/a8c/a8c-WA1n-*/guest/*_wake_cpu*.csv | head -1)
echo "A1n first run events > 1000 us: $(awk -F, '$1 ~ /^[0-9]+$/ && $4+0>1000' $c | wc -l)  (runlevel.json: $(python3 -c "import json;print(json.load(open('results/qnx/a8f/runlevel.json'))['groups']['A1n']['runs'][0]['k'])"))"
f=results/raw/a8e/a8e-V1-20261203T193018/harness/lka_steer.csv
echo "V1 193018 work part p50 of the first 2000 cycles (nearest rank 1000): $(awk -F, 'NR==1{for(i=1;i<=NF;i++){if($i=="cycle")c=i;if($i=="compute_us")w=i;if($i=="ts_us")t=i;if($i=="release_us")r=i};next} $c<2000{print $w-($t-$r)}' $f | sort -n | sed -n 1000p)  (workdrift.json: $(python3 -c "import json;print(json.load(open('results/qnx/a8f/workdrift.json'))['runs']['a8e-V1-20261203T193018']['first']['p50'])"))"
echo "## R3 decision-record and doc blocks present verbatim"
python3 - <<'PY'
import re, subprocess
t = subprocess.run(['python3', 'scripts/lib/a8f-docs/decisions.py'], capture_output=True, text=True, check=True).stdout
B, cur = {}, None
for l in t.split('\n'):
    m = re.match(r'^@@(\w+)@@$', l)
    if m: cur = m.group(1); B[cur] = []; continue
    if cur: B[cur].append(l)
pc = open('docs/PLAN_CHANGE_PROPOSALS.md').read(); vh = open('docs/VEHICLE_HARNESS.md').read()
print({k: ('\n'.join(v).strip('\n') in (vh if k == 'VH' else pc)) for k, v in B.items()})
PY
for d in a8c a8d a8e; do echo "$d docs: $(python3 scripts/lib/$d-docs/v5.py | grep -E 'VEHICLE_HARNESS|not found' | tr '\n' ' ')"; done
echo "## R4 plan, traces, host tests"
echo "plan $(sha256sum PROJECT_PLAN.md | cut -c1-64)"; for f in docs/PLAN_V13_3_TRACE.md docs/PLAN_V13_4_TRACE.md docs/PLAN_V13_5_TRACE.md docs/PLAN_V13_8_TRACE.md; do echo "$(sha256sum $f | cut -c1-8) $f"; done
scripts/verify-diag.sh </dev/null 2>&1 | tail -1
echo "## end"
