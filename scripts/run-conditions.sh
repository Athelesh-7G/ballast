#!/usr/bin/env bash
# scripts/run-conditions.sh: the plan 10.2 protocol, one block per call (A13 Task 6; P-A12-1: PILOT scale).
#   scripts/run-conditions.sh --seed S --block K --trials-per-condition N --conditions LIST [--tele on|off]
#                             [--tag TAG] [--plan-only | --check-only] [--no-repeat]
#   scripts/run-conditions.sh --thermal-idle [--tag TAG]     host thermal idle-delta check over one run length
# Host power (PROMPT 24 user decision 2026-12-06): every block is REFUSED (exit 3) unless scripts/host-power.py check
# passes (a Mains supply online = 1 and power profile = performance); re-checked before every trial (REFUSED, exit 3)
# and after it (lost = INVALID); both readings go into trial.json; pin-qemu.sh --verify also requires AC online.
# Host turbo OFF (P-A12-2, PROMPT 21): every block is REFUSED (exit 3) unless intel_pstate/no_turbo reads 1
# (scripts/host-turbo.py check; the USER sets it with sudo, it does not persist across reboots); it is re-checked
# before every trial (REFUSED, exit 3) and read again after it (changed during the trial = INVALID). no_turbo, the
# scaling driver and host CPU frequency samples before/after each trial go into trial.json as DIAGNOSTIC evidence only
# (the frequency is not fixed with turbo off; validity is decided by the unchanged throttle rule). --check-only runs
# the block preconditions (turbo, TIMING-READY, power profile) and exits 0/3 without touching the target.
# INVALID-TRIAL POLICY (PROMPT 21): an INVALID trial is kept as evidence (valid=false), its slot is repeated AT MOST
# ONCE (directory suffix -a2); the block STOPS (exit 1) when it has 3 INVALID trials or a slot is invalid twice
# (decision: scripts/lib/trial_policy.py over <raw block>/attempts.jsonl). Pinning is re-verified after every trial
# (lost = INVALID). Smoke-test hook: BALLAST_FORCE_INVALID=NN:A[,NN:A...] marks slot NN attempt A invalid before the
# harness starts; honoured only with a --tag starting with "smoke" and recorded in trial.json. --no-repeat: an INVALID
# trial STOPS the block at once (no repeat; used for the C0 validation trial, PROMPT 21 addendum).
# Thermal gate (permanent, user decision 2026-12-06): before EVERY trial scripts/thermal-gate.py waits (poll, bounded)
# until the host package temperature is <= config/a13.json thermal_gate.t_gate_c; a bound overrun ABORTS THE BLOCK
# (exit 8) and prints the lowest temperature and the T_gate evidence. The throttle rule is unchanged. The gate result,
# the package temperature before/after and the in-trial peak (sampled every sample_interval_s) go into trial.json.
# LIST: comma-separated C0, C1, C2, C3, R0-cpu3, RC3-<busy_us> (rc3 ladder), each optionally suffixed :on or :off to
# force the telemetry setting for that condition (default --tele, else config/a13.json "telemetry", the D-4 outcome).
# R0-cpu1 is not a separate condition: it is C2 (rc2 on CPU 1), reused.
# Block: pin-qemu.sh --verify must say TIMING-READY (the verify log path is stored in every trial.json) and the power
# profile must be "performance", else REFUSED (exit 3); re-checked after the block (exit 6 if lost). Trial order:
# conditions x N shuffled by Python random.Random("<seed>:<block>") (deterministic; printed before the first trial).
# Per trial (fresh start every time): host idle/thermal snapshot (scripts/host-idle-snapshot.py) before and after;
# the candidate container if any (rendered by scripts/lib/candidate-configs.py, prefix ballast-a13-, placement and
# worker priority read back; C3: it runs c3_candidate_run_s, then a scripted `qcmctl container stop`, gone verified,
# removed, and only then the harness starts); keep-hot spinners (FIFO 1, guest CPUs 1 2 3); the harness
# (scripts/target/cond-trial.sh: plant, gw, lka, mirror_ctl, telemetry per setting) for duration_s (63 s = 6300
# cycles: 200 warm-up + 6000 measured + tail); raw CSVs fetched with sha256 to results/raw/<block-run-id>/<trial>/;
# trial.json with the environment snapshot (QEMU, kernel, SDP, CPU model, git SHA, thermal before/after, telemetry).
# A trial is INVALID if a thermal_throttle counter increased (A8f rule), the temperature limit was reached, a process
# exited non-zero, a placement self-check is not OK, an output is missing, keep-hot failed or the candidate was not
# as declared; trial.json then says valid=false with the reason and the INVALID-TRIAL POLICY above applies.
# Summaries: scripts/summarize.py --warn-us W results/raw/<block-run-id> ... Log: results/logs/<block-run-id>.txt.
# P0 reaction probe (PROMPT 24 E2; scripts/run-p0.sh): conditions P0-C0 (harness as C0), P0-rc2-cpu1 (rc2, mask 0x2)
# and P0-rc2-cpu2 (rc2, mask 0x4: DIAGNOSTIC placement from config/diag-p0-rc2-cpu2.json, refused unless its header
# says DIAGNOSTIC). Per P0 trial, after the harness has printed its "started" line: the CPU 2 residents snapshot
# (pidin, once per condition until a trial of that condition is valid; before the stub starts), then, start_delay_s
# after the harness launch, build/a14/p0stub (config/a14-p0.json: CPU, FIFO priority, period, duration, lead) as root.
# INVALID also if the stub exit is not 0, its placement is not "-> OK", sleep_error or drops is not 0, its CSV fetch
# (sha256) fails, or its release window is not inside the lka_steer release window. Every environment.json records
# the QEMU process start time (ps lstart) next to the guest boot id.
# Containment probe (PROMPT 24 E3; scripts/run-a15.sh): conditions K-<schedset|kill>-<planned|nopriority|noschedule|
# nosignal>; config/a15-containment.json. rc2 at mask 0x2; the harness runs harness_duration_s; lifecycle snapshot
# "before" (qcmctl status JSON, pid check) after the candidate start; after the harness "started" line the runner waits
# until min_before_s and then for the first live late gateway verdict in the telemetry stream (bounded by max_wait_s),
# runs build/a14/contain_probe as root (CPU 2, FIFO 70, the ability configuration of the condition), takes the "after"
# snapshot lifecycle_after_s after the probe returned, and "end" before the scripted stop. INVALID also if the probe
# exit is not 0, its placement is not "-> OK" or a BEFORE/AFTER window is not inside the measured cycles
# (scripts/contain-analyze.py --classify). An UNINFORMATIVE slot (no late cycle BEFORE) is repeated ONCE as a new slot
# appended to the order (trial.json repeat_of_slot); this is separate from the INVALID-TRIAL POLICY, which is unchanged.
# After the harness of a K trial the keep-hot spinners are stopped before the scripted candidate stop (see the trial loop).
set -uo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "${REPO}"
T=scripts/target.sh
TD=/tmp/ballast_a13
CFG=config/a13.json
IDLE_SNAP=scripts/host-idle-snapshot.py
# shellcheck source=scripts/lib/keephot.sh
source scripts/lib/keephot.sh
# shellcheck source=scripts/lib/a7ctr.sh
source scripts/lib/a7ctr.sh
# shellcheck source=scripts/lib/target-clean.sh
source scripts/lib/target-clean.sh
A7_PREFIX="ballast-a13-"
cfg() { python3 -c "import json; v=json.load(open('${CFG}'))$1; print(' '.join(map(str, v)) if isinstance(v, list) else v)"; }
usage() { echo "usage: $0 --seed S --block K --trials-per-condition N --conditions LIST [--tele on|off] [--tag TAG] [--plan-only | --check-only] [--no-repeat] | --thermal-idle [--tag TAG]" >&2; exit 2; }
tssh() { local s="$1"; shift; timeout "${s}" "${T}" ssh root "$@"; }

