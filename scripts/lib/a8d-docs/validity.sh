#!/usr/bin/env bash
# A8d Task 8 validity review (V0-V8). Usage: scripts/lib/a8d-docs/validity.sh SCRATCH_DIR  (run from the repo root;
# SCRATCH_DIR receives the recomputed summary for the byte comparison). Read-only on the host (no sudo); on the target
# it only runs tickset --show and pidin. The current guest boot is never used for a measurement or the floor refit.
set -u
SP="$1"; HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"; S=results/qnx/a8d/summary.json; T=scripts/target.sh
q() { python3 -c "import json;S=json.load(open('$S'));print($1)"; }
rm -rf "$SP/recompute"; mkdir -p "$SP/recompute"
echo "# A8d Task 8 validity review, $(date -Iseconds)"
echo "## V0 context: host rebooted after Task 7 (host boot $(uptime -s)); QEMU and guest are new, expected; no run repeated"
python3 - <<'EOF'
import json
S = json.load(open('results/qnx/a8d/summary.json'))
print("guest boot id of the A8d runs:", sorted({r['boot_id'] for r in S['runs']}))
EOF
P=$(cat qnx-vm/output/qemu.pid 2>/dev/null); echo "current QEMU pid ${P:-none} start_time_ticks $(awk '{print $22}' /proc/${P:-0}/stat 2>/dev/null) (A8d runs: pid 6131, start 17344; results/logs/a8d-progress.txt TASK 0)"
echo "current guest boot id: $(timeout 60 "$T" ssh root "cat /dev/shmem/ballast_boot_id 2>/dev/null || echo NONE" </dev/null 2>&1 | tr -d '\n')"
echo "## V1 runs: every raw run dir is in summary.json, and valid or reported"
python3 - <<'EOF'
import json, glob, os
S = json.load(open('results/qnx/a8d/summary.json'))
dirs = sorted(os.path.basename(d) for d in glob.glob('results/raw/a8d/a8d-W*'))
ids = sorted(r['run_id'] for r in S['runs'])
print("raw run dirs", len(dirs), "summary runs", len(ids), "same set", dirs == ids, "valid", sum(r['validity']['valid'] for r in S['runs']))
for r in S['runs']:
    m = dict(l.strip().split('=', 1) for l in open(f"results/raw/a8d/{r['run_id']}/meta.txt") if '=' in l)
    bad = [k for k, v in r['validity'].items() if v is False]
    print(r['run_id'], "valid" if r['validity']['valid'] else "INVALID " + str(bad), "| timing", m.get('timing_before'), m.get('timing_after'),
          "| exit", m.get('run_exit'), "| clean", m.get('target_clean'), "| min_perf_pct", m.get('min_perf_pct'), "| precheck", m.get('precheck_deep'),
          "| variant", m.get('variant_tag'), "| guest_t0_us", m.get('guest_t0_us'), "| boot", r['boot_id'][:8])
