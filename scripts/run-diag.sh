#!/usr/bin/env bash
# scripts/run-diag.sh: one A8b baseline-noise run (Prompt 11 rev 2, Task 5.3). Measurement only.
#   scripts/run-diag.sh H0     guest idle, host sampler only                          (runs.duration_s)
#   scripts/run-diag.sh H1     one hiccup spinner (hiccup.h1_cpus) + host sampler
#   scripts/run-diag.sh H2     three hiccup spinners at once (hiccup.h2_cpus) + host sampler
#   scripts/run-diag.sh H3s    the committed A8 harness, scripts/run-harness.sh RA <duration> unchanged, + sampler
#   scripts/run-diag.sh H3n    the same WITHOUT the host sampler
#   scripts/run-diag.sh CAL    calibration repeatability: calprobe C-idle, then C-load with spinners + sampler
#   scripts/run-diag.sh --clean   list and kill leftover diag processes on the target
# Parameters come only from config/diag.json. Refuses unless scripts/pin-qemu.sh --verify says TIMING-READY; the
# verdict is checked again after the run and both are stored in results/raw/a8b/<run_id>/meta.txt. Every target
# call is bounded by `timeout`; if the guest does not answer within the run's duration + runs.unresponsive_margin_s
# the script stops with exit 5 (STOP: look at the QEMU console). Outputs: results/raw/a8b/<run_id>/ (ignored by git;
# guest files sha256-verified, then removed from the target), results/logs/a8b-run-<run_id>.txt.
# H3s/H3n: run-harness.sh writes its own results/raw/a8/<harness_run>/ and log; this script copies (never moves)
# the harness raw files into results/raw/a8b/<run_id>/harness/ and verifies the copies by sha256.
set -euo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "${REPO}"
T=scripts/target.sh
B=build/a8b
TD=/tmp/ballast_a8b
CFG=config/diag.json
cfg() { python3 -c "import json; v=json.load(open('${CFG}'))$1; print(' '.join(map(str, v)) if isinstance(v, list) else v)"; }
if [ "${1:-}" = "--clean" ]; then
  timeout 60 "${T}" ssh root "test -f ${TD}/a8b-diag.sh" || timeout 60 "${T}" put root scripts/target/a8b-diag.sh "${TD}/a8b-diag.sh"
  exec timeout 60 "${T}" ssh root "sh ${TD}/a8b-diag.sh clean; sh ${TD}/a8b-diag.sh check"
fi
[ $# -eq 1 ] || { echo "usage: $0 H0|H1|H2|H3s|H3n|CAL | --clean" >&2; exit 2; }
SC="$1"
case "${SC}" in H0 | H1 | H2 | H3s | H3n | CAL) ;; *) echo "error: scenario must be H0, H1, H2, H3s, H3n or CAL" >&2; exit 2 ;; esac

DUR="$(cfg "['runs']['duration_s']")"; MARGIN="$(cfg "['runs']['unresponsive_margin_s']")"
THR="$(cfg "['hiccup']['threshold_us']")"; CAP="$(cfg "['hiccup']['capacity']")"; BINS="$(cfg "['hiccup']['hist_bins']")"
TOL="$(cfg "['hiccup']['timebase_tolerance']")"; PRIO="$(cfg "['hiccup']['priority']")"
SI="$(cfg "['sampler']['interval_ms']")"; SM="$(cfg "['sampler']['missed_ms']")"; SW="$(cfg "['sampler']['watch_cpus']" | tr ' ' ',')"

verify() { # prints "VERDICT LOGPATH"
  local out v l
  out="$(scripts/pin-qemu.sh --verify 2>&1 || true)"
  v="$(printf '%s\n' "${out}" | sed -n 's/^VERDICT: //p' | tail -1)"
  l="$(ls -t results/logs/pin-*-verify-*.txt 2> /dev/null | sed -n 1p)"
  echo "${v:-NONE} ${l}"
}
read -r VB LB <<< "$(verify)"
if [ "${VB}" != "TIMING-READY" ]; then echo "REFUSED: pin-qemu.sh --verify verdict '${VB}' (log ${LB})" >&2; exit 3; fi

