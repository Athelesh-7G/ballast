#!/usr/bin/env bash
# scripts/verify-host.sh: the complete host verification (PROMPT 19 Task 10; `make verify-host`; docs/VERIFY.md).
#   scripts/verify-host.sh                     run the 13 steps (from the repository root)
#   scripts/verify-host.sh --simulate-fail N   runner self-test: every step is a no-op that passes, except step N
#                                              (0: none), which fails; nothing is built or run
#   scripts/verify-host.sh --props-summary LOG print the props summary of a step-11 log (below); exit 1 if it has none
# Steps, in order; the run stops at the first step that fails:
#    1 purity               core/, parse/, sim/ purity gate (and the gate's own tests)
#    2 spec-trace           SPEC/TRACE/rule-table checker (and its own tests)
#    3 lock-diff            tests/scripts/test-lock-diff.sh
#    4 personal-paths       no personal home-directory path in a tracked file changed in the B2 range (B2_BASE..HEAD)
#                           (the scanner's own test first; exact QNX guest paths /data/home/root, /data/home/qnxuser exempt)
#    5 unit-tests           vehicle host tests; core and simulator unit tests, strict and ASan+UBSan; PRNG KAT values;
#                           this runner's own test (tests/scripts/test_verify_host.sh, --simulate-fail)
#    6 parser-differential  manifest parser tests (strict, ASan+UBSan), simulator manifests, template test, the manifest
#                           differential over the Task 4 inputs and --extra-corpus tests/corpus/manifest
#    7 journal              journal tests (strict, ASan+UBSan) and the independent digest KAT values
#    8 fuzz-quick           make fuzz-quick
#    9 sim-determinism      make sim-determinism
#   10 scenarios            seed-range scenario rows (strict, ASan+UBSan), golden traces + side-by-side, R3 sweep
#   11 props                property tests P-8 (before/after hashes) and P-0 ... P-9 bounded (make props-p8 props)
#   12 coverage             scripts/coverage.sh --summary
#   13 ref-model            make ref-check: the core against the SPEC-only reference model on the SPEC examples,
#                           simulator and fuzz-corpus streams and the bounded explorer (docs/REFMODEL.md)
# Each step's full output goes to build/host/verify/stepNN-<name>.log (ignored by git); the terminal shows one line per
# step ("# verify-host: step N <name>: PASS|FAIL (<s> s)"), the last lines of a failed step's log, and the final line
# "# verify-host: PASS" or "# verify-host: FAIL <N> <name>". Exit 0 on PASS, 1 on FAIL, 2 on a usage error.
# After step 11 the runner prints one "#   props seeds A..B: failing runs per property: P-1=<n>
# P-1_pass_with_unknown=<n> ..." line per test_props run, so a BI-11 PASS_WITH_UNKNOWN (Q-44) is visible in the summary
# and never hidden inside a PASS.
set -uo pipefail
B2_BASE="${B2_BASE:-55538aa}" # the last B1 commit (origin/main when B2 started)
H=build/host
LOGDIR="${H}/verify"
NAMES=(purity spec-trace lock-diff personal-paths unit-tests parser-differential journal fuzz-quick
    sim-determinism scenarios props coverage ref-model)
SIMFAIL=-1
usage() { echo "usage: $0 [--simulate-fail N | --props-summary LOG]   (N = 0 ... 13)" >&2; exit 2; }
# the P-1 ... P-6 result line of every test_props run in a step-11 log, with its seed range
props_summary() { # log
    awk '/^test_props: seeds /{s=$3} /^ *failing runs per property: /{sub(/^ */,""); print "#   props seeds " s ": " $0; n++}
        END{exit n ? 0 : 1}' "$1"
}
case "${1:-}" in
"") ;;
--props-summary)
    [ $# -eq 2 ] && [ -f "$2" ] || usage
    props_summary "$2"
    exit $?
    ;;
--simulate-fail)
    [ $# -eq 2 ] && [[ "$2" =~ ^[0-9]+$ ]] && [ "$2" -le 13 ] || usage
    SIMFAIL="$2"
    ;;
*) usage ;;
esac

# a KAT value printed by an independent Python implementation must appear in the C test that asserts it
kat_in() { # script c-test
    local v miss=0 n=0
    for v in $(python3 "$1" | grep -oiE '0x[0-9a-f]+'); do
        n=$((n + 1))
        grep -qi "${v#0x}" "$2" || { echo "KAT value ${v} of $1 not in $2"; miss=1; }
    done
    echo "KAT: ${n} values of $1 found in $2: $([ "${miss}" = 0 ] && echo yes || echo NO)"
    [ "${n}" -gt 0 ] && [ "${miss}" = 0 ]
}
run_bins() { # binary...
    local b
    for b in "$@"; do
        echo "== ${b}"
        "${b}" || return 1
    done
}

