#!/usr/bin/env bash
# tests/scripts/test_verify_host.sh: the step runner of scripts/verify-host.sh (PROMPT 19 Task 10, docs/VERIFY.md).
#   tests/scripts/test_verify_host.sh          (run from the repository root)
# Uses --simulate-fail N, which runs every step as a no-op that passes, except step N, which fails; no build or test
# is run. Positive: N = 0 runs the 13 steps in the documented order, each reported PASS, then "# verify-host: PASS",
# exit 0. Negative: N = 1, 5, 12 and 13 stop at step N (no later step is started), the last line is
# "# verify-host: FAIL <N> <name>" and the exit code is 1; an invalid N is a usage error (exit 2, no step started).
# --props-summary prints the P-1 line (with P-1_pass_with_unknown) of each test_props run of a step-11 log (Q-44).
# Stops at the first failed check (exit 1).
set -euo pipefail
VH=scripts/verify-host.sh
fail() { echo "FAIL $*"; echo "# test-verify-host: FAIL"; exit 1; }
[ -x "${VH}" ] || fail "missing or not executable: ${VH}"
NAMES=(purity spec-trace lock-diff personal-paths unit-tests parser-differential journal fuzz-quick
    sim-determinism scenarios props coverage ref-model)
rc=0
out="$("${VH}" --simulate-fail 0 2>&1)" || rc=$?
[ "${rc}" = 0 ] || fail "--simulate-fail 0: exit ${rc}, expected 0"
[ "$(tail -1 <<< "${out}")" = "# verify-host: PASS" ] || fail "--simulate-fail 0: last line '$(tail -1 <<< "${out}")'"
got="$(sed -n 's/^# verify-host: step \([0-9]*\) \([a-z-]*\): PASS.*/\1 \2/p' <<< "${out}" | tr '\n' ' ')"
want=""
for i in "${!NAMES[@]}"; do want="${want}$((i + 1)) ${NAMES[$i]} "; done
[ "${got}" = "${want}" ] || fail "step order: got '${got}', expected '${want}'"
echo "ok   all steps pass: 13 steps in order, '# verify-host: PASS', exit 0"
for n in 1 5 12 13; do
    rc=0
    out="$("${VH}" --simulate-fail "${n}" 2>&1)" || rc=$?
    [ "${rc}" = 1 ] || fail "--simulate-fail ${n}: exit ${rc}, expected 1"
    last="$(tail -1 <<< "${out}")"
    [ "${last}" = "# verify-host: FAIL ${n} ${NAMES[$((n - 1))]}" ] || fail "--simulate-fail ${n}: last line '${last}'"
    started="$(grep -c '^# verify-host: step [0-9]* [a-z-]*: \(PASS\|FAIL\)' <<< "${out}" || true)"
    [ "${started}" = "${n}" ] || fail "--simulate-fail ${n}: ${started} steps reported, expected ${n}"
    grep -q "^# verify-host: step ${n} ${NAMES[$((n - 1))]}: FAIL" <<< "${out}" || fail "--simulate-fail ${n}: no FAIL line"
    echo "ok   step ${n} fails: stops there, '${last}', exit 1"
done
rc=0
out="$("${VH}" --simulate-fail 14 2>&1)" || rc=$?
[ "${rc}" = 2 ] || fail "--simulate-fail 14: exit ${rc}, expected 2"
grep -q '^# verify-host: step' <<< "${out}" && fail "--simulate-fail 14: a step was started"
rc=0
out="$("${VH}" --bogus 2>&1)" || rc=$?
[ "${rc}" = 2 ] || fail "--bogus: exit ${rc}, expected 2"
echo "ok   negative: invalid arguments are a usage error (exit 2), no step started"
# --props-summary (Q-44): the P-1 line of each test_props run, with its PASS_WITH_UNKNOWN count, from a step-11 log
LOG="$(mktemp)"
trap 'rm -f "${LOG}"' EXIT
printf '%s\n' "test_props: seeds 1..100 (E-H, simulated clock, not a QNX measurement)" \
    "  failing runs per property: P-1=0 P-1_pass_with_unknown=31 P-2=0 P-3=0 P-4=0 P-5=0 P-6=0" "ok   P1_x" \
    "test_props: seeds 1..20 (E-H, simulated clock, not a QNX measurement)" \
    "  failing runs per property: P-1=0 P-1_pass_with_unknown=4 P-2=0 P-3=0 P-4=0 P-5=0 P-6=0" > "${LOG}"
out="$("${VH}" --props-summary "${LOG}")" || fail "--props-summary: exit $?"
want="#   props seeds 1..100: failing runs per property: P-1=0 P-1_pass_with_unknown=31 P-2=0 P-3=0 P-4=0 P-5=0 P-6=0
#   props seeds 1..20: failing runs per property: P-1=0 P-1_pass_with_unknown=4 P-2=0 P-3=0 P-4=0 P-5=0 P-6=0"
[ "${out}" = "${want}" ] || fail "--props-summary: got '${out}'"
echo "ok   props summary: one line per test_props run, with P-1 and P-1_pass_with_unknown"
printf '%s\n' "test_props: seeds 1..100" "ok   P1_x" > "${LOG}"
rc=0
"${VH}" --props-summary "${LOG}" > /dev/null || rc=$?
[ "${rc}" = 1 ] || fail "--props-summary without a P-1 line: exit ${rc}, expected 1"
echo "ok   negative: a step-11 log without a P-1 result line gives exit 1"
echo "# test-verify-host: PASS"