RUN="a8b-${SC}-$(date +%Y%m%dT%H%M%S)"
RAW="results/raw/a8b/${RUN}"
LOG="results/logs/a8b-run-${RUN}.txt"
mkdir -p "${RAW}" results/logs
M="${RAW}/meta.txt"
note() { echo "$*" >> "${LOG}"; }
meta() { echo "$1=$2" >> "${M}"; }
: > "${LOG}"
note "# A8b run ${RUN}: scenario ${SC}; host $(date -Iseconds)"
meta run_id "${RUN}"; meta scenario "${SC}"; meta requested_duration_s "${DUR}"; meta host_start "$(date -Iseconds)"
meta git_head "$(git rev-parse --short HEAD)"; meta config_diag_sha256 "$(sha256sum "${CFG}" | cut -d' ' -f1)"
meta qemu_pid "$(cat qnx-vm/output/qemu.pid)"; meta timing_before "${VB}"; meta timing_before_log "${LB}"
meta sampler "$([ "${SC}" = H3n ] && echo no || echo yes)"

tssh() { # bounded target call: tssh SECONDS 'command'
  local s="$1"; shift
  timeout "${s}" "${T}" ssh root "$@"
}
stop5() { echo "STOP: $*" | tee -a "${LOG}" >&2; meta stop_reason "$*"; [ -n "${SPID:-}" ] && kill -TERM "${SPID}" 2> /dev/null || true; exit 5; }

# target state before
tssh 60 "mkdir -p ${TD}" || stop5 "target not reachable before the run"
timeout 60 "${T}" put root scripts/target/a8b-diag.sh "${TD}/a8b-diag.sh" || stop5 "cannot copy a8b-diag.sh"
pre="$(tssh 60 "sh ${TD}/a8b-diag.sh check")" || stop5 "target check failed"
note "--- target check before"; note "${pre}"
if printf '%s\n' "${pre}" | sed -n '/check: processes:/,/check: \/dev\/shmem/p' | grep -vqE 'check:|none'; then
  echo "REFUSED: processes on the target before the run (scripts/run-diag.sh --clean)" | tee -a "${LOG}" >&2; meta refused leftovers; exit 4
fi
meta boot_id "$(tssh 30 'cat /dev/shmem/ballast_boot_id 2>/dev/null || echo NONE')"

# binaries for the guest diagnostics
if [ "${SC}" = H1 ] || [ "${SC}" = H2 ] || [ "${SC}" = CAL ]; then
  (cd "${B}" && sha256sum -c --quiet SHA256SUMS) || { echo "error: build/a8b does not match SHA256SUMS; rebuild" >&2; exit 1; }
  files="hiccup calprobe"
  timeout 60 "${T}" put root "${B}/hiccup" "${TD}/hiccup"; timeout 60 "${T}" put root "${B}/calprobe" "${TD}/calprobe"
  if [ "${SC}" = CAL ]; then
    PRM="$(cfg "['calprobe']['params']")"
    grep -q " $(basename "${PRM}")\$" build/a8/SHA256SUMS && (cd build/a8 && sha256sum -c --quiet --ignore-missing SHA256SUMS) || { echo "error: ${PRM} not verified by build/a8/SHA256SUMS" >&2; exit 1; }
    timeout 60 "${T}" put root "${PRM}" "${TD}/a8.params"; files="${files} a8.params"
    meta calprobe_params_sha256 "$(sha256sum "${PRM}" | cut -d' ' -f1)"
  fi
  tssh 30 "chmod 755 ${TD}/hiccup ${TD}/calprobe"
  ts="$(tssh 60 "cd ${TD} && for f in ${files}; do openssl dgst -sha256 \$f; done")"
  for f in ${files}; do
    h="$( { [ "${f}" = a8.params ] && sha256sum "${PRM}" || sha256sum "${B}/${f}"; } | cut -d' ' -f1)"
    printf '%s\n' "${ts}" | grep -aq "(${f})= ${h}" || stop5 "target copy of ${f} differs"
    meta "target_sha256_${f}" "${h}"
  done
  note "target copies verified (sha256): ${files}"
fi

# host sampler (all but H3n)
SPID=""
if [ "${SC}" != H3n ]; then
  python3 scripts/host-sampler.py --out "${RAW}/host" --duration 3600 --interval-ms "${SI}" --missed-ms "${SM}" --watch "${SW}" 2>> "${LOG}" &
  SPID=$!
  sleep 1
  kill -0 "${SPID}" 2> /dev/null || stop5 "host sampler did not start"
  note "host sampler started (pid ${SPID})"
fi