SEED="" BLOCK="" NPER="" CONDS="" TELE_DEF="" TAG=a13 PLAN=0 IDLE=0 CHECK=0 NOREP=0
while [ $# -gt 0 ]; do
  case "$1" in
    --seed) SEED="${2:-}"; shift 2 ;;
    --block) BLOCK="${2:-}"; shift 2 ;;
    --trials-per-condition) NPER="${2:-}"; shift 2 ;;
    --conditions) CONDS="${2:-}"; shift 2 ;;
    --tele) TELE_DEF="${2:-}"; shift 2 ;;
    --tag) TAG="${2:-}"; shift 2 ;;
    --plan-only) PLAN=1; shift ;;
    --check-only) CHECK=1; shift ;;
    --no-repeat) NOREP=1; shift ;;
    --thermal-idle) IDLE=1; shift ;;
    *) usage ;;
  esac
done
[[ "${TAG}" =~ ^[a-z0-9]{1,8}$ ]] || { echo "error: --tag must be [a-z0-9]{1,8}" >&2; exit 2; }
DUR="$(cfg "['duration_s']")"
HCPUS="$(cfg "['host']['snapshot_cpus']")"; TLIM="$(cfg "['host']['max_temp_c']")"

if [ "${IDLE}" = 1 ]; then # thermal idle-delta check: no workload is started by this script; one run length
  RUNID="${TAG}-idle-$(date +%Y%m%dT%H%M%S)"; RAW="results/raw/${RUNID}"; mkdir -p "${RAW}"
  LOG="results/logs/${RUNID}.txt"; exec > >(tee -a "${LOG}") 2>&1
  echo "# thermal idle-delta check ${RUNID} $(date -Iseconds): host snapshots ${DUR} s apart, no workload started (guest idle; QEMU running)"
  python3 "${IDLE_SNAP}" --out "${RAW}/idle.jsonl" --label start --cpus "${HCPUS}" --max-temp-c "${TLIM}"; echo "start snapshot exit=$?"
  python3 scripts/host-turbo.py sample --cpus "${HCPUS}" --n 3 --interval-s 0.2 --label start --out "${RAW}/hostcpu.jsonl"
  sleep "${DUR}"
  python3 "${IDLE_SNAP}" --out "${RAW}/idle.jsonl" --label end --cpus "${HCPUS}" --max-temp-c "${TLIM}"; echo "end snapshot exit=$?"
  python3 scripts/host-turbo.py sample --cpus "${HCPUS}" --n 3 --interval-s 0.2 --label end --out "${RAW}/hostcpu.jsonl"
  echo "host turbo/frequency (diagnostic): $(tr '\n' ' ' < "${RAW}/hostcpu.jsonl" | cut -c1-600)"
  python3 "${IDLE_SNAP}" --throttle-check "${RAW}/idle.jsonl" --cpus "${HCPUS}"; rc=$?
  echo "throttle-check exit=${rc} ($([ "${rc}" = 0 ] && echo 'no thermal_throttle counter increased' || echo 'a counter INCREASED'))"
  python3 - "${RAW}/idle.jsonl" <<'PY'
import json, sys
a, b = [json.loads(l) for l in open(sys.argv[1])][-2:]
for c in sorted(b["cpus"], key=int):
    ta, tb = (a["cpus"].get(c) or {}).get("throttle"), b["cpus"][c].get("throttle")
    if ta and tb:
        print(f"cpu{c} core_throttle_count {ta['core_throttle_count']} -> {tb['core_throttle_count']}; package_throttle_count {ta['package_throttle_count']} -> {tb['package_throttle_count']}")
print("package temperature (mC):", a.get("package_temp_mC"), "->", b.get("package_temp_mC"))
PY
  echo "raw ${RAW}; log ${LOG}"
  exit "${rc}"
fi

[[ "${SEED}" =~ ^[0-9]{1,12}$ ]] && [[ "${BLOCK}" =~ ^[0-9]{1,3}$ ]] && [[ "${NPER}" =~ ^[1-9][0-9]?$ ]] && [ -n "${CONDS}" ] || usage
[ -z "${TELE_DEF}" ] && TELE_DEF="$(cfg "['telemetry']")"
[ "${TELE_DEF}" = on ] || [ "${TELE_DEF}" = off ] || { echo "error: telemetry must be on or off" >&2; exit 2; }
IFS=, read -r -a CL <<< "${CONDS}"
for c in "${CL[@]}"; do
  [[ "${c}" =~ ^(C0|C1|C2|C3|R0-cpu3|RC3-[1-9][0-9]{2,4}|P0-C0|P0-rc2-cpu1|P0-rc2-cpu2|K-(schedset|kill)-(planned|nopriority|noschedule|nosignal))(:on|:off)?$ ]] || { echo "error: bad condition '${c}' (R0-cpu1 = C2, reused)" >&2; exit 2; }
done
P0ANY=0 DIAGV="" DIAGM="" KANY=0
[[ ",${CONDS}," == *,P0-* ]] && P0ANY=1
[[ ",${CONDS}," == *,K-* ]] && KANY=1
KCFG=config/a15-containment.json
kcfg() { python3 -c "import json; print(json.load(open('${KCFG}'))['$1'])"; }
P0CFG=config/a14-p0.json DIAGCFG=config/diag-p0-rc2-cpu2.json
p0cfg() { python3 -c "import json; print(json.load(open('${P0CFG}'))['$1'])"; }
if [[ ",${CONDS}," == *,P0-rc2-cpu2* ]]; then
  read -r DIAGV DIAGM < <(python3 -c "import json,sys; d=json.load(open(sys.argv[1])); sys.exit(1) if 'DIAGNOSTIC' not in d.get('_header','') else print(d['variant'], d['mask'])" "${DIAGCFG}") ||
    { echo "error: ${DIAGCFG} missing or its _header does not say DIAGNOSTIC: P0-rc2-cpu2 refused" >&2; exit 2; }
  echo "# P0-rc2-cpu2: DIAGNOSTIC placement ${DIAGV} ${DIAGM} (${DIAGCFG}; never a normal deployment)"