step1() {
    scripts/check-core-purity.sh && scripts/check-core-purity.sh --module parse &&
        scripts/check-core-purity.sh --module sim && bash tests/scripts/test-check-core-purity.sh
}
step2() { make --no-print-directory check-spec-trace; }
step3() { bash tests/scripts/test-lock-diff.sh; }
step4() {
    local files hits
    bash tests/scripts/test-find-personal-paths.sh || return 1
    git rev-parse --verify --quiet "${B2_BASE}^{commit}" > /dev/null || { echo "B2 base ${B2_BASE} not found"; return 1; }
    files="$( (git diff --name-only --diff-filter=d "${B2_BASE}..HEAD"; git diff --name-only --diff-filter=d HEAD) |
        sort -u)"
    echo "tracked files changed in ${B2_BASE}..HEAD or in the working tree: $(grep -c . <<< "${files}")"
    hits="$(scripts/find-personal-paths.sh | awk -F'\t' -v L="${files}" \
        'BEGIN{n=split(L,a,"\n"); for(i=1;i<=n;i++) s[a[i]]=1} ($2 in s){print}')"
    echo "files with a personal path: ${hits:-none}"
    [ -z "${hits}" ]
}
step5() {
    make --no-print-directory build-host build-core build-sim ${H}/sim-san/test_prng ${H}/sim-san/test_sim &&
        make --no-print-directory test-vehicle test-core test-core-san &&
        run_bins ${H}/sim/test_prng ${H}/sim/test_sim ${H}/sim-san/test_prng ${H}/sim-san/test_sim &&
        kat_in tests/scripts/prng_kat.py sim/tests/test_prng.c && tests/scripts/test_verify_host.sh
}
step6() {
    make --no-print-directory build-parse ${H}/parse-san/test_manifest &&
        run_bins ${H}/parse/test_manifest ${H}/parse-san/test_manifest &&
        make --no-print-directory sim-manifests-check && python3 tests/scripts/test_manifest_templates.py &&
        python3 scripts/manifest-differential.py --mfcheck ${H}/parse/mfcheck --extra-corpus tests/corpus/manifest
}
step7() {
    make --no-print-directory ${H}/parse/test_journal ${H}/parse-san/test_journal &&
        run_bins ${H}/parse/test_journal ${H}/parse-san/test_journal &&
        kat_in tests/scripts/journal_digest_kat.py parse/tests/test_journal.c
}
step8() { make --no-print-directory fuzz-quick; }
step9() { make --no-print-directory sim-determinism; }
step10() {
    make --no-print-directory build-sim ${H}/sim-san/test_sim_scenarios &&
        run_bins ${H}/sim/test_sim_scenarios ${H}/sim-san/test_sim_scenarios &&
        make --no-print-directory sim-golden sim-sweep
}
step11() { make --no-print-directory props-p8 props; }
step12() { scripts/coverage.sh --summary; }
step13() { make --no-print-directory ref-check; }

[ "${SIMFAIL}" -ge 0 ] || mkdir -p "${LOGDIR}"
t_all=$(date +%s.%N)
for i in "${!NAMES[@]}"; do
    n=$((i + 1))
    name="${NAMES[$i]}"
    t0=$(date +%s.%N)
    if [ "${SIMFAIL}" -ge 0 ]; then
        rc=0
        [ "${n}" = "${SIMFAIL}" ] && rc=1
        log=/dev/null
    else
        log="${LOGDIR}/step$(printf %02d "${n}")-${name}.log"
        rc=0
        "step${n}" > "${log}" 2>&1 || rc=$?
    fi
    dt="$(awk -v a="${t0}" -v b="$(date +%s.%N)" 'BEGIN{printf "%.1f", b - a}')"
    if [ "${rc}" = 0 ]; then
        echo "# verify-host: step ${n} ${name}: PASS (${dt} s)"
        [ "${n}" != 11 ] || [ "${log}" = /dev/null ] || props_summary "${log}" ||
            echo "#   props: no P-1 result line in ${log}"
    else
        echo "# verify-host: step ${n} ${name}: FAIL (${dt} s, exit ${rc}; log ${log})"
        [ "${log}" = /dev/null ] || tail -n 25 "${log}" | sed 's/^/    | /'
        echo "# verify-host: wall $(awk -v a="${t_all}" -v b="$(date +%s.%N)" 'BEGIN{printf "%.1f", b - a}') s"
        echo "# verify-host: FAIL ${n} ${name}"
        exit 1
    fi
done
echo "# verify-host: wall $(awk -v a="${t_all}" -v b="$(date +%s.%N)" 'BEGIN{printf "%.1f", b - a}') s"
echo "# verify-host: PASS"
