#!/usr/bin/env bash
# scripts/container-smoke-interrupt-test.sh: regression test for container-smoke.sh cleanup (A5).
#
#   scripts/container-smoke-interrupt-test.sh [<name>] [--at "1 2 3 4 6"]
#
# Runs scripts/container-smoke.sh <name> (default hello) under `timeout -s TERM <t>` for each t,
# then checks the target: no container, no pod, and no file in /data/var/ballast_stage may remain.
# `timeout` signals the whole process group (ssh children and the log tee included); A5 found
# that this once killed the smoke script's log pipe, so cleanup died of SIGPIPE and left a pod
# plus staged JSON behind. This test guards the fix. A final uninterrupted run must PASS.
# Read-only apart from what container-smoke.sh itself creates and removes. Exit 0 only if every
# run left nothing behind and the normal run passed.
set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
T="${REPO}/scripts/target.sh"
NAME="hello"; AT="1 2 3 4 6"
while [ "$#" -gt 0 ]; do
  case "$1" in
    --at) [ "$#" -ge 2 ] || { echo "usage: $0 [<name>] [--at \"1 2 3\"]" >&2; exit 2; }; AT="$2"; shift ;;
    -*) echo "usage: $0 [<name>] [--at \"1 2 3\"]" >&2; exit 2 ;;
    *) NAME="$1" ;;
  esac
  shift
done
for t in ${AT}; do [[ "${t}" =~ ^[0-9]+$ ]] || { echo "bad --at value: ${t}" >&2; exit 2; }; done

mkdir -p "${REPO}/results/logs" "${REPO}/build/smoke"
LOG="${REPO}/results/logs/container-smoke-interrupt-test-$(date +%Y%m%d-%H%M%S).txt"
exec > >(trap "" INT TERM; exec tee -a "${LOG}") 2>&1
echo "# container-smoke-interrupt-test ${NAME} at=[${AT}] $(date -Iseconds) (QEMU pid $(cat "${REPO}/qnx-vm/output/qemu.pid" 2>/dev/null || echo none))"

leftovers() { "${T}" ssh root 'qcmctl container list | awk "NR>1{print \$1}"; qcmctl pod list | awk "NR>1{print \$1}"; ls /data/var/ballast_stage'; }
pre="$(leftovers)"
[ -z "${pre}" ] || { echo "FAIL: target not clean before the test: [${pre}] (not touched)"; exit 1; }

bad=0
for t in ${AT}; do
  out="${REPO}/build/smoke/interrupt-${NAME}-t${t}.out"
  set +e
  timeout -s TERM "${t}" "${REPO}/scripts/container-smoke.sh" "${NAME}" > "${out}" 2>&1
  rc=$?
  set -e
  sleep 3
  left="$(leftovers)"
  verdict="$(grep '^SMOKE ' "${out}" | tail -n 1)"
  if [ -n "${left}" ] || [ -z "${verdict}" ]; then bad=$((bad + 1)); r="FAIL"; else r="ok"; fi
  echo "TERM at ${t}s: exit ${rc}; verdict line: '${verdict:-NONE (cleanup did not finish)}'; leftovers: [${left}] -> ${r}"
done
set +e
"${REPO}/scripts/container-smoke.sh" "${NAME}" > "${REPO}/build/smoke/interrupt-${NAME}-normal.out" 2>&1
nrc=$?
set -e
left="$(leftovers)"
echo "normal run: exit ${nrc}; $(grep '^SMOKE ' "${REPO}/build/smoke/interrupt-${NAME}-normal.out" | tail -n 1); leftovers: [${left}]"
{ [ "${nrc}" -eq 0 ] && [ -z "${left}" ]; } || bad=$((bad + 1))
echo "RESULT: $([ "${bad}" -eq 0 ] && echo PASS || echo "FAIL (${bad})")"
[ "${bad}" -eq 0 ]