fi
mapfile -t ORDER < <(python3 -c '
import random, sys
seed, block, n = sys.argv[1], sys.argv[2], int(sys.argv[3])
L = [c for c in sys.argv[4].split(",") for _ in range(n)]
random.Random(f"{seed}:{block}").shuffle(L)
print("\n".join(L))' "${SEED}" "${BLOCK}" "${NPER}" "${CONDS}")
echo "# order (seed ${SEED}, block ${BLOCK}, random.Random(\"${SEED}:${BLOCK}\").shuffle): ${ORDER[*]}"
# run id = TAG b BLOCK t NN - <condition token> - on|off - HHMMSS; every harness process rejects an id that fails
# bv_run_id_valid (vehicle/common/bv_rec.c: 1..40 chars of [A-Za-z0-9_-]). K abilities other than "planned" use a
# short token in the run id only (condition names, raw directories and trial.json keep the full name). PROMPT 24:
# K-schedset-noschedule/-nopriority built 41-char ids and every harness process exited 2.
rid_base() { local b="$1"; case "${b}" in K-*-nopriority) b="${b%-nopriority}-noprio" ;; K-*-noschedule) b="${b%-noschedule}-nosched" ;; K-*-nosignal) b="${b%-nosignal}-nosig" ;; esac; echo "${b}"; }
NMAX=$((2 * ${#ORDER[@]})); RIDBAD=""
for c in $(printf '%s\n' "${ORDER[@]}" | sort -u); do
  b="${c%%:*}"; t="${TELE_DEF}"; [[ "${c}" == *:* ]] && t="${c##*:}"
  rid="${TAG}b${BLOCK}t$(printf %02d "${NMAX}")-$(rid_base "${b}")-${t}-000000"
  [[ "${rid}" =~ ^[A-Za-z0-9_-]{1,40}$ ]] || RIDBAD+=" ${rid}(${#rid})"
done
echo "# run-id form (largest slot ${NMAX}): ${TAG}b${BLOCK}tNN-$(for c in $(printf '%s\n' "${ORDER[@]}" | sort -u); do printf '%s|' "$(rid_base "${c%%:*}")"; done)-on|off-HHMMSS"
[ -z "${RIDBAD}" ] || { echo "error: run id would fail the harness rule (1..40 chars of [A-Za-z0-9_-]):${RIDBAD}" >&2; exit 2; }
[ "${PLAN}" = 1 ] && exit 0

verify() { # prints "VERDICT LOGPATH"
  local out v l
  out="$(scripts/pin-qemu.sh --verify 2>&1 || true)"
  v="$(printf '%s\n' "${out}" | sed -n 's/^VERDICT: //p' | tail -1)"
  l="$(ls -t results/logs/pin-*-verify-*.txt 2> /dev/null | sed -n 1p)"
  echo "${v%% *} ${l}"
}
TURBO="$(python3 scripts/host-turbo.py check 2> /dev/null)"; trb=$?
echo "host turbo check: ${TURBO} (exit ${trb})"
[ "${trb}" = 0 ] || { echo "REFUSED: host turbo is not disabled (P-A12-2). The user runs: echo 1 | sudo tee /sys/devices/system/cpu/intel_pstate/no_turbo"; exit 3; }
POWER="$(python3 scripts/host-power.py check 2> /dev/null)"; pwr=$?
echo "host power check: ${POWER} (exit ${pwr})"
[ "${pwr}" = 0 ] || { echo "REFUSED: host power precondition (AC adapter online = 1 and power profile = performance; PROMPT 24 user decision 2026-12-06). The user plugs in AC and runs: powerprofilesctl set performance"; exit 3; }
if [ "${CHECK}" = 1 ]; then
  read -r VB LB <<< "$(verify)"; PROF="$(powerprofilesctl get 2> /dev/null || echo unknown)"
  echo "pin verify: ${VB} (${LB}); power profile: ${PROF}"
  [ "${VB}" = TIMING-READY ] && [ "${PROF}" = performance ] || { echo "REFUSED: preconditions"; exit 3; }
  echo "check-only: block preconditions met (turbo off, TIMING-READY, performance)"; exit 0
fi

STAMP="$(date +%Y%m%dT%H%M%S)"
BRUN="${TAG}-b${BLOCK}-s${SEED}-${STAMP}"
RAWB="results/raw/${BRUN}"; LOG="results/logs/${BRUN}.txt"
mkdir -p "${RAWB}" results/logs
exec > >(tee -a "${LOG}") 2>&1
echo "# run-conditions ${BRUN} $(date -Iseconds): seed ${SEED} block ${BLOCK} trials/condition ${NPER} conditions ${CONDS} telemetry default ${TELE_DEF}"
echo "# order: ${ORDER[*]}"
RP="" CUR=""
cleanup() {
  local rc=$?
  set +e
  [ -n "${RP}" ] && kill -TERM "${RP}" 2> /dev/null
  [ -n "${P0P:-}" ] && kill -TERM "${P0P}" 2> /dev/null
  [ -n "${KH_PID:-}" ] && kh_stop "${CUR:-cleanup}" > /dev/null 2>&1
  if [ "${#A7_CTRS[@]}" -gt 0 ] || [ "${#A7_PODS[@]}" -gt 0 ] || [ "${#A7_JSON[@]}" -gt 0 ]; then a7_cleanup; fi
  echo "# exit ${rc}"
  exit "${rc}"
}
trap cleanup EXIT
trap 'exit 130' INT TERM

echo "host turbo check before the block: ${TURBO}"
read -r VB LB <<< "$(verify)"
PROF="$(powerprofilesctl get 2> /dev/null || echo unknown)"
echo "pin verify before the block: ${VB} (${LB}); power profile: ${PROF}"
[ "${VB}" = TIMING-READY ] || { echo "REFUSED: not TIMING-READY (${LB}); run the bring-up block (pin-qemu.sh, pin-qemu.sh --verify)"; exit 3; }
[ "${PROF}" = performance ] || { echo "REFUSED: power profile ${PROF}"; exit 3; }

# builds, copies to the target (sha256), keep-hot install, clean state, candidate images present
for b in build/a8 build/a10 build/a8e; do (cd "${b}" && sha256sum -c --quiet SHA256SUMS) || { echo "STOP: ${b} differs from SHA256SUMS"; exit 1; }; done
tssh 60 "mkdir -p ${TD}" || { echo "STOP: target not reachable"; exit 1; }
FILES="lka_steer actuator_gw vehicle_plant a8.params"
for f in ${FILES}; do timeout 60 "${T}" put root "build/a8/${f}" "${TD}/${f}" > /dev/null || exit 1; done
for f in mirror_ctl ballast_telemetry; do timeout 60 "${T}" put root "build/a10/${f}" "${TD}/${f}" > /dev/null || exit 1; done
timeout 60 "${T}" put root scripts/target/cond-trial.sh "${TD}/cond-trial.sh" > /dev/null || exit 1
tssh 30 "chmod 755 ${TD}/lka_steer ${TD}/actuator_gw ${TD}/vehicle_plant ${TD}/mirror_ctl ${TD}/ballast_telemetry" || exit 1
ts="$(tssh 60 "cd ${TD} && openssl dgst -sha256 ${FILES} mirror_ctl ballast_telemetry cond-trial.sh")"
for f in ${FILES}; do grep -q "$(sha256sum "build/a8/${f}" | cut -c1-64)" <<< "${ts}" || { echo "STOP: target copy of ${f} differs"; exit 1; }; done
for f in mirror_ctl ballast_telemetry; do grep -q "$(sha256sum "build/a10/${f}" | cut -c1-64)" <<< "${ts}" || { echo "STOP: target copy of ${f} differs"; exit 1; }; done
grep -q "$(sha256sum scripts/target/cond-trial.sh | cut -c1-64)" <<< "${ts}" || { echo "STOP: target copy of cond-trial.sh differs"; exit 1; }
if [ "${P0ANY}" = 1 ]; then # P0 stub: build/a14 (scripts/build-a14.sh), sha256 on both sides
  (cd build/a14 && sha256sum -c --quiet SHA256SUMS) || { echo "STOP: build/a14 differs from SHA256SUMS"; exit 1; }
  timeout 60 "${T}" put root build/a14/p0stub "${TD}/p0stub" > /dev/null && tssh 30 "chmod 755 ${TD}/p0stub" || exit 1
  grep -q "$(sha256sum build/a14/p0stub | cut -c1-64)" <<< "$(tssh 30 "openssl dgst -sha256 ${TD}/p0stub")" || { echo "STOP: target copy of p0stub differs"; exit 1; }
  grep -q p0stub <<< "$(tssh 30 "pidin -f an | grep p0stub | grep -v grep" || true)" && { echo "REFUSED: p0stub running"; exit 4; }
  P0CPU="$(p0cfg cpu)" P0PRIO="$(p0cfg prio)" P0PER="$(p0cfg period_us)" P0DUR="$(p0cfg duration_s)" P0LEAD="$(p0cfg lead_us)"
  P0DEL="$(p0cfg start_delay_s)" P0MAR="$(p0cfg stub_margin_s)"
  echo "p0stub copied and verified (sha256 $(sha256sum build/a14/p0stub | cut -c1-64)); cpu ${P0CPU} FIFO ${P0PRIO} period ${P0PER} us duration ${P0DUR} s lead ${P0LEAD} us start delay ${P0DEL} s"
fi
if [ "${KANY}" = 1 ]; then # containment probe: build/a14 (scripts/build-a14.sh), sha256 on both sides
  (cd build/a14 && sha256sum -c --quiet SHA256SUMS) || { echo "STOP: build/a14 differs from SHA256SUMS"; exit 1; }
  timeout 60 "${T}" put root build/a14/contain_probe "${TD}/contain_probe" > /dev/null && tssh 30 "chmod 755 ${TD}/contain_probe" || exit 1
  grep -q "$(sha256sum build/a14/contain_probe | cut -c1-64)" <<< "$(tssh 30 "openssl dgst -sha256 ${TD}/contain_probe")" || { echo "STOP: target copy of contain_probe differs"; exit 1; }
  KDUR="$(kcfg harness_duration_s)" KMIN="$(kcfg min_before_s)" KMAX="$(kcfg max_wait_s)" KLIFE="$(kcfg lifecycle_after_s)"
  KCPU="$(kcfg cpu)" KCP="$(kcfg prio)" KTO="$(kcfg to_prio)" KGTO="$(kcfg gone_timeout_ms)" KCAND="$(kcfg candidate)"
  echo "contain_probe copied and verified (sha256 $(sha256sum build/a14/contain_probe | cut -c1-64)); harness ${KDUR} s, op at >= ${KMIN} s, wait for a late verdict <= ${KMAX} s, probe CPU ${KCPU} FIFO ${KCP}"
fi
SPIN="$(kh_install build/a8e)" || { echo "STOP: keep-hot install failed"; exit 1; }
echo "target copies verified (sha256); spinhot ${SPIN}"
pre="$(tssh 60 "sh ${TD}/cond-trial.sh check; sh ${KH_TD}/keephot.sh check")"
echo "${pre}"
grep -q 'spinhot' <<< "$(tssh 30 "pidin -f an | grep spinhot | grep -v grep" || true)" && { echo "REFUSED: spinhot running"; exit 4; }
target_clean_ok processes objects spinhot <<< "${pre}" || { echo "REFUSED: target not clean (scripts/target/cond-trial.sh clean)"; exit 4; }
[ -z "$(a7_leftovers)" ] || { echo "REFUSED: leftover ${A7_PREFIX} objects on the target"; exit 4; }
need=""
for c in "${ORDER[@]}"; do case "${c%%:*}" in C1) need+=" telematics-agent-150" ;; C2 | C3 | R0-cpu3 | P0-rc2-* | K-*) need+=" telematics-agent-150rc2" ;; RC3-*) need+=" telematics-agent-150rc3" ;; esac; done
need="$(tr ' ' '\n' <<< "${need}" | sort -u | tr '\n' ' ')"
if [ -n "${need// /}" ]; then
  scripts/import-images.sh --verify-only ${need} > "${RAWB}/images-verify.txt" 2>&1 || { cat "${RAWB}/images-verify.txt"; echo "STOP: candidate images not present as locked (scripts/import-images.sh)"; exit 1; }
  echo "candidate images verified on the target:${need}"
