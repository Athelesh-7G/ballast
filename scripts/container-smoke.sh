#!/usr/bin/env bash
# scripts/container-smoke.sh: run one locked image as a container on the target and clean up (A5).
#
#   scripts/container-smoke.sh <name>
#
# Preconditions: <name> is present on the target with its locked image ID
# (scripts/import-images.sh --verify-only <name>), and no pod/container with the smoke-test names
# exists. Pod and container JSON are generated from workloads/templates/*.json.tmpl (plan §17
# fields; run_as_user/run_as_group 10, since this is not the declared interferer), copied to
# /data/var/ballast_stage/ and used with:
#   qcmctl pod create -I <pod.json>; qcmctl container create -I <ctr.json>; qcmctl container start
#   qcmctl container logs (bounded wait for "tick"); qcmctl container stop (only while Running:
#   stop on an Exited container fails, measured in A5); qcmctl container remove; qcmctl pod remove
# A trap cleans up on every exit path. PASS only if "tick" was seen AND nothing is left behind.
set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
source "${REPO}/scripts/lib/log.sh"
ORIG_ARGS=("$@")
T="${REPO}/scripts/target.sh"
LOCK="${REPO}/workloads/images.lock.json"
TPL="${REPO}/workloads/templates"
STAGE="/data/var/ballast_stage"
WAIT_S=20
RUN_AS=10

[ "$#" -eq 1 ] && [[ "$1" =~ ^[a-z0-9._-]+$ ]] || { echo "usage: $0 <name>" >&2; exit 2; }
NAME="$1"
REF="$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["images"][sys.argv[2]]["image_ref"])' "${LOCK}" "${NAME}" 2>/dev/null)" \
  || { echo "error: ${NAME} not in the lock" >&2; exit 2; }
POD="ballast-smoke-${NAME}-pod"; CTR="ballast-smoke-${NAME}"
PODJ="${STAGE}/smoke-${NAME}-pod.json"; CTRJ="${STAGE}/smoke-${NAME}-ctr.json"
LOCAL="${REPO}/build/smoke/${NAME}"; mkdir -p "${LOCAL}"

mkdir -p "${REPO}/results/logs"
LOG="${REPO}/results/logs/container-smoke-${NAME}-$(date +%Y%m%d-%H%M%S).txt"
log_init "${LOG}" "$0" "${ORIG_ARGS[@]}"   # group-signal-safe tee (scripts/lib/log.sh)
echo "# container-smoke ${NAME} (${REF}) $(date -Iseconds)"

created_pod=0; created_ctr=0; staged=0; tick=0; result="FAIL"
names_left() { "${T}" ssh root "qcmctl container list | awk 'NR>1{print \$1}' | grep -x -e ${CTR} || true; qcmctl pod list | awk 'NR>1{print \$1}' | grep -x -e ${POD} || true"; }

cleanup() {
  local rc=$? left
  log_protect_cleanup   # a signal, or a dead log pipe, during cleanup must not cut it short
  set +e
  echo "-- cleanup (created: pod=${created_pod} container=${created_ctr} staged=${staged})"
  if [ "${created_ctr}" -eq 1 ]; then
    state="$("${T}" ssh root "qcmctl container status ${CTR} | awk '\$1==\"State\"{print \$2}'")"
    echo "   container state: ${state:-unknown}"
    [ "${state}" = "Running" ] && { "${T}" ssh root "qcmctl container stop -T 5 ${CTR}"; echo "   stop exit=$?"; }
    "${T}" ssh root "qcmctl container remove ${CTR}"; echo "   container remove exit=$?"
  fi
  if [ "${created_pod}" -eq 1 ]; then "${T}" ssh root "qcmctl pod remove ${POD}"; echo "   pod remove exit=$?"; fi
  [ "${staged}" -eq 1 ] && "${T}" ssh root "rm -f ${PODJ} ${CTRJ}"
  left="$(names_left)"
  stg="$("${T}" ssh root "ls ${PODJ} ${CTRJ} 2>/dev/null")"
  echo "-- leftovers: containers/pods named ${CTR}/${POD}: '${left}'; staged json: '${stg}'"
  echo "$("${T}" ssh root 'qcmctl container list; qcmctl pod list')" | sed 's/^/   /'
  if [ "${rc}" -eq 0 ] && [ "${tick}" -eq 1 ] && [ -z "${left}" ] && [ -z "${stg}" ]; then result="PASS"; fi
  echo "SMOKE ${NAME}: ${result} (tick seen: ${tick}; log ${LOG#"${REPO}"/})"
  [ "${result}" = "PASS" ] && exit 0 || exit 1
}
trap cleanup EXIT
log_on_signal

