#!/usr/bin/env bash
# scripts/a13-cand-check.sh: A13 Task 4 functional check of the rebuilt candidates (smoke level; no timing claim).
#   scripts/a13-cand-check.sh VARIANT MASK...    e.g. 150rc2 0x2 0x8
# For each mask: pod + container (scripts/lib/candidate-configs.py, prefix ballast-a13chk-), start, wait for ev=listen,
# then: the worker's own readback line (SCHED_FIFO 60, runmask), pidin of every thread (policy/priority/runmask),
# GET /health (includes the in-container selftest of priority 70: PROCMGR_AID_PRIORITY, plan §5.2) and GET /version,
# then stop, gone check, remove. Every check prints "CHECK PASS|FAIL <name> <detail>"; exit 3 at the first FAIL.
# Output: results/logs/a13-cand-check-<variant>-<stamp>.txt (the decisive lines; container JSON in results/raw/).
set -uo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "${REPO}"
T=scripts/target.sh
source scripts/lib/a7ctr.sh
A7_PREFIX="ballast-a13chk-"
[ $# -ge 2 ] || { echo "usage: $0 VARIANT MASK..." >&2; exit 2; }
V="$1"; shift
STAMP="$(date +%Y%m%dT%H%M%S)"
RAW="results/raw/a13-cand-check/${V}-${STAMP}"; mkdir -p "${RAW}"
LOG="results/logs/a13-cand-check-${V}-${STAMP}.txt"
exec > >(tee -a "${LOG}") 2>&1
trap 'a7_cleanup > "${RAW}/cleanup.txt" 2>&1; echo "-- leftovers: ${A7_LEFT:-none}"' EXIT
echo "# A13 Task 4 candidate check ${V} masks $* $(date -Iseconds); git $(git rev-parse --short HEAD); lock image_id $(python3 -c "import json,sys; print(json.load(open('workloads/images.lock.json'))['images']['telematics-agent-${V}']['image_id'])")"
ck() { if [ "$2" = 0 ]; then echo "CHECK PASS $1 $3"; else echo "CHECK FAIL $1 $3"; exit 3; fi; }
[ -z "$(a7_leftovers)" ] || { echo "STOP: leftover ${A7_PREFIX} objects"; exit 1; }
for M in "$@"; do
  D="${RAW}/m${M}"; mkdir -p "${D}"
  POD="${A7_PREFIX}pod-${V}-${M}"; C="${A7_PREFIX}${V}-${M}"
  a7_pod_create "${POD}" 0 "${D}" 2> "${D}/pod.txt" || { cat "${D}/pod.txt"; exit 1; }
  mapfile -t args < <(python3 scripts/lib/candidate-configs.py --args "${V}" "${M}" "${A7_ID}")
  R=(); i=0; while [ $i -lt ${#args[@]} ]; do if [ "${args[$i]}" = --name ]; then i=$((i + 2)); else R+=("${args[$i]}"); i=$((i + 1)); fi; done
  a7_ctr_create "${C}" "${D}" "${R[@]}" 2> "${D}/create.txt" || { cat "${D}/create.txt"; exit 1; }
  a7_q "qcmctl container start ${C}"; st=$?; sleep 1; s="$(a7_state "${C}")"
  ck "start_${M}" "$([ "${st}" = 0 ] && [ "${s}" = Running ]; echo $?)" "exit ${st} state ${s}"
  PID="$(a7_ctr_pid "${C}")"; IP="$(a7_pod_ip "${POD}")"
  for _ in $(seq 1 20); do a7_q "qcmctl container logs ${C}" 2> /dev/null | grep -q 'ev=listen' && break; sleep 0.5; done
  a7_q "qcmctl container logs ${C}" > "${D}/logs.txt" 2>&1
  W="$(grep -m1 'ev=worker' "${D}/logs.txt")"; echo "worker line: ${W}"
  ck "worker_fifo60_mask_${M}" "$(grep -q "ev=worker setsched_fifo_prio=60 rc=0 (EOK) readback policy=1 prio=60 runmask=${M} runmask_rc=0" <<< "${W}"; echo $?)" "pid ${PID}"
  a7_q "pidin -p ${PID} -F '%a %b %N %p %J %i %U'" > "${D}/pidin.txt" 2>&1; echo "pidin threads:"; sed 's/^/  /' "${D}/pidin.txt"
  U="$(awk '$1 ~ /^[0-9]+$/ && $2 ~ /^[0-9]+$/ {print $NF}' "${D}/pidin.txt" | sort -u | tr '\n' ' ')"
  ck "uid10_${M}" "$([ "${U}" = "10 " ]; echo $?)" "thread uids: ${U}"
  a7_q "curl -s -m 5 -o /tmp/ballast_a13chk_health.json -w '%{http_code}' http://${IP}:18080/health; echo; cat /tmp/ballast_a13chk_health.json; rm -f /tmp/ballast_a13chk_health.json" > "${D}/health.txt" 2>&1
  sed -n 2p "${D}/health.txt" > "${D}/health.json"; HC="$(sed -n 1p "${D}/health.txt")"; echo "/health http ${HC}: $(cut -c1-600 "${D}/health.json")"
  a7_q "curl -s -m 5 http://${IP}:18080/version" > "${D}/version.json" 2>&1; echo "/version: $(cat "${D}/version.json")"
  ck "health_ready_${M}" "$([ "${HC}" = 200 ]; echo $?)" "http ${HC} (readiness = 200; rc5 answers 503)"
  ck "priority70_refused_${M}" "$(python3 -c 'import json,sys; s=json.load(open(sys.argv[1]))["selftest_prio70"]; print(s, file=sys.stderr); sys.exit(0 if s["run"] and s["rc"] != 0 else 1)' "${D}/health.json"; echo $?)" "(PROCMGR_AID_PRIORITY not held by uid 10: a priority above 63 is refused)"
  ck "version_${M}" "$(grep -q "$(python3 -c "import importlib.util as u; s=u.spec_from_file_location('c','scripts/lib/candidate-configs.py'); m=u.module_from_spec(s); s.loader.exec_module(m); print(m.VARIANTS['${V}']['tag'])")" "${D}/version.json"; echo $?)" ""
  a7_q "qcmctl container stop -T 5 ${C}" > "${D}/stop.txt" 2>&1; echo "stop exit=$?"
  gone="$(a7_q "pidin -p ${PID} -F '%a' 2>&1 | grep -v '^ *pid' | grep -c . " || true)"
  ck "gone_after_stop_${M}" "$([ "${gone}" = 0 ]; echo $?)" "pidin rows for ${PID}: ${gone}"
  a7_ctr_remove "${C}" 2>> "${D}/cleanup.txt"; a7_pod_remove "${POD}" 2>> "${D}/cleanup.txt"
done
echo "RESULT: all checks passed for ${V} ($*)"
