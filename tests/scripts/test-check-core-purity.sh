#!/usr/bin/env bash
# tests/scripts/test-check-core-purity.sh: scripts/check-core-purity.sh (B1 Task 3.1, CLAUDE.md §3, plan §5/§16.2).
# Each case builds a throw-away tree ROOT/core/{include,src,tests} and runs the checker on it. A clean core passes;
# every forbidden include, type, call and every non-const global or static fails with the file named; comments and
# string literals that merely mention a forbidden word pass; core/tests may use stdio; the real repository passes.
set -uo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
TOOL="${REPO}/scripts/check-core-purity.sh"
T="$(mktemp -d)"; checks=0; fails=0
case "${T}" in "${TMPDIR:-/tmp}"/tmp.*) ;; *) echo "unexpected temp dir"; exit 1 ;; esac
ck() { checks=$((checks + 1)); if [ "$2" = 0 ]; then echo "ok   $1"; else echo "FAIL $1"; fails=$((fails + 1)); fi; }
HDR='#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
typedef struct { int32_t a; } ok_t;
'
SRC='#include "ok.h"
static const int32_t table[3] = {1, 2, 3};
int32_t ok_f(const ok_t *p) { /* printf malloc float time */ return p->a + table[1]; }
const char *ok_name(void) { return "malloc printf time float"; }
'
n=0
mk() {  # mk SRC_BODY [HDR_BODY] -> prints the root of a new tree
    n=$((n + 1)); local r="${T}/c${n}"
    mkdir -p "${r}/core/include" "${r}/core/src" "${r}/core/tests"
    printf '%s' "${2:-${HDR}}" > "${r}/core/include/ok.h"
    printf '%s' "$1" > "${r}/core/src/ok.c"
    echo "${r}"
}
run() { "${TOOL}" "$1" > "${T}/out.txt" 2>&1; echo $?; }
fails_with() {  # fails_with NAME SRC [HDR] [PATTERN]
    local r rc; r="$(mk "$2" "${3:-${HDR}}")"; rc="$(run "${r}")"
    ck "$1" "$([ "${rc}" = 1 ] && grep -q "${4:-core/src/ok.c}" "${T}/out.txt"; echo $?)"
    [ "${rc}" = 1 ] || sed 's/^/    | /' "${T}/out.txt"
}

r="$(mk "${SRC}")"; rc="$(run "${r}")"
ck "clean_core_passes" "$([ "${rc}" = 0 ] && grep -q '^OK' "${T}/out.txt"; echo $?)"; [ "${rc}" = 0 ] || sed 's/^/    | /' "${T}/out.txt"
printf '#include <stdio.h>\nint main(void){ printf("x\\n"); return 0; }\n' > "${r}/core/tests/t.c"
rc="$(run "${r}")"; ck "core_tests_may_use_stdio" "$([ "${rc}" = 0 ]; echo $?)"

for h in stdio.h stdlib.h time.h unistd.h sys/types.h pthread.h math.h; do
    fails_with "include_${h//\//_}_fails" "#include <${h}>
${SRC}"
done
fails_with "include_in_header_fails" "${SRC}" "#include <stdlib.h>
${HDR}" "core/include/ok.h"
fails_with "include_not_in_allowlist_fails" "#include <signal.h>
${SRC}"
fails_with "float_fails" "${SRC}float ok_g(void) { return 1; }
"
fails_with "double_fails" "${SRC}int32_t ok_g(void) { double d = 1; return (int32_t)d; }
"
for fn in malloc calloc realloc free printf fopen clock clock_gettime time gettimeofday nanosleep; do
    case "${fn}" in calloc|realloc) args="0, 1" ;; *) args="0" ;; esac   # a valid call, so only the rule fails
    fails_with "call_${fn}_fails" "${SRC}void ok_${fn}_user(void) { ${fn}(${args}); }
