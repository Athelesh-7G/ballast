#!/usr/bin/env bash
# tests/scripts/test_sim_determinism.sh: simulator determinism (docs/SIM_SPEC.md §1; PROMPT 19 Task 7).
#   tests/scripts/test_sim_determinism.sh [SEED]          (default seed 1; run from the repository root)
# For every scenario id (`sim --list`) and both policies: run the strict build twice and the ASan+UBSan build once with
# the same seed and require three byte-identical traces (sha256), then run a campaign twice (each must exit 0: no
# invariant FAIL, no error) and compare its summary.
# Stops at the first failed step (exit 1). Prints one summary line per policy and "# sim-determinism: PASS".
set -euo pipefail
SEED="${1:-1}"
SIM=build/host/sim/sim
SAN=build/host/sim-san/sim
[ -x "${SIM}" ] && [ -x "${SAN}" ] || { echo "error: build the simulator first (make build-sim)" >&2; exit 2; }
W="$(mktemp -d "${TMPDIR:-/tmp}/sim-det-XXXXXX")"
cleanup() { rm -f "${W}/a.txt" "${W}/b.txt" "${W}/c.txt" "${W}/ca.txt" "${W}/cb.txt"; rmdir "${W}"; }
trap cleanup EXIT
fail() { echo "FAIL $*"; echo "# sim-determinism: FAIL"; exit 1; }
IDS="$("${SIM}" --list)"
for pol in full readiness_only; do
    n=0
    for id in ${IDS}; do
        "${SIM}" --scenario "${id}" --seed "${SEED}" --policy "${pol}" --out "${W}/a.txt" > /dev/null || true
        "${SIM}" --scenario "${id}" --seed "${SEED}" --policy "${pol}" --out "${W}/b.txt" > /dev/null || true
        "${SAN}" --scenario "${id}" --seed "${SEED}" --policy "${pol}" --out "${W}/c.txt" > /dev/null 2> "${W}/c.err" ||
            { grep -q "runtime error\|AddressSanitizer" "${W}/c.err" && { cat "${W}/c.err"; rm -f "${W}/c.err"; fail "sanitizer: ${id} ${pol}"; }; true; }
        rm -f "${W}/c.err"
        [ -s "${W}/a.txt" ] || fail "empty trace: ${id} ${pol}"
        ha="$(sha256sum < "${W}/a.txt" | cut -d' ' -f1)"
        hb="$(sha256sum < "${W}/b.txt" | cut -d' ' -f1)"
        hc="$(sha256sum < "${W}/c.txt" | cut -d' ' -f1)"
        [ "${ha}" = "${hb}" ] || fail "strict run twice differs: ${id} ${pol} seed ${SEED}"
        [ "${ha}" = "${hc}" ] || fail "strict and sanitized differ: ${id} ${pol} seed ${SEED}"
        n=$((n + 1))
    done
    echo "policy=${pol} seed=${SEED} scenarios=${n} identical(strict x2, asan+ubsan x1)=${n}"
done
"${SIM}" --campaign --seeds 1..20 --steps 20000 --policy full --out "${W}/ca.txt" ||
    fail "campaign: invariant FAIL or error ($(tail -1 "${W}/ca.txt"))"
"${SIM}" --campaign --seeds 1..20 --steps 20000 --policy full --out "${W}/cb.txt" || fail "campaign (second run)"
cmp -s "${W}/ca.txt" "${W}/cb.txt" || fail "campaign summaries differ"
echo "campaign seeds=1..20 steps=20000 policy=full: two runs identical, sha256 $(sha256sum < "${W}/ca.txt" | cut -c1-16)"
echo "# sim-determinism: PASS"
