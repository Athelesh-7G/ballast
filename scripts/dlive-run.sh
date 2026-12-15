#!/usr/bin/env bash
# scripts/dlive-run.sh: one live Ballast rollout on the QNX guest (PROMPT 28: R1-R4; PROMPT 29: R4 CONDDEATH, R5). One supervisor binary
# (build/dlive/ballastd, scripts/build-ballastd.sh) and this one runner serve every scenario; only the manifest, the
# policy and the fault injection differ.
#   scripts/dlive-run.sh setup                          once per boot: copy and verify binaries; start the previous
#                                                       version 1.4.0 (container ballast-dl-prev140, CPU 3) if absent
#   scripts/dlive-run.sh run --scenario R1|R2|R3|R4|R5 --policy ballast|readiness_only --cpu 1|3 [--tampered]
#                            [--kill-in-validate] [--tag T] [--dur S] [--max-s S] [--observe-s S]
#                            [--hold-down-s N --rollback-window-s N]
# R5 (healthy update reaches COMMITTED): the comfort manifest (rc2 beside the mirror, CPU 3) with hold_down_s and
# rollback_window_s overridden IN THE MANIFEST ONLY (demo values, recorded in run.json; plan defaults 10 s and 60 s),
# so that the whole rollout fits inside one harness run (<= 63 s). Core and harness are unchanged.
# Per run: host preconditions (no_turbo = 1, AC online + performance profile, pin-qemu --verify TIMING-READY), host
# thermal_throttle counters before/after (scripts/host-idle-snapshot.py), keep-hot spinners (FIFO 1, guest CPUs 1-3,
# as in the A13/A15 trials), a fresh harness (scripts/target/cond-trial.sh: plant, gw, lka_steer, mirror_ctl,
# telemetry), the candidate pod created beforehand (preparation), then ballastd as root; it imports/stages/starts the
# candidate itself through qcmctl. Raw output: results/raw/dlive/<run_id>/ (never committed); log results/logs/.
# R4 (--kill-in-validate): ballastd is started by the QNX HAM (ham_launch on the target); when its log shows
# VALIDATE the runner kills it with SIGKILL; HAM restarts it; the restarted process recovers from the journal.
set -uo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "${REPO}"
T=scripts/target.sh
TD=/tmp/ballast_a13      # harness directory (cond-trial.sh)
SD=/tmp/ballast_dlive    # supervisor directory
STAGE=/data/var/ballast_stage
PKGD=/data/ballast/pkg
JD=/data/ballast/journal
PREV=ballast-dl-prev140
CAND=ballast-dl-cand
DUR=50                   # harness seconds (rollout + 20 s observation + margin)
PORT=18300
tssh() { local s="$1"; shift; timeout "${s}" "${T}" ssh root "$@"; }

