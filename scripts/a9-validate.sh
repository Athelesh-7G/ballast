#!/usr/bin/env bash
# scripts/a9-validate.sh: A9 Task 9 functional validation of the telematics-agent candidates on the QNX target.
# Functional only: no lka_steer, no timing measurement, no claim about interference.
# Cases, one at a time, each cleaned up before the next: 140/0x8, 150/0x8, 140/0x8 again (1.4.0 after 1.5.0),
# 150rc2/0x2, 150rc2/0x8, 150rc3/0x2, 150rc3/0x8. Per case:
#   a) pod (POD network mode) + container from scripts/lib/candidate-configs.py (render-config.py), create, start;
#      /health and /version over the pod IP from a native root process on the target (curl; A7 N1 route);
#   b) native root inspection of the container's host pid (qcmctl annotation): uid/gid (pidin %U %V) and every
#      thread's priority/policy/state/runmask (pidin -F '%a %b %N %p %J %i');
#   c) /health again 20 s after the start (worker SELF-REPORTED stats); d) the FIFO 70 self-test result is in it;
#   e) qcmctl container stop, then pid gone (pidin), container and pod removed, nothing left with the prefix.
# The cache state is recorded twice: in /health (inside the container) and on the target host (/data/telematics).
# One attempt per variant: a create or start failure is recorded with its exact text and the case stops there.
# Raw outputs: results/raw/a9/<run>/<case>/ (ignored); log: results/logs/a9-validate-<run>.txt.
set -uo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "${REPO}"
T=scripts/target.sh
source scripts/lib/a7ctr.sh
A7_PREFIX="ballast-a9-"
RUN="a9-$(date +%Y%m%dT%H%M%S)"
RAW="results/raw/a9/${RUN}"; LOCAL="build/a9/run-${RUN}"; mkdir -p "${RAW}" "${LOCAL}"
LOG="results/logs/a9-validate-${RUN}.txt"
exec > >(tee -a "${LOG}") 2>&1
PORT=18080
finish() { local rc=$?; a7_cleanup; if [ -n "${A7_LEFT}" ]; then echo "RESULT: LEFTOVERS PRESENT: ${A7_LEFT}"; exit 1; fi; echo "a9-validate ${RUN} done exit=${rc}"; exit "${rc}"; }
trap finish EXIT
echo "# A9 functional validation ${RUN} $(date -Iseconds); boot $(a7_q 'cat /dev/shmem/ballast_boot_id')"
v="$(scripts/pin-qemu.sh --verify 2>&1 | sed -n 's/^VERDICT: //p' | tail -1)"; echo "pin verify (recorded; functional run): ${v} ($(ls -t results/logs/pin-*-verify-*.txt | sed -n 1p))"
echo "${v}" > "${RAW}/pin-verdict.txt"
pre="$(a7_leftovers)"; [ -z "${pre}" ] || { echo "STOP: leftover ballast-a9- objects before start: ${pre}"; exit 1; }
agents() { a7_q "pidin -f an | awk '\$2 ~ /telematics_agent\$/ {print}'" || true; }
[ -z "$(agents)" ] || { echo "STOP: a telematics_agent process exists before the run"; agents; exit 1; }
hostdata() { a7_q "ls -la /data/telematics /data/telematics/v1 2>&1; cat /data/telematics/v1/cache.dat 2>&1" || true; }

