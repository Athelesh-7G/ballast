#!/usr/bin/env bash
# A10 Task 9 validity review. Usage: scripts/lib/a10-docs/validity.sh SCRATCH_DIR (run from the repo root). Read-only
# except SCRATCH_DIR and build/host (make verify-host).
set -u
SP="$1"; rm -rf "$SP/a10-re"; mkdir -p "$SP/a10-re"
echo "# A10 validity review, $(date -Iseconds)"
echo "## R1 summary recomputes identically from the captured outputs; raw manifest verifies"
python3 scripts/a10-summary.py --out "$SP/a10-re" </dev/null | tail -1
for f in summary.json summary.md; do cmp -s "results/qnx/a10/$f" "$SP/a10-re/$f" && echo "$f IDENTICAL" || echo "$f DIFFERS"; done
scripts/make-raw-manifest.sh --verify results/qnx/a10/raw-manifest.sha256 </dev/null | tail -1
echo "## R2 independent re-reads of the raw captures (grep/awk/wc)"
R=results/raw/a10
for m in Htele Hnotele mirror; do d=$(ls -d $R/a10-$m-* | sort | tail -1)
  for c in $d/ballast_run_*.csv; do printf '%s rows(wc-1)=%s; ' "$(basename "$c" .csv | sed 's/.*_//')" "$(($(wc -l < "$c") - 1))"; done; echo " ($m)"; done
d=$(ls -d $R/a10-Htele-* | sort | tail -1)
echo "received records per src/kind (jq-free awk over telemetry.jsonl):"; grep -o '"src":"[a-z]*","kind":"[a-z_]*"' "$d/recv/telemetry.jsonl" | sort | uniq -c | tr -s ' '
echo "mirror late/warn columns (awk): late=$(awk -F, 'NR>1{s+=$12}END{print s}' $(ls $R/a10-mirror-*/ballast_run_*_mirror_ctl.csv)) warn=$(awk -F, 'NR>1{s+=$13}END{print s}' $(ls $R/a10-mirror-*/ballast_run_*_mirror_ctl.csv))"
echo "tele_ring lines in metas: $(grep -h '^tele_ring=' $R/a10-H*/*.meta | sort | uniq -c | tr -s ' ')"
echo "data-mount errno lines in the test log: $(grep -o "'errno': [0-9]*" results/logs/a10-datadir-*-test.txt | sort | uniq -c | tr -s ' ')"
echo "## R3 generated doc blocks present verbatim"
python3 - <<'PY'
import re, subprocess
t = subprocess.run(['python3', 'scripts/lib/a10-docs/render.py'], capture_output=True, text=True, check=True).stdout
B, cur = {}, None
for l in t.split('\n'):
    m = re.match(r'^@@(\w+)@@$', l)
    if m: cur = m.group(1); B[cur] = []; continue
    if cur: B[cur].append(l)
D = {'PF': 'docs/PLATFORM_FACTS.md', 'PCP': 'docs/PLAN_CHANGE_PROPOSALS.md', 'P101': 'docs/PLAN_CHANGE_PROPOSALS.md', 'INV': 'docs/STEP_A_INVENTORY.md', 'CLAIMS': 'docs/CLAIMS.md'}
print({k: '\n'.join(v).strip('\n') in open(D[k]).read() for k, v in B.items()})
PY
echo "## R4 host tests"
make -s verify-host 2>&1 | tail -1
for t in tests/scripts/test_*.py; do printf '%s: ' "$t"; python3 "$t" 2>&1 | tail -1; done
for t in tests/scripts/test-*.sh; do printf '%s: ' "$t"; bash "$t" >/dev/null 2>&1 && echo pass || echo "FAIL (exit $?)"; done
scripts/make-manifests.sh --clean 2>&1 | tail -1
echo "## R5 plan, gate, traces"
echo "plan sha256 $(sha256sum PROJECT_PLAN.md | cut -c1-64)"
git diff --quiet -- PROJECT_PLAN.md docs/gate && echo "plan and gate unchanged vs HEAD"
for v in 3 4 5 8; do printf 'PLAN_V13_%s_TRACE %s\n' "$v" "$(sha256sum docs/PLAN_V13_${v}_TRACE.md | cut -c1-8)"; done
