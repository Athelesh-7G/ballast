#!/usr/bin/env bash
# scripts/demo-live.sh: one R1 arm live on the QNX guest with a clean console for the demo video (PROMPT 29, T3).
#   scripts/demo-live.sh ballast|readiness-only
# Runs scripts/dlive-run.sh (R1: telematics 1.5.0-rc2 on CPU 1 beside the FIFO 60 lka_steer, 1.4.0 keeps running on
# CPU 3) with all preconditions it enforces (TIMING-READY, performance, no_turbo, AC). Its full output goes to its own
# log under results/logs/; this console shows only the rollout events from the supervisor's log on QNX (times from
# the supervisor start), then one summary line built from the raw files (scripts/dlive-replay.py). The events are
# printed after the run: polling the target during the run would add ssh load to the measurement.
set -uo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "${REPO}"
case "${1:-}" in
  ballast) POL=ballast ;;
  readiness-only) POL=readiness_only ;;
  *) echo "usage: $0 ballast|readiness-only" >&2; exit 2 ;;
esac
B=$'\e[1m' R=$'\e[31m' G=$'\e[32m' Y=$'\e[33m' N=$'\e[0m'
[ -t 1 ] || { B="" R="" G="" Y="" N=""; }
TMP="$(mktemp)"
trap 'rm -f "${TMP}"' EXIT
echo "${B}Ballast live demo on QNX 8.0.5 (QEMU x86_64): policy ${POL}${N}"
echo "update telematics-agent 1.4.0 -> 1.5.0-rc2"
echo "candidate on CPU 1 beside lka_steer (FIFO 60, 5 ms deadline)"
echo "running (about 1 minute; full log under results/logs/) ..."
T0=$(date +%s)
scripts/dlive-run.sh run --scenario R1 --policy "${POL}" --cpu 1 --tag demo --max-s 52 > "${TMP}" 2>&1
rc=$?
RUN="$(sed -n 's/^# dlive-run \([^ ]*\) .*/\1/p' "${TMP}" | head -1)"
RAW="results/raw/dlive/${RUN}"
LOGF="$(ls "${RAW}"/*.ballastd.log 2> /dev/null | head -1)"
if [ -z "${RUN}" ] || [ -z "${LOGF}" ]; then
  echo "${R}run did not complete (runner exit ${rc}); last lines:${N}"; tail -5 "${TMP}"; exit 1
fi
echo "run ${RUN} finished in $(( $(date +%s) - T0 )) s; precondition line:"
grep -m1 '^preconditions:' "${TMP}" | sed 's/.*pin \(TIMING-READY\|[A-Z-]*\).*profile \([a-z]*\).*/  pin \1, power profile \2/'
echo "${B}events (supervisor log on QNX; t = seconds since supervisor start)${N}"
awk -v R="${R}" -v G="${G}" -v Y="${Y}" -v N="${N}" '
  function f(k,  i, a) { for (i = 1; i <= NF; i++) { split($i, a, "="); if (a[1] == k) return substr($i, length(k) + 2) } return "" }
  { t = sprintf("%7.3f", substr($1, 6) / 1e6); ev = substr($3, 4) }
  ev == "CHECK"      { printf "%s  CHECK     digest_ok=%s version_ok=%s target_ok=%s\n", t, f("digest_ok"), f("version_ok"), f("target_ok") }
  ev == "START"      { printf "%s  START     %s on cpu_affinity=%s\n", t, f("name"), f("cpu_affinity") }
  ev == "FIRST_WARN" { printf "%s  %sWARN%s      first lka_steer warning: e2e %s us (warn 3100, deadline 5000)\n", t, Y, N, f("e2e_us") }
  ev == "FIRST_MISS" { printf "%s  %sLATE%s      first lka_steer deadline miss (cycle %s)\n", t, R, N, f("cycle") }
  ev == "DECISION" && f("name") ~ /^(promote|rollback|reject|commit)$/ {
                       c = (f("name") == "rollback" || f("name") == "reject") ? R : G
                       printf "%s  %sDECISION  %s%s reason=%s\n", t, c, f("name"), N, f("reason") }
  ev == "CONTAIN"    { printf "%s  CONTAIN   pid %s, %s threads -> priority 1 (%s, %s us)\n", t, f("pid"), f("threads"), f("method"), f("op_us") }
  ev == "STOP" && f("mode") != "" && f("aid") != "" { printf "%s  STOP      %s\n", t, f("mode") }
  ev == "STATE" && f("to") ~ /^(COMMITTED|ROLLED_BACK|REJECTED|WATCH)$/ { printf "%s  STATE     %s\n", t, f("to") }
' "${LOGF}"
python3 -I scripts/dlive-replay.py "${RAW}" "${RAW}/replay.json" > /dev/null 2>&1 || { echo "replay build failed"; exit 1; }
python3 -I - "${RAW}/replay.json" "${RAW}/run.json" <<'PY'
import json, sys
d, r = json.load(open(sys.argv[1])), json.load(open(sys.argv[2]))
c = d["counts"]["from_candidate_start_20s"]
fin = [e["type"] for e in d["events"] if e["type"] in ("COMMITTED", "ROLLED_BACK", "REJECTED")]
st = [e["detail"].get("to") for e in d["events"] if e["type"] in ("WATCH", "PROMOTE", "VALIDATE")]
p = r["previous"]
print(f"SUMMARY {r['policy']}: final {fin[-1] if fin else 'still ' + (st[-1] or '?')}")
print(f"  lka_steer, first {c['window_s']} s after candidate start: {c['late']} late, {c['warn']} warn of {c['cycles']} cycles")
print(f"  1.4.0 container {p['id_after'][:12]} {p['state_after']} "
      f"({'unchanged' if p['id_before'] == p['id_after'] else 'CHANGED'})")
PY
