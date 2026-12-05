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
#   scripts/run-wake.sh --study a8d N0a|S1|K0|T1|Q1|P1|N0b   A8d (Prompt 13) run from config/wake-a8d.json, binaries
#     build/a8d, outputs results/raw/a8d/<run_id>/ and results/logs/a8d-run-<run_id>.txt. In addition to the A8c
#     checks: host min_perf_pct read back and required to equal the condition's value (P1 100, others the
#     baseline); an idle precheck (two scripts/host-idle-snapshot.py snapshots host.precheck_s apart) requires the
#     deep-state usage of host CPUs 0-7 to rise (no idle limit held) or, for Q1, to stay flat (limit held);
#     one idle snapshot right before and one right after the probe (idle.jsonl; no periodic sampling) with the
#     thermal limit host.max_temp_c (at or above it: STOP, exit 7); guest first target (t0_us) stored in meta.
#     Conditions marked "skipped" in the config are refused (exit 2).
#   scripts/run-wake.sh --study a8e K2|K3   A8e (Prompt 14) exploratory W-K2/W-K3 from config/wake-a8e.json, binaries
#     build/a8e: wakeprobe on guest CPU 2 / 3 beside a keep-hot spinhot on the SAME CPU (FIFO 1); the A8d host
#     checks, snapshots and thermal limit apply unchanged; outputs results/raw/a8e/<run_id>/, results/logs/a8e-run-*.txt.
# Refuses unless pin-qemu.sh --verify says TIMING-READY before the run (C: before the variant is applied); the
# verdict after the run (C: after the restore) is stored too. Every target call is bounded by `timeout`; no answer
# within duration + margin -> exit 5 (STOP: look at the QEMU console). Outputs: results/raw/a8c/<run_id>/ (ignored;
# guest files sha256-verified, then removed from the target), results/logs/a8c-run-<run_id>.txt.
set -euo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "${REPO}"
T=scripts/target.sh
STUDY=a8c
if [ "${1:-}" = "--study" ]; then STUDY="${2:-}"; shift 2; fi
case "${STUDY}" in a8c | a8d | a8e) ;; *) echo "error: --study must be a8c, a8d or a8e" >&2; exit 2 ;; esac
B="build/${STUDY}"
TD=/tmp/ballast_a8c
CFG=config/wake.json
[ "${STUDY}" = a8d ] && CFG=config/wake-a8d.json
[ "${STUDY}" = a8e ] && CFG=config/wake-a8e.json
cfg() { python3 -c "import json; v=json.load(open('${CFG}'))$1; print(' '.join(map(str, v)) if isinstance(v, list) else ('1' if v is True else '0' if v is False else v))"; }
if [ "${1:-}" = "--clean" ]; then
  timeout 60 "${T}" ssh root "mkdir -p ${TD}"; timeout 60 "${T}" put root scripts/target/a8c-wake.sh "${TD}/a8c-wake.sh"
  exec timeout 60 "${T}" ssh root "sh ${TD}/a8c-wake.sh clean; sh ${TD}/a8c-wake.sh check"
fi
[ $# -eq 1 ] || { echo "usage: $0 A1s|A1n|A2|A3|B|C | --study a8d N0a|S1|K0|T1|Q1|P1|N0b | --study a8e K2|K3 | --clean" >&2; exit 2; }
SC="$1"
if [ "${STUDY}" = a8c ]; then
  case "${SC}" in A1s | A1n | A2 | A3 | B | C) ;; *) echo "error: condition must be A1s, A1n, A2, A3, B or C" >&2; exit 2 ;; esac
elif [ "${STUDY}" = a8e ]; then
  case "${SC}" in K2 | K3) ;; *) echo "error: a8e condition must be K2 or K3" >&2; exit 2 ;; esac
else
  case "${SC}" in N0a | S1 | K0 | T1 | Q1 | P1 | N0b) ;; *) echo "error: a8d condition must be N0a, S1, K0, T1, Q1, P1 or N0b" >&2; exit 2 ;; esac
  SKIP="$(python3 -c "import json; print(json.load(open('${CFG}'))['conditions']['${SC}'].get('skipped') or '')")"
  [ -z "${SKIP}" ] || { echo "REFUSED: condition ${SC} is skipped in ${CFG}: ${SKIP}" >&2; exit 2; }