fi

# environment (per block; copied into every trial.json)
QPID="$(cat qnx-vm/output/qemu.pid 2> /dev/null || echo 0)"
ENVF="${RAWB}/environment.json"
TENV="$(tssh 30 "sh ${TD}/cond-trial.sh env")"
python3 - "${ENVF}" "${QPID}" "${LB}" "${VB}" "${PROF}" "${SPIN}" "${TURBO}" "${POWER}" <<PY || { echo "STOP: environment snapshot failed"; exit 1; }
import json, os, subprocess, sys
out, qpid, lb, vb, prof, spin, turbo, power = sys.argv[1:]
def sh(c):
    try: return subprocess.run(c, shell=True, capture_output=True, text=True, timeout=20).stdout.strip()
    except Exception as e: return f"error: {e}"
cmd = open(f"/proc/{qpid}/cmdline").read().split("\0") if os.path.exists(f"/proc/{qpid}/cmdline") else []
tenv = dict(l.split("=", 1) for l in """${TENV}""".splitlines() if "=" in l)
import datetime
def iso(lst):
    try: return datetime.datetime.strptime(" ".join(lst.split()), "%a %b %d %H:%M:%S %Y").astimezone().isoformat()
    except Exception: return None
env = {"qemu_version": sh(f"{cmd[0]} --version | head -1") if cmd else "unknown", "qemu_cmdline": " ".join(os.path.basename(x) if x.startswith("/") else x for x in cmd),
       "qemu_pid": qpid, "qemu_affinity": sh(f"taskset -cp {qpid} 2>/dev/null | sed 's/.*: //'"),
       "host_cpu_model": sh("grep -m1 'model name' /proc/cpuinfo | sed 's/.*: //'"), "host_kernel": sh("uname -r"),
       "guest_kernel": tenv.get("uname"), "guest_boot_id": tenv.get("boot_id"),
       "qemu_start_lstart": sh(f"ps -o lstart= -p {qpid}") if cmd else None,
       "p0stub_sha256": sh("sha256sum build/a14/p0stub | cut -c1-64") if os.path.exists("build/a14/p0stub") else None,
       "sdp": sh("qcc -V gcc_ntox86_64 --version 2>/dev/null | head -1") or open("build/a8/BUILDINFO").readline().strip(),
       "build_a8_buildinfo": open("build/a8/BUILDINFO").read().strip().splitlines()[:2] if os.path.exists("build/a8/BUILDINFO") else None,
       "git_sha": sh("git rev-parse HEAD"), "git_dirty_paths": sh("git status --porcelain -- vehicle scripts config | wc -l"),
       "build_a8_sha256sums": sh("sha256sum build/a8/SHA256SUMS | cut -c1-64"), "build_a10_sha256sums": sh("sha256sum build/a10/SHA256SUMS | cut -c1-64"),
       "spinhot_sha256": spin, "power_profile": prof, "timing_ready": vb, "timing_ready_log": lb,
       "host_turbo_check": json.loads(turbo), "host_tag": "host turbo OFF" if json.loads(turbo).get("ok") else "host turbo ON"}
env["qemu_start_time"] = iso(env["qemu_start_lstart"]) if env.get("qemu_start_lstart") else None
env["host_power_block_start"] = json.loads(power)
json.dump(env, open(out, "w"), indent=1)
PY
echo "environment: $(tr -d '\n' < "${ENVF}" | cut -c1-400)"

PORT="$(cfg "['telemetry_port']")"; MARGIN="$(cfg "['unresponsive_margin_s']")"
KCPUS="$(cfg "['keephot']['cpus']")"; KPRIO="$(cfg "['keephot']['priority']")"; KEXTRA="$(cfg "['keephot']['max_extra_s']")"
C3RUN="$(cfg "['c3_candidate_run_s']")"; LWAIT="$(cfg "['candidate_listen_wait_s']")"
TG="$(cfg "['thermal_gate']['t_gate_c']")"; TGP="$(cfg "['thermal_gate']['poll_s']")"; TGB="$(cfg "['thermal_gate']['bound_s']")"; TGS="$(cfg "['thermal_gate']['sample_interval_s']")"
echo "thermal gate: T_gate ${TG} C, poll ${TGP} s, bound ${TGB} s (evidence: config/a13.json thermal_gate._evidence); in-trial package sampler every ${TGS} s"