cmd="${1:-}"; shift || true
if [ "${cmd}" = setup ]; then
  (cd build/dlive && sha256sum -c --quiet SHA256SUMS) || { echo "STOP: build/dlive differs from SHA256SUMS"; exit 1; }
  for b in build/a8 build/a10 build/a8e; do (cd "${b}" && sha256sum -c --quiet SHA256SUMS) || { echo "STOP: ${b} differs"; exit 1; }; done
  tssh 30 "mkdir -p ${TD} ${SD} ${STAGE} ${PKGD} ${JD}" || exit 1
  for f in lka_steer actuator_gw vehicle_plant a8.params; do timeout 60 "${T}" put root "build/a8/${f}" "${TD}/${f}" > /dev/null || exit 1; done
  for f in mirror_ctl ballast_telemetry; do timeout 60 "${T}" put root "build/a10/${f}" "${TD}/${f}" > /dev/null || exit 1; done
  timeout 60 "${T}" put root scripts/target/cond-trial.sh "${TD}/cond-trial.sh" > /dev/null || exit 1
  for f in ballastd ballast-eff.sh ham_launch ballastctl; do timeout 60 "${T}" put root "build/dlive/${f}" "${SD}/${f}" > /dev/null || exit 1; done
  tssh 30 "chmod 755 ${TD}/lka_steer ${TD}/actuator_gw ${TD}/vehicle_plant ${TD}/mirror_ctl ${TD}/ballast_telemetry ${SD}/ballastd ${SD}/ham_launch ${SD}/ballastctl" || exit 1
  ts="$(tssh 60 "openssl dgst -sha256 ${TD}/* ${SD}/ballastd ${SD}/ballast-eff.sh ${SD}/ham_launch ${SD}/ballastctl")"
  for f in build/a8/lka_steer build/a8/actuator_gw build/a8/vehicle_plant build/a8/a8.params build/a10/mirror_ctl \
           build/a10/ballast_telemetry scripts/target/cond-trial.sh build/dlive/ballastd build/dlive/ballast-eff.sh build/dlive/ham_launch build/dlive/ballastctl; do
    grep -q "$(sha256sum "${f}" | cut -c1-64)" <<< "${ts}" || { echo "STOP: target copy of ${f} differs"; exit 1; }
  done
  echo "target copies verified (sha256)"
  st="$(tssh 30 "qcmctl container status ${PREV} 2>/dev/null | awk '\$1==\"State\"{print \$2}'")"
  echo "previous ${PREV}: state=${st:-absent} id=$(tssh 30 "qcmctl container status -O json ${PREV} 2>/dev/null" | sed -n 's/.*"id":"\([0-9a-f]*\)".*/\1/p' | head -c 64)"
  [ "${st}" = Running ] || { echo "STOP: previous version not running (create it: see results/logs/dlive-handoff.md)"; exit 1; }
  exit 0
fi
[ "${cmd}" = run ] || { echo "usage: $0 setup | run --scenario R1|R2|R3|R4 --policy ballast|readiness_only --cpu 1|3 [--tampered] [--kill-in-validate] [--tag T]" >&2; exit 2; }

SCEN="" POL="" CPU="" TAMP=0 KILLV=0 KILL2=0 READER=0 TAG="" MAXS=70 OBS=20 HOLD="" RBW=""
while [ $# -gt 0 ]; do
  case "$1" in
    --scenario) SCEN="$2"; shift 2 ;; --policy) POL="$2"; shift 2 ;; --cpu) CPU="$2"; shift 2 ;;
    --tampered) TAMP=1; shift ;; --reader) READER=1; shift ;; --kill-in-recovery) KILL2=1; shift ;; --kill-in-validate) KILLV=1; shift ;; --tag) TAG="$2"; shift 2 ;; --dur) DUR="$2"; shift 2 ;; --max-s) MAXS="$2"; shift 2 ;; --observe-s) OBS="$2"; shift 2 ;;
    --hold-down-s) HOLD="$2"; shift 2 ;; --rollback-window-s) RBW="$2"; shift 2 ;;
    *) echo "bad arg $1" >&2; exit 2 ;;
  esac
done
[[ "${SCEN}" =~ ^R[1-6]$ ]] && [[ "${POL}" =~ ^(ballast|readiness_only)$ ]] && [[ "${CPU}" =~ ^[13]$ ]] || { echo "bad scenario/policy/cpu" >&2; exit 2; }
PTOK=$([ "${POL}" = ballast ] && echo bal || echo rdy)
RUN="dl-${SCEN,,}-${PTOK}-c${CPU}${TAG:+-${TAG}}-$(date +%H%M%S)"
RAW="results/raw/dlive/${RUN}"; mkdir -p "${RAW}"
LOG="results/logs/dlive-${RUN}.txt"
exec > >(tee -a "${LOG}") 2>&1
STARTW="$(date -Iseconds)"
echo "# dlive-run ${RUN} $(date -Iseconds): scenario ${SCEN} policy ${POL} cpu ${CPU} tampered ${TAMP} kill_in_validate ${KILLV}"

