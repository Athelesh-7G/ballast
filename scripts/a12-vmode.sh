#!/usr/bin/env bash
# scripts/a12-vmode.sh: A12 Task 2 smoke of the vehicle_mode telemetry record (P-A11-1 (b)) on the QNX target; derived
# from scripts/a11-vmode.sh. Functional only: no timing claim (the pin verdict is recorded with the run).
#   scripts/a12-vmode.sh run      harness (plant, gw, lka) + mirror_ctl + ballast_telemetry streaming to
#                                 scripts/telemetry-recv.py on the host; vmode set DRIVE (no change), PARKED, DRIVE
#                                 (scripts/target/a12-vmode.sh); fetch the run CSVs (sha256); then print every
#                                 vehicle_mode record of the stream and the target's vmode get lines
#   scripts/a12-vmode.sh clean    kill leftover harness processes, remove the region and rings
# Outputs: results/raw/a12/<run>/ (ignored), results/logs/a12-<run>.txt.
set -euo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "${REPO}"
T=scripts/target.sh
TD=/tmp/ballast_a12
DUR=20
PORT="$(python3 -c "import json; print(json.load(open('config/a10.json'))['telemetry_port'])")"
tssh() { local s="$1"; shift; timeout "${s}" "${T}" ssh root "$@"; }
[ $# -eq 1 ] || { echo "usage: $0 run|clean" >&2; exit 2; }
if [ "$1" = clean ]; then
  tssh 60 "mkdir -p ${TD}"; timeout 60 "${T}" put root scripts/target/a12-vmode.sh "${TD}/a12-vmode.sh"
  exec timeout 60 "${T}" ssh root "sh ${TD}/a12-vmode.sh clean; sh ${TD}/a12-vmode.sh check"
fi
[ "$1" = run ] || { echo "usage: $0 run|clean" >&2; exit 2; }
v="$(scripts/pin-qemu.sh --verify 2>&1 | sed -n 's/^VERDICT: //p' | tail -1)"
RUN="vmode-$(date +%Y%m%dT%H%M%S)"
RAW="results/raw/a12/${RUN}"; LOG="results/logs/a12-${RUN}.txt"
mkdir -p "${RAW}"
exec > >(tee -a "${LOG}") 2>&1
echo "# A12 Task 2 vehicle_mode record smoke ${RUN} $(date -Iseconds); pin verify: ${v} ($(ls -t results/logs/pin-*-verify-*.txt | sed -n 1p)); functional only, no timing claim"
echo "git HEAD $(git rev-parse --short HEAD)"
(cd build/a8 && sha256sum -c --quiet SHA256SUMS) && (cd build/a10 && sha256sum -c --quiet SHA256SUMS) || { echo "error: build outputs differ from SHA256SUMS" >&2; exit 1; }
cat build/a8/SHA256SUMS build/a10/SHA256SUMS
FILES="lka_steer actuator_gw vehicle_plant vmode vstatus a8.params"
tssh 60 "mkdir -p ${TD}"
for f in ${FILES}; do timeout 60 "${T}" put root "build/a8/${f}" "${TD}/${f}"; done
for f in mirror_ctl ballast_telemetry; do timeout 60 "${T}" put root "build/a10/${f}" "${TD}/${f}"; done
timeout 60 "${T}" put root scripts/target/a12-vmode.sh "${TD}/a12-vmode.sh"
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
tssh "$((DUR + 90))" "sh ${TD}/a12-vmode.sh run ${RUN} ${DUR} ${HOSTADDR} ${PORT}" > "${RAW}/target.txt" 2>&1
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
tssh 60 "sh ${TD}/a12-vmode.sh check" | tee "${RAW}/check-after.txt"
echo "--- vehicle_mode records in the stream (src mode):"
python3 - "${RAW}/recv/telemetry.jsonl" <<'PY'
import json, sys
n = 0
for line in open(sys.argv[1]):
    d = json.loads(line)
    if d.get("kind") == "vehicle_mode":
        n += 1
        print("vehicle_mode index=%d mode=%s mode_seq=%d plant_ts_us=%d observed_us=%d run_id=%s" % (d["index"], d["mode"], d["mode_seq"], d["plant_ts_us"], d["observed_us"], d["run_id"]))
print("vehicle_mode records:", n)
PY
grep -E "^--- S|mode=|mode_seq|src=mode" "${RAW}/target.txt" || true
echo "run ${RUN} done; raw ${RAW}; log ${LOG}"