fi

DUR="$(cfg "['runs']['duration_s']")"; MARGIN="$(cfg "['runs']['unresponsive_margin_s']")"
PRIO="$(cfg "['wakeprobe']['priority']")"; PER="$(cfg "['wakeprobe']['period_us']")"; LEAD="$(cfg "['wakeprobe']['lead_us']")"
CAP="$(cfg "['wakeprobe']['capacity']")"; HPRIO="$(cfg "['spinhot']['priority']")"; HEXTRA="$(cfg "['spinhot']['max_extra_s']")"
CPU="$(cfg "['conditions']['${SC}']['cpu']")"; SAMP="$(cfg "['conditions']['${SC}']['sampler']")"
HOT="$(cfg "['conditions']['${SC}']['hot']")"
if [ "${STUDY}" = a8c ]; then VAR="$(cfg "['conditions']['${SC}']['variant']")"; else VAR=None; fi
SI="$(cfg "['sampler']['interval_ms']")"; SM="$(cfg "['sampler']['missed_ms']")"; SW="$(cfg "['sampler']['watch_cpus']" | tr ' ' ',')"

verify() { # prints "VERDICT LOGPATH"
  local out v l
  out="$(scripts/pin-qemu.sh --verify 2>&1 || true)"
  v="$(printf '%s\n' "${out}" | sed -n 's/^VERDICT: //p' | tail -1)"
  l="$(ls -t results/logs/pin-*-verify-*.txt 2> /dev/null | sed -n 1p)"
  echo "${v%% *} ${l}"
}
read -r VB LB <<< "$(verify)"
if [ "${VB}" != "TIMING-READY" ]; then echo "REFUSED: pin-qemu.sh --verify verdict '${VB}' (log ${LB})" >&2; exit 3; fi

RUN="${STUDY}-W${SC}-$(date +%Y%m%dT%H%M%S)"
RAW="results/raw/${STUDY}/${RUN}"
LOG="results/logs/${STUDY}-run-${RUN}.txt"
mkdir -p "${RAW}" results/logs
M="${RAW}/meta.txt"
note() { echo "$*" >> "${LOG}"; }
meta() { echo "$1=$2" >> "${M}"; }
: > "${LOG}"
note "# ${STUDY} wake run ${RUN}: condition ${SC}; host $(date -Iseconds)"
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
  meta variant_restore_apply_log "$(ls -t results/logs/pin-*-apply-*.txt 2> /dev/null | sed -n 1p)"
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
(cd "${B}" && sha256sum -c --quiet SHA256SUMS) || { echo "error: ${B} does not match SHA256SUMS; rebuild" >&2; exit 1; }
for f in wakeprobe spinhot; do timeout 60 "${T}" put root "${B}/${f}" "${TD}/${f}"; done
tssh 30 "chmod 755 ${TD}/wakeprobe ${TD}/spinhot"
ts="$(tssh 60 "cd ${TD} && openssl dgst -sha256 wakeprobe spinhot")"
for f in wakeprobe spinhot; do
  h="$(sha256sum "${B}/${f}" | cut -d' ' -f1)"
  printf '%s\n' "${ts}" | grep -aq "(${f})= ${h}" || stop5 "target copy of ${f} differs"
  meta "target_sha256_${f}" "${h}"
done
note "target copies verified (sha256): wakeprobe spinhot"

