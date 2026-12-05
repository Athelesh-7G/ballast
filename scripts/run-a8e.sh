#!/usr/bin/env bash
# scripts/run-a8e.sh: one A8e run (Prompt 14 Task 2). Measurement only; the A8 harness is used UNCHANGED.
#   scripts/run-a8e.sh V0a|V1|V0b      the committed A8 harness via scripts/run-harness.sh RA <harness.duration_s>
#                                      (config/a8e.json); V1 with keep-hot spinners (spinhot FIFO 1) on guest CPUs
#                                      keephot.cpus, started before the harness and stopped after it
#   scripts/run-a8e.sh CHOT            dataset C-hot: calprobe (build/a8e, build/a8/a8.params; FIFO lka_prio on CPU
#                                      lka_cpu) calprobe.reps repetitions under keep-hot on keephot.cpus
#   scripts/run-a8e.sh FT              tool test (not a dataset): V1 procedure with a 20 s harness run
#   scripts/run-a8e.sh CFT             tool test (not a dataset): CHOT procedure with 3 repetitions
#   (W-K2/W-K3 run through scripts/run-wake.sh --study a8e K2|K3.)
# Every run: pin-qemu.sh --verify TIMING-READY before (else refused) and after; host min_perf_pct read back (must be
# host.min_perf_pct), every cpuidle state of CPUs 0-11 enabled, idle precheck (deep-state usage must rise), host idle
# snapshots right before and right after (scripts/host-idle-snapshot.py; thermal limit host.max_temp_c -> STOP, exit
# 7); guest boot id; target checked clean before and after (no harness, diag or spinhot process; no region).
# Harness runs: harness placement/priority read back with pidin during the run (thread 1 of lka_steer, actuator_gw,
# vehicle_plant against build/a8/a8.params); with keep-hot also the spinners (at start and during the run).
# Every target call is bounded; outputs: results/raw/a8e/<run_id>/ (ignored), results/logs/a8e-run-<run_id>.txt.
# Exit: 0 ok; 3 not TIMING-READY before; 4 target not clean before; 5 STOP (see log); 6 not TIMING-READY after;
# 7 temperature limit; 8 thermal gate bound exceeded (block aborted, scripts/lib/thermal-gate.sh).
set -euo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "${REPO}"
T=scripts/target.sh
CFG=config/a8e.json
B=build/a8e
PRM=build/a8/a8.params
TD=/tmp/ballast_a8e
# shellcheck source=scripts/lib/keephot.sh
source scripts/lib/keephot.sh
cfg() { python3 -c "import json; v=json.load(open('${CFG}'))$1; print(' '.join(map(str, v)) if isinstance(v, list) else ('1' if v is True else '0' if v is False else v))"; }
par() { sed -n "s/^$1=//p" "${PRM}"; }
[ $# -eq 1 ] || { echo "usage: $0 V0a|V1|V0b|CHOT|FT|CFT" >&2; exit 2; }
SC="$1"
case "${SC}" in V0a | V1 | V0b | CHOT | FT | CFT) ;; *) echo "error: condition must be V0a, V1, V0b, CHOT, FT or CFT" >&2; exit 2 ;; esac
HOT=0; { [ "${SC}" = V1 ] || [ "${SC}" = CHOT ] || [ "${SC}" = FT ] || [ "${SC}" = CFT ]; } && HOT=1
CAL=0; { [ "${SC}" = CHOT ] || [ "${SC}" = CFT ]; } && CAL=1
DUR="$(cfg "['harness']['duration_s']")"; [ "${SC}" = FT ] && DUR=20
MARGIN="$(cfg "['runs']['unresponsive_margin_s']")"; RBS="$(cfg "['harness']['readback_after_start_s']")"; [ "${SC}" = FT ] && RBS=8
KCPUS="$(cfg "['keephot']['cpus']")"; KPRIO="$(cfg "['keephot']['priority']")"; KEXTRA="$(cfg "['keephot']['max_extra_s']")"
HCPUS="$(cfg "['host']['snapshot_cpus']")"; TLIM="$(cfg "['host']['max_temp_c']")"; PRE_S="$(cfg "['host']['precheck_s']")"; MPP_WANT="$(cfg "['host']['min_perf_pct']")"
IDLE_SNAP=scripts/host-idle-snapshot.py

