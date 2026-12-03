#!/usr/bin/env bash
# A8e Task 6 validity review (V1-V8). Usage: scripts/lib/a8e-docs/validity.sh SCRATCH_DIR  (run from the repo root;
# SCRATCH_DIR receives the recomputed summary for the byte comparison). Read-only on the host (no sudo); on the target
# only pidin and reads.
set -u
SP="$1"; HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"; S=results/qnx/a8e/summary.json; T=scripts/target.sh
q() { python3 -c "import json;S=json.load(open('$S'));print($1)"; }
rm -rf "$SP/recompute"; mkdir -p "$SP/recompute"
echo "# A8e Task 6 validity review, $(date -Iseconds)"
echo "## V1 runs: every raw run dir is in summary.json, and valid or reported"
python3 - <<'EOF'
import json, glob, os
S = json.load(open('results/qnx/a8e/summary.json'))
dirs = sorted(os.path.basename(d) for d in glob.glob('results/raw/a8e/a8e-*') if os.path.basename(d) != 'functional')
ids = sorted(r['run_id'] for k in ('harness_runs', 'wake_runs', 'calibration_runs') for r in S[k])
print("raw run dirs", len(dirs), "summary runs", len(ids), "same set", dirs == ids)
for k in ('harness_runs', 'wake_runs', 'calibration_runs'):
    for r in S[k]:
        bad = [x for x, v in r['validity'].items() if v is False]
        print(k, r['run_id'], 'valid' if r['validity']['valid'] else 'INVALID ' + str(bad), '| boot', (r.get('boot_id') or '')[:8])
EOF
echo "## V2 outputs complete"
for d in results/raw/a8e/a8e-V*; do echo "$(basename "$d") lka_rows=$(grep -vc '^#\|^run_id' "$d/harness/lka_steer.csv") gw_rows=$(grep -vc '^#\|^run_id' "$d/harness/actuator_gw.csv") idle_lines=$(wc -l < "$d/idle.jsonl")"; done
for d in results/raw/a8e/a8e-WK*; do set -- "$d"/guest/*_wake_cpu*.csv; echo "$(basename "$d") wake_rows=$(awk -F, '$1 ~ /^[0-9]+$/' "$1" | wc -l) idle_lines=$(wc -l < "$d/idle.jsonl")"; done
for d in results/raw/a8e/a8e-CHOT*; do echo "$(basename "$d") reps=$(grep -c '^[0-9]' "$d"/guest/*_calprobe_C-hot.csv) exec_rows=$(grep -c '^[0-9]' "$d"/guest/*_calprobe_C-hot_exec.csv) idle_lines=$(wc -l < "$d/idle.jsonl")"; done
ls -l results/qnx/a8e/ | awk 'NR>1{print $5, $NF}'
scripts/make-raw-manifest.sh --verify results/qnx/a8e/raw-manifest.sha256 </dev/null 2>&1 | tail -1
echo "## V3 summary.json recomputed into a scratch dir and compared byte for byte"
python3 scripts/analyze-a8e.py --e2e-mode fresh --out "$SP/recompute" </dev/null | tail -1   # legacy mode: the committed A8e summary predates the A9r e2e correction
cmp results/qnx/a8e/summary.json "$SP/recompute/summary.json" && echo "summary.json IDENTICAL"
cmp results/qnx/a8e/summary.md "$SP/recompute/summary.md" && echo "summary.md IDENTICAL"
echo "## V4 numbers recomputed independently with awk/sort on the raw CSVs"
echo "V1 pooled warnings (actuator_gw.csv column 'warn'): $(for f in results/raw/a8e/a8e-V1-*/harness/actuator_gw.csv; do awk -F, 'NR==1{for(i=1;i<=NF;i++) if($i=="warn") c=i; next} {s+=$c} END{print s+0}' "$f"; done | paste -sd+ | bc)  (summary: $(q "S['datasets']['V1']['warn']"))"
echo "V1 pooled LATE (column 'late'): $(for f in results/raw/a8e/a8e-V1-*/harness/actuator_gw.csv; do awk -F, 'NR==1{for(i=1;i<=NF;i++) if($i=="late") c=i; next} {s+=$c} END{print s+0}' "$f"; done | paste -sd+ | bc)  (summary: $(q "S['datasets']['V1']['late']"))"
f=$(ls results/raw/a8e/a8e-V0a-*/harness/lka_steer.csv | head -1); rid=$(basename "$(dirname "$(dirname "$f")")")
echo "first V0a run ${rid}: max lka wake lateness (ts_us - release_us) us: $(awk -F, 'NR==1{for(i=1;i<=NF;i++){if($i=="ts_us")a=i;if($i=="release_us")b=i}; next}{print $a-$b}' "$f" | sort -n | tail -1)  (summary: $(q "[r for r in S['harness_runs'] if r['run_id']=='${rid}'][0]['lka_wake_lateness_us']['max']"))"
c=$(ls results/raw/a8e/a8e-CHOT-*/guest/*_calprobe_C-hot.csv | head -1)
echo "C-hot work_iters min/max: $(grep '^[0-9]' "$c" | cut -d, -f5 | sort -n | sed -n '1p;$p' | paste -sd/)  (summary: $(q "str(S['calibration_runs'][0]['verdict']['count_min'])+'/'+str(S['calibration_runs'][0]['verdict']['count_max'])"))"
echo "## V5 every A8e doc number traced to summary.json / config / a8.params / A8c-A8d summaries"
python3 "$HERE/v5.py" </dev/null
echo "## V6 pre-registration unchanged (results/logs/a8e-progress.txt PRE-REGISTERED line)"
echo "logged: $(grep -o 'section 15.1 text sha256 [0-9a-f]*' results/logs/a8e-progress.txt | awk '{print $NF}') / $(grep -o 'config/a8e.json sha256 [0-9a-f]*' results/logs/a8e-progress.txt | awk '{print $NF}') / $(grep -o 'config/wake-a8e.json sha256 [0-9a-f]*' results/logs/a8e-progress.txt | awk '{print $NF}')"
echo "now:    $(sed -n '/^### 15.1/,/^\*\*Recorded before the runs\*\* (`results\/logs\/a8e-progress.txt`/p' docs/VEHICLE_HARNESS.md | sha256sum | cut -c1-64) / $(sha256sum config/a8e.json | cut -c1-64) / $(sha256sum config/wake-a8e.json | cut -c1-64)"
echo "## V7 current host and guest state (read-only)"
scripts/pin-qemu.sh --verify </dev/null 2>&1 | grep -E 'VERDICT' | tail -1
echo "min_perf_pct=$(cat /sys/devices/system/cpu/intel_pstate/min_perf_pct) no_turbo=$(cat /sys/devices/system/cpu/intel_pstate/no_turbo)"
echo "cpuidle states disabled (CPUs 0-11): $(for s in /sys/devices/system/cpu/cpu[0-9]*/cpuidle/state*/disable; do [ "$(cat "$s")" = 0 ] || echo "$s"; done | wc -l)"
timeout 60 "$T" ssh root "pidin -f an | grep -E 'spinhot|lka_steer|actuator_gw|vehicle_plant|calprobe|wakeprobe' | grep -v grep || echo 'pidin: no spinhot, harness or diag process'; ls /dev/shmem/ballast_a8_vehicle 2>/dev/null || echo 'region: none'" </dev/null 2>&1
echo "## V8 host test suites"
scripts/verify-diag.sh </dev/null 2>&1 | tail -1
echo "## end"