# the run
T0="$(date +%s)"
rc=0
case "${SC}" in
  H0) note "--- H0: guest idle for ${DUR} s"; sleep "${DUR}" ;;
  H1 | H2)
    CPUS="$(cfg "['hiccup']['$([ "${SC}" = H1 ] && echo h1_cpus || echo h2_cpus)']")"
    meta cpus "${CPUS// /,}"
    note "--- target"
    set +e
    tssh "$((DUR + MARGIN + 15))" "sh ${TD}/a8b-diag.sh hiccup ${RUN} ${DUR} ${THR} ${CAP} ${BINS} ${TOL} ${PRIO} ${CPUS}" >> "${LOG}" 2>&1
    rc=$?
    set -e
    [ "${rc}" -ne 124 ] || stop5 "guest did not answer within duration + ${MARGIN} s"
    ;;
  CAL)
    REPS="$(cfg "['calprobe']['reps']")"; EXN="$(cfg "['calprobe']['exec_n']")"; LPRIO="$(cfg "['calprobe']['load_priority']")"
    LDUR="$(cfg "['calprobe']['load_duration_s']")"; LCPUS="$(cfg "['calprobe']['load_cpus']")"
    meta cpus "${LCPUS// /,}"; meta reps "${REPS}"; meta exec_n "${EXN}"
    bound=$((2 * REPS * (EXN + 40) / 100 + LDUR + MARGIN + 15))
    note "--- target (bound ${bound} s)"
    set +e
    tssh "${bound}" "sh ${TD}/a8b-diag.sh cal ${RUN} ${TD}/a8.params ${REPS} ${EXN} ${LPRIO} ${LDUR} ${THR} ${CAP} ${BINS} ${TOL} ${LCPUS}" >> "${LOG}" 2>&1
    rc=$?
    set -e
    [ "${rc}" -ne 124 ] || stop5 "guest did not answer within the bound ${bound} s"
    ;;
  H3s | H3n)
    note "--- scripts/run-harness.sh RA ${DUR} (unchanged)"
    set +e
    timeout "$((DUR + MARGIN + 180))" scripts/run-harness.sh RA "${DUR}" > "${RAW}/harness-stdout.txt" 2>&1
    rc=$?
    set -e
    cat "${RAW}/harness-stdout.txt" >> "${LOG}"
    [ "${rc}" -ne 124 ] || stop5 "run-harness.sh did not finish within its bound"
    HRUN="$(sed -n 's/^run \(a8-RA-[0-9T]*\) done.*/\1/p' "${RAW}/harness-stdout.txt" | tail -1)"
    [ -n "${HRUN}" ] || stop5 "harness run id not found in run-harness.sh output"
    meta harness_run_id "${HRUN}"; meta harness_log "results/logs/a8-run-${HRUN}.txt"
    mkdir -p "${RAW}/harness"
    for f in results/raw/a8/"${HRUN}"/*; do
      cp -p "${f}" "${RAW}/harness/"
      [ "$(sha256sum < "${f}")" = "$(sha256sum < "${RAW}/harness/$(basename "${f}")")" ] || stop5 "copy of ${f} differs"
    done
    note "harness raw files copied to ${RAW}/harness/ (sha256 verified; originals kept in results/raw/a8/${HRUN}/)"
    ;;
esac
T1="$(date +%s)"
meta run_exit "${rc}"; meta wall_s "$((T1 - T0))"

# fetch guest outputs, verify, remove target copies
if [ "${SC}" = H1 ] || [ "${SC}" = H2 ] || [ "${SC}" = CAL ]; then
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
fi

# stop the sampler (bounded)
if [ -n "${SPID}" ]; then
  kill -TERM "${SPID}" 2> /dev/null || true
  for _ in $(seq 1 150); do kill -0 "${SPID}" 2> /dev/null || break; sleep 0.1; done
  if kill -0 "${SPID}" 2> /dev/null; then kill -KILL "${SPID}"; meta sampler_stop killed; else meta sampler_stop term; fi
  wait "${SPID}" 2> /dev/null || true
fi

# target state after, timing after
post="$(tssh 60 "sh ${TD}/a8b-diag.sh check")" || stop5 "target check after the run failed"
note "--- target check after"; note "${post}"
if printf '%s\n' "${post}" | sed -n '/check: processes:/,/check: \/dev\/shmem/p' | grep -vqE 'check:|none'; then meta target_clean no; else meta target_clean yes; fi
if printf '%s\n' "${post}" | sed -n '/check: \/dev\/shmem diag files:/,/check: region/p' | grep -q "ballast_diag_${RUN}"; then meta target_files_left yes; else meta target_files_left no; fi
read -r VA LA <<< "$(verify)"
meta timing_after "${VA}"; meta timing_after_log "${LA}"; meta host_end "$(date -Iseconds)"
note "timing before ${VB} (${LB}); after ${VA} (${LA})"
echo "run ${RUN} done (exit ${rc}); timing before ${VB} after ${VA}; log ${LOG}; raw ${RAW}"
[ "${VA}" = "TIMING-READY" ] || { echo "STOP: timing after the run is ${VA}" >&2; exit 6; }
exit "${rc}"
