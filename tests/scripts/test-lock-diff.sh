#!/usr/bin/env bash
# tests/scripts/test-lock-diff.sh: lock_diff (scripts/lib/lock-diff.sh), the lock diff that
# scripts/build-container-image.sh prints (B1 Task 1.2). The repo root lies under a temporary directory whose
# absolute path contains a recognisable fake home prefix (built at run time, so this file never contains the
# personal-path pattern); no output line may contain it, the labels must be repo-relative, the diff body must
# still show the change, and an unchanged lock prints no diff. Control: the pre-fix form (diff -u on absolute
# paths) does contain the prefix, so the test can detect a leak.
set -uo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
T="$(mktemp -d)"; checks=0; fails=0
ck() { checks=$((checks + 1)); if [ "$2" = 0 ]; then echo "ok   $1"; else echo "FAIL $1"; fails=$((fails + 1)); fi; }
case "${T}" in "${TMPDIR:-/tmp}"/tmp.*) ;; *) echo "unexpected temp dir"; exit 1 ;; esac
h=home; FAKE="/${h}/zzfakeuser"
R="${T}${FAKE}/ballast"
mkdir -p "${R}/workloads" "${R}/build/images/stage/x"
printf '{\n  "images": {},\n  "schema": 1\n}\n' > "${R}/build/images/stage/x/lock.before.json"
printf '{\n  "images": {"x": 1},\n  "schema": 1\n}\n' > "${R}/workloads/images.lock.json"
if [ -r "${REPO}/scripts/lib/lock-diff.sh" ]; then source "${REPO}/scripts/lib/lock-diff.sh"; fi
out="$(lock_diff "${R}/build/images/stage/x/lock.before.json" "${R}/workloads/images.lock.json" "${R}" 2>&1)"
echo "${out}" | sed 's/^/    | /'
ck "no_line_contains_fake_home_prefix" "$(! grep -qF "${FAKE}" <<< "${out}" && [ -n "${out}" ]; echo $?)"
ck "no_line_contains_temp_root" "$(! grep -qF "${T}" <<< "${out}" && [ -n "${out}" ]; echo $?)"
ck "labels_repo_relative" "$(grep -q '^  --- build/images/stage/x/lock.before.json$' <<< "${out}" && grep -q '^  +++ workloads/images.lock.json$' <<< "${out}"; echo $?)"
ck "body_shows_change" "$(grep -qF '  +  "images": {"x": 1},' <<< "${out}"; echo $?)"
same="$(lock_diff "${R}/workloads/images.lock.json" "${R}/workloads/images.lock.json" "${R}" 2>&1)"; rc=$?
ck "unchanged_lock_prints_nothing_exit_0" "$([ -z "${same}" ] && [ ${rc} = 0 ]; echo $?)"
lock_diff "/elsewhere/a.json" "${R}/workloads/images.lock.json" "${R}" > "${T}/neg.txt" 2>&1; rc=$?
ck "file_outside_repo_refused" "$([ ${rc} != 0 ] && grep -q 'outside the repo' "${T}/neg.txt" && ! grep -qF "${FAKE}" "${T}/neg.txt"; echo $?)"
old="$(diff -u "${R}/build/images/stage/x/lock.before.json" "${R}/workloads/images.lock.json" | sed 's/^/  /')"
ck "control_prefix_form_leaks" "$(grep -qF "${FAKE}" <<< "${old}"; echo $?)"
ck "builder_uses_lock_diff" "$(grep -q '^lock_diff "\${ST}/lock.before.json" "\${LOCK}" "\${REPO}"' "${REPO}/scripts/build-container-image.sh" && ! grep -q '^diff -u "\${ST}/lock.before.json"' "${REPO}/scripts/build-container-image.sh"; echo $?)"
rm -f "${R}/build/images/stage/x/lock.before.json" "${R}/workloads/images.lock.json" "${T}/neg.txt"
for d in "${R}/build/images/stage/x" "${R}/build/images/stage" "${R}/build/images" "${R}/build" "${R}/workloads" "${R}" "${T}${FAKE}" "${T}/${h}" "${T}"; do rmdir "${d}"; done
echo "tests/scripts/test-lock-diff.sh: ${checks} checks, ${fails} failed"
[ "${fails}" = 0 ]
