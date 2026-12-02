#!/usr/bin/env bash
# scripts/a7-config-probe.sh: A7 Task 1 facts that need the target (container config behaviour).
#
#   scripts/a7-config-probe.sh
#
# (c) qcmctl pod/container status -O json fields (pod IP, container pid, state, exit code);
# (d) how a container process appears to a native root process (pidin family/user/arg, /proc);
# (a) which config.qnx.resources.cpu_affinity string formats qcmgr accepts and the runmask that
#     results (benign-work, run_as_user 10; read back with pidin rmasks);
# loader: the dynamic netprobe (A7, user-approved) without mounts (negative control) and with the
#     minimal host-path mounts; then the never-writing --write-test of every mounted path from
#     inside the container, as the container user (10) and as uid 0 via exec -U 0:0.
# Every pod/container is created from the templates and removed on every exit path (a7ctr.sh).
set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
source "${REPO}/scripts/lib/log.sh"
ORIG_ARGS=("$@")
T="${REPO}/scripts/target.sh"
source "${REPO}/scripts/lib/a7ctr.sh"
LOCAL="${REPO}/build/a7/config-probe"; mkdir -p "${LOCAL}"
LOG="${REPO}/results/logs/a7-task1-config-probe-$(date +%Y%m%d-%H%M%S).txt"
log_init "${LOG}" "$0" "${ORIG_ARGS[@]+"${ORIG_ARGS[@]}"}"
echo "# A7 Task 1 config probe, boot $(a7_q 'cat /dev/shmem/ballast_boot_id')"

# The minimal mount list for the dynamic netprobe (interpreter + NEEDED from the lock, + /dev/socket).
NETMOUNTS=(--mount /usr/lib/ldqnx-64.so.2=/proc/boot/ldqnx-64.so.2 --mount /proc/boot/libc.so.6=/proc/boot/libc.so.6
           --mount /proc/boot/libsocket.so.4=/proc/boot/libsocket.so.4 --mount /proc/boot/libgcc_s.so.1=/proc/boot/libgcc_s.so.1
           --mount /dev/socket=/dev/socket)
MOUNTED_PATHS="/usr/lib/ldqnx-64.so.2 /proc/boot/libc.so.6 /proc/boot/libsocket.so.4 /proc/boot/libgcc_s.so.1 /dev/socket"

finish() { local rc=$?; log_protect_cleanup; a7_cleanup; if [ -n "${A7_LEFT}" ]; then echo "RESULT: LEFTOVERS PRESENT"; exit 1; fi; echo "config-probe exit=${rc} (log ${LOG#"${REPO}"/})"; exit "${rc}"; }
trap finish EXIT
log_on_signal

pre="$(a7_leftovers)"; [ -z "${pre}" ] || { echo "FAIL: leftover a7 objects before start: ${pre}"; exit 1; }
"${REPO}/scripts/import-images.sh" --verify-only --all > /dev/null || { echo "FAIL: images not verified"; exit 1; }

POD="${A7_PREFIX}cfg-pod"
a7_pod_create "${POD}" 0 "${LOCAL}"; POD_ID="${A7_ID}"

echo "## (c) pod status (table and -O json)"
a7_q "qcmctl pod status ${POD}; echo; qcmctl pod status -O json ${POD}; echo; qcmctl pod status -O json-auto ${POD}"

echo "## (c),(d) benign-work, no placement, run_as_user 10"
C="${A7_PREFIX}cfg-work"
a7_ctr_create "${C}" "${LOCAL}" --pod-id "${POD_ID}" --image local/benign-work:v1 --run-as 10
a7_q "qcmctl container status -O json-auto ${C}"; echo "   (before start)"
a7_q "qcmctl container start ${C}"; echo "   start exit=$?"
sleep 1
a7_q "qcmctl container status ${C}; echo; qcmctl container status -O json-auto ${C}"
PID="$(a7_ctr_pid "${C}")"
echo "   pid from JSON: '${PID}'"
if [[ "${PID}" =~ ^[0-9]+$ ]]; then
  a7_q "pidin -p ${PID} family; pidin -p ${PID} user; pidin -p ${PID} arg; pidin -p ${PID} rmasks; ls -l /proc/${PID}/exefile 2>&1; tr '\0' '\n' < /proc/${PID}/exefile 2>&1; P=\$(pidin -p ${PID} family | awk 'NR==2{print \$5}'); echo parent=\$P; pidin -p \$P arg"
