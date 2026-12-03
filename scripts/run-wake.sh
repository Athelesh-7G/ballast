#!/usr/bin/env bash
# scripts/run-wake.sh: one A8c idle-wake run (Prompt 12 Task 5 + Amendment 1). Measurement only.
#   scripts/run-wake.sh A1s|A1n|A2|A3|B|C     condition from config/wake.json (wakeprobe 120 s = 12000 wakes)
#     A1s/A1n  wakeprobe on guest CPU 1, standard pinning, host sampler on / off
#     A2, A3   wakeprobe on guest CPU 2 / 3, sampler on (exploratory)
#     B        keep-hot diagnostic: wakeprobe on CPU 1 (FIFO 60) + spinhot on the SAME CPU at FIFO 1, sampler on
#     C        variant V-A: each vCPU thread (results/qnx/a8c/vcpu-map.json) pinned to exactly one host CPU of
#              {0,2,4,6} with taskset -pc per TID (no sudo), other QEMU threads unchanged, readback stored;
#              the standard pinning is ALWAYS restored afterwards (scripts/pin-qemu.sh, also on failure/abort via a
#              trap) and verified TIMING-READY
#   scripts/run-wake.sh --clean               list and kill leftover wakeprobe/spinhot processes on the target
# Refuses unless pin-qemu.sh --verify says TIMING-READY before the run (C: before the variant is applied); the
# verdict after the run (C: after the restore) is stored too. Every target call is bounded by `timeout`; no answer
# within duration + margin -> exit 5 (STOP: look at the QEMU console). Outputs: results/raw/a8c/<run_id>/ (ignored;
# guest files sha256-verified, then removed from the target), results/logs/a8c-run-<run_id>.txt.
set -euo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "${REPO}"
T=scripts/target.sh
B=build/a8c
TD=/tmp/ballast_a8c
CFG=config/wake.json
cfg() { python3 -c "import json; v=json.load(open('${CFG}'))$1; print(' '.join(map(str, v)) if isinstance(v, list) else ('1' if v is True else '0' if v is False else v))"; }
if [ "${1:-}" = "--clean" ]; then
  timeout 60 "${T}" ssh root "mkdir -p ${TD}"; timeout 60 "${T}" put root scripts/target/a8c-wake.sh "${TD}/a8c-wake.sh"
  exec timeout 60 "${T}" ssh root "sh ${TD}/a8c-wake.sh clean; sh ${TD}/a8c-wake.sh check"
fi
[ $# -eq 1 ] || { echo "usage: $0 A1s|A1n|A2|A3|B|C | --clean" >&2; exit 2; }
SC="$1"
case "${SC}" in A1s | A1n | A2 | A3 | B | C) ;; *) echo "error: condition must be A1s, A1n, A2, A3, B or C" >&2; exit 2 ;; esac

DUR="$(cfg "['runs']['duration_s']")"; MARGIN="$(cfg "['runs']['unresponsive_margin_s']")"
PRIO="$(cfg "['wakeprobe']['priority']")"; PER="$(cfg "['wakeprobe']['period_us']")"; LEAD="$(cfg "['wakeprobe']['lead_us']")"
CAP="$(cfg "['wakeprobe']['capacity']")"; HPRIO="$(cfg "['spinhot']['priority']")"; HEXTRA="$(cfg "['spinhot']['max_extra_s']")"
CPU="$(cfg "['conditions']['${SC}']['cpu']")"; SAMP="$(cfg "['conditions']['${SC}']['sampler']")"
HOT="$(cfg "['conditions']['${SC}']['hot']")"; VAR="$(cfg "['conditions']['${SC}']['variant']")"
SI="$(cfg "['sampler']['interval_ms']")"; SM="$(cfg "['sampler']['missed_ms']")"; SW="$(cfg "['sampler']['watch_cpus']" | tr ' ' ',')"

verify() { # prints "VERDICT LOGPATH"
  local out v l
  out="$(scripts/pin-qemu.sh --verify 2>&1 || true)"
  v="$(printf '%s\n' "${out}" | sed -n 's/^VERDICT: //p' | tail -1)"
  l="$(ls -t results/logs/pin-*-verify-*.txt 2> /dev/null | head -1)"
  echo "${v%% *} ${l}"
}
read -r VB LB <<< "$(verify)"
if [ "${VB}" != "TIMING-READY" ]; then echo "REFUSED: pin-qemu.sh --verify verdict '${VB}' (log ${LB})" >&2; exit 3; fi

