#!/usr/bin/env bash
# scripts/a11-validate.sh: A11 functional runs on the QNX target (Prompt 17 Tasks 4 and 5). Functional only: no timing
# or interference claim. A13 Task 5 (PROMPT 20 D-3) reuses it for variant Z (/dev/shmem/telematics, same path both sides). One container at a time; every object prefixed ballast-a11-, removed on every exit path.
#   scripts/a11-validate.sh prepare X|Y        root: mkdir -p <hostdir>; chown 10:10 <hostdir>; list it (numeric)
#   scripts/a11-validate.sh datadir X|Y        P-A9-1 retest, one pod, steps (a) 1.4.0 creates v1, (b) 1.5.0 on the
#                                              same mount, (c) 1.4.0 again, (d) container remove + recreate 1.4.0
#                                              from the same (byte-identical) config + start
#   scripts/a11-validate.sh rc4 | rc5          declared faults (no data mount)
#   scripts/a11-validate.sh mig X|Y            2.0.0 with 1.4.0's v1 present: migrated; restart -> already_present;
#                                              then 1.4.0 starts with v1 unchanged
#   scripts/a11-validate.sh cleanup-data X|Y   remove ONLY the files and directories this task creates, non-recursively
# Every check prints "CHECK PASS|FAIL <name> <detail>"; the first failed check stops the sequence (exit 3).
# Expected cache digests come from the host reference files (scripts/test-candidates.sh -> build/host-candidates/).
# Configs: scripts/lib/candidate-configs.py (render-config.py). Raw: results/raw/a11/<run>/ (ignored);
# log: results/logs/a11-<run>.txt. Summary: scripts/a11-summary.py.
set -uo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "${REPO}"
T=scripts/target.sh
source scripts/lib/a7ctr.sh
A7_PREFIX="ballast-a11-"
usage() { echo "usage: $0 prepare|datadir|mig|cleanup-data X|Y|Z | rc4 | rc5" >&2; exit 2; }
MODE="${1:-}"; DV="${2:-}"
case "${MODE}" in
  prepare | datadir | mig | cleanup-data) [ "${DV}" = X ] || [ "${DV}" = Y ] || [ "${DV}" = Z ] || usage ;;
  rc4 | rc5) [ $# -eq 1 ] || usage ;;
  *) usage ;;
esac
HOSTDIR="$(python3 -c "import importlib.util,sys; s=importlib.util.spec_from_file_location('c','scripts/lib/candidate-configs.py'); m=importlib.util.module_from_spec(s); s.loader.exec_module(m); print(m.A11_DATA[sys.argv[1]]['mount'][1] if sys.argv[1] else '')" "${DV}")"
REF1=build/host-candidates/ref-v1-cache.dat; REF2=build/host-candidates/ref-v2-cache.dat
[ -f "${REF1}" ] && [ -f "${REF2}" ] || { echo "error: run scripts/test-candidates.sh first (reference cache files)" >&2; exit 1; }
V1SHA="$(sha256sum "${REF1}" | cut -d' ' -f1)"; V1SZ="$(stat -c %s "${REF1}")"
V2SHA="$(sha256sum "${REF2}" | cut -d' ' -f1)"; V2SZ="$(stat -c %s "${REF2}")"
RUN="${MODE}${DV:+-${DV}}-$(date +%Y%m%dT%H%M%S)"
RAW="results/raw/a11/${RUN}"; LOCAL="build/a11/run-${RUN}"; mkdir -p "${RAW}" "${LOCAL}"
LOG="results/logs/a11-${RUN}.txt"
exec > >(tee -a "${LOG}") 2>&1
echo "# A11 ${MODE} ${DV} run ${RUN} $(date -Iseconds); git $(git rev-parse --short HEAD); boot $(a7_q 'cat /dev/shmem/ballast_boot_id'); pin verify (recorded, functional run): $(scripts/pin-qemu.sh --verify 2>&1 | sed -n 's/^VERDICT: //p' | tail -1)"
echo "reference v1 ${V1SZ} B sha256 ${V1SHA}; v2 ${V2SZ} B sha256 ${V2SHA}${HOSTDIR:+; host dir ${HOSTDIR}}"