fi
echo "## (c) exit code: stop the container, then status (table and JSON)"
a7_q "qcmctl container stop -T 5 ${C}"; echo "   stop exit=$?"
a7_q "qcmctl container status ${C}; echo; qcmctl container status -O json-auto ${C}"
a7_ctr_remove "${C}"

echo "## (a) cpu_affinity string formats (benign-work, run_as_user 10)"
# "15" separates decimal (0xf, valid) from hex (0x15: CPU 4 does not exist); "3" = 0x3 is no cluster
for fmt in 0x8 8 0x2 2 15 0xf 3; do
  C="${A7_PREFIX}cfg-aff-$(echo "${fmt}" | tr -c 'a-z0-9' '_' | sed 's/_$//')"
  echo "--- cpu_affinity=\"${fmt}\""
  if ! a7_ctr_create "${C}" "${LOCAL}" --pod-id "${POD_ID}" --image local/benign-work:v1 --run-as 10 --cpu-affinity "${fmt}"; then
    echo "   create refused for format ${fmt}"; continue
  fi
  a7_q "qcmctl container start ${C}" && echo "   start exit=0" || echo "   start exit=$? (refused)"
  sleep 1
  st="$(a7_state "${C}")"; echo "   state=${st}"
  PID="$(a7_ctr_pid "${C}")"
  [[ "${PID}" =~ ^[0-9]+$ ]] && a7_q "pidin -p ${PID} rmasks"
  a7_q "qcmctl container logs ${C} | tail -2"
  a7_ctr_remove "${C}"
done

echo "## loader negative control: dynamic netprobe WITHOUT mounts"
C="${A7_PREFIX}cfg-net-nomount"
a7_ctr_create "${C}" "${LOCAL}" --pod-id "${POD_ID}" --image local/netprobe:v1 --run-as 10 --arg=--port --arg=18080
a7_q "qcmctl container start ${C}" && echo "   start exit=0" || echo "   start exit=$? (refused: expected for the negative control)"
sleep 2
a7_q "qcmctl container status ${C}; echo logs:; qcmctl container logs ${C}; echo; P=\$(qcmctl container status -O json ${C} | sed -n 's/.*status.pid\":\"\([0-9]*\)\".*/\1/p'); echo pid=\$P; slog2info 2>/dev/null | grep -i -E \"qrunc|ldqnx|netprobe|\$P\" | tail -8" || true
a7_ctr_remove "${C}"

echo "## loader with the minimal host-path mounts: ${MOUNTED_PATHS}"
C="${A7_PREFIX}cfg-net"
a7_ctr_create "${C}" "${LOCAL}" --pod-id "${POD_ID}" --image local/netprobe:v1 --run-as 10 --arg=--port --arg=18080 "${NETMOUNTS[@]}"
a7_q "qcmctl container start ${C}" && echo "   start exit=0" || echo "   start exit=$? (refused)"
sleep 2
st="$(a7_state "${C}")"
a7_q "qcmctl container status ${C}; qcmctl container logs ${C}"
if [ "${st}" != "Running" ]; then echo "LOADER-RESULT: FAILED with mounts (state ${st}); STOP per user condition 3"; exit 3; fi
echo "LOADER-RESULT: netprobe Running with the mounts"
echo "## write test inside the container (never writes data), as the container user and as uid 0"
a7_q "qcmctl container exec -T 10 ${C} -- /netprobe_srv --write-test ${MOUNTED_PATHS} /proc/boot /usr/lib /; echo exec-exit=\$?"
a7_q "qcmctl container exec -T 10 -U 0:0 ${C} -- /netprobe_srv --write-test ${MOUNTED_PATHS} /proc/boot /usr/lib /; echo exec-exit=\$?"
echo "## host view of the mounted paths after the test (unchanged?)"
a7_q "ls -l /proc/boot/ldqnx-64.so.2 /proc/boot/libc.so.6 /proc/boot/libsocket.so.4 /proc/boot/libgcc_s.so.1; ls -la /dev/socket | head; ls -d /proc/boot/ballast_wtest_* /dev/socket/ballast_wtest_* 2>&1"
a7_ctr_remove "${C}"
exit 0
