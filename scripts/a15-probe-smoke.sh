#!/usr/bin/env bash
# scripts/a15-probe-smoke.sh: functional smoke test of build/a14/contain_probe on the target (PROMPT 24 E3). NOT a
# timing run: no harness, no measurement. For each case a fresh rc2 container (telematics-agent 1.5.0-rc2, non-root,
# mask 0x2, rendered by scripts/lib/candidate-configs.py; prefix ballast-a15s-) is started, its worker readback checked,
# the probe run as root (CPU 2, FIFO 70) with the case's operation and ability configuration, the container state
# recorded, and the container and pod removed. Cases: schedset planned, schedset noschedule, kill nosignal, kill planned.
# The script stops at the first failed STEP (a step = something this script itself must achieve: copy, start, probe
# exit 0, cleanup); the probe's operation result (OK or the exact error) is a RESULT, printed, not a failure.
# Log: results/logs/a15-probe-smoke-<stamp>.txt.
set -uo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "${REPO}"
T=scripts/target.sh
TD=/tmp/ballast_a15
# shellcheck source=scripts/lib/a7ctr.sh
source scripts/lib/a7ctr.sh
A7_PREFIX="ballast-a15s-"
LOG="results/logs/a15-probe-smoke-$(date +%Y%m%dT%H%M%S).txt"
exec > >(tee -a "${LOG}") 2>&1
trap 'rc=$?; set +e; a7_cleanup; echo "# exit ${rc}"; exit ${rc}' EXIT
step() { echo "STEP FAILED: $*"; exit 1; }
echo "# a15-probe-smoke $(date -Iseconds) (functional; not a timing run)"
(cd build/a14 && sha256sum -c --quiet SHA256SUMS) || step "build/a14 differs from SHA256SUMS"
timeout 30 "${T}" ssh root "mkdir -p ${TD}" || step "target not reachable"
timeout 60 "${T}" put root build/a14/contain_probe "${TD}/contain_probe" > /dev/null && timeout 30 "${T}" ssh root "chmod 755 ${TD}/contain_probe" || step "copy"
grep -q "$(sha256sum build/a14/contain_probe | cut -c1-64)" <<< "$(timeout 30 "${T}" ssh root "openssl dgst -sha256 ${TD}/contain_probe")" || step "target copy differs"
echo "boot_id $(timeout 30 "${T}" ssh root 'cat /dev/shmem/ballast_boot_id')"
[ -z "$(a7_leftovers)" ] || step "leftover ${A7_PREFIX} objects"
i=0
for c in "schedset planned" "schedset noschedule" "kill nosignal" "kill planned"; do
  set -- ${c}; op=$1 ab=$2; i=$((i + 1))
  d="$(mktemp -d)"; pod="${A7_PREFIX}pod-${i}"; cn="${A7_PREFIX}ta-${i}"
  echo; echo "== case ${i}: op ${op} abilities ${ab}"
  a7_pod_create "${pod}" 0 "${d}" || step "pod create"
  mapfile -t args < <(python3 scripts/lib/candidate-configs.py --args 150rc2 0x2 "${A7_ID}" | awk 'BEGIN{s=0} s{s=0; next} $0=="--name"{s=1; next} {print}')
  a7_ctr_create "${cn}" "${d}" "${args[@]}" || step "container create"
  a7_q "qcmctl container start ${cn}" > /dev/null || step "container start"
  sleep 2
  pid="$(a7_ctr_pid "${cn}")"; [ -n "${pid}" ] && [ "${pid}" != 0 ] || step "no container pid"
  a7_q "qcmctl container logs ${cn}" | grep -m1 'ev=worker' || step "no worker line"
  a7_q "qcmctl container logs ${cn}" | grep -q 'ev=worker setsched_fifo_prio=60 rc=0 (EOK) readback policy=1 prio=60 runmask=0x2' || step "worker readback"
  echo "state before: $(a7_state "${cn}") pid ${pid}"
  timeout 60 "${T}" ssh root "${TD}/contain_probe --run-id a15s${i} --op ${op} --pid ${pid} --abilities ${ab} --cpu 2 --prio 70" > "${d}/probe.txt" 2>&1; prc=$?
  sed 's/^/  /' "${d}/probe.txt"
  [ "${prc}" = 0 ] || step "probe exit ${prc}"
  sleep 1
  echo "state after: $(a7_state "${cn}"); pid check: $(a7_q "kill -0 ${pid} 2>/dev/null && echo alive || echo gone")"
  a7_q "pidin -p ${pid} -F '%a %b %N %p %J' 2>&1" | sed 's/^/  /'
  st="$(a7_state "${cn}")"
  if [ "${st}" = Running ]; then a7_q "qcmctl container stop -T 5 ${cn}" > /dev/null || step "stop"; fi
  a7_ctr_remove "${cn}" || step "container remove"; a7_pod_remove "${pod}" || step "pod remove"
  A7_CTRS=(); A7_PODS=()
  rm -f "${d}"/*.json "${d}/probe.txt"; rmdir "${d}"
done
a7_cleanup  # removes the staged JSON files too (a7_leftovers lists them), then the leftover check
[ -z "$(a7_leftovers)" ] || step "leftovers after the cases"
echo; echo "a15-probe-smoke: all steps passed (operation results above are results, not pass/fail)"