ck() { # ck <name> <0|1> <detail>
  if [ "$2" = 0 ]; then echo "CHECK PASS $1 $3"; return 0; fi
  echo "CHECK FAIL $1 $3"; return 1
}
# file facts as root: "<mode> <uid>:<gid> <size> <sha256>" or "absent"
ffacts() { a7_q "if [ -e $1 ]; then ls -ln $1 | awk '{printf \"%s %s:%s %s \", \$1, \$3, \$4, \$5}'; openssl dgst -sha256 $1 | sed 's/.*= //'; else echo absent; fi" 2> /dev/null; }
dfacts() { a7_q "if [ -e $1 ]; then ls -lnd $1 | awk '{print \$1, \$3\":\"\$4}'; else echo absent; fi" 2> /dev/null; }
hostview() { # hostview <file>: owner and mode of the host dir and of every entry under it (numeric), digests
  {
    echo "\$ ls -lnd ${HOSTDIR}; ls -ln ${HOSTDIR} ${HOSTDIR}/v1 ${HOSTDIR}/v2 ${HOSTDIR}/v2.tmp"
    a7_q "ls -lnd ${HOSTDIR}; ls -ln ${HOSTDIR} ${HOSTDIR}/v1 ${HOSTDIR}/v2 ${HOSTDIR}/v2.tmp 2>&1; for f in ${HOSTDIR}/v1/* ${HOSTDIR}/v2/*; do [ -f \$f ] && openssl dgst -sha256 \$f; done" 2>&1
  } > "$1"
  cat "$1"
}
rootfs_view() { # rootfs_view <cid> <out>: the A10 read-only listing: bundle mounts and the data path in the rootfs
  local d
  : > "$2"
  for d in $(a7_q "find /data/var/lib/containers /var/run /data/var/run -type d -name '*${1:0:12}*' 2>/dev/null" || true); do
    echo "## ${d}" >> "$2"
    a7_q "cat ${d}/bundle/config.json 2>/dev/null" > "${2%.txt}-bundle-config.json" 2>/dev/null || true
    [ -s "${2%.txt}-bundle-config.json" ] && echo "bundle mounts: $(python3 -c 'import json,sys; c=json.load(open(sys.argv[1])); print(json.dumps([m for m in c.get("mounts", []) if "data" in m.get("destination", "")]))' "${2%.txt}-bundle-config.json" 2>&1)" >> "$2"
    a7_q "for r in ${d}/bundle/rootfs ${d}/rootfs; do [ -d \$r ] && { echo rootfs \$r; ls -ld \$r/data \$r/data/telematics \$r/data/ballast-cand \$r/data/ballast-cand/telematics 2>&1; }; done" >> "$2" 2>&1
  done
  sed 's/^/   /' "$2"
}

trap 'a7_cleanup; echo "-- leftovers: ${A7_LEFT:-none}"; [ -z "${A7_LEFT}" ] || echo "RESULT: LEFTOVERS PRESENT"' EXIT

if [ "${MODE}" = prepare ]; then
  trap - EXIT
  echo "\$ mkdir -p ${HOSTDIR} && chown 10:10 ${HOSTDIR}"; a7_q "mkdir -p ${HOSTDIR} && chown 10:10 ${HOSTDIR}; echo exit=\$?"
  echo "\$ ls -lnd ${HOSTDIR}"; a7_q "ls -lnd ${HOSTDIR}"
  ck prepare_owner_10 "$([ "$(dfacts "${HOSTDIR}" | awk '{print $2}')" = 10:10 ]; echo $?)" "$(dfacts "${HOSTDIR}")"
  exit $?
fi
if [ "${MODE}" = cleanup-data ]; then
  trap - EXIT
  echo "## before"; a7_q "ls -lnd ${HOSTDIR}; ls -ln ${HOSTDIR} ${HOSTDIR}/v1 ${HOSTDIR}/v2 ${HOSTDIR}/v2.tmp 2>&1"
  # only the names this task's programs create (v1/cache.dat, v2/cache.dat, v2.tmp/cache.dat and their directories)
  a7_q "rm -f ${HOSTDIR}/v1/cache.dat ${HOSTDIR}/v2/cache.dat ${HOSTDIR}/v2.tmp/cache.dat; for d in ${HOSTDIR}/v1 ${HOSTDIR}/v2 ${HOSTDIR}/v2.tmp ${HOSTDIR}; do [ -d \$d ] && { rmdir \$d && echo removed \$d || echo KEPT \$d; }; done; true"
  echo "## after (listing 1)"; a7_q "ls -lnd ${HOSTDIR} 2>&1"
  echo "## after (listing 2)"; a7_q "ls -lnd ${HOSTDIR} 2>&1"
  exit 0
