#!/usr/bin/env bash
# scripts/a10-datadir.sh: A10 Task 7 (P-A9-1) candidate data-directory test on the QNX target. Functional only.
#   scripts/a10-datadir.sh prepare   create /data/ballast-cand/telematics (mkdir -p, chown 10:10) as root; list it
#   scripts/a10-datadir.sh test      (a) 1.4.0, (b) 1.5.0 on the same mount, (c) 1.4.0 again; one container at a time,
#                                    each cleaned up; per step: start result, /health cache result (inside the container),
#                                    host view as root (owner, size, sha256 of cache.dat), pidin uid. One attempt per step;
#                                    a failing step stops the test with the exact error text, pidin and qcmctl logs/slog.
# Configs from scripts/lib/candidate-configs.py --data-mount (render-config.py). No root work-around inside containers.
# Raw: results/raw/a10/datadir-<run>/ (ignored); log results/logs/a10-datadir-<run>.txt.
set -uo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "${REPO}"
T=scripts/target.sh
source scripts/lib/a7ctr.sh
A7_PREFIX="ballast-a10-"
HOSTDIR=/data/ballast-cand/telematics
[ $# -eq 1 ] || { echo "usage: $0 prepare|test|diag" >&2; exit 2; }
RUN="datadir-$(date +%Y%m%dT%H%M%S)"
RAW="results/raw/a10/${RUN}"; LOCAL="build/a10/run-${RUN}"; mkdir -p "${RAW}" "${LOCAL}"
LOG="results/logs/a10-${RUN}-$1.txt"
exec > >(tee -a "${LOG}") 2>&1
hostview() { a7_q "ls -la ${HOSTDIR} ${HOSTDIR}/v1 2>&1; ls -ln ${HOSTDIR}/v1/cache.dat 2>&1; openssl dgst -sha256 ${HOSTDIR}/v1/cache.dat 2>&1; cat ${HOSTDIR}/v1/cache.dat 2>&1" || true; }
if [ "$1" = prepare ]; then
  echo "# A10 Task 7.2 prepare $(date -Iseconds)"
  echo "\$ mkdir -p ${HOSTDIR} && chown 10:10 ${HOSTDIR}"; a7_q "mkdir -p ${HOSTDIR} && chown 10:10 ${HOSTDIR}; echo exit=\$?"
  echo "\$ ls -lnd /data/ballast-cand ${HOSTDIR}"; a7_q "ls -lnd /data/ballast-cand ${HOSTDIR}"
  exit 0
fi
if [ "$1" = diag ]; then
  # Task 7.3(d) diagnosis (not a test step): where did the /data/telematics mount go? Read-only listings of the bundle
  # and the prepared root filesystem after create, and again after start; then stop and remove.
  trap 'a7_cleanup; echo "-- leftovers: ${A7_LEFT:-none}"' EXIT
  echo "# A10 Task 7.3(d) diagnosis ${RUN} $(date -Iseconds)"
  POD="ballast-a10-pod-diag"; a7_pod_create "${POD}" 0 "${LOCAL}" 2>/dev/null || exit 1
  mapfile -t ARGS < <(python3 scripts/lib/candidate-configs.py --data-mount --args 140 0x8 "${A7_ID}")
  C="$(python3 -c 'import sys; a=sys.argv[1:]; print(a[a.index("--name")+1])' "${ARGS[@]}")-diag"
  R=(); i=0; while [ $i -lt ${#ARGS[@]} ]; do if [ "${ARGS[$i]}" = "--name" ]; then i=$((i + 2)); else R+=("${ARGS[$i]}"); i=$((i + 1)); fi; done
  a7_ctr_create "${C}" "${LOCAL}" "${R[@]}" 2>/dev/null || exit 1
  CID="${A7_ID}"
  for d in $(a7_q "find /data/var/lib/containers /var/run /data/var/run -type d -name '*${CID:0:12}*' 2>/dev/null" || true); do
    echo "## after create: ${d}"; a7_q "ls -l ${d} ${d}/bundle 2>&1 | head -20"
    a7_q "[ -f ${d}/bundle/config.json ] && python3 -c 1 2>/dev/null; cat ${d}/bundle/config.json 2>/dev/null" > "${RAW}/bundle-config.json"
    echo "bundle mounts: $(python3 -c 'import json,sys; c=json.load(open(sys.argv[1])); print(json.dumps(c.get("mounts")))' "${RAW}/bundle-config.json" 2>&1)"
    echo "## rootfs after create (ls -la of /, /data, /dev)"; a7_q "for r in ${d}/bundle/rootfs ${d}/rootfs; do [ -d \$r ] && { echo \$r; ls -la \$r; ls -la \$r/data \$r/dev 2>&1; }; done" 2>&1 | head -40
  done
  a7_q "qcmctl container start ${C}"; echo "start exit=$?"; sleep 1
  for d in $(a7_q "find /data/var/lib/containers /var/run /data/var/run -type d -name '*${CID:0:12}*' 2>/dev/null" || true); do
    echo "## rootfs after start: ${d}"; a7_q "for r in ${d}/bundle/rootfs ${d}/rootfs; do [ -d \$r ] && { echo \$r; ls -la \$r; ls -la \$r/data \$r/dev 2>&1; }; done" 2>&1 | head -40
  done
  echo "## qcmctl logs"; a7_q "qcmctl container logs ${C}"
  echo "## slog qrunc/qcmgr (last lines)"; a7_q "slog2info -b qrunc | tail -8; slog2info -b qcmgr | tail -4"
  exit 0
fi
finish() { local rc=$?; a7_cleanup; if [ -n "${A7_LEFT}" ]; then echo "RESULT: LEFTOVERS PRESENT: ${A7_LEFT}"; exit 1; fi; echo "a10-datadir ${RUN} done exit=${rc}"; exit "${rc}"; }
trap finish EXIT
echo "# A10 Task 7.3 data-directory test ${RUN} $(date -Iseconds); boot $(a7_q 'cat /dev/shmem/ballast_boot_id'); pin verify (recorded): $(scripts/pin-qemu.sh --verify 2>&1 | sed -n 's/^VERDICT: //p' | tail -1)"
[ -z "$(a7_leftovers)" ] || { echo "STOP: leftover ballast-a10- objects before start"; exit 1; }
echo "## host view before"; hostview | tee "${RAW}/hostview-before.txt"
step() { # step <label> <variant>; returns 0 if it ran to the end
  local L="$1" V="$2" D="${RAW}/$1" POD C PID IP st
  mkdir -p "${D}"; echo; echo "== step ${L}: variant ${V} (mask 0x8, data mount) $(date -Iseconds)"
  POD="ballast-a10-pod-${L}"
  a7_pod_create "${POD}" 0 "${LOCAL}" 2> "${D}/pod-create.txt" || { echo "STEP ${L} FAILED at pod create:"; cat "${D}/pod-create.txt"; return 1; }
  mapfile -t ARGS < <(python3 scripts/lib/candidate-configs.py --data-mount --args "${V}" 0x8 "${A7_ID}")
  C="$(python3 -c 'import sys; a=sys.argv[1:]; print(a[a.index("--name")+1])' "${ARGS[@]}")"
  local R=() i=0; while [ $i -lt ${#ARGS[@]} ]; do if [ "${ARGS[$i]}" = "--name" ]; then i=$((i + 2)); else R+=("${ARGS[$i]}"); i=$((i + 1)); fi; done
  if ! a7_ctr_create "${C}" "${LOCAL}" "${R[@]}" 2> "${D}/create.txt"; then
    echo "STEP ${L} FAILED at container create (exact text):"; cat "${D}/create.txt"
    a7_q "slog2info -b qcmgr | tail -6" > "${D}/slog.txt" 2>&1; cat "${D}/slog.txt"; return 1
  fi
  cp "${LOCAL}/${C}.json" "${D}/config.json"
  a7_q "qcmctl container start ${C}" > "${D}/start.txt" 2>&1; st=$?; echo "start exit=${st}" | tee -a "${D}/start.txt"
  sleep 1; echo "state=$(a7_state "${C}")" | tee "${D}/state.txt"
  if [ "${st}" != 0 ] || ! grep -q "state=Running" "${D}/state.txt"; then
    echo "STEP ${L} FAILED at start (exact text):"; cat "${D}/start.txt"
    a7_q "qcmctl container logs ${C}; slog2info -b qrunc | tail -8; slog2info -b qcmgr | tail -6; pidin -f an | awk '\$2 ~ /telematics_agent/'" > "${D}/fail-diag.txt" 2>&1; cat "${D}/fail-diag.txt"; return 1
  fi
  PID="$(a7_ctr_pid "${C}")"; IP="$(a7_pod_ip "${POD}")"; echo "pid=${PID} pod_ip=${IP}" | tee "${D}/ids.txt"
  for _ in $(seq 1 20); do a7_q "qcmctl container logs ${C}" 2> /dev/null | grep -q 'ev=listen' && break; sleep 0.5; done
  a7_q "curl -s -m 5 -w '\nhttp_code=%{http_code}\n' http://${IP}:18080/health" > "${D}/health.txt" 2>&1
  a7_q "curl -s -m 5 http://${IP}:18080/version" > "${D}/version.txt" 2>&1
  a7_q "pidin -p ${PID} -F '%a %N %U %V'" > "${D}/pidin-uid.txt" 2>&1
  a7_q "qcmctl container logs ${C}" > "${D}/logs.txt" 2>&1
  echo "health: $(head -1 "${D}/health.txt" | python3 -c 'import json,sys; d=json.loads(sys.stdin.read()); print(d["version"], "euid", d["euid"], "cache", d["cache"])' 2>&1)"
  echo "pidin uid: $(sed -n 2p "${D}/pidin-uid.txt")"
  echo "## host view after step ${L}"; hostview | tee "${D}/hostview.txt"
  a7_q "qcmctl container stop -T 5 ${C}" > "${D}/stop.txt" 2>&1; echo "stop exit=$?" >> "${D}/stop.txt"
  a7_ctr_remove "${C}" 2>> "${D}/cleanup.txt"; a7_pod_remove "${POD}" 2>> "${D}/cleanup.txt"
  a7_q "pidin -p ${PID} -F '%a %N' 2>&1" > "${D}/pid-after-stop.txt" 2>&1
  echo "step ${L} done: $(tr '\n' ' ' < "${D}/stop.txt")"
  return 0
}
step a-140 140 || exit 3
step b-150 150 || exit 3
step c-140-again 140 || exit 3
echo; echo "## host view at the end"; hostview | tee "${RAW}/hostview-end.txt"
echo "raw ${RAW}"