# ---- one candidate container: start_cand <tdir> <variant> <mask> [busy_us] ; sets CN POD CPID CIP ----
start_cand() {
  local d="$1" v="$2" m="$3" busy="${4:-}" args=() R=() i=0 st
  POD="${A7_PREFIX}pod-${CUR: -12}"; CN="${A7_PREFIX}ta-${CUR: -12}"
  a7_pod_create "${POD}" 0 "${d}" 2>> "${d}/cand-create.txt" || { echo "pod create failed"; return 1; }
  local PODID="${A7_ID}"
  mapfile -t args < <(python3 scripts/lib/candidate-configs.py --args "${v}" "${m}" "${PODID}" ${CDIAG:+--diag})
  while [ $i -lt ${#args[@]} ]; do
    if [ "${args[$i]}" = --name ]; then i=$((i + 2)); continue; fi
    if [ -n "${busy}" ] && [ "${args[$i]}" = "--arg=--worker-busy-us" ]; then R+=("${args[$i]}" "--arg=${busy}"); i=$((i + 2)); continue; fi
    R+=("${args[$i]}"); i=$((i + 1))
  done
  a7_ctr_create "${CN}" "${d}" "${R[@]}" 2>> "${d}/cand-create.txt" || { echo "container create failed"; return 1; }
  cp "${d}/${CN}.json" "${d}/cand-config.json"
  a7_q "qcmctl container start ${CN}" > "${d}/cand-start.txt" 2>&1; st=$?
  sleep 1
  local s; s="$(a7_state "${CN}")"; echo "start exit=${st} state=${s}" >> "${d}/cand-start.txt"
  [ "${st}" = 0 ] && [ "${s}" = Running ] || { echo "candidate not Running (start exit ${st}, state ${s})"; return 1; }
  CPID="$(a7_ctr_pid "${CN}")"; CIP="$(a7_pod_ip "${POD}")"
  for _ in $(seq 1 $((LWAIT * 2))); do a7_q "qcmctl container logs ${CN}" 2> /dev/null | grep -q 'ev=listen' && break; sleep 0.5; done
  a7_q "qcmctl container logs ${CN}" > "${d}/cand-logs-start.txt" 2>&1
  a7_q "pidin -p ${CPID} -F '%a %b %N %p %J %i'" > "${d}/cand-pidin.txt" 2>&1
  a7_q "curl -s -m 5 http://${CIP}:18080/health; echo; curl -s -m 5 http://${CIP}:18080/version; echo" > "${d}/cand-health.txt" 2>&1
  echo "candidate ${CN} variant ${v} mask ${m}${busy:+ busy_us ${busy}} pid ${CPID} ip ${CIP}: $(grep -m1 'ev=worker' "${d}/cand-logs-start.txt" || echo 'no worker line')"
  grep -q 'ev=listen' "${d}/cand-logs-start.txt" || { echo "candidate never logged ev=listen"; return 1; }
  if [ "${v}" != 150 ]; then
    grep -q "ev=worker setsched_fifo_prio=60 rc=0 (EOK) readback policy=1 prio=60 runmask=${m}" "${d}/cand-logs-start.txt" ||
      { echo "worker placement/priority readback not as declared (FIFO 60, runmask ${m})"; return 1; }
  fi
  return 0
}
stop_cand() { # stop_cand <tdir>: logs, stop, gone check, remove container and pod
  local d="$1"
  a7_q "qcmctl container logs ${CN}" > "${d}/cand-logs-end.txt" 2>&1
  date +%s.%N > "${d}/cand-stop-t0.txt"
  a7_q "qcmctl container stop -T 5 ${CN}" > "${d}/cand-stop.txt" 2>&1; echo "stop exit=$?" >> "${d}/cand-stop.txt"
  date +%s.%N >> "${d}/cand-stop-t0.txt"
  echo "state after stop: $(a7_state "${CN}")" >> "${d}/cand-stop.txt"
  a7_q "pidin -p ${CPID} -F '%a %N' 2>&1 | grep -v '^ *pid' || echo 'pid gone'" >> "${d}/cand-stop.txt" 2>&1
  a7_ctr_remove "${CN}" 2>> "${d}/cand-stop.txt"; a7_pod_remove "${POD}" 2>> "${d}/cand-stop.txt"
  grep -q 'pid gone' "${d}/cand-stop.txt"
}

declare -A SNAPOK=() REPOF=()
# klife <label>: containment lifecycle snapshot (qcmctl status JSON; pid check and telematics_agent processes)
klife() {
  a7_ctr_json "${CN}" > "${TDIR}/klife-$1.json" 2>&1
  { echo "host_time=$(date +%s.%N)"; a7_q "kill -0 ${CPID} 2>/dev/null && echo pid_alive=1 || echo pid_alive=0; pidin -p ${CPID} -F '%a %b %N %p %J' 2>&1; echo '--- telematics_agent processes'; pidin -f an | grep telematics_agent | grep -v grep || echo none"; } > "${TDIR}/klife-$1.txt" 2>&1
}
FORCE=""
if [ -n "${BALLAST_FORCE_INVALID:-}" ]; then
  [[ "${TAG}" == smoke* ]] || { echo "REFUSED: BALLAST_FORCE_INVALID is a smoke-test hook (needs --tag smoke...)"; exit 2; }
  FORCE=",${BALLAST_FORCE_INVALID},"; echo "SMOKE TEST HOOK: forced invalid attempts ${BALLAST_FORCE_INVALID}"
fi
N=1 ATT=1
while [ "${N}" -le "${#ORDER[@]}" ]; do
  COND="${ORDER[$((N - 1))]}"; NN="$(printf %02d "${N}")"
  BASE="${COND%%:*}"; TELE="${TELE_DEF}"; [[ "${COND}" == *:* ]] && TELE="${COND##*:}"
  CUR="${TAG}b${BLOCK}t${NN}-$(rid_base "${BASE}")-${TELE}-$(date +%H%M%S)"
  SUF=""; [ "${ATT}" = 1 ] || SUF="-a${ATT}"
  TDIR="${RAWB}/t${NN}-${BASE}-${TELE}${SUF}"; mkdir -p "${TDIR}"; KH_DIR="${TDIR}"
  echo; echo "== trial ${NN}/${#ORDER[@]} attempt ${ATT} ${COND} (telemetry ${TELE}) run ${CUR} $(date -Iseconds)"
  REASON="" FORCED=false
  fail() { [ -z "${REASON}" ] && REASON="$*"; echo "TRIAL FAILURE: $*"; }
  # permanent pre-trial thermal gate (user decision 2026-12-06): wait, bounded, until package <= T_gate; else abort the BLOCK
  python3 scripts/thermal-gate.py gate --t-gate-c "${TG}" --poll-s "${TGP}" --bound-s "${TGB}" --out "${TDIR}/gate.jsonl" > "${TDIR}/gate.txt" 2>&1; grc=$?
  echo "thermal gate: $(cat "${TDIR}/gate.txt")"
  if [ "${grc}" = 4 ]; then
    echo "ABORT BLOCK: the host package temperature did not reach T_gate ${TG} C within ${TGB} s; lowest seen $(python3 -c 'import json,sys; print(json.loads(open(sys.argv[1]).read().splitlines()[-1])["lowest_c"])' "${TDIR}/gate.jsonl") C. T_gate evidence: $(python3 -c "import json; print(json.load(open('${CFG}'))['thermal_gate']['_evidence'])"). T_gate is not raised and the gate is not skipped."
    exit 8
  fi
  [ "${grc}" = 0 ] || { echo "STOP: thermal gate error (exit ${grc})"; exit 1; }
  python3 scripts/host-turbo.py check > "${TDIR}/turbo-check.txt" 2>&1 || { echo "REFUSED: host turbo is not disabled before trial ${NN} ($(head -1 "${TDIR}/turbo-check.txt")); the user runs: echo 1 | sudo tee /sys/devices/system/cpu/intel_pstate/no_turbo"; exit 3; }
  python3 scripts/host-power.py check > "${TDIR}/power-before.json" 2>&1 || { echo "REFUSED: host power precondition not met before trial ${NN} ($(cat "${TDIR}/power-before.json")); the user plugs in AC and runs: powerprofilesctl set performance"; exit 3; }
  python3 scripts/host-turbo.py sample --cpus "${HCPUS}" --n 3 --interval-s 0.2 --label start --out "${TDIR}/hostcpu.jsonl"
  python3 "${IDLE_SNAP}" --out "${TDIR}/idle.jsonl" --label start --cpus "${HCPUS}" --max-temp-c "${TLIM}" > "${TDIR}/idle-start.txt" 2>&1
  trc=$?; [ "${trc}" = 3 ] && fail "temperature limit at the start"; [ "${trc}" = 0 ] || [ "${trc}" = 3 ] || fail "start snapshot failed (${trc})"
  if [ -n "${FORCE}" ] && [[ "${FORCE}" == *",${NN}:${ATT},"* ]]; then FORCED=true; fail "forced invalid (smoke-test hook BALLAST_FORCE_INVALID)"; fi
  CAND="" CN="" BUSY="" CDIAG="" P0P="" P0RC="" P0SNAP=0 KRC="" KCLS=""
  TDUR="${DUR}"; [[ "${BASE}" == K-* ]] && TDUR="${KDUR}"
  case "${BASE}" in
    C1) CAND="150 0x8" ;; C2 | C3 | P0-rc2-cpu1) CAND="150rc2 0x2" ;; R0-cpu3) CAND="150rc2 0x8" ;; RC3-*) CAND="150rc3 0x2"; BUSY="${BASE#RC3-}" ;;
    P0-rc2-cpu2) CAND="${DIAGV} ${DIAGM}"; CDIAG=1 ;;
    K-*) CAND="${KCAND}"; KOP="${BASE#K-}"; KAB="${KOP#*-}"; KOP="${KOP%%-*}" ;;
  esac
  if [ -z "${REASON}" ] && [ -n "${CAND}" ]; then
    # shellcheck disable=SC2086
    start_cand "${TDIR}" ${CAND} ${BUSY} || fail "candidate start/readback"
    [ -z "${REASON}" ] && [[ "${BASE}" == K-* ]] && klife before
    if [ -z "${REASON}" ] && [ "${BASE}" = C3 ]; then
      echo "C3: candidate runs ${C3RUN} s, then scripted qcmctl stop"; sleep "${C3RUN}"
      if stop_cand "${TDIR}"; then echo "C3: candidate stopped, pid gone, removed ($(tr '\n' ' ' < "${TDIR}/cand-stop-t0.txt"))"; CN=""; else fail "C3 stop: candidate not gone"; fi
    fi
  fi
  if [ -z "${REASON}" ]; then
    if ! kh_start "${CUR}" "${KPRIO}" "$((TDUR + KEXTRA))" ${KCPUS}; then fail "keep-hot spinners not ready / readback mismatch"; fi
  fi
  if [ -z "${REASON}" ]; then
    HOSTADDR=none TF=0
    if [ "${TELE}" = on ]; then
      TF=1; rm -f "${TDIR}/recv.ready"
      python3 scripts/telemetry-recv.py --out "${TDIR}/recv" --port "${PORT}" --duration-s "$((TDUR + 40))" --idle-timeout-s 5 --ready-file "${TDIR}/recv.ready" > "${TDIR}/recv-stdout.txt" 2>&1 &
      RP=$!
      for _ in $(seq 1 50); do [ -s "${TDIR}/recv.ready" ] && break; sleep 0.1; done
      [ -s "${TDIR}/recv.ready" ] && HOSTADDR="$(cut -d: -f1 "${TDIR}/recv.ready")" || fail "receiver not listening"
    fi
  fi
  if [ -z "${REASON}" ]; then
    python3 scripts/thermal-gate.py sample --interval-s "${TGS}" --duration-s "$((TDUR + 20))" --out "${TDIR}/pkg-temp.txt" > /dev/null 2>&1 &
    SP=$!
    tssh "$((TDUR + MARGIN))" "sh ${TD}/cond-trial.sh trial ${CUR} ${TDUR} ${TF} ${HOSTADDR} ${PORT}" > "${TDIR}/target.txt" 2>&1 &
    TP=$!; TL=$(date +%s.%N)
    if [[ "${BASE}" == P0-* ]]; then
      for _ in $(seq 1 100); do grep -q '^started ' "${TDIR}/target.txt" && break; sleep 0.1; done
      grep -q '^started ' "${TDIR}/target.txt" || fail "P0: harness 'started' line not seen within 10 s"
      if [ -z "${REASON}" ] && [ -z "${SNAPOK[${BASE}]:-}" ]; then # CPU 2 residents, before the stub starts
        tssh 30 "pidin -F '%a %b %N %p %J %i'" > "${TDIR}/p0-residents-pidin.txt" 2>&1 && P0SNAP=1
        echo "P0: CPU ${P0CPU} residents snapshot ($(date -Iseconds)): $(python3 scripts/lib/pidin_residents.py --brief "${TDIR}/p0-residents-pidin.txt" "${P0CPU}")"
      fi
      w="$(python3 -c "import sys,time; print(max(0.0, ${TL} + ${P0DEL} - time.time()))")"; sleep "${w}"
      if [ -z "${REASON}" ]; then
        date -Iseconds > "${TDIR}/p0stub-launch.txt"
        tssh "$((P0DUR + P0MAR))" "${TD}/p0stub --run-id ${CUR} --cpu ${P0CPU} --prio ${P0PRIO} --duration-s ${P0DUR} --period-us ${P0PER} --lead-us ${P0LEAD}" > "${TDIR}/p0stub.txt" 2>&1 &
        P0P=$!
      fi
    fi
    if [[ "${BASE}" == K-* ]]; then
      for _ in $(seq 1 100); do grep -q '^started ' "${TDIR}/target.txt" && break; sleep 0.1; done
      grep -q '^started ' "${TDIR}/target.txt" || fail "K: harness 'started' line not seen within 10 s"
      w="$(python3 -c "import time; print(max(0.0, ${TL} + ${KMIN} - time.time()))")"; sleep "${w}"
      python3 - "${TDIR}/recv/telemetry.jsonl" "${CUR}" "${TL}" "${KMAX}" > "${TDIR}/contain-wait.txt" 2>&1 <<'PY'