fi

[ -z "$(a7_leftovers)" ] || { echo "STOP: leftover ballast-a11- objects before start"; exit 1; }
POD="ballast-a11-pod-${MODE}${DV:+-${DV}}"
a7_pod_create "${POD}" 0 "${LOCAL}" 2> "${RAW}/pod-create.txt" || { echo "STOP: pod create failed"; cat "${RAW}/pod-create.txt"; exit 1; }
POD_ID="${A7_ID}"

# start_ctr <label> <variant> <data_variant|-> : create (rendered config), start, wait for listen; sets C CID PID IP.
# Returns 1 if create/start fails (the caller decides whether that is the expected outcome).
start_ctr() {
  local L="$1" V="$2" X="$3" D="${RAW}/$1" st args=()
  [ "${X}" = - ] && X=""
  mkdir -p "${D}"; echo; echo "== ${L}: variant ${V} (mask 0x8${X:+, data ${X}}) $(date -Iseconds)"
  mapfile -t args < <(python3 scripts/lib/candidate-configs.py ${X:+--data-variant "${X}"} --args "${V}" 0x8 "${POD_ID}")
  C="$(python3 -c 'import sys; a=sys.argv[1:]; print(a[a.index("--name")+1])' "${args[@]}")"
  local R=() i=0; while [ $i -lt ${#args[@]} ]; do if [ "${args[$i]}" = "--name" ]; then i=$((i + 2)); else R+=("${args[$i]}"); i=$((i + 1)); fi; done
  a7_ctr_create "${C}" "${LOCAL}" "${R[@]}" 2> "${D}/create.txt" || { echo "create failed:"; cat "${D}/create.txt"; return 1; }
  CID="${A7_ID}"
  cp "${LOCAL}/${C}.json" "${D}/config.json"; echo "config sha256 $(sha256sum "${D}/config.json" | cut -d' ' -f1)" | tee "${D}/config.sha256"
  a7_q "qcmctl container start ${C}" > "${D}/start.txt" 2>&1; st=$?; echo "start exit=${st}" | tee -a "${D}/start.txt"
  sleep 1; echo "state=$(a7_state "${C}")" | tee "${D}/state.txt"
  PID="$(a7_ctr_pid "${C}")"; IP="$(a7_pod_ip "${POD}")"; echo "pid=${PID} pod_ip=${IP}" | tee "${D}/ids.txt"
  [ "${st}" = 0 ] && grep -q "state=Running" "${D}/state.txt" || return 1
  for _ in $(seq 1 20); do a7_q "qcmctl container logs ${C}" 2> /dev/null | grep -q 'ev=listen' && break; sleep 0.5; done
  return 0
}
http() { a7_q "curl -s -m 5 -w '\nhttp_code=%{http_code}\n' http://${IP}:18080$1" 2>&1; }
code() { sed -n 's/^http_code=//p' "$1" | tail -1; }
json_get() { head -1 "$1" | python3 -c "import json,sys; d=json.loads(sys.stdin.read()); print($2)" 2>/dev/null; }
finish_ctr() { # finish_ctr <label> [keep]: logs, pidin uid, stop, remove (unless keep), pid gone
  local D="${RAW}/$1"
  a7_q "pidin -p ${PID} -F '%a %N %U %V'" > "${D}/pidin-uid.txt" 2>&1
  a7_q "qcmctl container logs ${C}" > "${D}/logs.txt" 2>&1
  a7_q "qcmctl container stop -T 5 ${C}" > "${D}/stop.txt" 2>&1; echo "stop exit=$?" >> "${D}/stop.txt"
  [ "${2:-}" = keep ] || a7_ctr_remove "${C}" 2>> "${D}/cleanup.txt"
  a7_q "pidin -p ${PID} -F '%a %N' 2>&1" > "${D}/pid-after-stop.txt" 2>&1
  echo "pidin uid: $(sed -n 2p "${D}/pidin-uid.txt"); $(tr '\n' ' ' < "${D}/stop.txt")"
}
uid10() { [ "$(sed -n 2p "${RAW}/$1/pidin-uid.txt" | awk '{print $3}')" = 10 ]; echo $?; }

# data step: checks the cache result reported inside the container and the host file (root view) after the step
data_step() { # data_step <label> <variant> <expect: created|existed>
  local L="$1" D="${RAW}/$1" f
  start_ctr "${L}" "$2" "${DV}" || { ck "${L}_start" 1 "$(tr '\n' ' ' < "${D}/start.txt" 2>/dev/null) $(cat "${D}/state.txt" 2>/dev/null)"; a7_q "qcmctl container logs ${C}; slog2info -b qrunc | tail -8" > "${D}/fail-diag.txt" 2>&1; cat "${D}/fail-diag.txt"; return 1; }
  ck "${L}_start" 0 "Running pid ${PID}" || return 1
  http /health > "${D}/health.txt"; http /version > "${D}/version.txt"
  rootfs_view "${CID}" "${D}/rootfs-view.txt"
  echo "health cache: $(json_get "${D}/health.txt" "d['cache']")"
  hostview "${D}/hostview.txt" > /dev/null; f="$(ffacts "${HOSTDIR}/v1/cache.dat")"; echo "${f}" > "${D}/v1-facts.txt"
  echo "host dir: $(dfacts "${HOSTDIR}"); v1 dir: $(dfacts "${HOSTDIR}/v1"); v1/cache.dat: ${f}"
  finish_ctr "${L}"
  ck "${L}_uid_10" "$(uid10 "${L}")" "$(sed -n 2p "${D}/pidin-uid.txt")" || return 1
  ck "${L}_health_200" "$([ "$(code "${D}/health.txt")" = 200 ]; echo $?)" "code $(code "${D}/health.txt")" || return 1
  if [ "$3" = created ]; then
    ck "${L}_cache_created_in_container" "$([ "$(json_get "${D}/health.txt" "d['cache']['file_created'], d['cache']['errno']")" = "1 0" ]; echo $?)" "$(json_get "${D}/health.txt" "d['cache']")" || return 1
  else
    ck "${L}_cache_existed_in_container" "$([ "$(json_get "${D}/health.txt" "d['cache']['file_existed'], d['cache']['file_created'], d['cache']['errno']")" = "1 0 0" ]; echo $?)" "$(json_get "${D}/health.txt" "d['cache']")" || return 1
  fi
  ck "${L}_v1_owner_10" "$([ "$(awk '{print $2}' <<< "${f}")" = 10:10 ]; echo $?)" "${f}" || return 1
  ck "${L}_v1_size_sha_reference" "$([ "$(awk '{print $3, $4}' <<< "${f}")" = "${V1SZ} ${V1SHA}" ]; echo $?)" "${f}" || return 1
  echo "step ${L} done"
}

case "${MODE}" in
  datadir)
    echo "## host view before"; hostview "${RAW}/hostview-before.txt"
    data_step a-140 140 created || exit 3
    data_step b-150 150 existed || exit 3
    data_step c-140-again 140 existed || exit 3
    # (d): recreate from the SAME config: identical render (same name, pod id, args) checked byte for byte
    data_step d-140-recreated 140 existed || exit 3
    ck d_config_identical_to_c "$(cmp -s "${RAW}/c-140-again/config.json" "${RAW}/d-140-recreated/config.json"; echo $?)" "$(cat "${RAW}/d-140-recreated/config.sha256")" || exit 3
    echo "## host view at the end"; hostview "${RAW}/hostview-end.txt"
    ;;
  rc4)
    L=rc4; D="${RAW}/${L}"
    if start_ctr "${L}" 150rc4 -; then started=0; else started=1; fi
    sleep 2
    a7_ctr_json "${C}" > "${D}/status.json" 2>&1
    a7_q "qcmctl container logs ${C}" > "${D}/logs.txt" 2>&1
    echo "status: $(python3 -c 'import json,sys; s=json.load(open(sys.argv[1]))["status"]; print({k: s.get(k) for k in ("state","exit_code","reason","message","started_at","finished_at")}, {k: v for k, v in s.get("annotations", {}).items() if "exit" in k or "signal" in k or "pid" in k})' "${D}/status.json" 2>&1)"
    echo "logs:"; sed 's/^/   /' "${D}/logs.txt"
    for i in 1 2 3; do http /health > "${D}/health-${i}.txt"; sleep 1; done
    a7_q "pidin -f an | awk '{n=\$2; sub(/ +\$/,\"\",n)} n ~ /telematics_agent\$/'" > "${D}/pidin-agent.txt" 2>&1
    [ -n "${PID}" ] && a7_q "pidin -p ${PID} -F '%a %N' 2>&1" > "${D}/pid-after.txt" 2>&1
    ck rc4_fatal_line_logged "$(grep -c '^ev=fatal reason=declared_test_fault_rc4 action=abort version=1.5.0-rc4$' "${D}/logs.txt" | grep -qx 1; echo $?)" "$(grep '^ev=' "${D}/logs.txt" | tr '\n' '|')" || exit 3
    ck rc4_no_listen "$(grep -q 'ev=listen' "${D}/logs.txt"; [ $? = 1 ]; echo $?)" "" || exit 3
    ck rc4_not_running "$([ "$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["status"]["state"])' "${D}/status.json" 2>/dev/null)" != Running ] && [ "${started}" = 1 -o "$(a7_state "${C}")" != Running ]; echo $?)" "state $(a7_state "${C}") start_exit $(sed -n 's/^start exit=//p' "${D}/start.txt")" || exit 3
    ck rc4_health_never_reachable "$(for i in 1 2 3; do [ "$(code "${D}/health-${i}.txt")" = 000 ] || exit 1; done; echo 0)" "codes $(for i in 1 2 3; do code "${D}/health-${i}.txt"; done | tr '\n' ' ')" || exit 3
    ck rc4_process_gone "$([ ! -s "${D}/pidin-agent.txt" ]; echo $?)" "pidin telematics_agent: '$(tr '\n' ' ' < "${D}/pidin-agent.txt")'" || exit 3
    ;;
  rc5)
    L=rc5; D="${RAW}/${L}"
    start_ctr "${L}" 150rc5 - || { ck rc5_start 1 "$(cat "${D}/state.txt")"; exit 3; }
    ck rc5_start 0 "Running pid ${PID}" || exit 3
    http /version > "${D}/version.txt"
    ck rc5_version_200 "$([ "$(code "${D}/version.txt")" = 200 ] && head -1 "${D}/version.txt" | grep -qx '1.5.0-rc5'; echo $?)" "$(head -1 "${D}/version.txt") code $(code "${D}/version.txt")" || exit 3
    # 30 polls, one per second, run ON the target in one session (no per-poll ssh latency); target clock recorded
    a7_q "echo t_start=\$(date +%s); i=0; while [ \$i -lt 30 ]; do curl -s -m 2 -w ' code=%{http_code}\n' http://${IP}:18080/health; sleep 1; i=\$((i+1)); done; echo t_end=\$(date +%s)" > "${D}/health-window.txt" 2>&1
    n="$(grep -c 'code=' "${D}/health-window.txt")"; good="$(grep -cx '{"ready":false,"reason":"not_ready"} code=503' "${D}/health-window.txt")"
    span=$(( $(sed -n 's/^t_end=//p' "${D}/health-window.txt") - $(sed -n 's/^t_start=//p' "${D}/health-window.txt") ))
    echo "health polls ${n} over ${span} s (target clock); 503 with the exact body: ${good}"
    finish_ctr "${L}"
    ck rc5_health_503_body_whole_window "$([ "${n}" = 30 ] && [ "${good}" = 30 ] && [ "${span}" -ge 30 ]; echo $?)" "polls ${n}, 503+body ${good}, span ${span} s" || exit 3
    ck rc5_uid_10 "$(uid10 "${L}")" "$(sed -n 2p "${D}/pidin-uid.txt")" || exit 3
    ck rc5_stops_cleanly "$(grep -q 'stop exit=0' "${D}/stop.txt" && ! grep -q telematics "${D}/pid-after-stop.txt"; echo $?)" "$(tr '\n' ' ' < "${D}/stop.txt")" || exit 3
    ;;
  mig)
    echo "## host view before"; hostview "${RAW}/hostview-before.txt"
    f0="$(ffacts "${HOSTDIR}/v1/cache.dat")"
    ck mig_v1_present_reference "$([ "$(awk '{print $2, $3, $4}' <<< "${f0}")" = "10:10 ${V1SZ} ${V1SHA}" ]; echo $?)" "${f0}" || exit 3
    ck mig_v2_absent_before "$([ "$(dfacts "${HOSTDIR}/v2")" = absent ] && [ "$(dfacts "${HOSTDIR}/v2.tmp")" = absent ]; echo $?)" "v2 $(dfacts "${HOSTDIR}/v2"), v2.tmp $(dfacts "${HOSTDIR}/v2.tmp")" || exit 3
    for L in m1-200-first m2-200-restart; do
      D="${RAW}/${L}"
      start_ctr "${L}" 200 "${DV}" || { ck "${L}_start" 1 "$(cat "${D}/state.txt")"; exit 3; }
      ck "${L}_start" 0 "Running pid ${PID}" || exit 3
      http /health > "${D}/health.txt"; http /version > "${D}/version.txt"
      echo "health data: $(json_get "${D}/health.txt" "d['data']")"
      hostview "${D}/hostview.txt" > /dev/null
      f1="$(ffacts "${HOSTDIR}/v1/cache.dat")"; f2="$(ffacts "${HOSTDIR}/v2/cache.dat")"
      echo "${f1}" > "${D}/v1-facts.txt"; echo "${f2}" > "${D}/v2-facts.txt"
      echo "v1: ${f1}; v2: ${f2}; v2 dir $(dfacts "${HOSTDIR}/v2"); v2.tmp $(dfacts "${HOSTDIR}/v2.tmp")"
      finish_ctr "${L}"
      want=migrated; [ "${L}" = m2-200-restart ] && want=already_present
      ck "${L}_uid_10" "$(uid10 "${L}")" "$(sed -n 2p "${D}/pidin-uid.txt")" || exit 3
      ck "${L}_version" "$([ "$(head -1 "${D}/version.txt")" = 2.0.0 ]; echo $?)" "$(head -1 "${D}/version.txt")" || exit 3
      ck "${L}_state_${want}" "$([ "$(json_get "${D}/health.txt" "d['data']['data_version'], d['data']['state'], d['data']['errno']")" = "2 ${want} 0" ]; echo $?)" "$(json_get "${D}/health.txt" "d['data']")" || exit 3
      ck "${L}_v1_unchanged" "$([ "${f1}" = "${f0}" ]; echo $?)" "${f1}" || exit 3
      ck "${L}_v2_reference" "$([ "$(awk '{print $2, $3, $4}' <<< "${f2}")" = "10:10 ${V2SZ} ${V2SHA}" ]; echo $?)" "${f2}" || exit 3
      ck "${L}_no_v2_tmp" "$([ "$(dfacts "${HOSTDIR}/v2.tmp")" = absent ]; echo $?)" "" || exit 3
      [ "${L}" = m1-200-first ] && F2FIRST="${f2}" && V2INO="$(a7_q "ls -lin ${HOSTDIR}/v2/cache.dat | awk '{print \$1}'")"
      if [ "${L}" = m2-200-restart ]; then
        ck "${L}_v2_unchanged" "$([ "${f2}" = "${F2FIRST}" ] && [ "$(a7_q "ls -lin ${HOSTDIR}/v2/cache.dat | awk '{print \$1}'")" = "${V2INO}" ]; echo $?)" "inode ${V2INO}" || exit 3
      fi
    done
    data_step m3-140-after-200 140 existed || exit 3
    ck m3_v1_unchanged_vs_before "$([ "$(cat "${RAW}/m3-140-after-200/v1-facts.txt")" = "${f0}" ]; echo $?)" "$(cat "${RAW}/m3-140-after-200/v1-facts.txt")" || exit 3
    echo "## host view at the end"; hostview "${RAW}/hostview-end.txt"
    ;;
esac
echo "RESULT: all checks passed (${MODE} ${DV}); raw ${RAW}"