# A8d host checks: setting readback, idle precheck, start snapshot (temperature limit)
IDLE_SNAP=scripts/host-idle-snapshot.py
if [ "${STUDY}" != a8c ]; then
  MPP_WANT="$(cfg "['conditions']['${SC}']['min_perf_pct']")"; DEEP_WANT="$(cfg "['conditions']['${SC}']['deep_idle']")"
  HCPUS="$(cfg "['host']['snapshot_cpus']")"; TLIM="$(cfg "['host']['max_temp_c']")"; PRE_S="$(cfg "['host']['precheck_s']")"
  PS=/sys/devices/system/cpu/intel_pstate
  MPP="$(cat ${PS}/min_perf_pct)"
  meta min_perf_pct "${MPP}"; meta no_turbo "$(cat ${PS}/no_turbo)"; meta max_perf_pct "$(cat ${PS}/max_perf_pct)"
  meta governor_cpu0 "$(cat /sys/devices/system/cpu/cpu0/cpufreq/scaling_governor)"
  meta epp_cpu0 "$(cat /sys/devices/system/cpu/cpu0/cpufreq/energy_performance_preference)"
  meta variant_tag "${SC}"; meta snapshot_cpus "${HCPUS}"; meta max_temp_c "${TLIM}"
  [ "${MPP}" = "${MPP_WANT}" ] || stop5 "host min_perf_pct is ${MPP}, condition ${SC} needs ${MPP_WANT} (setting not applied or not restored)"
  python3 "${IDLE_SNAP}" --out "${RAW}/precheck.jsonl" --label pre1 --cpus "${HCPUS}" >> "${LOG}" 2>&1 || stop5 "idle precheck snapshot failed"
  sleep "${PRE_S}"
  python3 "${IDLE_SNAP}" --out "${RAW}/precheck.jsonl" --label pre2 --cpus "${HCPUS}" >> "${LOG}" 2>&1 || stop5 "idle precheck snapshot failed"
  pc="$(python3 "${IDLE_SNAP}" --deep-flat "${RAW}/precheck.jsonl" --cpus "${HCPUS}" || true)"
  note "idle precheck: ${pc}"
  inc="$(printf '%s\n' "${pc}" | sed -n 's/^deep_usage_increase \([0-9]*\) .*/\1/p')"
  meta precheck_deep_usage "${inc}"
  if [ "${inc}" = 0 ]; then meta precheck_deep flat; else meta precheck_deep rises; fi
  [ -n "${inc}" ] || stop5 "idle precheck produced no result"
  if { [ "${DEEP_WANT}" = flat ] && [ "${inc}" != 0 ]; } || { [ "${DEEP_WANT}" = rises ] && [ "${inc}" = 0 ]; }; then
    stop5 "idle precheck: deep-state usage increase ${inc} over ${PRE_S} s, condition ${SC} needs '${DEEP_WANT}'"
  fi
  # permanent pre-trial thermal gate (user decision 2026-12-06; scripts/lib/thermal-gate.sh): abort on a bound overrun
  source scripts/lib/thermal-gate.sh
  tgate "${RAW}" >> "${LOG}" 2>&1 || { grc=$?; tail -1 "${LOG}" >&2; meta thermal_gate "abort ${grc}"; exit 8; }
  meta thermal_gate "$(tail -1 "${RAW}/gate.jsonl")"
  set +e
  python3 "${IDLE_SNAP}" --out "${RAW}/idle.jsonl" --label start --cpus "${HCPUS}" --max-temp-c "${TLIM}" >> "${LOG}" 2>&1
  trc=$?
  set -e
  if [ "${trc}" = 3 ]; then meta temperature_limit start; echo "STOP: temperature limit reached at the start of ${RUN}" | tee -a "${LOG}" >&2; exit 7; fi
  [ "${trc}" = 0 ] || stop5 "start idle snapshot failed (exit ${trc})"
fi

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
TEMP_END=0
if [ "${STUDY}" != a8c ]; then
  set +e
  python3 "${IDLE_SNAP}" --out "${RAW}/idle.jsonl" --label end --cpus "${HCPUS}" --max-temp-c "${TLIM}" >> "${LOG}" 2>&1
  trc=$?
  set -e
  if [ "${trc}" = 3 ]; then TEMP_END=1; meta temperature_limit end; elif [ "${trc}" != 0 ]; then meta end_snapshot_failed "${trc}"; fi
fi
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
if [ "${STUDY}" != a8c ]; then
  meta guest_t0_us "$(sed -n 's/^# t0_us=//p' "${RAW}"/guest/*_wake_cpu*.csv 2> /dev/null | head -1)"
  meta guest_clockperiod_nsec "$(sed -n 's/^# clockperiod_nsec=//p' "${RAW}"/guest/*_wake_cpu*.csv 2> /dev/null | head -1)"
fi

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
[ "${TEMP_END}" = 0 ] || { echo "STOP: temperature limit reached at the end of ${RUN}" | tee -a "${LOG}" >&2; exit 7; }
exit "${rc}"