run_case() { # run_case <label> <variant> <mask>
  local L="$1" V="$2" M="$3" D="${RAW}/$1" C POD PODID IP PID t0 st
  mkdir -p "${D}"
  echo; echo "== case ${L}: variant ${V} mask ${M} $(date -Iseconds)"
  hostdata > "${D}/hostdata-before.txt"
  POD="ballast-a9-pod-${L}"
  a7_pod_create "${POD}" 0 "${LOCAL}" 2> "${D}/pod-create.txt" || { echo "case ${L}: pod create FAILED"; cat "${D}/pod-create.txt"; echo "create_failed=pod" > "${D}/result.txt"; return 0; }
  PODID="${A7_ID}"
  mapfile -t ARGS < <(python3 scripts/lib/candidate-configs.py --args "${V}" "${M}" "${PODID}")
  C="$(python3 -c 'import sys; a=sys.argv[1:]; print(a[a.index("--name")+1])' "${ARGS[@]}")"
  local R=() i=0; while [ $i -lt ${#ARGS[@]} ]; do if [ "${ARGS[$i]}" = "--name" ]; then i=$((i + 2)); else R+=("${ARGS[$i]}"); i=$((i + 1)); fi; done
  echo "container ${C}"; echo "${C}" > "${D}/name.txt"
  if ! a7_ctr_create "${C}" "${LOCAL}" "${R[@]}" 2> "${D}/create.txt"; then
    echo "case ${L}: container create FAILED:"; cat "${D}/create.txt"; echo "create_failed=container" > "${D}/result.txt"; a7_pod_remove "${POD}"; return 0
  fi
  cp "${LOCAL}/${C}.json" "${D}/config.json"
  t0="$(date +%s)"
  a7_q "qcmctl container start ${C}" > "${D}/start.txt" 2>&1; st=$?
  echo "start exit=${st}" | tee -a "${D}/start.txt"
  sleep 1
  echo "state=$(a7_state "${C}")" | tee "${D}/state.txt"
  if [ "${st}" != 0 ] || ! grep -q "state=Running" "${D}/state.txt"; then
    echo "case ${L}: NOT RUNNING; slog:"; a7_q "slog2info -b qrunc | tail -6; slog2info -b qcmgr | tail -4" > "${D}/slog.txt" 2>&1; cat "${D}/slog.txt"
    a7_q "qcmctl container logs ${C}" > "${D}/logs.txt" 2>&1
    echo "start_failed=1" > "${D}/result.txt"; a7_ctr_remove "${C}" 2>> "${D}/cleanup.txt"; a7_pod_remove "${POD}" 2>> "${D}/cleanup.txt"; return 0
  fi
  a7_ctr_json "${C}" > "${D}/ctr-status.json"
  a7_pod_json "${POD}" > "${D}/pod-status.json"
  PID="$(a7_ctr_pid "${C}")"; IP="$(a7_pod_ip "${POD}")"; echo "pid=${PID} pod_ip=${IP}" | tee "${D}/ids.txt"
  for _ in $(seq 1 20); do a7_q "qcmctl container logs ${C}" 2> /dev/null | grep -q 'ev=listen' && break; sleep 0.5; done
  # a) /health and /version from a native root process over the pod IP
  a7_q "curl -s -m 5 -w '\nhttp_code=%{http_code}\n' http://${IP}:${PORT}/health" > "${D}/health-0.txt" 2>&1
  a7_q "curl -s -m 5 -w '\nhttp_code=%{http_code}\n' http://${IP}:${PORT}/version" > "${D}/version.txt" 2>&1
  a7_q "curl -s -m 5 -o /dev/null -w 'http_code=%{http_code}\n' http://${IP}:${PORT}/nope" > "${D}/notfound.txt" 2>&1
  # b) native root inspection
  a7_q "pidin -p ${PID} -F '%a %N %U %V'" > "${D}/pidin-uid.txt" 2>&1
  a7_q "pidin -p ${PID} -F '%a %b %N %p %J %i'" > "${D}/pidin-threads.txt" 2>&1
  # c) /health 20 s after the start
  local w=$(( t0 + 20 - $(date +%s) )); [ "${w}" -gt 0 ] && sleep "${w}"
  a7_q "curl -s -m 5 -w '\nhttp_code=%{http_code}\n' http://${IP}:${PORT}/health" > "${D}/health-20.txt" 2>&1
  echo "health_20_at_s=$(( $(date +%s) - t0 ))" >> "${D}/ids.txt"
  a7_q "qcmctl container logs ${C}" > "${D}/logs.txt" 2>&1
  # e) stop through qcmctl, then prove the process and the objects are gone
  a7_q "qcmctl container stop -T 5 ${C}" > "${D}/stop.txt" 2>&1; echo "stop exit=$?" >> "${D}/stop.txt"
  sleep 1
  echo "state_after_stop=$(a7_state "${C}")" >> "${D}/stop.txt"
  a7_q "pidin -p ${PID} -F '%a %N' 2>&1; echo pidin_exit=\$?" > "${D}/pid-after-stop.txt" 2>&1
  a7_ctr_remove "${C}" 2>> "${D}/cleanup.txt"; a7_pod_remove "${POD}" 2>> "${D}/cleanup.txt"
  { echo "leftovers_with_prefix='$(a7_leftovers)'"; echo "telematics_agent_processes='$(agents)'"; a7_q "qcmctl container list; qcmctl pod list"; } > "${D}/after.txt" 2>&1
  hostdata > "${D}/hostdata-after.txt"
  echo "ran=1" > "${D}/result.txt"
  echo "case ${L} done: $(tr '\n' ' ' < "${D}/stop.txt")"
}

run_case 1-140 140 0x8
run_case 2-150 150 0x8
run_case 3-140-again 140 0x8
run_case 4-rc2-m2 150rc2 0x2
run_case 5-rc2-m8 150rc2 0x8
run_case 6-rc3-m2 150rc3 0x2
run_case 7-rc3-m8 150rc3 0x8
echo "raw ${RAW}"
