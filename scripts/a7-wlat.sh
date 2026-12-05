#!/usr/bin/env bash
# scripts/a7-wlat.sh: A7 Part 2 driver: write() latency while another thread fsyncs (plan §7.2).
#
#   scripts/a7-wlat.sh [--dur-s S] [--trials N] [--b-period-us N] [--a-period-ms N] COND [COND...]
#       COND: W-idle | W-fsync | W-fsync-dirty | W-shm      (defaults: 60 s, 3 trials, 2000 us, 100 ms)
#
# Uploads build/probes/wlat_probe to /data/var/ballast_probe (root). Before each condition:
# scripts/pin-qemu.sh --verify must say TIMING-READY (else exit 4). Per trial: start the probe (its own
# ssh session), wait for PREFIX.ready (workers set up and blocked), take the host pidin snapshot
# (rmasks + per-thread priority) = "start", create PREFIX.go, then do NOTHING on the target for the
# trial duration, wait for PREFIX.done, take the "end" snapshot, create PREFIX.release, wait for the
# probe to exit, fetch meta/a/b/pidin files to results/raw/a7/full/ (ignored, never staged) and remove
# every probe output and data file on the target. The analysis is scripts/wlat-classify.py.
# The probe binary is removed from the target by `scripts/a7-wlat.sh --cleanup`.
set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
source "${REPO}/scripts/lib/log.sh"
ORIG_ARGS=("$@")
T="${REPO}/scripts/target.sh"
D=/data/var/ballast_probe
OUTD="${D}/wlat_out"
FULL="${REPO}/results/raw/a7/full"
DUR=60; TRIALS=3; BPER=2000; APER=100; CONDS=()
q() { "${T}" ssh root "$@"; }

if [ "${1:-}" = "--cleanup" ]; then
  q "rm -rf ${OUTD}; rm -f ${D}/wlat_probe ${D}/wlat_a.dat ${D}/wlat_b.dat ${D}/wlat_dirty.dat /dev/shmem/wlat_b.dat; rmdir ${D} 2>/dev/null; ls -la ${D} 2>&1; ls /dev/shmem | grep wlat || echo 'no wlat files in /dev/shmem'"
  exit 0
fi
while [ "$#" -gt 0 ]; do
  case "$1" in
    --dur-s) DUR="$2"; shift 2 ;;
    --trials) TRIALS="$2"; shift 2 ;;
    --b-period-us) BPER="$2"; shift 2 ;;
    --a-period-ms) APER="$2"; shift 2 ;;
    W-idle|W-fsync|W-fsync-dirty|W-shm) CONDS+=("$1"); shift ;;
    *) echo "usage: $0 [--dur-s S] [--trials N] [--b-period-us N] [--a-period-ms N] COND... | --cleanup" >&2; exit 2 ;;
  esac
done
[ "${#CONDS[@]}" -gt 0 ] || { echo "no condition given" >&2; exit 2; }
mkdir -p "${FULL}"
LOG="${REPO}/results/logs/a7-wlat-$(date +%Y%m%d-%H%M%S).txt"
log_init "${LOG}" "$0" "${ORIG_ARGS[@]}"

PROBE_PID=""
cleanup() {
  local rc=$?
  log_protect_cleanup; set +e
  if [ -n "${PROBE_PID}" ] && kill -0 "${PROBE_PID}" 2>/dev/null; then
    echo "-- cleanup: probe ssh session still running; releasing and killing on the target"
    q "for f in ${OUTD}/*.ready; do b=\${f%.ready}; touch \$b.go \$b.release; done 2>/dev/null; sleep 1; for p in \$(pidin ar | grep -v grep | grep 'wlat_probe --cond' | awk '{print \$1}'); do kill -9 \$p; done"
    wait "${PROBE_PID}" 2>/dev/null
  fi
  q "rm -f ${D}/wlat_a.dat ${D}/wlat_b.dat ${D}/wlat_dirty.dat /dev/shmem/wlat_b.dat; pidin ar | grep -v grep | grep 'wlat_probe' || echo 'no wlat_probe process'"
  echo "a7-wlat exit=${rc} (log ${LOG#"${REPO}"/})"
  exit "${rc}"
}
trap cleanup EXIT
log_on_signal

