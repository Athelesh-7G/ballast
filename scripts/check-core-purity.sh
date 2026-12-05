#!/usr/bin/env bash
# scripts/check-core-purity.sh [--module NAME] [ROOT]: purity gate of the portable core (CLAUDE.md §3, plan §5,
# §16.2; B1 Task 3.1) and, with --module, of another pure module (B2 Task 4: parse).
#
# Scans ROOT/NAME/include/**/*.h and ROOT/NAME/src/*.{c,h} (NAME defaults to core; ROOT defaults to the repository;
# NAME/tests is not scanned and may use stdio). NAME is one directory name (no "/"); a missing ROOT/NAME/src is exit 2.
# Sources of a module other than core are compiled with ROOT/core/include and ROOT/parse/include (the pure parsers, which
# the simulator links; B2 Task 7) on the include path as well. Comments are removed with the compiler's own preprocessor and string literals are
# blanked before the token checks, so a comment or a message text that mentions a word is not a violation.
#   - include: <stdio.h> <stdlib.h> <time.h> <unistd.h> <sys/...> <pthread.h> <math.h> are forbidden, and any other
#     <...> header outside the freestanding allowlist {stdint.h, stdbool.h, stddef.h, limits.h}; a "..." include
#     must not contain "..";
#   - types: float, double;
#   - calls / identifiers: malloc calloc realloc free *printf fopen clock* time gettimeofday nanosleep;
#   - headers under core/include: no recovery function `core_recover` (D7, SPEC §12.8: recovery is specified later);
#   - writable storage: every core/src/*.c is compiled (-std=c11 -O0 -fno-common -fno-pic -fno-pie, so relocated const data
#     stays in .rodata) and any object the symbol table
#     places in .data/.bss/common (nm types B b C D d G g S s V v) is a non-const global or static (including static
#     locals and non-const pointers to const data).
# Exit 0 "OK: ..." when clean; 1 with one line per violation; 2 on usage error, no sources, or a compile error.
set -uo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
USAGE="usage: scripts/check-core-purity.sh [--module NAME] [ROOT]"
MOD=core
if [ "${1:-}" = "--module" ]; then
    [ $# -ge 2 ] || { echo "${USAGE}" >&2; exit 2; }
    MOD="$2"; shift 2
fi
[[ "${MOD}" =~ ^[A-Za-z0-9_-]+$ ]] || { echo "error: module name must be one directory name" >&2; exit 2; }
ROOT="${1:-${REPO}}"; ROOT="${ROOT%/}"
CCP="${CC_PURITY:-gcc}"
[ $# -le 1 ] || { echo "${USAGE}" >&2; exit 2; }
[ -d "${ROOT}/${MOD}/src" ] || { echo "error: no ${MOD}/src under the given root" >&2; exit 2; }
mapfile -t SRCS < <(find "${ROOT}/${MOD}/src" -maxdepth 1 -type f -name '*.c' | sort)
mapfile -t HDRS < <({ find "${ROOT}/${MOD}/include" -type f -name '*.h' 2>/dev/null; find "${ROOT}/${MOD}/src" -maxdepth 1 -type f -name '*.h'; } | sort)
[ "${#SRCS[@]}" -gt 0 ] || { echo "error: no ${MOD}/src/*.c to check" >&2; exit 2; }
W="$(mktemp -d)"
cleanup() { rm -f "${W}/s.c" "${W}/n.c" "${W}/err" "${W}/o.o" "${W}/nm.txt"; rmdir "${W}"; }
trap cleanup EXIT
rel() { printf '%s' "${1#"${ROOT}"/}"; }
viol=0
v() { echo "$1: $2"; viol=$((viol + 1)); }
FORBID_INC=' stdio.h stdlib.h time.h unistd.h pthread.h math.h '
ALLOW_INC=' stdint.h stdbool.h stddef.h limits.h '
TOKRE='\b([A-Za-z]*printf|clock[A-Za-z0-9_]*|malloc|calloc|realloc|free|fopen|time|gettimeofday|nanosleep|float|double)\b'

for f in "${HDRS[@]}" "${SRCS[@]}"; do
    r="$(rel "${f}")"
    if ! "${CCP}" -fpreprocessed -dD -E -P -x c "${f}" > "${W}/s.c" 2> "${W}/err"; then
        echo "error: ${r}: comment removal failed"; sed 's/^/  /' "${W}/err"; exit 2
    fi
    while IFS= read -r line; do
        if [[ "${line}" =~ \<([^\>]+)\> ]]; then
            h="${BASH_REMATCH[1]}"
            if [[ "${FORBID_INC}" == *" ${h} "* || "${h}" == sys/* ]]; then v "${r}" "forbidden include <${h}>"
            elif [[ "${ALLOW_INC}" != *" ${h} "* ]]; then v "${r}" "include <${h}> is not in the freestanding allowlist"; fi
        elif [[ "${line}" =~ \"([^\"]+)\" ]]; then
            [[ "${BASH_REMATCH[1]}" != *..* ]] || v "${r}" "include \"${BASH_REMATCH[1]}\" leaves the core tree"
        else
            v "${r}" "unparsed include: ${line}"
        fi
    done < <(grep -E '^[[:space:]]*#[[:space:]]*include' "${W}/s.c")
    sed -E 's/"([^"\\]|\\.)*"/""/g' "${W}/s.c" | grep -vE '^[[:space:]]*#[[:space:]]*include' > "${W}/n.c"
    while IFS= read -r tok; do
        v "${r}" "forbidden identifier '${tok}'"
    done < <(grep -oE "${TOKRE}" "${W}/n.c" | sort -u)
    if [[ "${r}" == core/include/* ]] && grep -qE '\bcore_recover\b' "${W}/n.c"; then
        v "${r}" "declares the recovery function 'core_recover' (D7, SPEC §12.8: recovery is specified later)"
    fi
done

for f in "${SRCS[@]}"; do
    r="$(rel "${f}")"
    if ! "${CCP}" -std=c11 -O0 -fno-common -fno-pic -fno-pie -I"${ROOT}/core/include" -I"${ROOT}/parse/include" -I"${ROOT}/${MOD}/include" -I"${ROOT}/${MOD}/src" -c "${f}" -o "${W}/o.o" 2> "${W}/err"; then
        echo "error: ${r}: does not compile for the storage check"; sed "s|${ROOT}/||g; s/^/  /" "${W}/err"; exit 2
    fi
    nm "${W}/o.o" > "${W}/nm.txt" || { echo "error: nm failed on ${r}"; exit 2; }
    while read -r _ typ sym; do
        v "${r}" "non-const object '${sym}' in writable storage (nm type ${typ})"
    done < <(awk 'NF == 3 && $2 ~ /^[BbCDdGgSsVv]$/' "${W}/nm.txt")
done

if [ "${viol}" -gt 0 ]; then
    echo "check-core-purity: ${viol} violation(s)"; exit 1
fi
[ "${MOD}" = core ] && LBL="" || LBL="${MOD}: "   # the core's OK line is unchanged from B1
echo "OK: ${LBL}${#SRCS[@]} sources, ${#HDRS[@]} headers: no forbidden include, type or call, no writable global or static"
