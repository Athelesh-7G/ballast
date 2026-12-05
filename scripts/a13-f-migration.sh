#!/usr/bin/env bash
# scripts/a13-f-migration.sh: A13 Task 5, P-A9-1 fallback F and the plan §13-A 2.0.0 migration test (PROMPT 20
# user decision after probe variant 1 worked; functional, smoke level, E-Q).
#   scripts/a13-f-migration.sh
# Fallback F: no data is shared between containers. 1.4.0 writes its v1 cache inside its own container rootfs;
# 2.0.0 ships a build-time snapshot of that v1 data (workloads/telematics-agent/rootfs-extras/v200.txt, the
# deterministic host reference v1 cache) and migrates it to v2 inside ITS own rootfs. The test proves that the
# snapshot equals what 1.4.0 actually wrote (SHA-256), then follows plan §13-A ("start it on a target with 1.4.0's
# data, confirm the new directory is created and the old one is unchanged, and confirm 1.4.0 still starts on its own
# data after 2.0.0 is stopped"):
#   1 start 1.4.0                    /health cache file_created; v1 sha A (root-side, bundle rootfs) == snapshot sha
#   2 start 2.0.0 (1.4.0 running)    /health data state migrated, errno 0; its v1 sha == A (unchanged); v2 sha B
#   3 restart 2.0.0 (stop + start)   /health data state already_present; v1 == A, v2 == B
#   4 stop 2.0.0, stop + start 1.4.0 /health cache dir_existed and file_existed, errno 0; its v1 == A; no v2 in it
# Checksums are taken by root from the bundle rootfs (openssl dgst): /health has no checksum field (deviation from
# "verified by checksum through /health"; changing the agent would make every candidate image stale).
# Every check prints "CHECK PASS|FAIL <name> <detail>"; exit 3 at the first FAIL, 1 on infrastructure failure.
# Log: results/logs/a13-f-migration-<stamp>.txt; raw: results/raw/a13-f-migration/<stamp>/.
set -uo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "${REPO}"
T=scripts/target.sh
source scripts/lib/a7ctr.sh
A7_PREFIX="ballast-a13f-"
STAMP="$(date +%Y%m%dT%H%M%S)"
RAW="results/raw/a13-f-migration/${STAMP}"; mkdir -p "${RAW}"
LOG="results/logs/a13-f-migration-${STAMP}.txt"
exec > >(tee -a "${LOG}") 2>&1
trap 'a7_cleanup > "${RAW}/cleanup.txt" 2>&1; echo "-- leftovers: ${A7_LEFT:-none}"' EXIT
M=0x8
SNAP="$(awk '$1 == "file" && $2 == "/data/telematics/v1/cache.dat" {print $6}' workloads/telematics-agent/rootfs-extras/v200.txt)"
echo "# A13 Task 5 fallback F + plan 13-A migration test $(date -Iseconds); git $(git rev-parse --short HEAD); snapshot sha256 ${SNAP}"
for v in 140 200; do echo "lock telematics-agent-${v}: $(python3 -c "import json; e=json.load(open('workloads/images.lock.json'))['images']['telematics-agent-${v}']; print(e['image_id'], 'rootfs_extras', e.get('rootfs_extras', {}).get('spec'))")"; done
ck() { if [ "$2" = 0 ]; then echo "CHECK PASS $1 $3"; else echo "CHECK FAIL $1 $3"; exit 3; fi; }
[ -z "$(a7_leftovers)" ] || { echo "STOP: leftover ${A7_PREFIX} objects"; exit 1; }
declare -A POD CTR CID IP
mk() { # mk V: pod + container
  local V="$1" D="${RAW}/${1}"; mkdir -p "${D}"
  POD[$V]="${A7_PREFIX}pod-${V}"; CTR[$V]="${A7_PREFIX}${V}"
  a7_pod_create "${POD[$V]}" 0 "${D}" 2> "${D}/pod.txt" || { cat "${D}/pod.txt"; exit 1; }
  mapfile -t args < <(python3 scripts/lib/candidate-configs.py --args "${V}" "${M}" "${A7_ID}")
  local R=() i=0; while [ $i -lt ${#args[@]} ]; do if [ "${args[$i]}" = --name ]; then i=$((i + 2)); else R+=("${args[$i]}"); i=$((i + 1)); fi; done
  a7_ctr_create "${CTR[$V]}" "${D}" "${R[@]}" 2> "${D}/create.txt" || { cat "${D}/create.txt"; exit 1; }
  CID[$V]="${A7_ID}"
  IP[$V]=""
}
start() { # start V STEP: start, wait for ev=listen, /health -> RAW/V/STEP-health.json
  local V="$1" S="$2" D="${RAW}/${1}" st s n0 n
  n0="$(a7_q "qcmctl container logs ${CTR[$V]}" 2> /dev/null | grep -c 'ev=listen')"
  a7_q "qcmctl container start ${CTR[$V]}"; st=$?; sleep 1; s="$(a7_state "${CTR[$V]}")"
  ck "${S}_start_${V}" "$([ "${st}" = 0 ] && [ "${s}" = Running ]; echo $?)" "exit ${st} state ${s}"
  IP[$V]="$(a7_pod_ip "${POD[$V]}")"
  for _ in $(seq 1 20); do n="$(a7_q "qcmctl container logs ${CTR[$V]}" 2> /dev/null | grep -c 'ev=listen')"; [ "${n:-0}" -gt "${n0:-0}" ] && break; sleep 0.5; done
  a7_q "qcmctl container logs ${CTR[$V]}" > "${D}/${S}-logs.txt" 2>&1
  a7_q "curl -s -m 5 -o /tmp/ballast_a13f_health.json -w '%{http_code}' http://${IP[$V]}:18080/health; echo; cat /tmp/ballast_a13f_health.json; rm -f /tmp/ballast_a13f_health.json" > "${D}/${S}-health.txt" 2>&1
  sed -n 2p "${D}/${S}-health.txt" > "${D}/${S}-health.json"
  echo "${S} ${V} /health http $(sed -n 1p "${D}/${S}-health.txt"): $(python3 -c 'import json,sys; h=json.load(open(sys.argv[1])); print(json.dumps({k: h[k] for k in ("version", "uid", "cache", "data") if k in h}))' "${D}/${S}-health.json" 2>&1)"
}
stop() { a7_q "qcmctl container stop -T 5 ${CTR[$1]}" > "${RAW}/${1}/stop-$2.txt" 2>&1; echo "$2 stop ${1} exit=$? state $(a7_state "${CTR[$1]}")"; }
view() { # view V STEP: root-side listing + sha256 of <bundle rootfs>/data/telematics -> RAW/V/STEP-view.txt; sets V1 V2
  local V="$1" S="$2" F="${RAW}/${1}/${2}-view.txt" d
  d="$(a7_q "find /data/var/lib/containers -maxdepth 1 -type d -name '${CID[$V]:0:12}*' 2>/dev/null" | head -1)"
  a7_q "r=${d}/bundle/rootfs/data/telematics; ls -lnR \$r 2>&1; for f in \$r/v1/cache.dat \$r/v2/cache.dat; do [ -f \$f ] && openssl dgst -sha256 \$f; done" > "${F}" 2>&1
  echo "${S} ${V} rootfs ${d}/bundle/rootfs/data/telematics:"; sed 's/^/  /' "${F}"
  V1="$(awk -F'= ' '/v1\/cache.dat\)=/ {print $2}' "${F}")"; V2="$(awk -F'= ' '/v2\/cache.dat\)=/ {print $2}' "${F}")"
}
hj() { python3 -c 'import json,sys; h=json.load(open(sys.argv[1])); print(eval(sys.argv[2], {}, {"h": h}))' "$1" "$2" 2>/dev/null; }

mk 140; mk 200
# 1: 1.4.0 creates its v1 data in its own rootfs
start 140 s1; H="${RAW}/140/s1-health.json"
ck s1_140_cache_created "$([ "$(hj "$H" 'h["cache"]["file_created"] == 1 and h["cache"]["errno"] == 0')" = True ]; echo $?)" "cache $(hj "$H" 'h["cache"]')"
view 140 s1; A="${V1}"
ck s1_140_v1_equals_snapshot "$([ -n "${A}" ] && [ "${A}" = "${SNAP}" ]; echo $?)" "1.4.0 v1 ${A} vs 2.0.0 snapshot ${SNAP}"
# 2: 2.0.0 starts beside the running 1.4.0 and migrates its shipped snapshot
start 200 s2; H="${RAW}/200/s2-health.json"
ck s2_200_migrated "$([ "$(hj "$H" 'h["data"]["state"] == "migrated" and h["data"]["errno"] == 0')" = True ]; echo $?)" "data $(hj "$H" 'h["data"]')"
view 200 s2; B="${V2}"
ck s2_200_v1_unchanged "$([ "${V1}" = "${A}" ]; echo $?)" "v1 ${V1}"
ck s2_200_v2_created "$([ -n "${B}" ]; echo $?)" "v2 ${B}"
ck s2_140_still_running "$([ "$(a7_state "${CTR[140]}")" = Running ]; echo $?)" ""
view 140 s2
ck s2_140_own_v1_unchanged "$([ "${V1}" = "${A}" ] && [ -z "${V2}" ]; echo $?)" "v1 ${V1} v2 '${V2}'"
# 3: restart 2.0.0: v2 already present, nothing rewritten
stop 200 s3; start 200 s3; H="${RAW}/200/s3-health.json"
ck s3_200_already_present "$([ "$(hj "$H" 'h["data"]["state"] == "already_present" and h["data"]["errno"] == 0')" = True ]; echo $?)" "data $(hj "$H" 'h["data"]')"
view 200 s3
ck s3_200_v1_v2_unchanged "$([ "${V1}" = "${A}" ] && [ "${V2}" = "${B}" ]; echo $?)" "v1 ${V1} v2 ${V2}"
# 4: 2.0.0 stopped; 1.4.0 restarts on its own data
stop 200 s4; stop 140 s4; start 140 s4; H="${RAW}/140/s4-health.json"
ck s4_140_own_data "$([ "$(hj "$H" 'h["cache"]["dir_existed"] == 1 and h["cache"]["file_existed"] == 1 and h["cache"]["file_created"] == 0 and h["cache"]["errno"] == 0')" = True ]; echo $?)" "cache $(hj "$H" 'h["cache"]')"
view 140 s4
ck s4_140_v1_unchanged "$([ "${V1}" = "${A}" ] && [ -z "${V2}" ]; echo $?)" "v1 ${V1} v2 '${V2}'"
stop 140 s5
for v in 140 200; do a7_ctr_remove "${CTR[$v]}" 2>> "${RAW}/cleanup.txt"; a7_pod_remove "${POD[$v]}" 2>> "${RAW}/cleanup.txt"; done
echo "RESULT: fallback F migration test passed (A ${A}, B ${B})"