# ---- preconditions (recorded per run)
TURBO="$(python3 scripts/host-turbo.py check 2> /dev/null)"; trb=$?
POWER="$(python3 scripts/host-power.py check 2> /dev/null)"; pwr=$?
VOUT="$(scripts/pin-qemu.sh --verify 2>&1 || true)"; VB="$(sed -n 's/^VERDICT: //p' <<< "${VOUT}" | tail -1)"; VB="${VB%% *}"
VLOG="$(ls -t results/logs/pin-*-verify-*.txt 2> /dev/null | sed -n 1p)"
PROF="$(powerprofilesctl get 2> /dev/null || echo unknown)"
echo "preconditions: turbo ${TURBO} (exit ${trb}); power ${POWER} (exit ${pwr}); pin ${VB} (${VLOG}); profile ${PROF}"
[ "${trb}" = 0 ] && [ "${pwr}" = 0 ] && [ "${VB}" = TIMING-READY ] && [ "${PROF}" = performance ] || { echo "REFUSED: preconditions"; exit 3; }
python3 scripts/host-idle-snapshot.py --out "${RAW}/thermal.jsonl" --label before --cpus 0-7 --max-temp-c 95 > /dev/null 2>&1
BOOT="$(tssh 30 'cat /dev/shmem/ballast_boot_id')"

# ---- manifest and package
if [ "${TAMP}" = 1 ]; then
  MLOC=build/a10/manifests/telematics-1.5.0-tampered.json
  PKGLOC=build/tampered/telematics-agent-150-1.5.0-tampered.tar
  VARIANT=150 MASK=0x8
else
  tmpl=config/manifests/telematics-1.5.0-rc2.$([ "${CPU}" = 1 ] && echo steering || echo comfort).json
  PKGLOC=build/images/telematics-agent-150rc2-1.5.0-rc2.tar
  MLOC="${RAW}/manifest.json"
  python3 scripts/lib/manifest_check.py fill "${tmpl}" "${PKGLOC}" "${MLOC}" || { echo "STOP: manifest fill"; exit 1; }
  if [ -n "${HOLD}${RBW}" ]; then
    [[ "${HOLD}" =~ ^[0-9]+$ ]] && [[ "${RBW}" =~ ^[0-9]+$ ]] || { echo "STOP: --hold-down-s and --rollback-window-s go together"; exit 2; }
    python3 -I - "${MLOC}" "${HOLD}" "${RBW}" <<'PYM' || { echo "STOP: manifest override"; exit 1; }
import json, sys
p, h, r = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
m = json.load(open(p))
print("manifest override (demo values): hold_down_s %d -> %d, rollback_window_s %d -> %d"
      % (m["policy"]["hold_down_s"], h, m["policy"]["rollback_window_s"], r))
m["policy"]["hold_down_s"], m["policy"]["rollback_window_s"] = h, r
json.dump(m, open(p, "w"), indent=2)
PYM
  fi
  VARIANT=150rc2 MASK=$([ "${CPU}" = 1 ] && echo 0x2 || echo 0x8)
fi
cp "${MLOC}" "${RAW}/manifest.json" 2> /dev/null || true
PKGF="$(basename "${PKGLOC}")"
timeout 60 "${T}" put root "${PKGLOC}" "${PKGD}/${PKGF}" > /dev/null || exit 1
timeout 60 "${T}" put root "${RAW}/manifest.json" "${SD}/${RUN}.manifest.json" > /dev/null || exit 1
echo "manifest ${MLOC} package ${PKGLOC} sha256 $(sha256sum "${PKGLOC}" | cut -c1-64)"

