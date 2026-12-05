#!/usr/bin/env bash
# tests/scripts/test_sim_golden.sh: simulator golden traces (docs/SIM_SPEC.md S-35; PROMPT 19 Task 7).
#   tests/scripts/test_sim_golden.sh            (run from the repository root after make build-sim)
# Regenerates each golden trace of sim/golden/ with the simulator and requires it to be byte-identical to the checked-in
# file (sha256 printed). Negative self-check: a copy of the first golden with one changed byte must be detected.
# Stops at the first failed step (exit 1). A golden changes only together with a reviewed SPEC or simulator change; this
# script never writes into sim/golden/.
set -euo pipefail
SIM=build/host/sim/sim
G=sim/golden
[ -x "${SIM}" ] || { echo "error: build the simulator first (make build-sim)" >&2; exit 2; }
# file | arguments (all seed 1): scenario 8 with CP-7 kill, scenario 10 under both policies, scenario 12 both placements
GOLDENS=(
  "sc8-cp7-kill-seed1-full.trace|--scenario 8 --seed 1 --policy full --crash CP-7 kill"
  "sc10-seed1-full.trace|--scenario 10 --seed 1 --policy full"
  "sc10-seed1-readiness_only.trace|--scenario 10 --seed 1 --policy readiness_only"
  "sc12-cpu3-seed1-full.trace|--scenario 12-cpu3 --seed 1 --policy full"
  "sc12-cpu1-seed1-full.trace|--scenario 12-cpu1 --seed 1 --policy full"
)
W="$(mktemp -d "${TMPDIR:-/tmp}/sim-golden-XXXXXX")"
cleanup() { rm -f "${W}/t.trace" "${W}/m.trace"; rmdir "${W}"; }
trap cleanup EXIT
fail() { echo "FAIL $*"; echo "# sim-golden: FAIL"; exit 1; }
n=0
for g in "${GOLDENS[@]}"; do
    f="${g%%|*}"; args="${g#*|}"
    [ -f "${G}/${f}" ] || fail "missing golden ${G}/${f}"
    # shellcheck disable=SC2086
    "${SIM}" ${args} --out "${W}/t.trace" > /dev/null || true
    if ! cmp -s "${G}/${f}" "${W}/t.trace"; then
        diff "${G}/${f}" "${W}/t.trace" | head -20
        fail "${f} differs from a fresh run (sim ${args})"
    fi
    echo "ok   ${f} sha256 $(sha256sum < "${G}/${f}" | cut -c1-16) (sim ${args})"
    n=$((n + 1))
done
# negative self-check: one changed byte is detected
first="${GOLDENS[0]%%|*}"
cp "${G}/${first}" "${W}/m.trace"
printf 'X' | dd of="${W}/m.trace" bs=1 seek=200 conv=notrunc status=none
cmp -s "${G}/${first}" "${W}/m.trace" && fail "a changed byte was not detected"
echo "ok   negative: one changed byte in ${first} is detected"
echo "# sim-golden: PASS goldens=${n}"
