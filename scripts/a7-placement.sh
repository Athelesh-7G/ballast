#!/usr/bin/env bash
# scripts/a7-placement.sh: A7 R2 placement and privilege matrix (P/D/A/O x S1/S2) with the S3 native
# inspection and its four-value mask-unchanged proof.
#
#   scripts/a7-placement.sh [OUTDIR]        (default results/raw/a7/placement)
#
# For each identity S1 (run_as_user 10) and S2 (run_as_user 0) and each case:
#   P  cpu_affinity "0x8" (CPU 3), sched_ctr no-set-runmask
#   D  no cpu_affinity,            sched_ctr no-set-runmask
#   A  no cpu_affinity,            sched_ctr set-runmask 3
#   O  cpu_affinity "0x2" (CPU 1), sched_ctr set-runmask 3
# sched_ctr parameters come from config.envs (SCHED_CTR_RUNMASK, SCHED_CTR_PRIO_TESTS=63,70,
# SCHED_CTR_THREADS=50,55,60); config.args is not used (A7 R1: it replaces the image entrypoint).
# While sched_ctr sleeps, as root on the target: (1) pidin -p PID rmasks, (2)+(3) inspect_probe
# readback PID (two ThreadCtlExt reads per thread, plus two inherit-mask reads), (4) pidin rmasks
# again. Raw outputs go to OUTDIR/<S>-<case>.{config,ctrlog,pidin1,readback,pidin2}.txt; the matrix
# and the proofs are produced by scripts/a7-placement-report.py. Every pod/container is removed on
# every exit path (a7ctr.sh).
set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
source "${REPO}/scripts/lib/log.sh"
ORIG_ARGS=("$@")
T="${REPO}/scripts/target.sh"
source "${REPO}/scripts/lib/a7ctr.sh"
OUT="${1:-${REPO}/results/raw/a7/placement}"; mkdir -p "${OUT}"
LOCAL="${REPO}/build/a7/placement"; mkdir -p "${LOCAL}"
INSPECT=/data/var/ballast_probe/inspect_probe
REF="$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["images"]["sched-ctr"]["image_ref"])' "${REPO}/workloads/images.lock.json")"
LOG="${REPO}/results/logs/a7-placement-$(date +%Y%m%d-%H%M%S).txt"
log_init "${LOG}" "$0" "${ORIG_ARGS[@]+"${ORIG_ARGS[@]}"}"

finish() { local rc=$?; log_protect_cleanup; a7_cleanup; if [ -n "${A7_LEFT}" ]; then echo "RESULT: LEFTOVERS PRESENT"; exit 1; fi; echo "a7-placement exit=${rc} (log ${LOG#"${REPO}"/})"; exit "${rc}"; }
trap finish EXIT
log_on_signal

echo "# a7-placement boot $(a7_q 'cat /dev/shmem/ballast_boot_id') image ${REF} out ${OUT#"${REPO}"/}"
pre="$(a7_leftovers)"; [ -z "${pre}" ] || { echo "FAIL: leftover a7 objects before start: ${pre}"; exit 1; }
a7_q "[ -x ${INSPECT} ]" || { echo "FAIL: ${INSPECT} missing on the target"; exit 1; }

POD="${A7_PREFIX}place-pod"; a7_pod_create "${POD}" 0 "${LOCAL}"; PODID="${A7_ID}"

for S in S1 S2; do
  [ "${S}" = S1 ] && UID_=10 || UID_=0
  for CASE in P D A O; do
    case "${CASE}" in
      P) AFF=(--cpu-affinity 0x8); RM=none ;;
      D) AFF=(); RM=none ;;
      A) AFF=(); RM=3 ;;
      O) AFF=(--cpu-affinity 0x2); RM=3 ;;
    esac
    TAG="${S}-${CASE}"; C="${A7_PREFIX}place-$(echo "${TAG}" | tr 'A-Z' 'a-z')"
    echo "=== ${TAG}: run_as_user ${UID_}, cpu_affinity '${AFF[1]:-none}', SCHED_CTR_RUNMASK=${RM}"
    a7_ctr_create "${C}" "${LOCAL}" --pod-id "${PODID}" --image "${REF}" --run-as "${UID_}" \
      --env SCHED_CTR_RUNMASK="${RM}" --env SCHED_CTR_PRIO_TESTS=63,70 --env SCHED_CTR_THREADS=50,55,60 "${AFF[@]+"${AFF[@]}"}"
    cp "${LOCAL}/${C}.json" "${OUT}/${TAG}.config.txt"
    if a7_q "qcmctl container start ${C}"; then echo "   start exit=0"; else echo "   start exit=$? (refused)"; fi
    ready=0
    for i in $(seq 1 20); do
      if a7_q "qcmctl container logs ${C}" 2>/dev/null | grep -q 'step=ready'; then ready=1; break; fi
      sleep 0.25
    done
    PID="$(a7_ctr_pid "${C}")"
    echo "   ready=${ready} state=$(a7_state "${C}") pid=${PID}"
    if [ "${ready}" -eq 1 ] && [[ "${PID}" =~ ^[0-9]+$ ]]; then
      a7_q "pidin -p ${PID} rmasks" > "${OUT}/${TAG}.pidin1.txt"
      a7_q "${INSPECT} readback ${PID}" > "${OUT}/${TAG}.readback.txt" || true
      a7_q "pidin -p ${PID} rmasks" > "${OUT}/${TAG}.pidin2.txt"
      a7_q "pidin -p ${PID} user; pidin -p ${PID} family" > "${OUT}/${TAG}.identity.txt"
    else
      echo "   NOT READY: no inspection for ${TAG}"
    fi
    a7_q "qcmctl container logs ${C}" > "${OUT}/${TAG}.ctrlog.txt" 2>&1 || true
    sed 's/^/   /' "${OUT}/${TAG}.ctrlog.txt" | grep -E 'schedset|set_runmask|pthread_create|identity' || true
    a7_ctr_remove "${C}"
  done
done
exit 0
