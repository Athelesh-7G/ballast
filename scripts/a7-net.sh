#!/usr/bin/env bash
# scripts/a7-net.sh: A7 R1b container networking attempts and the N1-N3 pod-IP measurements.
#
#   scripts/a7-net.sh attempt <image-name> <label> [--dl-debug]
#       One start attempt of netprobe_srv (reply mode, port 18080, run_as_user 10) in a POD-mode pod.
#       envs PATH and LD_LIBRARY_PATH = /proc/boot:/system/lib; the ONLY mount is /dev/socket.
#       Records the config, start exit code, state, container logs (the DL_DEBUG=libs loader output
#       when --dl-debug), the qrunc/qcmgr slog lines of this attempt, and, if it runs, one native
#       root connect plus the in-container never-writing --write-test of /dev/socket.
#   scripts/a7-net.sh n1 | n2 | n3
#       N1 pod-IP reachability (3 trials root + 3 trials qnxuser); N2 pod-IP stability (3 pod cycles,
#       then a container stop/start inside one pod); N3 failure behaviour (a) container stopped,
#       (b) pod removed, (c) held connection + container stop, (d) held connection + pod remove;
#       3 trials each, every client bounded at 10 s.
# Image: local/netprobe-sdp:v1 for n1-n3. netprobe_srv stays single-process (network-jail caveat).
# Every pod/container is created from the templates and removed on every exit path (a7ctr.sh).
set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
source "${REPO}/scripts/lib/log.sh"
ORIG_ARGS=("$@")
T="${REPO}/scripts/target.sh"
source "${REPO}/scripts/lib/a7ctr.sh"
LOCK="${REPO}/workloads/images.lock.json"
LOCAL="${REPO}/build/a7/net"; mkdir -p "${LOCAL}"
CLI=/data/var/ballast_probe/netprobe_cli
PORT=18080
TO_MS=10000
NETENV=(--env PATH=/proc/boot:/system/lib --env LD_LIBRARY_PATH=/proc/boot:/system/lib --mount /dev/socket=/dev/socket)

usage() { echo "usage: $0 attempt <image-name> <label> [--dl-debug] [--argv=args|env|command] | diag-rootfs <image-name> | diag-static | n1 | n2 | n3" >&2; exit 2; }
[ "$#" -ge 1 ] || usage
MODE="$1"; shift
LOG="${REPO}/results/logs/a7-net-${MODE}-$(date +%Y%m%d-%H%M%S).txt"
log_init "${LOG}" "$0" "${ORIG_ARGS[@]}"

finish() { local rc=$?; log_protect_cleanup; a7_cleanup; if [ -n "${A7_LEFT}" ]; then echo "RESULT: LEFTOVERS PRESENT"; exit 1; fi; echo "a7-net ${MODE} exit=${rc} (log ${LOG#"${REPO}"/})"; exit "${rc}"; }
trap finish EXIT
log_on_signal

ref_of() { python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["images"][sys.argv[2]]["image_ref"])' "${LOCK}" "$1"; }
echo "# a7-net ${MODE} boot $(a7_q 'cat /dev/shmem/ballast_boot_id') $(date -Iseconds)"
pre="$(a7_leftovers)"; [ -z "${pre}" ] || { echo "FAIL: leftover a7 objects before start: ${pre}"; exit 1; }

# the latest qrunc/qcmgr slog lines (each line names the container id it concerns)
slog_for() { a7_q "slog2info -b qrunc | tail -5; slog2info -b qcmgr | tail -4" || true; }

# start_ctr <name> <pod-id> <image-ref> <extra render args...>: create + start; prints state
start_ctr() {
  local name="$1" pod="$2" ref="$3"; shift 3
  a7_ctr_create "${name}" "${LOCAL}" --pod-id "${pod}" --image "${ref}" --run-as 10 "$@" || return 1
  if a7_q "qcmctl container start ${name}"; then echo "   start ${name} exit=0"; else echo "   start ${name} exit=$? (refused)"; fi
  sleep 1
  echo "   state ${name}: $(a7_state "${name}")"
}

cli() { # cli root|qnxuser once|hold ip [-- cmd...]
  local who="$1"; shift
  "${T}" ssh "${who}" "${CLI} $*" 2>&1 || true
}

