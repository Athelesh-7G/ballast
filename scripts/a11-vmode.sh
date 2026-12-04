#!/usr/bin/env bash
# scripts/a11-vmode.sh: A11 Task 7 vehicle-mode source check on the QNX target (Prompt 17 + amendment 3). Functional
# only: no timing claim (the pin verdict is recorded with the run).
#   scripts/a11-vmode.sh run      harness (plant, gw, lka R-A) + mirror_ctl (status on) + ballast_telemetry streaming to
#                                 scripts/telemetry-recv.py on the host; vmode PARKED then DRIVE; vstatus reads; mirror
#                                 stopped by SIGTERM (scripts/target/a11-vmode.sh); then fetch the run CSVs (sha256)
#   scripts/a11-vmode.sh clean    kill leftover harness processes, remove the region and rings
# Binaries: build/a8 (scripts/build-qnx.sh) and build/a10 (scripts/build-a10.sh), checked against SHA256SUMS and on the
# target by openssl sha256. Outputs: results/raw/a11/<run>/ (ignored), results/logs/a11-<run>.txt.
# Evaluation: scripts/a11-summary.py (vmode section of results/qnx/a11/summary.json).
set -euo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "${REPO}"
T=scripts/target.sh
TD=/tmp/ballast_a11
DUR=20
PORT="$(python3 -c "import json; print(json.load(open('config/a10.json'))['telemetry_port'])")"
tssh() { local s="$1"; shift; timeout "${s}" "${T}" ssh root "$@"; }
[ $# -eq 1 ] || { echo "usage: $0 run|clean" >&2; exit 2; }
if [ "$1" = clean ]; then
  tssh 60 "mkdir -p ${TD}"; timeout 60 "${T}" put root scripts/target/a11-vmode.sh "${TD}/a11-vmode.sh"
  exec timeout 60 "${T}" ssh root "sh ${TD}/a11-vmode.sh clean; sh ${TD}/a11-vmode.sh check"
fi
[ "$1" = run ] || { echo "usage: $0 run|clean" >&2; exit 2; }
v="$(scripts/pin-qemu.sh --verify 2>&1 | sed -n 's/^VERDICT: //p' | tail -1)"
RUN="vmode-$(date +%Y%m%dT%H%M%S)"
RAW="results/raw/a11/${RUN}"; LOG="results/logs/a11-${RUN}.txt"
mkdir -p "${RAW}"
exec > >(tee -a "${LOG}") 2>&1
echo "# A11 Task 7 vehicle-mode check ${RUN} $(date -Iseconds); pin verify: ${v} ($(ls -t results/logs/pin-*-verify-*.txt | sed -n 1p)); functional only, no timing claim"
echo "git HEAD $(git rev-parse --short HEAD)"
(cd build/a8 && sha256sum -c --quiet SHA256SUMS) && (cd build/a10 && sha256sum -c --quiet SHA256SUMS) || { echo "error: build outputs differ from SHA256SUMS" >&2; exit 1; }
cat build/a8/SHA256SUMS build/a10/SHA256SUMS
FILES="lka_steer actuator_gw vehicle_plant vmode vstatus a8.params"
tssh 60 "mkdir -p ${TD}"
for f in ${FILES}; do timeout 60 "${T}" put root "build/a8/${f}" "${TD}/${f}"; done
for f in mirror_ctl ballast_telemetry; do timeout 60 "${T}" put root "build/a10/${f}" "${TD}/${f}"; done
timeout 60 "${T}" put root scripts/target/a11-vmode.sh "${TD}/a11-vmode.sh"
tssh 30 "chmod 755 ${TD}/lka_steer ${TD}/actuator_gw ${TD}/vehicle_plant ${TD}/vmode ${TD}/vstatus ${TD}/mirror_ctl ${TD}/ballast_telemetry"
ts="$(tssh 60 "cd ${TD} && openssl dgst -sha256 ${FILES} mirror_ctl ballast_telemetry")"
for f in ${FILES}; do grep -q "$(sha256sum "build/a8/${f}" | cut -c1-64)" <<< "${ts}" || { echo "error: target copy of ${f} differs"; exit 1; }; done
for f in mirror_ctl ballast_telemetry; do grep -q "$(sha256sum "build/a10/${f}" | cut -c1-64)" <<< "${ts}" || { echo "error: target copy of ${f} differs"; exit 1; }; done
echo "target copies verified (sha256)"
rm -f "${RAW}/recv.ready"
python3 scripts/telemetry-recv.py --out "${RAW}/recv" --port "${PORT}" --duration-s "$((DUR + 40))" --idle-timeout-s 5 --ready-file "${RAW}/recv.ready" > "${RAW}/recv-stdout.txt" 2>&1 &
RP=$!
for _ in $(seq 1 50); do [ -s "${RAW}/recv.ready" ] && break; sleep 0.1; done
[ -s "${RAW}/recv.ready" ] || { echo "error: receiver not listening"; kill "${RP}" 2> /dev/null; exit 1; }
HOSTADDR="$(cut -d: -f1 "${RAW}/recv.ready")"; echo "receiver listening on $(cat "${RAW}/recv.ready")"
set +e
tssh "$((DUR + 90))" "sh ${TD}/a11-vmode.sh run ${RUN} ${DUR} ${HOSTADDR} ${PORT}" > "${RAW}/target.txt" 2>&1
rc=$?
set -e
cat "${RAW}/target.txt"
echo "target script exit ${rc}"
wait "${RP}"; echo "receiver exit $?"; cat "${RAW}/recv-stdout.txt"
n=0
for src in $(sed -n "s/^SHA2\{0,1\}-\{0,1\}256(\(\/dev\/shmem\/ballast_run_${RUN}_[^)]*\))= .*/\1/p" "${RAW}/target.txt"); do
  dst="${RAW}/$(basename "${src}")"
  timeout 120 "${T}" get root "${src}" "${dst}"
  want="$(sed -n "s|^SHA2\{0,1\}-\{0,1\}256(${src})= ||p" "${RAW}/target.txt" | tail -1)"; got="$(sha256sum "${dst}" | cut -d' ' -f1)"
  if [ "${want}" = "${got}" ]; then tssh 30 "rm -f ${src}"; n=$((n + 1)); else echo "MISMATCH $(basename "${src}")"; fi
done
echo "fetched ${n} output files (sha256 verified; target copies removed)"
tssh 60 "sh ${TD}/a11-vmode.sh check" | tee "${RAW}/check-after.txt"
echo "run ${RUN} done; raw ${RAW}; log ${LOG}"
