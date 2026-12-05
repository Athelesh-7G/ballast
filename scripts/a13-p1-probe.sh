#!/usr/bin/env bash
# scripts/a13-p1-probe.sh: A13 Task 5, P-A9-1 probe variant 1 (PROMPT 20 user decision; smoke level, functional).
#   scripts/a13-p1-probe.sh [VARIANT...]      default: 140 200
# Question: can uid 10 write inside its own container rootfs when the image holds /data/telematics owned by 10:10
# (workloads/telematics-agent/rootfs-extras/), under the bundle's root.readonly setting? No data mount is given.
# Per variant (mask 0x8, prefix ballast-a13p1-): pod + container (scripts/lib/candidate-configs.py), start, wait for
# ev=listen, container logs (ev=cache / ev=migrate lines), GET /health (cache: errno/where; 2.0.0: data), the bundle
# config (root.readonly, mounts) and a root-side listing of <rootfs>/data/telematics with SHA-256 of every file, then
# stop, remove, leftovers check. Prints "PROBE <variant> <fact>" lines; verdict lines "VERDICT <variant> WRITABLE|
# NOT_WRITABLE errno=<n> (<text>)" from the agent's own /health cache result (140). Exit 0 when the probe ran
# (whatever the verdict), 1 on an infrastructure failure. Log: results/logs/a13-p1-probe-<stamp>.txt; raw in
# results/raw/a13-p1-probe/<stamp>/.
set -uo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "${REPO}"
T=scripts/target.sh
source scripts/lib/a7ctr.sh
A7_PREFIX="ballast-a13p1-"
STAMP="$(date +%Y%m%dT%H%M%S)"
RAW="results/raw/a13-p1-probe/${STAMP}"; mkdir -p "${RAW}"
LOG="results/logs/a13-p1-probe-${STAMP}.txt"
exec > >(tee -a "${LOG}") 2>&1
trap 'a7_cleanup > "${RAW}/cleanup.txt" 2>&1; echo "-- leftovers: ${A7_LEFT:-none}"' EXIT
[ $# -ge 1 ] || set -- 140 200
M=0x8
echo "# A13 Task 5 P-A9-1 probe variant 1: $* $(date -Iseconds); git $(git rev-parse --short HEAD)"
[ -z "$(a7_leftovers)" ] || { echo "STOP: leftover ${A7_PREFIX} objects"; exit 1; }
for V in "$@"; do
  D="${RAW}/${V}"; mkdir -p "${D}"
  echo "== ${V}: lock image_id $(python3 -c "import json; print(json.load(open('workloads/images.lock.json'))['images']['telematics-agent-${V}']['image_id'])"), rootfs_extras $(python3 -c "import json; e=json.load(open('workloads/images.lock.json'))['images']['telematics-agent-${V}'].get('rootfs_extras'); print(e['spec'] if e else 'none')")"
  POD="${A7_PREFIX}pod-${V}"; C="${A7_PREFIX}${V}"
  a7_pod_create "${POD}" 0 "${D}" 2> "${D}/pod.txt" || { cat "${D}/pod.txt"; exit 1; }
  mapfile -t args < <(python3 scripts/lib/candidate-configs.py --args "${V}" "${M}" "${A7_ID}")
  R=(); i=0; while [ $i -lt ${#args[@]} ]; do if [ "${args[$i]}" = --name ]; then i=$((i + 2)); else R+=("${args[$i]}"); i=$((i + 1)); fi; done
  echo "container args: ${R[*]}"
  a7_ctr_create "${C}" "${D}" "${R[@]}" 2> "${D}/create.txt" || { cat "${D}/create.txt"; exit 1; }
  CID="${A7_ID}"
  a7_q "qcmctl container start ${C}"; st=$?; sleep 1; s="$(a7_state "${C}")"
  echo "PROBE ${V} start exit=${st} state=${s}"
  IP="$(a7_pod_ip "${POD}")"
  for _ in $(seq 1 20); do a7_q "qcmctl container logs ${C}" 2> /dev/null | grep -q 'ev=listen' && break; sleep 0.5; done
  a7_q "qcmctl container logs ${C}" > "${D}/logs.txt" 2>&1
  echo "PROBE ${V} log lines:"; grep -E 'ev=(cache|migrate|data|listen|fatal)' "${D}/logs.txt" | sed 's/^/  /'
  a7_q "curl -s -m 5 -o /tmp/ballast_a13p1_health.json -w '%{http_code}' http://${IP}:18080/health; echo; cat /tmp/ballast_a13p1_health.json; rm -f /tmp/ballast_a13p1_health.json" > "${D}/health.txt" 2>&1
  sed -n 2p "${D}/health.txt" > "${D}/health.json"
  echo "PROBE ${V} /health http $(sed -n 1p "${D}/health.txt"): $(python3 -c 'import json,sys; h=json.load(open(sys.argv[1])); print(json.dumps({k: h[k] for k in ("version", "uid", "cache", "data") if k in h}))' "${D}/health.json" 2>&1)"
  # bundle config and rootfs view (root, read-only listing)
  for d in $(a7_q "find /data/var/lib/containers /var/run /data/var/run -type d -name '*${CID:0:12}*' 2>/dev/null" || true); do
    a7_q "cat ${d}/bundle/config.json 2>/dev/null" > "${D}/bundle-config.json" 2>/dev/null || true
    if [ -s "${D}/bundle-config.json" ]; then
      echo "PROBE ${V} bundle ${d}: $(python3 -c 'import json,sys; c=json.load(open(sys.argv[1])); print(json.dumps({"root": c.get("root"), "mounts": c.get("mounts")}))' "${D}/bundle-config.json" 2>&1)"
    fi
    a7_q "for r in ${d}/bundle/rootfs ${d}/rootfs; do [ -d \$r ] && { echo rootfs \$r; ls -lnR \$r/data 2>&1; for f in \$(find \$r/data -type f 2>/dev/null); do openssl dgst -sha256 \$f; done; }; done" > "${D}/rootfs-view.txt" 2>&1
    sed 's/^/  /' "${D}/rootfs-view.txt"
  done
  if [ "${V}" != 200 ]; then
    python3 - "${D}/health.json" "${V}" <<'PYEOF'
import json, sys
c = json.load(open(sys.argv[1])).get("cache", {})
w = c.get("file_created") == 1 or c.get("file_existed") == 1
print(f"VERDICT {sys.argv[2]} {'WRITABLE' if w and c.get('errno') == 0 else 'NOT_WRITABLE'} errno={c.get('errno')} ({c.get('error')}) where={c.get('where')}")
PYEOF
  fi
  a7_q "qcmctl container stop -T 5 ${C}" > "${D}/stop.txt" 2>&1; echo "PROBE ${V} stop exit=$?"
  a7_ctr_remove "${C}" 2>> "${D}/cleanup.txt"; a7_pod_remove "${POD}" 2>> "${D}/cleanup.txt"
done
echo "RESULT: probe ran for $*"
