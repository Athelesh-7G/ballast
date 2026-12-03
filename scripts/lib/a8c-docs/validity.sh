#!/usr/bin/env bash
# A8c Task 6 validity review (V1-V6). Usage: scripts/lib/a8c-docs/validity.sh SCRATCH_DIR  (run from the repo root;
# SCRATCH_DIR receives the recomputed summary for the byte comparison)
set -u
SP="$1"; HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"; S=results/qnx/a8c/summary.json
q() { python3 -c "import json;S=json.load(open('$S'));print($1)"; }
rm -rf "$SP/recompute"; mkdir -p "$SP/recompute"
echo "# A8c Task 6 validity review, $(date -Iseconds)"
echo "## V1 runs: every raw run dir is in summary.json, and valid or reported"
python3 - <<'EOF'
import json,glob,os
S=json.load(open('results/qnx/a8c/summary.json'))
dirs=sorted(os.path.basename(d) for d in glob.glob('results/raw/a8c/a8c-W*'))
ids=sorted(r['run_id'] for r in S['runs'])
print("raw run dirs", len(dirs), "summary runs", len(ids), "same set", dirs==ids, "valid", sum(r['validity']['valid'] for r in S['runs']))
for r in S['runs']:
    m=dict(l.strip().split('=',1) for l in open(f"results/raw/a8c/{r['run_id']}/meta.txt") if '=' in l)
    print(r['run_id'], "valid" if r['validity']['valid'] else "INVALID "+str(r['validity']), "| timing_before", m.get('timing_before'), "timing_after", m.get('timing_after'), "run_exit", m.get('run_exit'), "target_clean", m.get('target_clean'), "variant_readback", m.get('variant_readback','-'), "variant_restored", m.get('variant_restored','-'))
EOF
echo "## V2 outputs complete (rows whose column 1 is the integer wake index)"
for d in results/raw/a8c/a8c-W*; do
  set -- "$d"/guest/*_wake_cpu*.csv
  if [ "$#" -ne 1 ] || [ ! -f "$1" ]; then echo "$(basename "$d") MISSING or ambiguous csv: $*"; continue; fi
  n=$(awk -F, '$1 ~ /^[0-9]+$/' "$1" | wc -l)
  echo "$(basename "$d") $(basename "$1") wake_rows=$n host=$(ls "$d"/host 2>/dev/null | tr '\n' ' ')"
done
ls -l results/qnx/a8c/ | awk 'NR>1{print $5, $NF}'
echo "## V3 summary.json recomputed into a scratch dir and compared byte for byte"
python3 scripts/analyze-wake.py --out "$SP/recompute" </dev/null | tail -1
cmp results/qnx/a8c/summary.json "$SP/recompute/summary.json" && echo "summary.json IDENTICAL"
cmp results/qnx/a8c/summary.md "$SP/recompute/summary.md" && echo "summary.md IDENTICAL"
echo "## V4 numbers recomputed independently with awk/sort on the raw CSVs (rows whose column 1 is the integer wake index; column 4 = lateness_us)"
echo "A1s pooled wakes > 1000 us: $(cat results/raw/a8c/a8c-WA1s-*/guest/*_wake_cpu*.csv | awk -F, '$1 ~ /^[0-9]+$/ && $4+0>1000' | wc -l)  (summary: $(q "S['datasets']['A1s']['stats']['above']['1000']"))"
echo "C run 151734 wakes > 2000 us: $(awk -F, '$1 ~ /^[0-9]+$/ && $4+0>2000' results/raw/a8c/a8c-WC-20261203T151734/guest/*_wake_cpu*.csv | wc -l)  (summary: $(q "[r for r in S['runs'] if r['run_id'].endswith('151734')][0]['stats']['above']['2000']"))"
echo "B run 150916 max lateness us: $(awk -F, '$1 ~ /^[0-9]+$/{print $4}' results/raw/a8c/a8c-WB-20261203T150916/guest/*_wake_cpu*.csv | sort -n | tail -1)  (summary: $(q "[r for r in S['runs'] if r['run_id'].endswith('150916')][0]['stats']['max']"))"
echo "A1s pooled p99.9 nearest rank (rank ceil(0.999*36000)=35964): $(cat results/raw/a8c/a8c-WA1s-*/guest/*_wake_cpu*.csv | awk -F, '$1 ~ /^[0-9]+$/{print $4}' | sort -n | sed -n '35964p')  (summary: $(q "S['datasets']['A1s']['stats']['p99.9']"))"
echo "## V5 every A8c doc number traced to summary.json / vcpu-map.json / config / task3 log"
python3 "$HERE/v5.py" </dev/null
echo "## V6 standard pinning restored"
scripts/pin-qemu.sh --verify </dev/null 2>&1 | command grep -E 'VERDICT|log' | tail -2
echo "## end"