EOF
echo "## V2 outputs complete (rows whose column 1 is the integer wake index; idle.jsonl lines; generated files; manifest)"
for d in results/raw/a8d/a8d-W*; do
  set -- "$d"/guest/*_wake_cpu*.csv
  if [ "$#" -ne 1 ] || [ ! -f "$1" ]; then echo "$(basename "$d") MISSING or ambiguous csv: $*"; continue; fi
  echo "$(basename "$d") wake_rows=$(awk -F, '$1 ~ /^[0-9]+$/' "$1" | wc -l) idle_lines=$(wc -l < "$d/idle.jsonl") precheck_lines=$(wc -l < "$d/precheck.jsonl" 2>/dev/null)"
done
ls -l results/qnx/a8d/ | awk 'NR>1{print $5, $NF}'
scripts/make-raw-manifest.sh --verify results/qnx/a8d/raw-manifest.sha256 </dev/null 2>&1 | tail -1
echo "## V3 summary.json recomputed into a scratch dir and compared byte for byte"
python3 scripts/analyze-wake.py --study a8d --out "$SP/recompute" </dev/null | tail -1
cmp results/qnx/a8d/summary.json "$SP/recompute/summary.json" && echo "summary.json IDENTICAL"
cmp results/qnx/a8d/summary.md "$SP/recompute/summary.md" && echo "summary.md IDENTICAL"
echo "## V4 numbers recomputed independently with awk/sort on the raw CSVs (column 4 = lateness_us; floor = run minimum)"
ex() { awk -F, -v t="$2" '$1 ~ /^[0-9]+$/{v[NR]=$4+0; if(m==""||$4+0<m)m=$4+0} END{c=0; for(i in v) if(v[i]-m>t)c++; print c}' "$1"; }
n=0; for f in results/raw/a8d/a8d-WN0b-*/guest/*_wake_cpu*.csv; do n=$((n + $(ex "$f" 500))); done
echo "N0b pooled excess > 500 us: $n  (summary: $(q "S['datasets']['N0b']['stats']['excess_above']['500']"))"
echo "P1 run 162721 max lateness us: $(awk -F, '$1 ~ /^[0-9]+$/{print $4}' results/raw/a8d/a8d-WP1-20261203T162721/guest/*_wake_cpu*.csv | sort -n | tail -1)  (summary: $(q "[r for r in S['runs'] if r['run_id'].endswith('162721')][0]['stats']['lat_max']"))"
n=0; for f in results/raw/a8d/a8d-WQ1-*/guest/*_wake_cpu*.csv; do n=$((n + $(ex "$f" 250))); done
echo "Q1 pooled excess > 250 us: $n  (summary: $(q "S['datasets']['Q1']['stats']['excess_above']['250']"))"
echo "K0 run floors us (min lateness per run): $(for f in results/raw/a8d/a8d-WK0-*/guest/*_wake_cpu*.csv; do awk -F, '$1 ~ /^[0-9]+$/{print $4}' "$f" | sort -n | head -1; done | tr '\n' ' ') (summary: $(q "S['datasets']['K0']['stats']['floors_us']"))"
echo "## V5 every A8d doc number traced to summary.json / wake-a8d.json / host-facts / tickset log"
python3 "$HERE/v5.py" </dev/null
echo "## V6 pre-registration unchanged (results/logs/a8d-progress.txt PRE-REGISTERED line)"
echo "logged: $(grep -o 'section 14.1 text sha256 [0-9a-f]*' results/logs/a8d-progress.txt | awk '{print $NF}') / $(grep -o 'config/wake-a8d.json sha256 [0-9a-f]*' results/logs/a8d-progress.txt | awk '{print $NF}')"
echo "now:    $(sed -n '/^### 14.1/,/^\*\*Recorded before the runs\*\* (`results\/logs\/a8d-progress.txt`/p' docs/VEHICLE_HARNESS.md | sha256sum | cut -c1-64) / $(sha256sum config/wake-a8d.json | cut -c1-64)"
echo "summary.json config_sha256: $(q "S['config_sha256']")"
echo "## V7 current host and guest state (read-only; after the reboot)"
scripts/pin-qemu.sh --verify </dev/null 2>&1 | grep -E 'VERDICT' | tail -1
for f in status min_perf_pct max_perf_pct no_turbo hwp_dynamic_boost; do printf '%s=%s ' "$f" "$(cat /sys/devices/system/cpu/intel_pstate/$f)"; done; echo
echo "governor_cpu0=$(cat /sys/devices/system/cpu/cpu0/cpufreq/scaling_governor) epp_cpu0=$(cat /sys/devices/system/cpu/cpu0/cpufreq/energy_performance_preference) power_profile=$(powerprofilesctl get 2>/dev/null)"
echo "cpuidle states disabled on CPUs 0-7 (disable != 0): $(for c in 0 1 2 3 4 5 6 7; do for s in /sys/devices/system/cpu/cpu$c/cpuidle/state*; do [ "$(cat $s/disable)" = 0 ] || echo "cpu$c/$(basename $s)"; done; done | tr '\n' ' ')none-listed-means-all-enabled; states cpu0: $(cat /sys/devices/system/cpu/cpu0/cpuidle/state*/name | tr '\n' ' ')"
echo "/dev/cpu_dma_latency open fds visible to this user (no sudo; root processes not visible): $(ls -l /proc/[0-9]*/fd 2>/dev/null | grep -c cpu_dma_latency)"
python3 scripts/host-idle-snapshot.py --out "$SP/v7-idle.jsonl" --label v7-a --cpus 0-7 --max-temp-c 95 >/dev/null; sleep 2
python3 scripts/host-idle-snapshot.py --out "$SP/v7-idle.jsonl" --label v7-b --cpus 0-7 --max-temp-c 95 >/dev/null
python3 scripts/host-idle-snapshot.py --deep-rises "$SP/v7-idle.jsonl"; echo "deep_rises_exit=$? (0 = deep-state usage rose: no idle-latency hold in effect)"
timeout 60 "$T" ssh root "mkdir -p /tmp/ballast_a8c" </dev/null >/dev/null 2>&1; timeout 60 "$T" put root build/a8d/tickset /tmp/ballast_a8c/tickset </dev/null >/dev/null 2>&1
timeout 60 "$T" ssh root "openssl sha256 /tmp/ballast_a8c/tickset; /tmp/ballast_a8c/tickset --show; echo show_exit=\$?; rm -f /tmp/ballast_a8c/tickset; pidin -f an | grep -E 'wakeprobe|spinhot|tickset|lka_steer|actuator_gw|vehicle_plant' || echo 'pidin: no ballast diagnostic or harness process'" </dev/null 2>&1
echo "tickset sha256 expected: $(grep tickset build/a8d/SHA256SUMS | cut -c1-64)"
echo "## V8 host test suites"
scripts/verify-diag.sh </dev/null 2>&1 | tail -1
echo "## end"
