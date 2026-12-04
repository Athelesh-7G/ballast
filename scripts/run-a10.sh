#!/usr/bin/env bash
# scripts/run-a10.sh: A10 functional runs on the QNX target (Prompt 16 Task 6). Functional only: no timing claim.
#   scripts/run-a10.sh mirror          mirror_ctl alone for config/a10.json duration_s on mirror_cpu (6.2)
#   scripts/run-a10.sh harness-notele  lka_steer, actuator_gw, vehicle_plant (R-A) + mirror_ctl, rings ON, telemetry NOT attached
#   scripts/run-a10.sh harness-tele    the same with ballast_telemetry attached and scripts/telemetry-recv.py on the host (6.3)
#   scripts/run-a10.sh clean           kill leftover A10/harness processes, remove the region and rings
# Binaries: build/a8 (harness, rebuilt with the P-A10-1 rings) and build/a10 (mirror_ctl, ballast_telemetry), checked
# against their SHA256SUMS and on the target by openssl sha256. The pin verdict is recorded with every run (functional
# runs do not need TIMING-READY). Outputs: results/raw/a10/<run>/ (ignored), results/logs/a10-run-<run>.txt.
set -euo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "${REPO}"
T=scripts/target.sh
TD=/tmp/ballast_a10
CFG=config/a10.json
cfg() { python3 -c "import json; print(json.load(open('${CFG}'))$1)"; }
tssh() { local s="$1"; shift; timeout "${s}" "${T}" ssh root "$@"; }
[ $# -eq 1 ] || { echo "usage: $0 mirror|harness-notele|harness-tele|clean" >&2; exit 2; }
MODE="$1"
if [ "${MODE}" = clean ]; then
  tssh 60 "mkdir -p ${TD}"; timeout 60 "${T}" put root scripts/target/a10-run.sh "${TD}/a10-run.sh"
  exec timeout 60 "${T}" ssh root "sh ${TD}/a10-run.sh clean; sh ${TD}/a10-run.sh check"
fi
case "${MODE}" in mirror | harness-notele | harness-tele) ;; *) echo "error: bad mode" >&2; exit 2 ;; esac
DUR="$(cfg "['duration_s']")"; PORT="$(cfg "['telemetry_port']")"; MCPU="$(cfg "['mirror_cpu']")"; MARGIN="$(cfg "['unresponsive_margin_s']")"
v="$(scripts/pin-qemu.sh --verify 2>&1 | sed -n 's/^VERDICT: //p' | tail -1)"
RUN="a10-${MODE/harness-/H}-$(date +%Y%m%dT%H%M%S)"
RAW="results/raw/a10/${RUN}"; LOG="results/logs/a10-run-${RUN}.txt"
mkdir -p "${RAW}"
exec > >(tee -a "${LOG}") 2>&1
echo "# A10 functional run ${RUN} (${MODE}) $(date -Iseconds); pin verify: ${v} ($(ls -t results/logs/pin-*-verify-*.txt | sed -n 1p)); functional only, no timing claim"
echo "git HEAD $(git rev-parse --short HEAD); config ${CFG} sha256 $(sha256sum "${CFG}" | cut -c1-64)"
(cd build/a8 && sha256sum -c --quiet SHA256SUMS) && (cd build/a10 && sha256sum -c --quiet SHA256SUMS) || { echo "error: build outputs differ from SHA256SUMS" >&2; exit 1; }
cat build/a8/SHA256SUMS build/a10/SHA256SUMS
tssh 60 "mkdir -p ${TD}"
FILES="lka_steer actuator_gw vehicle_plant a8.params"
for f in ${FILES}; do timeout 60 "${T}" put root "build/a8/${f}" "${TD}/${f}"; done
for f in mirror_ctl ballast_telemetry; do timeout 60 "${T}" put root "build/a10/${f}" "${TD}/${f}"; done
timeout 60 "${T}" put root scripts/target/a10-run.sh "${TD}/a10-run.sh"
tssh 30 "chmod 755 ${TD}/lka_steer ${TD}/actuator_gw ${TD}/vehicle_plant ${TD}/mirror_ctl ${TD}/ballast_telemetry"
ts="$(tssh 60 "cd ${TD} && openssl dgst -sha256 ${FILES} mirror_ctl ballast_telemetry")"
for f in ${FILES}; do grep -q "$(sha256sum "build/a8/${f}" | cut -c1-64)" <<< "${ts}" || { echo "error: target copy of ${f} differs"; exit 1; }; done
for f in mirror_ctl ballast_telemetry; do grep -q "$(sha256sum "build/a10/${f}" | cut -c1-64)" <<< "${ts}" || { echo "error: target copy of ${f} differs"; exit 1; }; done
echo "target copies verified (sha256)"
RP=""
if [ "${MODE}" = harness-tele ]; then
  rm -f "${RAW}/recv.ready"
  python3 scripts/telemetry-recv.py --out "${RAW}/recv" --port "${PORT}" --duration-s "$((DUR + 40))" --idle-timeout-s 5 --ready-file "${RAW}/recv.ready" > "${RAW}/recv-stdout.txt" 2>&1 &
  RP=$!
  for _ in $(seq 1 50); do [ -s "${RAW}/recv.ready" ] && break; sleep 0.1; done
  [ -s "${RAW}/recv.ready" ] || { echo "error: receiver not listening"; kill "${RP}" 2> /dev/null; exit 1; }
  HOSTADDR="$(cut -d: -f1 "${RAW}/recv.ready")"; echo "receiver listening on $(cat "${RAW}/recv.ready")"
fi
set +e
case "${MODE}" in
  mirror) tssh "$((DUR + MARGIN + 30))" "sh ${TD}/a10-run.sh mirror ${RUN} ${DUR} ${MCPU}" > "${RAW}/target.txt" 2>&1 ;;
  harness-notele) tssh "$((DUR + MARGIN + 30))" "sh ${TD}/a10-run.sh harness ${RUN} ${DUR} 0 none 0" > "${RAW}/target.txt" 2>&1 ;;
  harness-tele) tssh "$((DUR + MARGIN + 40))" "sh ${TD}/a10-run.sh harness ${RUN} ${DUR} 1 ${HOSTADDR} ${PORT}" > "${RAW}/target.txt" 2>&1 ;;
esac
rc=$?
set -e
cat "${RAW}/target.txt"
echo "target script exit ${rc}"
if [ -n "${RP}" ]; then
  wait "${RP}"; echo "receiver exit $?"; cat "${RAW}/recv-stdout.txt"
fi
n=0
for src in $(sed -n "s/^SHA2\{0,1\}-\{0,1\}256(\(\/dev\/shmem\/ballast_run_${RUN}_[^)]*\))= .*/\1/p" "${RAW}/target.txt"); do
  dst="${RAW}/$(basename "${src}")"
  timeout 120 "${T}" get root "${src}" "${dst}"
  want="$(sed -n "s|^SHA2\{0,1\}-\{0,1\}256(${src})= ||p" "${RAW}/target.txt" | tail -1)"; got="$(sha256sum "${dst}" | cut -d' ' -f1)"
  if [ "${want}" = "${got}" ]; then tssh 30 "rm -f ${src}"; n=$((n + 1)); else echo "MISMATCH $(basename "${src}")"; fi
done
echo "fetched ${n} output files (sha256 verified; target copies removed)"
tssh 60 "sh ${TD}/a10-run.sh check" | tee "${RAW}/check-after.txt"
echo "run ${RUN} done; raw ${RAW}; log ${LOG}"