wait_listen() { # wait (bounded 5 s) for the listen line in the container logs
  local i; for i in 1 2 3 4 5 6 7 8 9 10; do a7_q "qcmctl container logs $1" 2>/dev/null | grep -q 'ev=listen' && return 0; sleep 0.5; done; return 1
}

case "${MODE}" in
attempt)
  [ "$#" -ge 2 ] || usage
  IMG="$1"; LABEL="$2"; DL=0; ARGV=args
  for o in "${@:3}"; do case "${o}" in --dl-debug) DL=1 ;; --argv=*) ARGV="${o#--argv=}" ;; *) usage ;; esac; done
  REF="$(ref_of "${IMG}")"
  echo "## attempt ${LABEL}: image ${REF} ($(python3 -c 'import json,sys; e=json.load(open(sys.argv[1]))["images"][sys.argv[2]]; print("link=%s interp_symlink=%s image_id=%s" % (e.get("link"), e.get("interp_symlink"), e["image_id"]))' "${LOCK}" "${IMG}")) dl_debug=${DL} argv=${ARGV}"
  POD="${A7_PREFIX}net-pod"; a7_pod_create "${POD}" 0 "${LOCAL}"; PODID="${A7_ID}"
  EXTRA=(); [ "${DL}" -eq 1 ] && EXTRA=(--env DL_DEBUG=libs)
  C="${A7_PREFIX}net-${LABEL}"
  # ARGV selects how the port reaches netprobe_srv: "args" (config.args; att1 showed qcmgr then drops
  # the image ENTRYPOINT), "env" (NETPROBE_PORT, no args), "command" (config.command + config.args).
  case "${ARGV}" in
    args) PARGS=(--arg=--port --arg="${PORT}") ;;
    env) PARGS=(--env NETPROBE_PORT="${PORT}") ;;
    command) PARGS=(--command=/netprobe_srv --arg=--port --arg="${PORT}") ;;
    *) usage ;;
  esac
  start_ctr "${C}" "${PODID}" "${REF}" "${PARGS[@]}" "${NETENV[@]}" "${EXTRA[@]+"${EXTRA[@]}"}" || true
  CID="$(a7_ctr_json "${C}" | python3 -c 'import json,sys; print(json.load(sys.stdin)["status"]["id"])' 2>/dev/null || true)"
  sleep 1
  ST="$(a7_state "${C}")"
  echo "## status"; a7_q "qcmctl container status ${C}" || true
  echo "## container logs (loader output appears here with DL_DEBUG=libs)"; a7_q "qcmctl container logs ${C}" || true
  echo "## qrunc/qcmgr slog lines for container ${CID}"; slog_for "${CID}"
  if [ "${ST}" = "Running" ]; then
    IP="$(a7_pod_ip "${POD}")"; echo "pod IP ${IP}"
    wait_listen "${C}" && echo "listen line seen" || echo "NO listen line within 5 s"
    echo "## one native root connect"; cli root once "${IP}" "${PORT}" 2000
    echo "## /dev/socket write test inside the container (never writes data), as the container user 10"
    a7_q "qcmctl container exec -T 10 ${C} -- /netprobe_srv --write-test /dev/socket; echo exec-exit=\$?" || true
    echo "## container logs after"; a7_q "qcmctl container logs ${C}" || true
    echo "ATTEMPT-RESULT ${LABEL}: RUNNING"
  else
    echo "ATTEMPT-RESULT ${LABEL}: NOT RUNNING (state ${ST})"
  fi
  ;;
diag-rootfs)
  # D1 (not a start attempt): create, but do not start, a container of <image-name>, then list the
  # rootfs prepared for it on the target (read-only), to see whether the import kept the layout.
  [ "$#" -ge 1 ] || usage
  REF="$(ref_of "$1")"
  POD="${A7_PREFIX}diag-pod"; a7_pod_create "${POD}" 0 "${LOCAL}"; PODID="${A7_ID}"
  C="${A7_PREFIX}diag-rootfs"
  a7_ctr_create "${C}" "${LOCAL}" --pod-id "${PODID}" --image "${REF}" --run-as 10 --env NETPROBE_PORT="${PORT}" "${NETENV[@]}"
  CID="${A7_ID}"
  echo "## files on the target whose path contains the container id ${CID:0:12} or pod id ${PODID:0:12}"
  a7_q "find /data/var/lib/containers /var/run /data/var/run -path '*${CID:0:12}*' -prune -print 2>/dev/null | head; find /data/var/lib/containers /var/run /data/var/run -path '*${PODID:0:12}*' -prune -print 2>/dev/null | head" || true
  for d in $(a7_q "find /data/var/lib/containers /var/run /data/var/run -type d -name '*${CID:0:12}*' 2>/dev/null" || true); do
    echo "## ls -lR ${d}"; a7_q "ls -lR ${d} 2>&1 | head -60" || true
    a7_q "[ -f ${d}/bundle/config.json ] && { echo '## ${d}/bundle/config.json'; cat ${d}/bundle/config.json; echo; echo '## ${d}/request.json'; cat ${d}/request.json; echo; }" || true
  done
  ;;