# ---- candidate pod (preparation) and container config (staged by ballastd itself)
source scripts/lib/a7ctr.sh; A7_PREFIX="ballast-dl-"; REPO_SAVE="${REPO}"
tssh 30 "qcmctl container stop -T 2 ${CAND} > /dev/null 2>&1; qcmctl container remove ${CAND} > /dev/null 2>&1; qcmctl pod remove ${CAND}-pod > /dev/null 2>&1; true"
python3 scripts/lib/render-config.py pod --name "${CAND}-pod" --hostname "${CAND}-pod" --network-namespace 0 > "${RAW}/pod.json"
timeout 60 "${T}" put root "${RAW}/pod.json" "${STAGE}/${CAND}-pod.json" > /dev/null || exit 1
PODID="$(tssh 30 "qcmctl pod create -I ${STAGE}/${CAND}-pod.json")"
[[ "${PODID}" =~ ^[0-9a-f]{64}$ ]] || { echo "STOP: pod create: ${PODID}"; exit 1; }
mapfile -t args < <(python3 scripts/lib/candidate-configs.py --args "${VARIANT}" "${MASK}" "${PODID}")
R=(); i=0; while [ $i -lt ${#args[@]} ]; do if [ "${args[$i]}" = --name ]; then i=$((i + 2)); continue; fi; R+=("${args[$i]}"); i=$((i + 1)); done
python3 scripts/lib/render-config.py container --name "${CAND}" "${R[@]}" > "${RAW}/cand.json" || exit 1
timeout 60 "${T}" put root "${RAW}/cand.json" "${STAGE}/${CAND}.json" > /dev/null || exit 1
echo "candidate config: $(cat "${RAW}/cand.json")"
PREVID="$(tssh 30 "qcmctl container status -O json ${PREV}" | sed -n 's/.*"id":"\([0-9a-f]*\)".*/\1/p' | head -c 64)"
echo "previous ${PREV} id ${PREVID}"

# ---- harness, keep-hot, telemetry receiver
source scripts/lib/keephot.sh; KH_DIR="${RAW}"
tssh 30 "sh ${TD}/cond-trial.sh check" | tee "${RAW}/pre-check.txt"
grep -q "none" "${RAW}/pre-check.txt" || { echo "STOP: harness leftovers on target"; exit 4; }
kh_install build/a8e > /dev/null && kh_start "${RUN}" 1 "$((DUR + 60))" 1 2 3 || { echo "STOP: keep-hot"; exit 1; }
python3 scripts/telemetry-recv.py --out "${RAW}/recv" --port "${PORT}" --duration-s "$((DUR + 40))" --idle-timeout-s 5 --ready-file "${RAW}/recv.ready" > "${RAW}/recv-stdout.txt" 2>&1 &
RP=$!
for _ in $(seq 1 50); do [ -s "${RAW}/recv.ready" ] && break; sleep 0.1; done
HOSTADDR="$(cut -d: -f1 "${RAW}/recv.ready")"
tssh "$((DUR + 60))" "sh ${TD}/cond-trial.sh trial ${RUN} ${DUR} 1 ${HOSTADDR} ${PORT}" > "${RAW}/target.txt" 2>&1 &
HP=$!
for _ in $(seq 1 100); do grep -q '^started ' "${RAW}/target.txt" && break; sleep 0.1; done
grep '^started ' "${RAW}/target.txt" || { echo "STOP: harness did not start"; cat "${RAW}/target.txt"; }
sleep 4   # harness warm-up (lka_steer start lead, first windows)

# ---- the supervisor
BARGS="--run-id ${RUN} --policy ${POL} --manifest ${SD}/${RUN}.manifest.json --pkg ${PKGD}/${PKGF} --cand ${CAND} --cand-json ${STAGE}/${CAND}.json --prev ${PREV} --journal ${JD}/${RUN}.journal --observe-s ${OBS} --max-s ${MAXS} --helper ${SD}/ballast-eff.sh --prev-id ${PREVID}"
if [ "${READER}" = 1 ]; then
  BARGS="${BARGS} --resmgr"
  # E1 reader check: ballastctl polls /dev/ballast/status at 10 Hz (SCHED_OTHER default priority) for the whole run
  tssh 10 "nohup ${SD}/ballastctl poll 10 $((MAXS + 5)) > ${SD}/${RUN}.reader.txt 2>&1 < /dev/null &"
fi
echo "ballastd ${BARGS}  ($(date -Iseconds))"
if [ "${KILLV}" = 1 ]; then
  # R4: HAM starts ballastd (ham_attach pid -1, CONDDEATH -> restart, as ham_probe); ham_launch holds the HAM
  # connection and detaches when the ballastd log shows ev=EXIT (CONDDEATH would also restart after a normal exit)
  # attempt 2 (dl-r4-bal-c1-a2-142056): CONDABNORMALDEATH, attached, SIGKILL, no restart
  # attempt 1 (dl-r4-bal-c1-a1-141459): ham_attach EINVAL with the ~400-char command line and a long entity name;
  # now a short wrapper script (exec keeps the pid HAM watches) and the entity name ballast_sup
  printf '#!/bin/sh\nexec %s %s\n' "${SD}/ballastd" "${BARGS}" > "${RAW}/r4-wrapper.sh"
  timeout 60 "${T}" put root "${RAW}/r4-wrapper.sh" "${SD}/r4.sh" > /dev/null && tssh 10 "chmod 755 ${SD}/r4.sh"
  tssh 30 "rm -f ${SD}/${RUN}.hamstop; nohup ${SD}/ham_launch hold ballast_sup ${SD}/${RUN}.hamstop $((MAXS + 60)) '${SD}/r4.sh' ${SD}/${RUN}.ballastd.log > ${SD}/${RUN}.ham.txt 2>&1 < /dev/null &"
  # kill point: right after the START effect line (INTENT start durable, no decision yet); the core leaves VALIDATE
  # within ~0.1 ms when the evidence already fails, so VALIDATE itself cannot be targeted. On-target poll, 10 ms.
  tssh 60 "i=0; while ! grep -q 'ev=START ' ${SD}/${RUN}.ballastd.log 2>/dev/null; do sleep 0.01; i=\$((i+1)); [ \$i -gt 3000 ] && break; done; P=\$(pidin -f an | awk '\$2 ~ /ballastd\$/ {print \$1}' | head -1); echo victim_pid=\$P; echo killed_host_mono_us=\$(${SD}/ham_launch mono); kill -9 \$P; echo kill_rc=\$?" | tee "${RAW}/kill.txt"
  if [ "${KILL2}" = 1 ]; then
    # R6 (CP-11, RV-10): kill the HAM-restarted supervisor again while its recovery is in progress: after its CONTAIN
    # line (containment done), before the terminal record (stop not finished). On-target poll, 5 ms.
    tssh 60 "i=0; while ! grep -q 'ev=CONTAIN ' ${SD}/${RUN}.ballastd.log 2>/dev/null; do sleep 0.005; i=\$((i+1)); [ \$i -gt 6000 ] && break; done; term=\$(grep -c 'ev=TERMINAL ' ${SD}/${RUN}.ballastd.log); P=\$(pidin -f an | awk '\$2 ~ /ballastd\$/ {print \$1}' | head -1); echo victim2_pid=\$P terminal_before_kill2=\$term; echo killed2_host_mono_us=\$(${SD}/ham_launch mono); kill -9 \$P; echo kill2_rc=\$?" | tee "${RAW}/kill2.txt"
  fi
  for _ in $(seq 1 600); do tssh 10 "grep -q 'ev=EXIT' ${SD}/${RUN}.ballastd.log" && break; sleep 0.2; done
  tssh 30 "touch ${SD}/${RUN}.hamstop; sleep 1; cat ${SD}/${RUN}.ham.txt; pidin -f an | grep -c '[b]allastd'" | tee "${RAW}/ham.txt"
else
  tssh "$((MAXS + 60))" "${SD}/ballastd ${BARGS}"; echo "ballastd exit $?"
fi
date -Iseconds
wait "${HP}"; echo "harness session exit $?"
kill -TERM "${RP}" 2> /dev/null; wait "${RP}" 2> /dev/null
kh_stop "${RUN}" > /dev/null 2>&1 || echo "WARN: keep-hot stop check failed"

# ---- fetch
for src in $(sed -n "s/^SHA2\{0,1\}-\{0,1\}256(\(\/dev\/shmem\/ballast_run_${RUN}_[^)]*\))= .*/\1/p" "${RAW}/target.txt"); do
  timeout 120 "${T}" get root "${src}" "${RAW}/$(basename "${src}")" > /dev/null 2>&1 || echo "WARN: fetch ${src}"
  tssh 30 "rm -f ${src}"
done
[ "${READER}" = 1 ] && { tssh 10 "slay -f ballastctl > /dev/null 2>&1; true"; timeout 60 "${T}" get root "${SD}/${RUN}.reader.txt" "${RAW}/reader.txt" > /dev/null 2>&1 || echo "WARN: fetch reader"; }
for f in "${SD}/${RUN}.ballastd.log" "${SD}/${RUN}.trace" "${JD}/${RUN}.journal"; do
  timeout 60 "${T}" get root "${f}" "${RAW}/$(basename "${f}")" > /dev/null 2>&1 || echo "WARN: fetch ${f}"
done
tssh 30 "cat ${SD}/${RUN}.*.out 2>/dev/null" > "${RAW}/helper-outputs.txt" 2>&1

# ---- candidate cleanup (outside the measured run); the previous version is never touched
tssh 60 "qcmctl container logs ${CAND} 2>/dev/null | tail -20" > "${RAW}/cand-logs.txt" 2>&1
tssh 60 "qcmctl container status ${CAND} 2>&1 | head -5; qcmctl container stop -T 2 ${CAND} > /dev/null 2>&1; qcmctl container remove ${CAND}; qcmctl pod remove ${CAND}-pod; qcmctl container list" > "${RAW}/cleanup.txt" 2>&1
PREVID2="$(tssh 30 "qcmctl container status -O json ${PREV}" | sed -n 's/.*"id":"\([0-9a-f]*\)".*/\1/p' | head -c 64)"
PREVST="$(tssh 30 "qcmctl container status ${PREV} | awk '\$1==\"State\"{print \$2}'")"
echo "previous after: id ${PREVID2} state ${PREVST} (unchanged: $([ "${PREVID}" = "${PREVID2}" ] && echo yes || echo NO))"

# ---- post: thermal and pin
python3 scripts/host-idle-snapshot.py --out "${RAW}/thermal.jsonl" --label after --cpus 0-7 --max-temp-c 95 > /dev/null 2>&1
python3 scripts/host-idle-snapshot.py --throttle-check "${RAW}/thermal.jsonl" --cpus 0-7; THR=$?
VOUT2="$(scripts/pin-qemu.sh --verify 2>&1 || true)"; VB2="$(sed -n 's/^VERDICT: //p' <<< "${VOUT2}" | tail -1)"; VB2="${VB2%% *}"
python3 - "${RAW}/run.json" <<PY
import json, sys
json.dump({"run_id": "${RUN}", "scenario": "${SCEN}", "policy": "${POL}", "placement_cpu": ${CPU}, "tampered": ${TAMP},
 "kill_in_validate": ${KILLV}, "kill_in_recovery": ${KILL2}, "resmgr_reader": ${READER}, "observe_s": ${OBS}, "max_s": ${MAXS},
 "manifest_override": $([ -n "${HOLD}" ] && echo "{\"hold_down_s\": ${HOLD}, \"rollback_window_s\": ${RBW}, \"note\": \"demo values; plan defaults 10 and 60\"}" || echo None), "boot_id": "${BOOT}", "previous": {"name": "${PREV}", "id_before": "${PREVID}", "id_after": "${PREVID2}", "state_after": "${PREVST}"},
 "package": "${PKGF}", "package_sha256": "$(sha256sum "${PKGLOC}" | cut -c1-64)", "variant": "${VARIANT}", "mask": "${MASK}",
 "a8_params_sha256": "$(sha256sum build/a8/a8.params | cut -c1-64)", "preconditions": {"turbo": json.loads('''${TURBO}''' or '{}'),
 "power": json.loads('''${POWER}''' or '{}'), "timing_ready_before": "${VB}", "timing_ready_after": "${VB2}", "pin_log": "${VLOG}",
 "power_profile": "${PROF}", "throttle_check_exit": ${THR}}, "harness_duration_s": ${DUR}, "started_wall": "${STARTW}"}, open(sys.argv[1], "w"), indent=1)
PY
echo "pin after: ${VB2}; throttle-check exit ${THR}; raw ${RAW}; log ${LOG}"
grep -E "ev=(STATE|DECISION|CONTAIN|STOP|FIRST_|HEALTH|CHECK|COUNTS|EXIT|RECOVER|ERROR|WARN)" "${RAW}/${RUN}.ballastd.log" 2> /dev/null | cut -c1-260