RUN="a8c-W${SC}-$(date +%Y%m%dT%H%M%S)"
RAW="results/raw/a8c/${RUN}"
LOG="results/logs/a8c-run-${RUN}.txt"
mkdir -p "${RAW}" results/logs
M="${RAW}/meta.txt"
note() { echo "$*" >> "${LOG}"; }
meta() { echo "$1=$2" >> "${M}"; }
: > "${LOG}"
note "# A8c wake run ${RUN}: condition ${SC}; host $(date -Iseconds)"
PID="$(cat qnx-vm/output/qemu.pid)"
meta run_id "${RUN}"; meta condition "${SC}"; meta cpu "${CPU}"; meta requested_duration_s "${DUR}"; meta host_start "$(date -Iseconds)"
meta git_head "$(git rev-parse --short HEAD)"; meta config_wake_sha256 "$(sha256sum "${CFG}" | cut -d' ' -f1)"
meta qemu_pid "${PID}"; meta qemu_start_time "$(awk '{print $22}' "/proc/${PID}/stat")"
meta timing_before "${VB}"; meta timing_before_log "${LB}"; meta sampler "$([ "${SAMP}" = 1 ] && echo yes || echo no)"
meta hot "$([ "${HOT}" = 1 ] && echo yes || echo no)"; meta variant "${VAR}"

tssh() { local s="$1"; shift; timeout "${s}" "${T}" ssh root "$@"; }
SPID=""
VA_APPLIED=0
restore_va() { # restore the standard pinning and verify (idempotent)
  [ "${VA_APPLIED}" = 1 ] || return 0
  VA_APPLIED=0
  scripts/pin-qemu.sh > "${RAW}/restore-apply.txt" 2>&1 || true
  local rv rl
  read -r rv rl <<< "$(verify)"
  meta variant_restore_apply_log "$(ls -t results/logs/pin-*-apply-*.txt 2> /dev/null | head -1)"
  meta variant_restored "${rv}"; meta variant_restored_log "${rl}"
  note "variant V-A restored: standard pinning re-applied; verify ${rv} (${rl})"
}
cleanup() {
  local rc=$?
  [ -n "${SPID}" ] && kill -TERM "${SPID}" 2> /dev/null || true
  restore_va
  exit "${rc}"
}
trap cleanup EXIT
trap 'exit 130' INT TERM
stop5() { echo "STOP: $*" | tee -a "${LOG}" >&2; meta stop_reason "$*"; exit 5; }

# target state before, binaries
tssh 60 "mkdir -p ${TD}" || stop5 "target not reachable before the run"
timeout 60 "${T}" put root scripts/target/a8c-wake.sh "${TD}/a8c-wake.sh" || stop5 "cannot copy a8c-wake.sh"
pre="$(tssh 60 "sh ${TD}/a8c-wake.sh check")" || stop5 "target check failed"
note "--- target check before"; note "${pre}"
if printf '%s\n' "${pre}" | sed -n '/check: processes:/,/check: \/dev\/shmem/p' | grep -vqE 'check:|none'; then
  echo "REFUSED: processes on the target before the run (scripts/run-wake.sh --clean)" | tee -a "${LOG}" >&2; meta refused leftovers; exit 4
fi
meta boot_id "$(tssh 30 'cat /dev/shmem/ballast_boot_id 2>/dev/null || echo NONE')"
(cd "${B}" && sha256sum -c --quiet SHA256SUMS) || { echo "error: build/a8c does not match SHA256SUMS; rebuild" >&2; exit 1; }
for f in wakeprobe spinhot; do timeout 60 "${T}" put root "${B}/${f}" "${TD}/${f}"; done
tssh 30 "chmod 755 ${TD}/wakeprobe ${TD}/spinhot"
ts="$(tssh 60 "cd ${TD} && openssl dgst -sha256 wakeprobe spinhot")"
for f in wakeprobe spinhot; do
  h="$(sha256sum "${B}/${f}" | cut -d' ' -f1)"
  printf '%s\n' "${ts}" | grep -aq "(${f})= ${h}" || stop5 "target copy of ${f} differs"
  meta "target_sha256_${f}" "${h}"
done
note "target copies verified (sha256): wakeprobe spinhot"

# variant V-A (C only): per-TID affinity from the observed mapping, read back
if [ "${VAR}" = "V-A" ]; then
  MAPF="$(cfg "['variant_va']['vcpu_map']")"
  read -r MPID MSTART MSTAT <<< "$(python3 -c "import json; m=json.load(open('${MAPF}')); print(m['qemu_pid'], m['qemu_start_time_ticks'], m['status'])")"
  [ "${MPID}" = "${PID}" ] && [ "${MSTART}" = "$(awk '{print $22}' "/proc/${PID}/stat")" ] && [ "${MSTAT}" = ok ] || stop5 "vcpu-map.json is not for this QEMU process (pid/start time) or not ok"
  meta vcpu_map_sha256 "$(sha256sum "${MAPF}" | cut -d' ' -f1)"
  VA_APPLIED=1
  for k in 0 1 2 3; do
    tid="$(python3 -c "import json; print(json.load(open('${MAPF}'))['mapping_guest_cpu_to_tid']['${k}'])")"
    hc="$(cfg "['variant_va']['host_cpus_by_guest_cpu']['${k}']")"
    if ! taskset -pc "${hc}" "${tid}" >> "${RAW}/variant-apply.txt" 2>&1; then stop5 "taskset -pc ${hc} ${tid} failed (privileges?)"; fi
  done
  ok=1
  : > "${RAW}/variant-readback.txt"
  for t in /proc/"${PID}"/task/*; do
    tid="$(basename "${t}")"; lst="$(sed -n 's/^Cpus_allowed_list:[[:space:]]*//p' "${t}/status")"
    want="$(python3 -c "