diag-static)
  # D2 (not a networking attempt): a STATIC image (benign-work) started with exactly the envs and the
  # /dev/socket mount used for netprobe, to see whether the mount/envs alone break process creation.
  REF="$(ref_of benign-work)"
  POD="${A7_PREFIX}diag-pod"; a7_pod_create "${POD}" 0 "${LOCAL}"; PODID="${A7_ID}"
  C="${A7_PREFIX}diag-static"
  start_ctr "${C}" "${PODID}" "${REF}" "${NETENV[@]}" || true
  echo "## status"; a7_q "qcmctl container status ${C}" || true
  echo "## logs"; a7_q "qcmctl container logs ${C} | tail -2" || true
  echo "## slog"; slog_for x
  echo "DIAG-STATIC-RESULT: state $(a7_state "${C}")"
  ;;
n1)
  REF="$(ref_of netprobe-sdp)"
  POD="${A7_PREFIX}n1-pod"; a7_pod_create "${POD}" 0 "${LOCAL}"; PODID="${A7_ID}"
  C="${A7_PREFIX}n1-srv"; start_ctr "${C}" "${PODID}" "${REF}" --env NETPROBE_PORT="${PORT}" "${NETENV[@]}"
  [ "$(a7_state "${C}")" = Running ] || { echo "FAIL: server not running"; exit 1; }
  wait_listen "${C}" || { echo "FAIL: no listen line"; exit 1; }
  IP="$(a7_pod_ip "${POD}")"; echo "pod IP (qcmctl pod status -O json .status.network.ip): ${IP}"
  for t in 1 2 3; do echo "N1a trial ${t} (native root):"; cli root once "${IP}" "${PORT}" 2000; done
  for t in 1 2 3; do echo "N1b trial ${t} (native qnxuser):"; cli qnxuser once "${IP}" "${PORT}" 2000; done
  echo "## server log"; a7_q "qcmctl container logs ${C}"
  ;;
n2)
  REF="$(ref_of netprobe-sdp)"
  for cyc in 1 2 3; do
    POD="${A7_PREFIX}n2-pod${cyc}"; a7_pod_create "${POD}" 0 "${LOCAL}"; PODID="${A7_ID}"
    C="${A7_PREFIX}n2-srv${cyc}"; start_ctr "${C}" "${PODID}" "${REF}" --env NETPROBE_PORT="${PORT}" "${NETENV[@]}"
    echo "N2 cycle ${cyc}: pod ${PODID:0:12} IP $(a7_pod_ip "${POD}") state $(a7_state "${C}")"
    a7_ctr_remove "${C}"; a7_pod_remove "${POD}"
  done
  POD="${A7_PREFIX}n2-restart-pod"; a7_pod_create "${POD}" 0 "${LOCAL}"; PODID="${A7_ID}"
  C="${A7_PREFIX}n2-restart-srv"; start_ctr "${C}" "${PODID}" "${REF}" --env NETPROBE_PORT="${PORT}" "${NETENV[@]}"
  echo "N2 restart: before stop IP $(a7_pod_ip "${POD}") pid $(a7_ctr_pid "${C}")"
  a7_q "qcmctl container stop -T 5 ${C}"; echo "   stop exit=$?; state $(a7_state "${C}"); IP now $(a7_pod_ip "${POD}")"
  if a7_q "qcmctl container start ${C}"; then echo "   restart (start on the Exited container) exit=0"; else echo "   restart exit=$? (refused)"; fi
  sleep 1
  echo "N2 restart: after start state $(a7_state "${C}") IP $(a7_pod_ip "${POD}") pid $(a7_ctr_pid "${C}")"
  if [ "$(a7_state "${C}")" = Running ] && wait_listen "${C}"; then cli root once "$(a7_pod_ip "${POD}")" "${PORT}" 2000; fi
  ;;