"${REPO}/scripts/import-images.sh" --verify-only "${NAME}" > /dev/null \
  || { echo "FAIL: ${NAME} is not on the target with its locked image ID (run import-images.sh ${NAME})"; exit 1; }
echo "precondition: ${REF} present with the locked image ID"
pre="$(names_left)"
[ -z "${pre}" ] || { echo "FAIL: leftover from an earlier run present: ${pre} (not touched)"; exit 1; }

sed -e "s/@POD_NAME@/${POD}/" -e "s/@HOSTNAME@/ballast-smoke/" -e "s/@NETWORK_NAMESPACE@/0/" "${TPL}/pod.json.tmpl" > "${LOCAL}/pod.json"
python3 -m json.tool "${LOCAL}/pod.json" > /dev/null
"${T}" ssh root "mkdir -p ${STAGE} && chmod 700 ${STAGE}"
"${T}" put root "${LOCAL}/pod.json" "${PODJ}"; staged=1
POD_ID="$("${T}" ssh root "qcmctl pod create -I ${PODJ}")"; created_pod=1
[[ "${POD_ID}" =~ ^[0-9a-f]{64}$ ]] || { echo "FAIL: pod create returned '${POD_ID}'"; exit 1; }
echo "pod ${POD} created: ${POD_ID}"

sed -e "s/@POD_ID@/${POD_ID}/" -e "s/@CTR_NAME@/${CTR}/" -e "s#@IMAGE_REF@#${REF}#" \
    -e "s/@RUN_AS_USER@/${RUN_AS}/" -e "s/@RUN_AS_GROUP@/${RUN_AS}/" \
    -e "s/@COMMAND_MEMBER@//" -e "s/@ARGS_MEMBER@//" -e "s/@ENVS_MEMBER@//" -e "s/@MOUNTS_MEMBER@//" -e "s/@RESOURCES_MEMBER@//" "${TPL}/container.json.tmpl" > "${LOCAL}/ctr.json"
python3 -m json.tool "${LOCAL}/ctr.json" > /dev/null
"${T}" put root "${LOCAL}/ctr.json" "${CTRJ}"
CID="$("${T}" ssh root "qcmctl container create -I ${CTRJ}")"; created_ctr=1
[[ "${CID}" =~ ^[0-9a-f]{64}$ ]] || { echo "FAIL: container create returned '${CID}'"; exit 1; }
echo "container ${CTR} created: ${CID} (run_as_user ${RUN_AS})"
"${T}" ssh root "qcmctl container start ${CTR}"
echo "container started; waiting up to ${WAIT_S}s for 'tick' in the logs"
end=$((SECONDS + WAIT_S))
while [ "${SECONDS}" -lt "${end}" ]; do
  logs="$("${T}" ssh root "qcmctl container logs ${CTR}" 2>&1 || true)"
  if grep -q 'tick' <<< "${logs}"; then tick=1; break; fi
  sleep 1
done
echo "logs:"; sed 's/^/   /' <<< "${logs}"
[ "${tick}" -eq 1 ] || { echo "FAIL: no 'tick' within ${WAIT_S}s"; exit 1; }
exit 0