import json; m=json.load(open('${MAPF}'))['mapping_guest_cpu_to_tid']; h=json.load(open('${CFG}'))['variant_va']['host_cpus_by_guest_cpu']
inv={str(v):k for k,v in m.items()}; print(h[inv['${tid}']] if '${tid}' in inv else '0,2,4,6')")"
    echo "${tid} $(cat "${t}/comm") ${lst} want ${want}" >> "${RAW}/variant-readback.txt"
    [ "${lst}" = "${want}" ] || ok=0
  done
  meta variant_readback "$([ "${ok}" = 1 ] && echo OK || echo MISMATCH)"
  scripts/pin-qemu.sh --verify > "${RAW}/variant-verify.txt" 2>&1 || true
  note "variant V-A applied; readback $([ "${ok}" = 1 ] && echo OK || echo MISMATCH):"; cat "${RAW}/variant-readback.txt" >> "${LOG}"
  [ "${ok}" = 1 ] || stop5 "variant V-A readback mismatch"
fi

# host sampler
if [ "${SAMP}" = 1 ]; then
  python3 scripts/host-sampler.py --out "${RAW}/host" --duration 3600 --interval-ms "${SI}" --missed-ms "${SM}" --watch "${SW}" 2>> "${LOG}" &
  SPID=$!
  sleep 1
  kill -0 "${SPID}" 2> /dev/null || stop5 "host sampler did not start"
  note "host sampler started (pid ${SPID})"
fi

# the run
HOTARGS=""
[ "${HOT}" = 1 ] && HOTARGS="${CPU} ${HPRIO} $((DUR + HEXTRA))"
T0="$(date +%s)"
note "--- target"
set +e
tssh "$((DUR + MARGIN + 15))" "sh ${TD}/a8c-wake.sh probe ${RUN} ${CPU} ${PRIO} ${DUR} ${PER} ${LEAD} ${CAP} ${HOTARGS}" >> "${LOG}" 2>&1
rc=$?
set -e
[ "${rc}" -ne 124 ] || stop5 "guest did not answer within duration + ${MARGIN} s"
T1="$(date +%s)"
meta run_exit "${rc}"; meta wall_s "$((T1 - T0))"

# fetch guest output, verify, remove target copy
mkdir -p "${RAW}/guest"
n=0
for src in $(sed -n "s/^SHA2\{0,1\}-\{0,1\}256(\(\/dev\/shmem\/ballast_diag_${RUN}_[^)]*\))= .*/\1/p" "${LOG}"); do
  dst="${RAW}/guest/$(basename "${src}")"
  timeout 120 "${T}" get root "${src}" "${dst}"
  want="$(sed -n "s|^SHA2\{0,1\}-\{0,1\}256(${src})= ||p" "${LOG}" | tail -1)"; got="$(sha256sum "${dst}" | cut -d' ' -f1)"
  if [ -n "${want}" ] && [ "${want}" = "${got}" ]; then
    tssh 30 "rm -f ${src}"; note "fetched $(basename "${src}") sha256 ${got} (verified; target copy removed)"; n=$((n + 1))
  else
    note "MISMATCH $(basename "${src}"): target ${want:-none} host ${got}; target copy kept"; meta fetch_mismatch "$(basename "${src}")"
  fi
done
meta guest_files "${n}"

# stop the sampler (bounded)
if [ -n "${SPID}" ]; then
  kill -TERM "${SPID}" 2> /dev/null || true
  for _ in $(seq 1 150); do kill -0 "${SPID}" 2> /dev/null || break; sleep 0.1; done
  if kill -0 "${SPID}" 2> /dev/null; then kill -KILL "${SPID}"; meta sampler_stop killed; else meta sampler_stop term; fi
  wait "${SPID}" 2> /dev/null || true
  SPID=""
fi

# variant restore before the final checks
restore_va

# target state after, timing after
post="$(tssh 60 "sh ${TD}/a8c-wake.sh check")" || stop5 "target check after the run failed"
note "--- target check after"; note "${post}"
if printf '%s\n' "${post}" | sed -n '/check: processes:/,/check: \/dev\/shmem/p' | grep -vqE 'check:|none'; then meta target_clean no; else meta target_clean yes; fi
if printf '%s\n' "${post}" | grep -q "ballast_diag_${RUN}"; then meta target_files_left yes; else meta target_files_left no; fi
read -r VA LA <<< "$(verify)"
meta timing_after "${VA}"; meta timing_after_log "${LA}"; meta host_end "$(date -Iseconds)"
note "timing before ${VB} (${LB}); after ${VA} (${LA})"
echo "run ${RUN} done (exit ${rc}); timing before ${VB} after ${VA}; log ${LOG}; raw ${RAW}"
[ "${VA}" = "TIMING-READY" ] || { echo "STOP: timing after the run is ${VA}" >&2; exit 6; }
exit "${rc}"