n3)
  REF="$(ref_of netprobe-sdp)"
  # (a) pod up, container stopped
  POD="${A7_PREFIX}n3a-pod"; a7_pod_create "${POD}" 0 "${LOCAL}"; PODID="${A7_ID}"
  C="${A7_PREFIX}n3a-srv"; start_ctr "${C}" "${PODID}" "${REF}" --env NETPROBE_PORT="${PORT}" "${NETENV[@]}"; wait_listen "${C}" || true
  IP="$(a7_pod_ip "${POD}")"; echo "N3a pod IP ${IP}; sanity connect:"; cli root once "${IP}" "${PORT}" 2000
  a7_q "qcmctl container stop -T 5 ${C}"; echo "   stop exit=$? state $(a7_state "${C}")"
  for t in 1 2 3; do echo "N3a trial ${t} (pod up, container stopped):"; cli root once "${IP}" "${PORT}" "${TO_MS}"; done
  # (b) pod removed
  a7_ctr_remove "${C}"; a7_pod_remove "${POD}"
  for t in 1 2 3; do echo "N3b trial ${t} (pod removed, former IP ${IP}):"; cli root once "${IP}" "${PORT}" "${TO_MS}"; done
  # (c) held connection, container stopped; (d) held connection, pod removed (fresh pod per trial)
  for t in 1 2 3; do
    POD="${A7_PREFIX}n3c-pod${t}"; a7_pod_create "${POD}" 0 "${LOCAL}"; PODID="${A7_ID}"
    C="${A7_PREFIX}n3c-srv${t}"; start_ctr "${C}" "${PODID}" "${REF}" --env NETPROBE_PORT="${PORT}" --env NETPROBE_MODE=hold "${NETENV[@]}"; wait_listen "${C}" || true
    IP="$(a7_pod_ip "${POD}")"
    echo "N3c trial ${t} (held connection to ${IP}, then: qcmctl container stop -T 5):"
    cli root hold "${IP}" "${PORT}" "${TO_MS}" -- qcmctl container stop -T 5 "${C}"
    a7_q "qcmctl container logs ${C} | tail -3" || true
    a7_ctr_remove "${C}"; a7_pod_remove "${POD}"
  done
  for t in 1 2 3; do
    POD="${A7_PREFIX}n3d-pod${t}"; a7_pod_create "${POD}" 0 "${LOCAL}"; PODID="${A7_ID}"
    C="${A7_PREFIX}n3d-srv${t}"; start_ctr "${C}" "${PODID}" "${REF}" --env NETPROBE_PORT="${PORT}" --env NETPROBE_MODE=hold "${NETENV[@]}"; wait_listen "${C}" || true
    IP="$(a7_pod_ip "${POD}")"
    echo "N3d trial ${t} (held connection to ${IP}, then: qcmctl pod remove, container still running):"
    cli root hold "${IP}" "${PORT}" "${TO_MS}" -- qcmctl pod remove "${POD}"
    echo "   after pod remove: container state '$(a7_state "${C}")'; pod list:"; a7_q "qcmctl pod list | grep -a '${POD}' || echo '   (pod gone)'"
    # forget the pod if it is gone, so cleanup does not try twice
    if ! a7_q "qcmctl pod list | awk 'NR>1{print \$1}' | grep -qx '${POD}'"; then
      keep=(); for p in "${A7_PODS[@]}"; do [ "${p}" = "${POD}" ] || keep+=("${p}"); done; A7_PODS=("${keep[@]+"${keep[@]}"}")
      if ! a7_q "qcmctl container list | awk 'NR>1{print \$1}' | grep -qx '${C}'"; then
        echo "   container ${C} also gone with the pod"
        keep=(); for c in "${A7_CTRS[@]}"; do [ "${c}" = "${C}" ] || keep+=("${c}"); done; A7_CTRS=("${keep[@]+"${keep[@]}"}")
      fi
    fi
    a7_cleanup
  done
  ;;
*) usage ;;
esac
exit 0