import json, sys, time
f, run, tl, kmax = sys.argv[1], sys.argv[2], float(sys.argv[3]), float(sys.argv[4])
while True:
    seen = None
    try:
        for l in open(f):
            if '"gateway_verdict"' in l and run in l:
                try:
                    x = json.loads(l)
                except ValueError:
                    continue
                if x.get("run_id") == run and (x.get("late") == 1 or (x.get("e2e_us") or 0) > 5000):
                    seen = x; break
    except OSError:
        pass
    if seen:
        print(f"late verdict seen: cycle {seen.get('cycle')} e2e_us {seen.get('e2e_us')} ts_monotonic_us {seen.get('ts_monotonic_us')}; host +{time.time() - tl:.2f} s after the harness launch")
        break
    if time.time() >= tl + kmax:
        print(f"no late verdict seen by +{kmax} s after the harness launch (operation runs anyway; BEFORE decides)")
        break
    time.sleep(0.2)
PY
      echo "K: $(cat "${TDIR}/contain-wait.txt")"
      if [ -z "${REASON}" ]; then
        tssh 60 "${TD}/contain_probe --run-id ${CUR} --op ${KOP} --pid ${CPID} --abilities ${KAB} --cpu ${KCPU} --prio ${KCP} --to-prio ${KTO} --gone-timeout-ms ${KGTO}" > "${TDIR}/contain-probe.txt" 2>&1; KRC=$?
        echo "K: contain_probe exit ${KRC}: $(grep -E '^(op_result|t_start_us)=' "${TDIR}/contain-probe.txt" | tr '\n' ' ')"
        sleep "${KLIFE}"; klife after
      fi
    fi
    sleep 20; kh_readback "${CUR}" "${KPRIO}" || fail "keep-hot mid-run readback"
    wait "${TP}"; trc=$?
    if [ -n "${P0P}" ]; then wait "${P0P}"; P0RC=$?; P0P=""; echo "p0stub exit ${P0RC}: $(tail -1 "${TDIR}/p0stub.txt")"; fi
    kill "${SP}" 2> /dev/null; wait "${SP}" 2> /dev/null
    echo "in-trial package temperature: $(python3 scripts/thermal-gate.py peak "${TDIR}/pkg-temp.txt")"
    [ "${trc}" = 0 ] || fail "target trial script exit ${trc}"
    for p in lka_steer actuator_gw vehicle_plant mirror_ctl; do grep -q "^${p} exit=0$" "${TDIR}/target.txt" || fail "${p} did not exit 0"; done
    [ "${TF}" = 0 ] || grep -q '^ballast_telemetry exit=0$' "${TDIR}/target.txt" || fail "ballast_telemetry did not exit 0"
    if [ -n "${CN}" ]; then
      s="$(a7_state "${CN}")"; echo "candidate state at the end of the measurement: ${s}" | tee "${TDIR}/cand-state-end.txt"
      [[ "${BASE}" == K-* ]] && klife end
      [ "${s}" = Running ] || [[ "${BASE}" == K-kill-* ]] || fail "candidate not Running through the measurement"
      # containment trials: the keep-hot spinners (FIFO 1, CPUs 1-3) are stopped BEFORE the scripted stop: a candidate
      # contained to priority 1 on CPU 1 did not stop (qcmctl stop -T 5 "Call timed out") while the FIFO 1 spinner ran
      # there (smoke 2026-12-06, results/logs/smokek-b1-s1-20261206T162206.txt); both measurement windows are over here
      if [[ "${BASE}" == K-* ]] && [ -n "${KH_PID:-}" ]; then kh_stop "${CUR}" || fail "keep-hot stop"; fi
      stop_cand "${TDIR}" || fail "candidate stop: not gone"; CN=""
    fi
  fi
  [ -n "${KH_PID:-}" ] && { kh_stop "${CUR}" || fail "keep-hot stop"; }
  [ -n "${CN}" ] && { stop_cand "${TDIR}" || true; CN=""; }
  if [ -n "${RP}" ]; then wait "${RP}"; echo "receiver exit $?: $(tail -1 "${TDIR}/recv-stdout.txt")"; RP=""; fi
  python3 "${IDLE_SNAP}" --out "${TDIR}/idle.jsonl" --label end --cpus "${HCPUS}" --max-temp-c "${TLIM}" > "${TDIR}/idle-end.txt" 2>&1
  trc=$?; [ "${trc}" = 3 ] && fail "temperature limit at the end"
  python3 "${IDLE_SNAP}" --throttle-check "${TDIR}/idle.jsonl" --cpus "${HCPUS}" > "${TDIR}/throttle-check.txt" 2>&1
  THR=$?; [ "${THR}" = 0 ] || fail "thermal_throttle counter increased (A8f rule: INVALID)"
  python3 scripts/host-turbo.py sample --cpus "${HCPUS}" --n 3 --interval-s 0.2 --label end --out "${TDIR}/hostcpu.jsonl"
  [ "$(python3 -c 'import json,sys; print(json.loads(open(sys.argv[1]).read().splitlines()[-1])["no_turbo"])' "${TDIR}/hostcpu.jsonl")" = 1 ] || fail "host no_turbo changed during the trial (P-A12-2)"
  python3 scripts/host-power.py check > "${TDIR}/power-after.json" 2>&1 || fail "host power precondition lost during the trial (AC offline or power profile changed; $(head -c 200 "${TDIR}/power-after.json"))"
  read -r VT LT <<< "$(verify)"
  [ "${VT}" = TIMING-READY ] || fail "pinning lost: pin-qemu.sh --verify after the trial says ${VT} (${LT})"
  n=0
  for src in $(sed -n "s/^SHA2\{0,1\}-\{0,1\}256(\(\/dev\/shmem\/ballast_run_${CUR}_[^)]*\))= .*/\1/p" "${TDIR}/target.txt" 2> /dev/null); do
    dst="${TDIR}/$(basename "${src}")"
    timeout 120 "${T}" get root "${src}" "${dst}" > /dev/null 2>&1
    want="$(sed -n "s|^SHA2\{0,1\}-\{0,1\}256(${src})= ||p" "${TDIR}/target.txt" | tail -1)"; got="$(sha256sum "${dst}" 2> /dev/null | cut -d' ' -f1)"
    if [ "${want}" = "${got}" ]; then tssh 30 "rm -f ${src}"; n=$((n + 1)); else fail "fetch mismatch $(basename "${src}")"; fi
  done
  [ "${n}" = 8 ] || fail "fetched ${n} of 8 output files"
  if [[ "${BASE}" == P0-* ]]; then # P0 stub result, CSV fetch (sha256), window inside the lka_steer release window
    P0CSV="/dev/shmem/ballast_p0_${CUR}.csv"
    if [ "${P0RC}" != 0 ]; then fail "P0: p0stub exit ${P0RC:-not started}"; fi
    grep -q '^p0stub done .*-> OK.* sleep_error=0 ' "${TDIR}/p0stub.txt" || fail "P0: p0stub placement not OK or sleep_error"
    grep -q ' drops=0 ' "${TDIR}/p0stub.txt" || fail "P0: p0stub recorder drops"
    want="$(tssh 30 "openssl dgst -sha256 ${P0CSV}" 2> /dev/null | sed 's/.*= //')"
    timeout 120 "${T}" get root "${P0CSV}" "${TDIR}/$(basename "${P0CSV}")" > /dev/null 2>&1
    got="$(sha256sum "${TDIR}/$(basename "${P0CSV}")" 2> /dev/null | cut -d' ' -f1)"
    if [ -n "${want}" ] && [ "${want}" = "${got}" ]; then tssh 30 "rm -f ${P0CSV}"; else fail "P0: stub CSV fetch mismatch or missing"; fi
    python3 - "${TDIR}/$(basename "${P0CSV}")" "${TDIR}/ballast_run_${CUR}_lka_steer.csv" > "${TDIR}/p0-window.txt" 2>&1 <<'PY' || fail "P0: stub window not inside the lka_steer release window ($(tail -1 "${TDIR}/p0-window.txt"))"