echo "# a7-wlat boot $(q 'cat /dev/shmem/ballast_boot_id') dur=${DUR}s trials=${TRIALS} b_period=${BPER}us a_period=${APER}ms conds=${CONDS[*]}"
q "mkdir -p ${D} ${OUTD} && chmod 755 ${D}"
"${T}" put root "${REPO}/build/probes/wlat_probe" "${D}/wlat_probe" > /dev/null
q "chmod 755 ${D}/wlat_probe"
echo "probe sha256 local=$(sha256sum "${REPO}/build/probes/wlat_probe" | cut -c1-64) target=$(q "openssl dgst -sha256 ${D}/wlat_probe" | sed 's/.*= *//')"

wait_target_file() { # path timeout_s
  local i; for i in $(seq 1 $(( $2 * 4 ))); do q "[ -f $1 ]" && return 0; sleep 0.25; done; return 1
}

# permanent pre-trial thermal gate (user decision 2026-12-06)
source "${REPO}/scripts/lib/thermal-gate.sh"
for C in "${CONDS[@]}"; do
  V="$("${REPO}/scripts/pin-qemu.sh" --verify 2>&1 | grep -a 'VERDICT' || true)"
  echo "== condition ${C}: pin ${V}"
  [[ "${V}" == *TIMING-READY* ]] || { echo "STOP: pin --verify not TIMING-READY before ${C}"; exit 4; }
  for t in $(seq 1 "${TRIALS}"); do
    TAG="${C}-t${t}"; P="${OUTD}/${TAG}"
    q "rm -f ${P}.*"
    mkdir -p "${FULL}/gate-${TAG}"
    tgate "${FULL}/gate-${TAG}" || { echo "STOP: thermal gate (scripts/lib/thermal-gate.sh) aborted the block before ${TAG}"; exit 8; }
    echo "-- trial ${TAG} start $(date -Iseconds)"
    q "${D}/wlat_probe --cond ${C} --dur-s ${DUR} --b-period-us ${BPER} --a-period-ms ${APER} --out ${P} > ${P}.stdout 2>&1; echo exit=\$? >> ${P}.stdout" &
    PROBE_PID=$!
    wait_target_file "${P}.ready" 30 || { echo "STOP: ${TAG} never became ready"; exit 5; }
    q "W=\$(pidin ar | grep -v grep | grep 'wlat_probe --cond ${C}' | awk '{print \$1}'); echo pid=\$W; pidin -p \$W rmasks; pidin -p \$W" > "${FULL}/${TAG}.pidin-start.txt"
    q "touch ${P}.go"
    sleep $(( DUR + 1 ))
    wait_target_file "${P}.done" 30 || { echo "STOP: ${TAG} never reported done"; exit 5; }
    q "W=\$(pidin ar | grep -v grep | grep 'wlat_probe --cond ${C}' | awk '{print \$1}'); echo pid=\$W; pidin -p \$W rmasks; pidin -p \$W" > "${FULL}/${TAG}.pidin-end.txt"
    q "touch ${P}.release"
    wait "${PROBE_PID}" || true
    PROBE_PID=""
    for ext in meta.txt a.csv b.csv stdout; do "${T}" get root "${P}.${ext}" "${FULL}/${TAG}.${ext}" > /dev/null; done
    q "rm -f ${P}.* ${D}/wlat_a.dat ${D}/wlat_b.dat ${D}/wlat_dirty.dat /dev/shmem/wlat_b.dat"
    echo "   $(cat "${FULL}/${TAG}.stdout" | tr '\n' ' ')"
  done
done
exit 0
