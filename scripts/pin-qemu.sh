#!/usr/bin/env bash
# scripts/pin-qemu.sh: timing precondition for QEMU (plan §10.1, gate G4).
#
#   scripts/pin-qemu.sh [--verify] [--pidfile PATH] [--timeout SECONDS]
#
# Default: wait (bounded) for QEMU, restrict ALL its threads to host CPUs 0,2,4,6
# (taskset -a: a process-wide mask, not per-vCPU pinning), make sure the power profile is
# "performance" (without sudo), then verify.
# --verify: change nothing; re-check every thread, the profile and the host power source (AC online,
# scripts/host-power.py; PROMPT 24). Timing scripts call this
#           before each run; a NOT-READY verdict blocks timing.
# Verification is independent of taskset's own output: every TID in /proc/<pid>/task/ is read
# from its status file (Cpus_allowed_list) and compared with the exact set {0,2,4,6}.
# Writes results/logs/pin-<timestamp>.txt. Exit 0 only for TIMING-READY.
set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PIDFILE="${REPO}/qnx-vm/output/qemu.pid"
TIMEOUT=30
VERIFY=0
WANT_LIST="0,2,4,6"
WANT_SET="0 2 4 6"

usage() { echo "usage: $0 [--verify] [--pidfile PATH] [--timeout SECONDS]" >&2; exit 2; }
while [ "$#" -gt 0 ]; do
  case "$1" in
    --verify) VERIFY=1 ;;
    --pidfile) [ "$#" -ge 2 ] || usage; PIDFILE="$2"; shift ;;
    --timeout) [ "$#" -ge 2 ] || usage; [[ "$2" =~ ^[0-9]+$ ]] || usage; TIMEOUT="$2"; shift ;;
    *) usage ;;
  esac
  shift
done

expand() { # "0-2,6" -> "0 1 2 6" (sorted, unique)
  local out=() part a b i
  IFS=',' read -ra parts <<< "$1"
  for part in "${parts[@]}"; do
    if [[ "${part}" == *-* ]]; then a="${part%-*}"; b="${part#*-}"; for ((i = a; i <= b; i++)); do out+=("${i}"); done
    elif [ -n "${part}" ]; then out+=("${part}"); fi
  done
  printf '%s\n' "${out[@]}" | sort -n -u | tr '\n' ' ' | sed 's/ $//'
}

# 1. Bounded wait for the pidfile and a live PID.
pid=""
deadline=$((SECONDS + TIMEOUT))
while :; do
  if [ -f "${PIDFILE}" ]; then
    pid="$(tr -dc '0-9' < "${PIDFILE}")"
    if [ -n "${pid}" ] && [ -d "/proc/${pid}/task" ]; then break; fi
  fi
  if [ "${SECONDS}" -ge "${deadline}" ]; then
    if [ ! -f "${PIDFILE}" ]; then echo "ERROR: pidfile ${PIDFILE} not found after ${TIMEOUT}s (is QEMU running?)" >&2
    else echo "ERROR: pidfile ${PIDFILE} holds '${pid}', which is not a live process (after ${TIMEOUT}s)" >&2; fi
    exit 1
  fi
  sleep 1
done
comm="$(cat "/proc/${pid}/comm" 2>/dev/null || true)"
if [[ "${comm}" != qemu-system* ]]; then echo "ERROR: pid ${pid} is '${comm}', not qemu-system-*" >&2; exit 1; fi

mkdir -p "${REPO}/results/logs"
TS="$(date +%Y%m%d-%H%M%S)"
LOG="${REPO}/results/logs/pin-${TS}-$([ "${VERIFY}" -eq 1 ] && echo verify || echo apply)-$$.txt"
exec > >(tee -a "${LOG}") 2>&1
echo "# pin-qemu ${TS} mode=$([ "${VERIFY}" -eq 1 ] && echo VERIFY || echo APPLY)"
echo "pid: ${pid} (${comm}); pidfile: ${PIDFILE#"${REPO}/"}"

# 2. Apply (not in --verify).
if [ "${VERIFY}" -eq 0 ]; then
  echo "+ taskset -a -cp ${WANT_LIST} ${pid}"
  taskset -a -cp "${WANT_LIST}" "${pid}" > /dev/null
  prof="$(powerprofilesctl get 2>/dev/null || echo unavailable)"
  if [ "${prof}" != "performance" ]; then
    echo "+ powerprofilesctl set performance (was: ${prof})"
    powerprofilesctl set performance || echo "  (could not set the profile without sudo)"
  fi
fi

# 3. Independent per-TID verification.
bad=0; n=0
echo "threads (tid comm Cpus_allowed_list):"
for t in /proc/"${pid}"/task/*; do
  tid="${t##*/}"
  [ -r "${t}/status" ] || continue
  lst="$(sed -n 's/^Cpus_allowed_list:[[:space:]]*//p' "${t}/status")"
  tcomm="$(cat "${t}/comm" 2>/dev/null || echo '?')"
  n=$((n + 1))
  if [ "$(expand "${lst}")" = "${WANT_SET}" ]; then
    printf '  %-8s %-18s %-10s OK\n' "${tid}" "${tcomm}" "${lst}"
  else
    printf '  %-8s %-18s %-10s MISMATCH (want %s)\n' "${tid}" "${tcomm}" "${lst}" "${WANT_LIST}"
    bad=$((bad + 1))
  fi
done
echo "threads checked: ${n}; mismatching: ${bad}"

# 4. Power profile (re-read).
prof="$(powerprofilesctl get 2>/dev/null || echo unavailable)"
echo "power profile: ${prof}"

# 4b. Host power source (PROMPT 24 user decision 2026-12-06): AC online (and the profile) via scripts/host-power.py.
powrc=0; pow="$(python3 "${REPO}/scripts/host-power.py" check 2>/dev/null)" || powrc=$?
ac="$(printf '%s' "${pow}" | python3 -c 'import json,sys; print(json.load(sys.stdin).get("ac_online"))' 2>/dev/null || echo None)"
echo "host power: ${pow}"

# 5. Metadata.
echo "qemu cmdline: $(tr '\0' ' ' < "/proc/${pid}/cmdline")"
echo "kernel: $(uname -srm)"
echo "cpu model: $(lscpu | sed -n 's/^Model name:[[:space:]]*//p' | head -n1)"
echo "repo HEAD: $(git -C "${REPO}" rev-parse --short HEAD 2>/dev/null || echo '?')"

if [ "${n}" -gt 0 ] && [ "${bad}" -eq 0 ] && [ "${prof}" = "performance" ] && [ "${powrc}" = 0 ] && [ "${ac}" = 1 ]; then
  echo "VERDICT: TIMING-READY"
  exit 0
fi
echo "VERDICT: NOT-READY ($([ "${n}" -eq 0 ] && echo 'no threads read; ')${bad} mismatching threads; profile=${prof}; ac_online=${ac})"
exit 1