verify() { # prints "VERDICT LOGPATH"
  local out v l
  out="$(scripts/pin-qemu.sh --verify 2>&1 || true)"
  v="$(printf '%s\n' "${out}" | sed -n 's/^VERDICT: //p' | tail -1)"
  l="$(ls -t results/logs/pin-*-verify-*.txt 2> /dev/null | sed -n 1p)"
  echo "${v%% *} ${l}"
}
read -r VB LB <<< "$(verify)"
if [ "${VB}" != "TIMING-READY" ]; then echo "REFUSED: pin-qemu.sh --verify verdict '${VB}' (log ${LB})" >&2; exit 3; fi

RUN="a8e-${SC}-$(date +%Y%m%dT%H%M%S)"
RAW="results/raw/a8e/${RUN}"; { [ "${SC}" = FT ] || [ "${SC}" = CFT ]; } && RAW="results/raw/a8e/functional/${RUN}"
LOG="results/logs/a8e-run-${RUN}.txt"
mkdir -p "${RAW}" results/logs
KH_DIR="${RAW}"
M="${RAW}/meta.txt"
note() { echo "$*" >> "${LOG}"; }
meta() { echo "$1=$2" >> "${M}"; }
: > "${LOG}"
note "# A8e run ${RUN}: condition ${SC}; host $(date -Iseconds)"
PID="$(cat qnx-vm/output/qemu.pid)"
meta run_id "${RUN}"; meta condition "${SC}"; meta variant_tag "${SC}"; meta keephot "$([ "${HOT}" = 1 ] && echo "cpus ${KCPUS// /,} FIFO ${KPRIO}" || echo none)"
meta host_start "$(date -Iseconds)"; meta git_head "$(git rev-parse --short HEAD)"; meta config_a8e_sha256 "$(sha256sum "${CFG}" | cut -d' ' -f1)"
meta qemu_pid "${PID}"; meta qemu_start_time "$(awk '{print $22}' "/proc/${PID}/stat")"
meta timing_before "${VB}"; meta timing_before_log "${LB}"; meta sampler no

tssh() { local s="$1"; shift; timeout "${s}" "${T}" ssh root "$@"; }
HP=""
cleanup() {
  local rc=$?
  [ -n "${HP}" ] && kill -TERM "${HP}" 2> /dev/null || true
  if [ -n "${KH_PID:-}" ]; then kh_stop "${RUN}" > /dev/null 2>&1 || true; fi
  exit "${rc}"
}
trap cleanup EXIT
trap 'exit 130' INT TERM
stop5() { echo "STOP: $*" | tee -a "${LOG}" >&2; meta stop_reason "$*"; exit 5; }
target_state() { # prints the processes and the region on the target
  tssh 60 "pidin -f an 2>/dev/null | grep -E 'lka_steer|actuator_gw|vehicle_plant|vmode|spinhot|calprobe|wakeprobe|hiccup' | grep -v grep || echo 'processes: none'; ls /dev/shmem/ballast_a8_vehicle 2>/dev/null && echo 'REGION PRESENT' || echo 'region: none'; ls /dev/shmem | grep -E 'ballast_diag_a8e|ballast_run_' || echo 'diag/run files: none'"
}

# host checks: setting readback, cpuidle enabled, idle precheck, start snapshot (temperature limit)
PS=/sys/devices/system/cpu/intel_pstate
MPP="$(cat ${PS}/min_perf_pct)"
meta min_perf_pct "${MPP}"; meta no_turbo "$(cat ${PS}/no_turbo)"; meta max_perf_pct "$(cat ${PS}/max_perf_pct)"
meta governor_cpu0 "$(cat /sys/devices/system/cpu/cpu0/cpufreq/scaling_governor)"
meta epp_cpu0 "$(cat /sys/devices/system/cpu/cpu0/cpufreq/energy_performance_preference)"
DIS="$(for s in /sys/devices/system/cpu/cpu[0-9]*/cpuidle/state*/disable; do [ "$(cat "$s")" = 0 ] || echo "$s"; done | wc -l)"
meta cpuidle_disabled_states "${DIS}"; meta snapshot_cpus "${HCPUS}"; meta max_temp_c "${TLIM}"
[ "${MPP}" = "${MPP_WANT}" ] || stop5 "host min_perf_pct is ${MPP}, A8e needs ${MPP_WANT}"
[ "${DIS}" = 0 ] || stop5 "${DIS} cpuidle states are disabled on the host"
python3 "${IDLE_SNAP}" --out "${RAW}/precheck.jsonl" --label pre1 --cpus "${HCPUS}" >> "${LOG}" 2>&1 || stop5 "idle precheck snapshot failed"
sleep "${PRE_S}"
python3 "${IDLE_SNAP}" --out "${RAW}/precheck.jsonl" --label pre2 --cpus "${HCPUS}" >> "${LOG}" 2>&1 || stop5 "idle precheck snapshot failed"
pc="$(python3 "${IDLE_SNAP}" --deep-flat "${RAW}/precheck.jsonl" --cpus "${HCPUS}" || true)"
note "idle precheck: ${pc}"
inc="$(printf '%s\n' "${pc}" | sed -n 's/^deep_usage_increase \([0-9]*\) .*/\1/p')"
[ -n "${inc}" ] || stop5 "idle precheck produced no result"
meta precheck_deep_usage "${inc}"; if [ "${inc}" = 0 ]; then meta precheck_deep flat; else meta precheck_deep rises; fi
[ "${inc}" != 0 ] || stop5 "idle precheck: deep-state usage did not rise (an idle limit is held on the host?)"

# target state before
tssh 60 "mkdir -p ${TD}" || stop5 "target not reachable before the run"
pre="$(target_state)" || stop5 "target state check failed"
note "--- target state before"; note "${pre}"
if printf '%s\n' "${pre}" | grep -qvE '^processes: none$|^region: none$|^diag/run files: none$'; then
  echo "REFUSED: target not clean before the run (scripts/run-harness.sh --clean; scripts/lib/keephot.sh clean)" | tee -a "${LOG}" >&2; meta refused leftovers; exit 4
fi
meta boot_id "$(tssh 30 'cat /dev/shmem/ballast_boot_id 2>/dev/null || echo NONE')"
(cd "${B}" && sha256sum -c --quiet SHA256SUMS) || { echo "error: ${B} does not match SHA256SUMS; rebuild" >&2; exit 1; }
(cd build/a8 && sha256sum -c --quiet SHA256SUMS) || { echo "error: build/a8 does not match SHA256SUMS" >&2; exit 1; }
meta build_a8_sha256sums "$(sha256sum build/a8/SHA256SUMS | cut -d' ' -f1)"
timeout 60 "${T}" put root scripts/target/keephot.sh "${TD}/keephot.sh" || stop5 "cannot copy keephot.sh"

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

# keep-hot spinners (before the workload)
if [ "${HOT}" = 1 ]; then
  h="$(kh_install "${B}")" || stop5 "keep-hot install failed"
  meta target_sha256_spinhot "${h}"
  KMAX=$((DUR + KEXTRA))
  if kh_start "${RUN}" "${KPRIO}" "${KMAX}" ${KCPUS}; then meta keephot_start_readback OK; else meta keephot_start_readback FAIL; stop5 "keep-hot spinners not ready or readback mismatch"; fi
  note "keep-hot spinners started on CPUs ${KCPUS} (FIFO ${KPRIO}, self-stop after ${KMAX} s); readback OK"
fi

T0="$(date +%s)"
rc=0
if [ "${CAL}" = 1 ]; then
  REPS="$(cfg "['calprobe']['reps']")"; [ "${SC}" = CFT ] && REPS=3; EXN="$(cfg "['calprobe']['exec_n']")"; SET="$(cfg "['calprobe']['set']")"
  for f in calprobe; do timeout 60 "${T}" put root "${B}/${f}" "${TD}/${f}"; done
  timeout 60 "${T}" put root "${PRM}" "${TD}/a8.params"
  tssh 30 "chmod 755 ${TD}/calprobe"
  ts="$(tssh 60 "cd ${TD} && openssl dgst -sha256 calprobe a8.params")"
  for f in calprobe a8.params; do
    hh="$( { [ "${f}" = a8.params ] && sha256sum "${PRM}" || sha256sum "${B}/${f}"; } | cut -d' ' -f1)"
    printf '%s\n' "${ts}" | grep -aq "(${f})= ${hh}" || stop5 "target copy of ${f} differs"
    meta "target_sha256_${f}" "${hh}"
  done
  meta reps "${REPS}"; meta exec_n "${EXN}"; meta set "${SET}"
  bound=$((REPS * (EXN + 40) / 100 + MARGIN + 30))
  note "--- target: calprobe ${SET} reps ${REPS} exec_n ${EXN} (bound ${bound} s)"
  tssh "${bound}" "cd ${TD} && ./calprobe --params ${TD}/a8.params --run-id ${RUN} --set ${SET} --reps ${REPS} --exec-n ${EXN}; echo calprobe exit=\$?; for f in /dev/shmem/ballast_diag_${RUN}_*; do openssl dgst -sha256 \$f; done" >> "${LOG}" 2>&1 &
  HP=$!
  sleep 20
  if kh_readback "${RUN}" "${KPRIO}"; then meta keephot_mid_readback OK; else meta keephot_mid_readback FAIL; fi
  set +e; wait "${HP}"; rc=$?; set -e; HP=""
  [ "${rc}" -ne 124 ] || stop5 "guest did not answer within the bound ${bound} s"
  grep -q "^calprobe exit=0" "${LOG}" || rc=1
else
  meta harness_duration_s "${DUR}"
  note "--- scripts/run-harness.sh RA ${DUR} (unchanged)"
  timeout "$((DUR + MARGIN + 180))" scripts/run-harness.sh RA "${DUR}" > "${RAW}/harness-stdout.txt" 2>&1 &
  HP=$!
  # readback during the run: wait until the three harness processes exist, then RBS seconds more
  EXP="lka_steer:$(par lka_prio):f:$(printf '0x%08x' $((1 << $(par lka_cpu)))) actuator_gw:$(par gw_prio):f:$(printf '0x%08x' $((1 << $(par gw_cpu)))) vehicle_plant:$(par plant_prio):f:$(printf '0x%08x' $((1 << $(par plant_cpu))))"
  meta placement_expected "${EXP// /;}"
  seen=0
  for _ in $(seq 1 40); do
    kill -0 "${HP}" 2> /dev/null || break
    if tssh 20 "pidin -f an | grep -c -E 'lka_steer|actuator_gw|vehicle_plant'" 2> /dev/null | grep -qx 3; then seen=1; break; fi
    sleep 2
  done
  if [ "${seen}" = 1 ]; then
    sleep "${RBS}"
    { echo "# harness readback $(date -Iseconds) (${RBS} s after the processes were seen)"; tssh 60 "sh ${TD}/keephot.sh harness ${EXP}" 2>&1 || true; } >> "${RAW}/harness-readback.txt"
    if tail -1 "${RAW}/harness-readback.txt" | grep -q "^harness readback OK"; then meta placement_readback OK; else meta placement_readback MISMATCH; fi
    if [ "${HOT}" = 1 ]; then if kh_readback "${RUN}" "${KPRIO}"; then meta keephot_mid_readback OK; else meta keephot_mid_readback FAIL; fi; fi
  else
    meta placement_readback NOT_SEEN
  fi
  set +e; wait "${HP}"; rc=$?; set -e; HP=""
  cat "${RAW}/harness-stdout.txt" >> "${LOG}"
  [ "${rc}" -ne 124 ] || stop5 "run-harness.sh did not finish within its bound"
fi
T1="$(date +%s)"
meta run_exit "${rc}"; meta wall_s "$((T1 - T0))"

# keep-hot stop (after the workload), pidin verification
if [ "${HOT}" = 1 ]; then
  if kh_stop "${RUN}"; then meta keephot_stop OK; else meta keephot_stop FAIL; fi
  cat "${RAW}/keephot-hold.txt" "${RAW}/keephot-stop.txt" >> "${LOG}" 2> /dev/null || true
fi

# end snapshot (temperature)
TEMP_END=0
set +e
python3 "${IDLE_SNAP}" --out "${RAW}/idle.jsonl" --label end --cpus "${HCPUS}" --max-temp-c "${TLIM}" >> "${LOG}" 2>&1
trc=$?
set -e
if [ "${trc}" = 3 ]; then TEMP_END=1; meta temperature_limit end; elif [ "${trc}" != 0 ]; then meta end_snapshot_failed "${trc}"; fi

# outputs
if [ "${CAL}" = 1 ]; then
  mkdir -p "${RAW}/guest"; n=0
  for src in $(sed -n "s/^SHA2\{0,1\}-\{0,1\}256(\(\/dev\/shmem\/ballast_diag_${RUN}_[^)]*\))= .*/\1/p" "${LOG}"); do
    dst="${RAW}/guest/$(basename "${src}")"
    timeout 120 "${T}" get root "${src}" "${dst}"
    want="$(sed -n "s|^SHA2\{0,1\}-\{0,1\}256(${src})= ||p" "${LOG}" | tail -1)"; got="$(sha256sum "${dst}" | cut -d' ' -f1)"
    if [ -n "${want}" ] && [ "${want}" = "${got}" ]; then tssh 30 "rm -f ${src}"; note "fetched $(basename "${src}") sha256 ${got} (verified; target copy removed)"; n=$((n + 1))
    else note "MISMATCH $(basename "${src}"): target ${want:-none} host ${got}; target copy kept"; meta fetch_mismatch "$(basename "${src}")"; fi
  done
  meta guest_files "${n}"
  meta guest_start_ns "$(grep -v '^#' "${RAW}"/guest/*_calprobe_*[!c].csv 2> /dev/null | sed -n 2p | cut -d, -f2)"
else
  HRUN="$(sed -n 's/^run \(a8-RA-[0-9T]*\) done.*/\1/p' "${RAW}/harness-stdout.txt" | tail -1)"
  [ -n "${HRUN}" ] || stop5 "harness run id not found in run-harness.sh output"
  meta harness_run_id "${HRUN}"; meta harness_log "results/logs/a8-run-${HRUN}.txt"
  mkdir -p "${RAW}/harness"
  for f in results/raw/a8/"${HRUN}"/*; do
    cp -p "${f}" "${RAW}/harness/"
    [ "$(sha256sum < "${f}")" = "$(sha256sum < "${RAW}/harness/$(basename "${f}")")" ] || stop5 "copy of ${f} differs"
  done
  note "harness raw files copied to ${RAW}/harness/ (sha256 verified; originals kept in results/raw/a8/${HRUN}/)"
  meta guest_t0_us "$(sed -n 's/^t0_us=//p' "${RAW}/harness/lka_steer.meta")"
fi

# target state after, timing after
post="$(target_state)" || stop5 "target state check after the run failed"
note "--- target state after"; note "${post}"
if printf '%s\n' "${post}" | grep -qvE '^processes: none$|^region: none$|^diag/run files: none$'; then meta target_clean no; else meta target_clean yes; fi
read -r VA LA <<< "$(verify)"
meta timing_after "${VA}"; meta timing_after_log "${LA}"; meta host_end "$(date -Iseconds)"
note "timing before ${VB} (${LB}); after ${VA} (${LA})"
echo "run ${RUN} done (exit ${rc}); timing before ${VB} after ${VA}; log ${LOG}; raw ${RAW}"
[ "${VA}" = "TIMING-READY" ] || { echo "STOP: timing after the run is ${VA}" >&2; exit 6; }
[ "${TEMP_END}" = 0 ] || { echo "STOP: temperature limit reached at the end of ${RUN}" | tee -a "${LOG}" >&2; exit 7; }
grep -q "^target_clean=yes" "${M}" || { echo "STOP: target not clean after ${RUN} (see ${LOG})" | tee -a "${LOG}" >&2; exit 5; }
exit "${rc}"
