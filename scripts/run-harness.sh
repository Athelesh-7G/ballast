#!/usr/bin/env bash
# scripts/run-harness.sh: one A8 vehicle-harness run on the QNX target (Prompt 10 Task 5).
#   scripts/run-harness.sh <RA|RB|RC|RD> <duration_s>     run a scenario
#   scripts/run-harness.sh --clean                        remove a stale region / leftover harness processes
# Refuses unless scripts/pin-qemu.sh --verify says TIMING-READY. Uses build/a8/ from scripts/build-qnx.sh
# (checked against build/a8/SHA256SUMS). Target access only through scripts/target.sh (root).
# Outputs: results/logs/a8-run-<run_id>.txt (log), results/raw/a8/<run_id>/ (CSV + meta, sha256-verified,
# ignored by git); the target copies in /dev/shmem are removed after verification.
set -euo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
T="${REPO}/scripts/target.sh"
B="${REPO}/build/a8"
TD=/tmp/ballast_a8
cd "${REPO}"
if [ "${1:-}" = "--clean" ]; then
  "${T}" put root scripts/target/a8-run.sh "${TD}/a8-run.sh" 2> /dev/null || { "${T}" ssh root "mkdir -p ${TD}"; "${T}" put root scripts/target/a8-run.sh "${TD}/a8-run.sh"; }
  exec "${T}" ssh root "sh ${TD}/a8-run.sh --clean"
fi
[ $# -eq 2 ] || { echo "usage: $0 <RA|RB|RC|RD> <duration_s> | --clean" >&2; exit 2; }
SC="$1"; DUR="$2"
case "${SC}" in RA | RB | RC | RD) ;; *) echo "error: scenario must be RA, RB, RC or RD" >&2; exit 2 ;; esac
[[ "${DUR}" =~ ^[0-9]+$ ]] && [ "${DUR}" -ge 1 ] || { echo "error: duration must be a positive integer" >&2; exit 2; }
max="$(sed -n 's/^max_duration_s=//p' "${B}/a8.params")"
[ "${DUR}" -le "${max}" ] || { echo "error: duration ${DUR} > max_duration_s ${max}" >&2; exit 2; }

# 1. timing precondition
verify="$(scripts/pin-qemu.sh --verify 2>&1 || true)"
verdict="$(printf '%s\n' "${verify}" | sed -n 's/^VERDICT: //p' | tail -1)"
pinlog="$(ls -t results/logs/pin-*-verify-*.txt 2> /dev/null | sed -n 1p)"
if [ "${verdict}" != "TIMING-READY" ]; then echo "REFUSED: pin-qemu.sh --verify verdict '${verdict}' (log ${pinlog})" >&2; exit 3; fi

# 2. binaries as built
(cd "${B}" && sha256sum -c --quiet SHA256SUMS) || { echo "error: build/a8 does not match its SHA256SUMS; rebuild" >&2; exit 1; }

RUN="a8-${SC}-$(date +%Y%m%dT%H%M%S)"
LOG="results/logs/a8-run-${RUN}.txt"
RAW="results/raw/a8/${RUN}"
mkdir -p "${RAW}" results/logs
{
  echo "# A8 run ${RUN}: scenario ${SC}, ${DUR} s; host $(date -Iseconds)"
  echo "pin verify: ${verdict} (${pinlog})"
  echo "build/a8/BUILDINFO:"; sed 's/^/  /' "${B}/BUILDINFO"
  echo "build/a8/SHA256SUMS:"; sed 's/^/  /' "${B}/SHA256SUMS"
} > "${LOG}"

# 3. install on the target and verify the copies
"${T}" ssh root "mkdir -p ${TD}"
for f in lka_steer lka_steer_test actuator_gw vehicle_plant vmode a8.params; do "${T}" put root "${B}/${f}" "${TD}/${f}"; done
"${T}" put root scripts/target/a8-run.sh "${TD}/a8-run.sh"
"${T}" ssh root "chmod 755 ${TD}/lka_steer ${TD}/lka_steer_test ${TD}/actuator_gw ${TD}/vehicle_plant ${TD}/vmode"
tsums="$("${T}" ssh root "cd ${TD} && for f in lka_steer lka_steer_test actuator_gw vehicle_plant vmode a8.params; do openssl dgst -sha256 \$f; done")"
while read -r h f; do
  printf '%s\n' "${tsums}" | command grep -aq "(${f})= ${h}" || { echo "error: target copy of ${f} differs" | tee -a "${LOG}" >&2; exit 1; }
done < "${B}/SHA256SUMS"
echo "target copies verified (sha256)" >> "${LOG}"

# 4. run
echo "--- target" >> "${LOG}"
set +e
"${T}" ssh root "sh ${TD}/a8-run.sh ${RUN} ${SC} ${DUR}" >> "${LOG}" 2>&1
rc=$?
set -e
echo "--- target script exit ${rc}" >> "${LOG}"

# 5. fetch, verify, then remove the target copies
for p in lka_steer actuator_gw vehicle_plant; do
  for ext in csv meta; do
    src="/dev/shmem/ballast_run_${RUN}_${p}.${ext}"
    if "${T}" ssh root "test -e ${src}"; then
      "${T}" get root "${src}" "${RAW}/${p}.${ext}"
      want="$(command grep -a "(${src})= " "${LOG}" | sed 's/.*= //' | tail -1)"
      got="$(sha256sum "${RAW}/${p}.${ext}" | cut -d' ' -f1)"
      if [ -n "${want}" ] && [ "${want}" = "${got}" ]; then
        "${T}" ssh root "rm -f ${src}"; echo "fetched ${p}.${ext} sha256 ${got} (verified; target copy removed)" >> "${LOG}"
      else
        echo "MISMATCH ${p}.${ext}: target ${want:-none} host ${got}; target copy kept" >> "${LOG}"
      fi
    else
      echo "absent: ${p}.${ext}" >> "${LOG}"
    fi
  done
done
"${T}" ssh root "ls /dev/shmem | grep -E 'ballast_run_${RUN}|ballast_a8_vehicle' || echo 'target /dev/shmem: no run files, no region'" >> "${LOG}"
echo "run ${RUN} done (target script exit ${rc}); log ${LOG}; raw ${RAW}"
exit "${rc}"
