#!/usr/bin/env bash
# scripts/import-images-interrupt-test.sh: prove that import-images.sh handles a mid-run SIGTERM
# (A6 Task 1). Read-only on the target: only --verify-only runs are interrupted.
#
#   scripts/import-images-interrupt-test.sh
#
# For each interruption point the script under test runs in the background in ITS OWN process group
# (setsid), its output goes to a file, and once a marker line has appeared, SIGTERM is sent to that
# whole process group (as `timeout` would). Marker: the first per-image status line
# ("   local archive: ..."), which import-images.sh prints only after it has queried the target.
#   point 1: the real lock (2 entries). The run may finish before the marker can be acted on: then
#            the point is INCONCLUSIVE (reported, not a pass).
#   point 2: a temporary lock (build/neg/, ignored) with N copies of the hello entry, so the loop
#            after the target query is long by construction; no delay or hook in the production script.
# PASS for a point requires: exit status 143 (128+SIGTERM) rather than a normal completion; a header
# with populated args=; the "interrupted by SIGTERM" line; fewer status lines than entries; and
# afterwards a separate --verify-only with the real lock exits 0 (target unchanged).
set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
source "${REPO}/scripts/lib/log.sh"
ORIG_ARGS=("$@")
[ "$#" -eq 0 ] || { echo "usage: $0" >&2; exit 2; }
N=300
WAIT_S=60
log_init "${REPO}/results/logs/import-images-interrupt-test-$(date +%Y%m%d-%H%M%S).txt" "$0" "${ORIG_ARGS[@]}"

mkdir -p "${REPO}/build/neg"
TMPLOCK="${REPO}/build/neg/lock-interrupt-${N}.json"
python3 - "${REPO}/workloads/images.lock.json" "${TMPLOCK}" "${N}" <<'EOF'
import json, sys
src, dst, n = sys.argv[1], sys.argv[2], int(sys.argv[3])
lock = json.load(open(src))
e = lock["images"]["hello"]
json.dump({"schema": 1, "images": {f"hello-r{i:03d}": e for i in range(n)}}, open(dst, "w"), indent=1)
EOF

run_point() { # <label> <expected-entries> <import args...>
  local label="$1" entries="$2"; shift 2
  local out="${REPO}/build/neg/interrupt-${label}.out"
  : > "${out}"
  setsid "${REPO}/scripts/import-images.sh" "$@" > "${out}" 2>&1 &
  local pid=$! pgid
  pgid="$(ps -o pgid= -p "${pid}" | tr -d ' ')"
  echo "== ${label}: pid ${pid}, process group ${pgid} (own group: $([ "${pgid}" = "${pid}" ] && echo yes || echo NO)); args: $*"
  [ "${pgid}" = "${pid}" ] || { echo "   cannot isolate the process group"; wait "${pid}" || true; return 2; }
  local end=$((SECONDS + WAIT_S)) seen=0
  while [ "${SECONDS}" -lt "${end}" ]; do
    if grep -q '^   local archive: ' "${out}"; then seen=1; break; fi
    kill -0 "${pid}" 2> /dev/null || break
    sleep 0.05
  done
  local alive=0; kill -0 "${pid}" 2> /dev/null && alive=1
  if [ "${seen}" -eq 1 ] && [ "${alive}" -eq 1 ]; then
    echo "   marker seen while running: sending SIGTERM to process group ${pgid}"
    kill -TERM -- "-${pgid}"
  fi
  local rc=0
  wait "${pid}" || rc=$?
  local status_lines header intr
  status_lines="$(grep -c '^   local archive: ' "${out}" || true)"
  header="$(grep -m1 '^# import-images.sh ' "${out}" || true)"
  intr="$(grep -c '^interrupted by SIGTERM$' "${out}" || true)"
  echo "   exit status ${rc}; header: '${header}'; 'interrupted by SIGTERM' lines: ${intr}; status lines: ${status_lines} of ${entries}"
  if [ "${seen}" -eq 0 ] || [ "${alive}" -eq 0 ]; then
    echo "   RESULT ${label}: INCONCLUSIVE (the run finished before the marker could be acted on; marker seen: ${seen})"
    return 3
  fi
  if [ "${rc}" -eq 143 ] && [[ "${header}" == *"args=--lock"* || "${header}" == *"args=--verify-only"* ]] &&
     [ "${intr}" -eq 1 ] && [ "${status_lines}" -lt "${entries}" ]; then
    echo "   RESULT ${label}: PASS (interrupted mid-run)"
    return 0
  fi
  echo "   RESULT ${label}: FAIL"
  return 1
}

set +e
run_point point1-real-lock 2 --verify-only --all; r1=$?
run_point point2-long-lock "${N}" --lock "${TMPLOCK}" --verify-only --all; r2=$?
set -e
echo "== target unchanged? separate --verify-only with the real lock:"
set +e
"${REPO}/scripts/import-images.sh" --verify-only --all > "${REPO}/build/neg/interrupt-after.out" 2>&1; ra=$?
set -e
grep -E '^== |target:|verify-only result' "${REPO}/build/neg/interrupt-after.out" | sed 's/^/   /'
echo "   exit ${ra}"
echo "SUMMARY: point1=$([ ${r1} -eq 0 ] && echo PASS || { [ ${r1} -eq 3 ] && echo INCONCLUSIVE || echo FAIL; }) point2=$([ ${r2} -eq 0 ] && echo PASS || { [ ${r2} -eq 3 ] && echo INCONCLUSIVE || echo FAIL; }) after=$([ ${ra} -eq 0 ] && echo unchanged || echo CHANGED)"
{ [ "${r1}" -eq 0 ] || [ "${r2}" -eq 0 ]; } && [ "${ra}" -eq 0 ]
