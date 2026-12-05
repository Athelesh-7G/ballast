#!/usr/bin/env bash
# scripts/coverage.sh: line coverage of core/src, parse/src and sim/src by every host test (PROMPT 19 Task 9).
#   scripts/coverage.sh [--summary]        (run from the repository root; gcc and gcov on PATH)
# Builds each source once with --coverage -O0 into build/host/cov/obj (ignored by git), links every core, parser and
# simulator test, the fuzz harness and mfcheck against those objects, runs them (the counters accumulate): every unit
# test binary; the property tests on seeds 1..100; fuzz-quick's inputs (tests/corpus replay, seeds 1..4 x 5000); the
# manifest differential (Task 4 inputs and tests/corpus/manifest). A test that fails is reported with its exit code but
# does not stop the measurement (failures are the job of the test steps). Then prints, from gcov's own output, the
# per-file and per-module line coverage and (without --summary) every line never executed as file:line: source.
# Exit 0 if the build, the runs that are not expected to fail (everything except test_props, Q-44) and gcov worked.
# No source is annotated or excluded (no LCOV_EXCL markers).
set -euo pipefail
SUMMARY=0
[ "${1:-}" = "--summary" ] && SUMMARY=1
OUT=build/host/cov
OBJ="${OUT}/obj"
mkdir -p "${OBJ}"
rm -f "${OBJ}"/*.o "${OBJ}"/*.gcda "${OBJ}"/*.gcno "${OUT}"/bin_* "${OUT}"/runs.log
CFL=(-std=c11 -O0 --coverage -Icore/include -Icore/tests -Iparse/include -Isim/include)
SRCS=(core/src/*.c parse/src/*.c sim/src/*.c)
for s in "${SRCS[@]}"; do
    gcc "${CFL[@]}" -c "${s}" -o "${OBJ}/$(basename "${s%.c}").o"
done
gcc -std=c11 -O0 -Icore/include -Icore/tests -c core/tests/th.c -o "${OUT}/th.o" # the harness is not measured
link() { # name main.c [with-harness]
    gcc "${CFL[@]}" -o "${OUT}/bin_$1" "$2" ${3:+"${OUT}/th.o"} "${OBJ}"/*.o
}
TESTS=()
for t in core/tests/test_*.c parse/tests/test_*.c sim/tests/test_*.c; do
    n="$(basename "${t%.c}")"
    link "${n}" "${t}" th
    TESTS+=("${n}")
done
link fuzz tests/fuzz/fuzz.c
link mfcheck parse/tools/mfcheck.c
bad=0
run() { # label expected-to-pass command...
    local label="$1" must="$2" rc=0
    shift 2
    "$@" >> "${OUT}/runs.log" 2>&1 || rc=$?
    echo "run ${label}: exit ${rc}"
    if [ "${rc}" -ne 0 ] && [ "${must}" = 1 ]; then bad=1; fi
}
for n in "${TESTS[@]}"; do
    if [ "${n}" = test_props ]; then
        run "${n} 1..100" 0 "${OUT}/bin_${n}" 1..100 # P-1 fails until Q-44 is decided (results/logs/b2-props.txt)
    else
        run "${n}" 1 "${OUT}/bin_${n}"
    fi
done
run "fuzz-quick inputs" 1 "${OUT}/bin_fuzz" --replay tests/corpus --seeds 1..4 --iters 5000
run "manifest-differential" 1 python3 scripts/manifest-differential.py --mfcheck "${OUT}/bin_mfcheck" \
    --extra-corpus tests/corpus/manifest
echo "# coverage: gcov $(gcov --version | head -1 | awk '{print $NF}'), gcc -O0 --coverage; counters accumulated over the runs above"
declare -A MOD_L MOD_X
UNC=()
for s in "${SRCS[@]}"; do
    o="${OBJ}/$(basename "${s%.c}").o"
    sumline="$(gcov -n -o "${OBJ}" "${s}" 2> /dev/null | awk -v f="${s}" '$0 ~ "^File .*"f"'"'"'" {hit=1; next} hit && /^Lines executed/ {print; exit}')"
    pct="$(sed -n 's/^Lines executed:\([0-9.]*\)% of \([0-9]*\)$/\1 \2/p' <<< "${sumline}")"
    echo "File '${s}' ${sumline}"
    mod="${s%%/*}"
    tot="${pct#* }"
    exe="$(awk -v p="${pct% *}" -v t="${tot}" 'BEGIN{printf "%d", p * t / 100 + 0.5}')"
    MOD_L[${mod}]=$(( ${MOD_L[${mod}]:-0} + tot ))
    MOD_X[${mod}]=$(( ${MOD_X[${mod}]:-0} + exe ))
    while IFS= read -r ln; do UNC+=("${ln}"); done < <(gcov -t -o "${OBJ}" "${s}" 2> /dev/null |
        awk -v f="${s}" -F: '$1 ~ /#####/ {n=$2; gsub(/ /, "", n); src=$0; sub(/^[^:]*:[^:]*:/, "", src); print f ":" n ":" src}')
done
for mod in core parse sim; do
    awk -v m="${mod}" -v x="${MOD_X[${mod}]}" -v l="${MOD_L[${mod}]}" \
        'BEGIN{printf "module %s: lines executed %d of %d (%.2f%%)\n", m, x, l, 100 * x / l}'
done
echo "# lines never executed: ${#UNC[@]}"
if [ "${SUMMARY}" = 0 ]; then printf '%s\n' "${UNC[@]}"; fi
[ "${bad}" = 0 ] || { echo "# coverage: FAIL (a run that must pass failed; see ${OUT}/runs.log)"; exit 1; }
echo "# coverage: done"
