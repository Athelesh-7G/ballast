#!/usr/bin/env bash
# tests/scripts/test-make-raw-manifest.sh: positive and negative tests of scripts/make-raw-manifest.sh (A8b Task 3).
# Works only in a private temporary directory; never touches results/raw/.
set -uo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
M="${REPO}/scripts/make-raw-manifest.sh"
T="$(mktemp -d)"
trap 'rm -rf "${T}"' EXIT
pass=0; fail=0
ok() { if eval "$2"; then echo "ok   $1"; pass=$((pass + 1)); else echo "FAIL $1"; fail=$((fail + 1)); fi; }

# fake repo with a raw tree
mkdir -p "${T}/repo/results/raw/zz/run1" "${T}/repo/results/raw/zz/run2" "${T}/arch"
printf 'a,b\n1,2\n' > "${T}/repo/results/raw/zz/run1/x.csv"
printf 'k=v\n' > "${T}/repo/results/raw/zz/run1/x.meta"
printf 'hello\n' > "${T}/repo/results/raw/zz/run2/with space.txt"
snap() { (cd "${T}/repo" && find results/raw/zz -type f -exec sha256sum {} + | sort; find results/raw/zz -printf '%p %T@\n' | sort); }
before="$(snap)"

# 1. positive: manifest only
out="${T}/m1.sha256"
(cd "${T}/repo" && "${M}" --repo "${T}/repo" --out "${out}" results/raw/zz) > "${T}/o1" 2>&1; rc=$?
ok "manifest_exit_0" "[ ${rc} -eq 0 ]"
ok "manifest_has_three_entries" "[ \$(grep -vc '^#' '${out}') -eq 3 ]"
ok "manifest_paths_relative" "! grep -v '^#' '${out}' | awk '{print \$3}' | grep -q '^/'"
ok "manifest_no_absolute_path_anywhere" "! grep -qF '${T}' '${out}'"
want="$(cd "${T}/repo" && sha256sum results/raw/zz/run1/x.csv | cut -d' ' -f1)"
ok "manifest_sha256_correct" "grep -q '^${want}  8  results/raw/zz/run1/x.csv\$' '${out}'"
ok "manifest_path_with_space" "grep -q '  results/raw/zz/run2/with space.txt\$' '${out}'"
ok "manifest_header_counts" "grep -q '^# files 3; bytes 18\$' '${out}'"
ok "manifest_verify_passes" "(cd '${T}/repo' && '${M}' --repo '${T}/repo' --verify '${out}') > /dev/null 2>&1"

# 2. positive: with archive
out2="${T}/m2.sha256"
(cd "${T}/repo" && "${M}" --repo "${T}/repo" --out "${out2}" --archive "${T}/arch" --archive-label "ARCH" --date 20990101 results/raw/zz) > "${T}/o2" 2>&1; rc=$?
ok "archive_exit_0" "[ ${rc} -eq 0 ]"
ok "archive_created" "[ -f '${T}/arch/zz-raw-20990101.tar.gz' ]"
ah="$(sha256sum "${T}/arch/zz-raw-20990101.tar.gz" | cut -d' ' -f1)"
ok "archive_hash_in_header" "grep -q '^# archive: ARCH/zz-raw-20990101.tar.gz sha256 ${ah}\$' '${out2}'"
ok "archive_lists_all_files" "[ \$(tar -tzf '${T}/arch/zz-raw-20990101.tar.gz' | grep -vc '/\$') -eq 3 ]"
ok "archive_header_no_absolute_tmp_path" "! grep -qF '${T}' '${out2}'"

# 3. negative: existing archive is never overwritten
(cd "${T}/repo" && "${M}" --repo "${T}/repo" --out "${T}/m3.sha256" --archive "${T}/arch" --archive-label ARCH --date 20990101 results/raw/zz) > "${T}/o3" 2>&1; rc=$?
ok "archive_exists_refused" "[ ${rc} -ne 0 ] && grep -q 'exists' '${T}/o3'"
ok "archive_unchanged_after_refusal" "[ \"\$(sha256sum '${T}/arch/zz-raw-20990101.tar.gz' | cut -d' ' -f1)\" = '${ah}' ]"

# 4. negative: missing directory fails clearly, no manifest written
(cd "${T}/repo" && "${M}" --repo "${T}/repo" --out "${T}/m4.sha256" results/raw/nope) > "${T}/o4" 2>&1; rc=$?
ok "missing_dir_fails" "[ ${rc} -eq 2 ]"
ok "missing_dir_message" "grep -q 'error: directory not found: results/raw/nope' '${T}/o4'"
ok "missing_dir_no_manifest" "[ ! -e '${T}/m4.sha256' ]"

# 5. negative: empty directory, absolute or escaping path
mkdir -p "${T}/repo/results/raw/empty"
(cd "${T}/repo" && "${M}" --repo "${T}/repo" --out "${T}/m5.sha256" results/raw/empty) > "${T}/o5" 2>&1; rc=$?
ok "empty_dir_fails" "[ ${rc} -eq 2 ] && grep -q 'no files' '${T}/o5'"
(cd "${T}/repo" && "${M}" --repo "${T}/repo" --out "${T}/m6.sha256" "${T}/repo/results/raw/zz") > "${T}/o6" 2>&1; rc=$?
ok "absolute_dir_refused" "[ ${rc} -eq 2 ]"
(cd "${T}/repo" && "${M}" --repo "${T}/repo" --out "${T}/m7.sha256" results/raw/../raw/zz) > "${T}/o7" 2>&1; rc=$?
ok "dotdot_dir_refused" "[ ${rc} -eq 2 ]"

# 6. negative: verify detects a changed file (on a copy)
cp -a "${T}/repo" "${T}/repo2"
printf 'tampered\n' > "${T}/repo2/results/raw/zz/run1/x.meta"
(cd "${T}/repo2" && "${M}" --repo "${T}/repo2" --verify "${out}") > "${T}/o8" 2>&1; rc=$?
ok "verify_detects_change" "[ ${rc} -ne 0 ] && grep -q 'MISMATCH' '${T}/o8'"

# 7. raw files never modified by any of the above
ok "raw_tree_unchanged" "[ \"\${before}\" = \"\$(snap)\" ]"

echo "tests/scripts/test-make-raw-manifest.sh: $((pass + fail)) checks, ${fail} failed"
[ "${fail}" -eq 0 ]
