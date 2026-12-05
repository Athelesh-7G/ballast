#!/usr/bin/env bash
# tests/scripts/test_verify_host.sh: the step runner of scripts/verify-host.sh (PROMPT 19 Task 10, docs/VERIFY.md).
#   tests/scripts/test_verify_host.sh          (run from the repository root)
# Uses --simulate-fail N, which runs every step as a no-op that passes, except step N, which fails; no build or test
# is run. Positive: N = 0 runs the 12 steps in the documented order, each reported PASS, then "# verify-host: PASS",
# exit 0. Negative: N = 1, 5 and 12 stop at step N (no later step is started), the last line is
# "# verify-host: FAIL <N> <name>" and the exit code is 1; an invalid N is a usage error (exit 2, no step started).
# Stops at the first failed check (exit 1).
set -euo pipefail
VH=scripts/verify-host.sh
fail() { echo "FAIL $*"; echo "# test-verify-host: FAIL"; exit 1; }
[ -x "${VH}" ] || fail "missing or not executable: ${VH}"
NAMES=(purity spec-trace lock-diff personal-paths unit-tests parser-differential journal fuzz-quick
    sim-determinism scenarios props coverage)
rc=0
out="$("${VH}" --simulate-fail 0 2>&1)" || rc=$?
[ "${rc}" = 0 ] || fail "--simulate-fail 0: exit ${rc}, expected 0"
[ "$(tail -1 <<< "${out}")" = "# verify-host: PASS" ] || fail "--simulate-fail 0: last line '$(tail -1 <<< "${out}")'"
got="$(sed -n 's/^# verify-host: step \([0-9]*\) \([a-z-]*\): PASS.*/\1 \2/p' <<< "${out}" | tr '\n' ' ')"
want=""
for i in "${!NAMES[@]}"; do want="${want}$((i + 1)) ${NAMES[$i]} "; done
[ "${got}" = "${want}" ] || fail "step order: got '${got}', expected '${want}'"
echo "ok   all steps pass: 12 steps in order, '# verify-host: PASS', exit 0"
for n in 1 5 12; do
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
out="$("${VH}" --simulate-fail 13 2>&1)" || rc=$?
[ "${rc}" = 2 ] || fail "--simulate-fail 13: exit ${rc}, expected 2"
grep -q '^# verify-host: step' <<< "${out}" && fail "--simulate-fail 13: a step was started"
rc=0
out="$("${VH}" --bogus 2>&1)" || rc=$?
[ "${rc}" = 2 ] || fail "--bogus: exit ${rc}, expected 2"
echo "ok   negative: invalid arguments are a usage error (exit 2), no step started"
echo "# test-verify-host: PASS"