"
done
fails_with "snprintf_fails" "${SRC}void ok_s(char *b) { snprintf(b, 1, \"\"); }
"
fails_with "nonconst_global_fails" "${SRC}int32_t ok_counter = 3;
"
fails_with "nonconst_global_bss_fails" "${SRC}int32_t ok_counter2;
"
fails_with "static_global_fails" "${SRC}static int32_t ok_hidden = 1;
int32_t ok_get(void) { return ok_hidden++; }
"
fails_with "static_local_fails" "${SRC}int32_t ok_next(void) { static int32_t k; return ++k; }
"
fails_with "pointer_to_const_global_fails" "${SRC}const char *ok_ptr = \"x\";
"
r="$(mk "${SRC}const char *const ok_cptr = \"x\";
static const char *const ok_names[2] = {\"a\", \"b\"};
const char *ok_n(int i) { return ok_names[i & 1]; }
")"; rc="$(run "${r}")"
ck "const_pointer_const_table_passes" "$([ "${rc}" = 0 ]; echo $?)"; [ "${rc}" = 0 ] || sed 's/^/    | /' "${T}/out.txt"
r="$(mk "${SRC}int32_t ok_bad(void) { return undefined_symbol_zz; }
")"; rc="$(run "${r}")"
ck "compile_error_is_exit_2" "$([ "${rc}" = 2 ]; echo $?)"
mkdir -p "${T}/empty/core/src"; rc="$(run "${T}/empty")"
ck "no_sources_is_exit_2" "$([ "${rc}" = 2 ]; echo $?)"
# C-12 (Q-39 / DR-C1 (a), SPEC §12.8 RV): the public header declares the recovery entry core_recover, and the gate
# accepts it (the D7 refusal was removed); its body is held to the same purity rules as every core source
r="$(mk "${SRC}")"; rc="$(run "${r}")"
ck "header_declares_recover" "$([ "${rc}" = 0 ] && grep -q 'int core_recover(' "${REPO}/core/include/ballast_core.h"; echo $?)"
r="$(mk "${SRC}" "${HDR}int core_recover(ok_t *p);
")"; rc="$(run "${r}")"
ck "fake_header_with_recover_accepted" "$([ "${rc}" = 0 ]; echo $?)"
fails_with "recover_body_with_stdio_refused" "#include <stdio.h>
${SRC}
int core_recover(void) { return printf(\"x\"); }
"
# B2 Task 4: the same gate on another module (--module NAME scans ROOT/NAME/{include,src}; default: core)
mkm() {  # mkm MODULE SRC_BODY -> prints the root of a new tree with ROOT/core (clean) and ROOT/MODULE
    local r; r="$(mk "${SRC}")"
    mkdir -p "${r}/$1/include" "${r}/$1/src"
    printf '%s' "${HDR}" > "${r}/$1/include/m.h"
    printf '%s' "$2" | sed 's/"ok.h"/"m.h"/' > "${r}/$1/src/m.c"
    echo "${r}"
}
runm() { "${TOOL}" --module "$1" "$2" > "${T}/out.txt" 2>&1; echo $?; }
r="$(mkm parse "${SRC}")"; rc="$(runm parse "${r}")"
ck "module_parse_clean_passes" "$([ "${rc}" = 0 ] && grep -q '^OK' "${T}/out.txt"; echo $?)"; [ "${rc}" = 0 ] || sed 's/^/    | /' "${T}/out.txt"
r="$(mkm parse "${SRC}void m_use(void) { malloc(0); }
")"; rc="$(runm parse "${r}")"
ck "module_parse_malloc_refused" "$([ "${rc}" = 1 ] && grep -q 'parse/src/m.c' "${T}/out.txt"; echo $?)"; [ "${rc}" = 1 ] || sed 's/^/    | /' "${T}/out.txt"
r="$(mkm parse "${SRC}static int32_t m_hidden = 1;
int32_t m_get(void) { return m_hidden++; }
")"; rc="$(runm parse "${r}")"
ck "module_parse_static_refused" "$([ "${rc}" = 1 ] && grep -q 'parse/src/m.c' "${T}/out.txt"; echo $?)"
r="$(mk "${SRC}")"; rc="$(runm nosuchmod "${r}")"
ck "module_missing_is_exit_2" "$([ "${rc}" = 2 ]; echo $?)"
rc="$("${TOOL}" --module "../core" "${r}" > "${T}/out.txt" 2>&1; echo $?)"
ck "module_name_with_slash_is_exit_2" "$([ "${rc}" = 2 ]; echo $?)"
rc="$(run "${REPO}")"
ck "repository_core_passes" "$([ "${rc}" = 0 ]; echo $?)"; [ "${rc}" = 0 ] || sed 's/^/    | /' "${T}/out.txt" | head -20
rc="$(runm parse "${REPO}")"
ck "repository_parse_passes" "$([ "${rc}" = 0 ]; echo $?)"; [ "${rc}" = 0 ] || sed 's/^/    | /' "${T}/out.txt" | head -20

# Remove only the mktemp tree created above (checked to lie under the temp root): files, then the empty dirs.
find "${T}" -type f -delete; find "${T}" -depth -type d -exec rmdir {} +
echo "tests/scripts/test-check-core-purity.sh: ${checks} checks, ${fails} failed"
[ "${fails}" = 0 ]
