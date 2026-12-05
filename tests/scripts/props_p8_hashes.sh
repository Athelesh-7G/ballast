#!/usr/bin/env bash
# tests/scripts/props_p8_hashes.sh: property P-8 (PROMPT 19 Task 8, as modified by PROMPT 19-B): the policy-full
# decision traces of the B1 example inputs (docs/SPEC.md §14.3–§14.5; core/tests/test_core_golden.c, unchanged since
# B1) never diverge from the B1 golden traces, except where the Q-42 candidate evidence epoch applies.
#   tests/scripts/props_p8_hashes.sh            (run from the repository root; needs the git history)
# For each core version (B1 = 55538aa, B2 before Q-42 = 8582807, HEAD) the script extracts core/include, core/src and
# core/tests/{th.c,th.h,test_core_golden.c} with `git show` (read-only) into a temporary directory, builds a dumper
# that runs the three golden examples, writes each actual trace and its sha256, and prints the before/after table.
# The golden check inside each example (CK_STR against the SPEC text) must pass for every version (failed=0); any
# difference between versions is listed. Exit 0 iff every version passes and the three traces are identical across
# versions; exit 1 otherwise (stops at the first failed build). Evidence class E-H.
set -euo pipefail
REVS=("55538aa" "8582807" "HEAD")
NAMES=("B1" "B2-pre-Q42" "HEAD")
W="$(mktemp -d "${TMPDIR:-/tmp}/p8-XXXXXX")"
cleanup() {
    local d
    for d in "${W}"/v*; do
        [ -d "${d}" ] || continue
        rm -f "${d}"/inc/*.h "${d}"/src/*.c "${d}"/src/*.h "${d}"/tests/*.c "${d}"/tests/*.h "${d}"/dump.c "${d}"/dump \
            "${d}"/ex*.trace "${d}"/build.log
        rmdir "${d}/inc" "${d}/src" "${d}/tests" "${d}"
    done
    rm -f "${W}/dump.c"
    rmdir "${W}"
}
trap cleanup EXIT
cat > "${W}/dump.c" <<'EOF'
/* P-8 dumper: runs the three golden examples of test_core_golden.c and writes each actual trace */
#define main golden_main_unused
#include "test_core_golden.c"
#undef main
static void put(const char *path)
{
    FILE *f = fopen(path, "w");
    if (f) {
        fputs(T->full, f);
        fclose(f);
    }
}
int main(void)
{
    join_all(); /* the expected texts, as the test's own main builds them */
    golden_example1_clean_rollout();
    put("ex1.trace");
    golden_example2_validate_rollback_lka();
    put("ex2.trace");
    golden_example3_watch_rollback_attention();
    put("ex3.trace");
    printf("failed=%d\n", th_test_failed);
    return th_test_failed != 0;
}
EOF
declare -A H
i=0
for rev in "${REVS[@]}"; do
    d="${W}/v${i}"
    mkdir -p "${d}/inc" "${d}/src" "${d}/tests"
    for f in $(git ls-tree --name-only "${rev}" core/include/ core/src/); do
        case "${f}" in
        core/include/*.h) git show "${rev}:${f}" > "${d}/inc/$(basename "${f}")" ;;
        core/src/*.c | core/src/*.h) git show "${rev}:${f}" > "${d}/src/$(basename "${f}")" ;;
        esac
    done
    for f in th.c th.h test_core_golden.c; do git show "${rev}:core/tests/${f}" > "${d}/tests/${f}"; done
    cp "${W}/dump.c" "${d}/dump.c"
    if ! gcc -std=c11 -O1 -w -I"${d}/inc" -I"${d}/src" -I"${d}/tests" -o "${d}/dump" "${d}/dump.c" "${d}"/src/*.c \
        "${d}/tests/th.c" > "${d}/build.log" 2>&1; then
        cat "${d}/build.log"
        echo "# props-p8: FAIL build ${NAMES[$i]} (${rev})"
        exit 1
    fi
    res="$(cd "${d}" && ./dump | tail -1)" || true
    echo "core ${NAMES[$i]} ($(git rev-parse --short "${rev}")): golden examples ${res}; test_core_golden.c sha256 $(sha256sum < "${d}/tests/test_core_golden.c" | cut -c1-16)"
    [ "${res}" = "failed=0" ] || { echo "# props-p8: FAIL golden check ${NAMES[$i]}"; exit 1; }
    for e in 1 2 3; do H["${i},${e}"]="$(sha256sum < "${d}/ex${e}.trace" | cut -c1-16)"; done
    i=$((i + 1))
done
echo "example | ${NAMES[0]} | ${NAMES[1]} | ${NAMES[2]} | identical"
ok=1
for e in 1 2 3; do
    same=yes
    [ "${H[0,$e]}" = "${H[1,$e]}" ] && [ "${H[1,$e]}" = "${H[2,$e]}" ] || { same=no; ok=0; }
    echo "SPEC §14 example ${e} | ${H[0,$e]} | ${H[1,$e]} | ${H[2,$e]} | ${same}"
done
if [ "${ok}" = 1 ]; then
    echo "# props-p8: PASS (no Q-42 exception needed: the B1 examples deliver their first candidate samples after the VALIDATE entry)"
else
    echo "# props-p8: DIFF (see the table; each difference must be the Q-42 epoch effect)"
    exit 1
fi
