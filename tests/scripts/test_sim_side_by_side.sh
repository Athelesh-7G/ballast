#!/usr/bin/env bash
# tests/scripts/test_sim_side_by_side.sh: scripts/sim-side-by-side.py (docs/SIM_SPEC.md S-36; PROMPT 19 Task 7).
#   tests/scripts/test_sim_side_by_side.sh       (run from the repository root after make build-sim)
# Positive: on scenario 10 (seed 1, policy full vs readiness_only) the script reports exactly one first diverging step,
# marks exactly that step with ">>", and that step is the first step whose EV/ST/AC lines differ (computed here
# independently with awk); with --from 1 the same holds for steps >= 1 (the behavioural divergence). Negative: two identical traces give "no difference" and exit 0 with no ">>" mark.
# Stops at the first failed step (exit 1).
set -euo pipefail
SIM=build/host/sim/sim
SBS=scripts/sim-side-by-side.py
[ -x "${SIM}" ] || { echo "error: build the simulator first (make build-sim)" >&2; exit 2; }
[ -f "${SBS}" ] || { echo "FAIL missing ${SBS}"; echo "# sim-side-by-side: FAIL"; exit 1; }
W="$(mktemp -d "${TMPDIR:-/tmp}/sim-sbs-XXXXXX")"
cleanup() { rm -f "${W}/a.trace" "${W}/b.trace" "${W}/out.txt" "${W}/ea" "${W}/eb"; rmdir "${W}"; }
trap cleanup EXIT
fail() { echo "FAIL $*"; echo "# sim-side-by-side: FAIL"; exit 1; }
"${SIM}" --scenario 10 --seed 1 --policy full --out "${W}/a.trace" > /dev/null || true
"${SIM}" --scenario 10 --seed 1 --policy readiness_only --out "${W}/b.trace" > /dev/null || true
python3 "${SBS}" "${W}/a.trace" "${W}/b.trace" > "${W}/out.txt" || fail "script exit status on differing traces"
# independent first diverging step: per step, the concatenated EV/ST/AC lines (the step number is field 2)
step_lines() { awk '/^(EV|ST|AC) /{print $2 "\t" $0}' "$1" | sort -s -n -k1,1; }
step_lines "${W}/a.trace" > "${W}/ea"
step_lines "${W}/b.trace" > "${W}/eb"
want="$(awk -F'\t' 'NR==FNR{a[$1]=a[$1] $2 "\n"; next} {b[$1]=b[$1] $2 "\n"} END{for(k in a) if(a[k]!=b[k]) print k; for(k in b) if(!(k in a)) print k}' "${W}/ea" "${W}/eb" | sort -n | head -1)"
[ -n "${want}" ] || fail "scenario 10 traces do not differ (expected a policy difference)"
got="$(sed -n 's/^# first diverging step: \([0-9][0-9]*\)$/\1/p' "${W}/out.txt")"
[ "${got}" = "${want}" ] || fail "first diverging step: script says '${got}', expected ${want}"
marks="$(grep -c '^>>' "${W}/out.txt" || true)"
[ "${marks}" -ge 1 ] || fail "no '>>' mark"
grep '^>>' "${W}/out.txt" | grep -qv "^>> *${want} " && fail "a '>>' mark on a step other than ${want}"
echo "ok   scenario 10 full vs readiness_only: first diverging step ${got} marked (${marks} marked lines)"
# --from 1: step 0 differs only by the policy named in INIT; the first behavioural divergence is computed independently
want1="$(awk -F'\t' 'NR==FNR{a[$1]=a[$1] $2 "\n"; next} {b[$1]=b[$1] $2 "\n"} END{for(k in a) if(k>=1 && a[k]!=b[k]) print k; for(k in b) if(k>=1 && !(k in a)) print k}' "${W}/ea" "${W}/eb" | sort -n | head -1)"
[ -n "${want1}" ] && [ "${want1}" -gt 0 ] || fail "scenario 10 traces do not differ after step 0"
python3 "${SBS}" --from 1 "${W}/a.trace" "${W}/b.trace" > "${W}/out.txt" || fail "script exit status with --from 1"
got1="$(sed -n 's/^# first diverging step: \([0-9][0-9]*\)$/\1/p' "${W}/out.txt")"
[ "${got1}" = "${want1}" ] || fail "--from 1: script says '${got1}', expected ${want1}"
grep '^>>' "${W}/out.txt" | grep -qv "^>> *${want1} " && fail "--from 1: a '>>' mark on a step other than ${want1}"
grep -q '^>>' "${W}/out.txt" || fail "--from 1: no '>>' mark"
echo "ok   --from 1: first behavioural divergence at step ${got1} marked"
python3 "${SBS}" "${W}/a.trace" "${W}/a.trace" > "${W}/out.txt" || fail "script exit status on identical traces"
grep -q '^# no difference$' "${W}/out.txt" || fail "identical traces not reported as 'no difference'"
grep -q '^>>' "${W}/out.txt" && fail "a '>>' mark on identical traces"
echo "ok   negative: identical traces give 'no difference' and no mark"
echo "# sim-side-by-side: PASS"