import csv, sys
m = {l[1:].split("=", 1)[0].strip(): l.split("=", 1)[1].strip() for l in open(sys.argv[1]) if l.startswith("#") and "=" in l}
s0 = int(m["t0_us"]); s1 = s0 + int(m["releases"]) * int(m["period_us"])
r = [int(x["release_us"]) for x in csv.DictReader(open(sys.argv[2]))]
l0, l1 = min(r), max(r)
print(f"stub window [{s0}, {s1}) us; lka_steer releases [{l0}, {l1}] us; margins start {s0 - l0} us end {l1 - s1} us")
sys.exit(0 if l0 <= s0 and s1 <= l1 else 1)
PY
    cat "${TDIR}/p0-window.txt"
    if [ -f "${TDIR}/p0-residents-pidin.txt" ]; then python3 scripts/lib/pidin_residents.py "${TDIR}/p0-residents-pidin.txt" "${P0CPU}" > "${TDIR}/p0-residents.json" || fail "P0: residents parse"; fi
    [ -n "$(tssh 30 "ls /dev/shmem/ballast_p0_* 2> /dev/null; pidin -f an | grep p0stub | grep -v grep" || true)" ] && fail "P0: stub output or process left on the target"
  fi
  if [[ "${BASE}" == K-* ]]; then # containment: probe result, windows, lifecycle file
    [ "${KRC}" = 0 ] || fail "K: contain_probe exit ${KRC:-not run}"
    grep -q '^placement=.*-> OK' "${TDIR}/contain-probe.txt" || fail "K: probe placement not OK"
    grep -q '^op_result=' "${TDIR}/contain-probe.txt" || fail "K: no op_result line"
    python3 - "${TDIR}" <<'PY' || fail "K: lifecycle file"
import json, os, sys
d = sys.argv[1]; out = {}
for lab in ("before", "after", "end"):
    j, t = os.path.join(d, f"klife-{lab}.json"), os.path.join(d, f"klife-{lab}.txt")
    if not os.path.exists(j):
        continue
    raw = open(j).read(); i = raw.find("{")
    try:
        st = json.JSONDecoder().raw_decode(raw[i:])[0] if i >= 0 else None
    except ValueError:
        st = None
    txt = open(t).read() if os.path.exists(t) else ""
    out[lab] = {"status": st, "pid_alive": True if "pid_alive=1" in txt else False if "pid_alive=0" in txt else None,
                "raw": txt.strip().splitlines()}
json.dump(out, open(os.path.join(d, "contain-lifecycle.json"), "w"), indent=1)
PY
    KCLS="$(python3 scripts/contain-analyze.py --classify "${TDIR}" --run-id "${CUR}" 2>&1)" || fail "K: classify failed (${KCLS})"
    echo "${KCLS}" > "${TDIR}/contain-classify.txt"; echo "K: ${KCLS}"
    grep -q 'before_complete=True after_complete=True' <<< "${KCLS}" || fail "K: a BEFORE/AFTER window is not inside the measured cycles"
  fi
  for f in lka_steer.meta actuator_gw.meta vehicle_plant.meta mirror_ctl.csv.meta; do
    grep -q -- '-> OK' "${TDIR}/ballast_run_${CUR}_${f}" 2> /dev/null || fail "placement self-check not OK in ${f}"
  done
  post="$(tssh 60 "sh ${TD}/cond-trial.sh check")"; echo "${post}" > "${TDIR}/check-after.txt"
  target_clean_ok processes objects <<< "${post}" > /dev/null || fail "target not clean after the trial"
  python3 - "${TDIR}" "${ENVF}" <<PY
import json, sys
d, envf = sys.argv[1], sys.argv[2]
t = {"trial_id": "${BRUN}/t${NN}", "run_id": "${CUR}", "condition": "${BASE}", "group": "${COND}" if ":" in "${COND}" else "${BASE}",
     "telemetry": "${TELE}", "block": ${BLOCK}, "seed": ${SEED}, "order_index": ${N}, "block_run_id": "${BRUN}",
     "candidate": "${CAND}" or None, "candidate_busy_us": "${BUSY}" or None, "valid": not """${REASON}""", "invalid_reason": """${REASON}""" or None,
     "timing_ready": "${VB}", "timing_ready_log": "${LB}", "throttle_check_exit": ${THR}, "duration_s": ${TDUR},
     "repeat_of_slot": ${REPOF[$N]:-None},
     "slot": ${N}, "attempt": ${ATT}, "forced_invalid_test_hook": ${FORCED^}, "timing_ready_after_trial": "${VT}", "timing_ready_after_trial_log": "${LT}",
     "thermal": "idle.jsonl (labels start/end) + throttle-check.txt", "environment": json.load(open(envf))}
import os
g = [json.loads(l) for l in open(d + "/gate.jsonl")] if os.path.exists(d + "/gate.jsonl") else []
t["environment"]["thermal_gate"] = g[-1] if g else None
sn = {}
for l in open(d + "/idle.jsonl"):
    x = json.loads(l); sn[x.get("label")] = x.get("package_temp_mC")
pk = [float(l.split()[1]) for l in open(d + "/pkg-temp.txt")] if os.path.exists(d + "/pkg-temp.txt") else []
t["environment"]["package_temp_c"] = {"before": sn.get("start", 0) / 1000 if sn.get("start") is not None else None,
    "after": sn.get("end", 0) / 1000 if sn.get("end") is not None else None, "peak_in_trial": max(pk) if pk else None, "in_trial_samples": len(pk)}
hc = [json.loads(l) for l in open(d + "/hostcpu.jsonl")] if os.path.exists(d + "/hostcpu.jsonl") else []
t["environment"]["host_cpu"] = {"diagnostic_only": True, "samples": hc}
def _pj(f):
    try: return json.load(open(d + "/" + f))
    except Exception: return None
t["environment"]["host_power"] = {"before": _pj("power-before.json"), "after": _pj("power-after.json"),
    "rule": "AC adapter online = 1 and power profile = performance before and after every trial (PROMPT 24 user decision 2026-12-06)"}
t["environment"]["host_tag"] = "host turbo OFF" if hc and all(x.get("no_turbo") == "1" for x in hc) else "host turbo NOT verified OFF"
if t["condition"].startswith("K-"):
    rd = lambda f: open(d + "/" + f).read().strip() if os.path.exists(d + "/" + f) else None
    t["containment"] = {"config": json.load(open("${KCFG}")), "op": "${KOP:-}", "abilities": "${KAB:-}", "probe_exit": "${KRC}" or None,
                        "probe_output": rd("contain-probe.txt"), "wait": rd("contain-wait.txt"), "classify": rd("contain-classify.txt"),
                        "lifecycle_file": "contain-lifecycle.json", "worker_pid": "${CPID:-}" or None}
if t["condition"].startswith("P0-"):
    rd = lambda f: open(d + "/" + f).read().strip() if os.path.exists(d + "/" + f) else None
    t["p0"] = {"config": json.load(open("${P0CFG}")), "diagnostic_placement": "${CDIAG}" == "1",
               "diagnostic_config": json.load(open("${DIAGCFG}")) if "${CDIAG}" == "1" else None,
               "stub_launch": rd("p0stub-launch.txt"), "stub_exit": "${P0RC}" or None, "stub_summary": rd("p0stub.txt"),
               "window_check": rd("p0-window.txt"),
               "cpu2_residents": json.load(open(d + "/p0-residents.json")) if os.path.exists(d + "/p0-residents.json") else None,
               "cpu2_residents_note": "pidin -F '%a %b %N %p %J %i' after the harness 'started' line, before the stub; once per condition until a valid trial has it"}
json.dump(t, open(d + "/trial.json", "w"), indent=1)
PY
  echo "{\"slot\": ${N}, \"attempt\": ${ATT}, \"valid\": $([ -z "${REASON}" ] && echo true || echo false), \"dir\": \"$(basename "${TDIR}")\"}" >> "${RAWB}/attempts.jsonl"
  POL="$(python3 scripts/lib/trial_policy.py "${RAWB}/attempts.jsonl")" || { echo "STOP: trial policy error (${RAWB}/attempts.jsonl)"; exit 1; }
  [ "${NOREP}" = 1 ] && [ "${POL%% *}" = repeat ] && POL="stop --no-repeat: an INVALID trial stops the block (policy would have said: ${POL})"
  case "${POL%% *}" in
    next) echo "trial ${NN} ${COND} attempt ${ATT}: valid; raw ${TDIR}"; [ "${P0SNAP}" = 1 ] && SNAPOK[${BASE}]=1
      if [[ "${KCLS}" == R-eff=UNINFORMATIVE* ]] && [ -z "${REPOF[$N]:-}" ]; then
        ORDER+=("${COND}"); REPOF[${#ORDER[@]}]="${N}"
        echo "K: slot ${N} UNINFORMATIVE (no late cycle BEFORE): repeated ONCE as slot ${#ORDER[@]} (separate from the INVALID-TRIAL POLICY)"
      fi
      N=$((N + 1)); ATT=1 ;;
    repeat) echo "trial ${NN} ${COND} attempt ${ATT} INVALID (discarded, kept as evidence): ${REASON} (raw ${TDIR}); policy: ${POL}"; ATT=$((ATT + 1)) ;;
    *) echo "STOP: trial ${NN} ${COND} attempt ${ATT} INVALID: ${REASON} (raw ${TDIR}); policy: ${POL}"; exit 1 ;;
  esac
done
read -r VA LA <<< "$(verify)"
echo "pin verify after the block: ${VA} (${LA})"
NINV="$(grep -c '"valid": false' "${RAWB}/attempts.jsonl" || true)"
echo "{\"block_run_id\": \"${BRUN}\", \"invalid_attempts_discarded\": ${NINV:-0}, \"host_tag\": \"host turbo OFF\", \"timing_before\": \"${VB}\", \"timing_before_log\": \"${LB}\", \"timing_after\": \"${VA}\", \"timing_after_log\": \"${LA}\", \"order\": \"${ORDER[*]}\"}" > "${RAWB}/block.json"
[ "${VA}" = TIMING-READY ] || { echo "STOP: timing after the block is ${VA}"; exit 6; }
echo "block ${BRUN} done: ${#ORDER[@]} slots valid, ${NINV:-0} INVALID attempt(s) discarded (kept as evidence); host turbo OFF; raw ${RAWB}; log ${LOG}"
echo "next block: scripts/run-conditions.sh --seed ${SEED} --block $((BLOCK + 1)) --trials-per-condition ${NPER} --conditions ${CONDS}"
