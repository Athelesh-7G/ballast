#!/usr/bin/env bash
# tests/scripts/test-find-personal-paths.sh: scripts/find-personal-paths.sh on a synthetic git repo (A11 Task 9.2).
# Pattern handling (home and Users paths matched; placeholders, ~ paths, /homework and a bare /home/ not matched),
# per-file line counts, untracked files ignored, binary tracked files reported separately, the matched text never
# printed, the repo left unchanged (read-only), a non-repo refused; the exact QNX guest paths /data/home/root and
# /data/home/qnxuser exempt, nothing else (PROMPT 23-B D1). Synthetic paths are built at run time so that
# this file itself never contains the pattern.
set -uo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
S="${REPO}/scripts/find-personal-paths.sh"
D="$(mktemp -d)"; checks=0; fails=0
ck() { checks=$((checks + 1)); if [ "$2" = 0 ]; then echo "ok   $1"; else echo "FAIL $1"; fails=$((fails + 1)); fi; }
h=home; u=Users; n1=zqalice; n2=zqbob
case "${D}" in "${TMPDIR:-/tmp}"/tmp.*) ;; *) echo "unexpected temp dir"; exit 1 ;; esac
git -C "${D}" init -q --template=
printf 'a /%s/%s/x\nb\nc /%s/%s/y and /%s/%s/z\n' "${h}" "${n1}" "${h}" "${n1}" "${h}" "${n1}" > "${D}/two.txt"
printf 'see /%s/%s/Library\n' "${u}" "${n2}" > "${D}/mac.md"
printf '/%s/<user>/x\n~/ballast\n/%swork/x\n/%s/\n$HOME/x\n' "${h}" "${h}" "${h}" > "${D}/clean.txt"
printf '\000\001bin /%s/%s/b\000\n' "${h}" "${n1}" > "${D}/blob.bin"
printf '/%s/%s/untracked\n' "${h}" "${n1}" > "${D}/untracked.txt"
git -C "${D}" add two.txt mac.md clean.txt blob.bin
before="$(git -C "${D}" status --porcelain; find "${D}" -path "${D}/.git" -prune -o -type f -print | sort | xargs sha256sum)"
out="$("${S}" --repo "${D}" 2>&1)"; rc=$?
echo "${out}" | sed 's/^/    | /'
ck "exit_0" "$([ ${rc} = 0 ]; echo $?)"
ck "two_txt_counts_lines_not_occurrences" "$(grep -qx $'2\ttwo.txt' <<< "${out}"; echo $?)"
ck "users_path_matched" "$(grep -qx $'1\tmac.md' <<< "${out}"; echo $?)"
ck "placeholders_not_matched" "$(! grep -q 'clean.txt' <<< "${out}"; echo $?)"
ck "untracked_ignored" "$(! grep -q 'untracked.txt' <<< "${out}"; echo $?)"
ck "binary_reported_separately" "$(grep -qx $'binary\tblob.bin' <<< "${out}"; echo $?)"
ck "total_line" "$(grep -qx 'TOTAL text_files=2 lines=3 binary_files=1' <<< "${out}"; echo $?)"
ck "matched_text_never_printed" "$(! grep -q -e "${n1}" -e "${n2}" <<< "${out}"; echo $?)"
md="$("${S}" --repo "${D}" --markdown 2>&1)"; rc=$?
ck "markdown_exit_0" "$([ ${rc} = 0 ]; echo $?)"
ck "markdown_rows" "$(grep -qx '| `two.txt` | 2 |' <<< "${md}" && grep -qx '| `mac.md` | 1 |' <<< "${md}" && grep -qx '| `blob.bin` | binary |' <<< "${md}"; echo $?)"
ck "markdown_never_prints_match" "$(! grep -q -e "${n1}" -e "${n2}" <<< "${md}"; echo $?)"
"${S}" --repo "${D}" --doc > "${D}/../fpp-doc.$$" 2> "${D}/../fpp-err.$$"; rc=$?
ck "doc_exit_0_and_no_stderr" "$([ ${rc} = 0 ] && [ ! -s "${D}/../fpp-err.$$" ]; echo $?)"
ck "doc_text_verbatim_backticks_not_executed" "$(grep -q '^## Known items' "${D}/../fpp-doc.$$" && grep -qF '`scripts/build-container-image.sh` still does this' "${D}/../fpp-doc.$$" && grep -qx '| `two.txt` | 2 |' "${D}/../fpp-doc.$$"; echo $?)"
rm -f "${D}/../fpp-doc.$$" "${D}/../fpp-err.$$"
after="$(git -C "${D}" status --porcelain; find "${D}" -path "${D}/.git" -prune -o -type f -print | sort | xargs sha256sum)"
ck "repo_unchanged_read_only" "$([ "${before}" = "${after}" ]; echo $?)"
printf 'clean now\n' > "${D}/two.txt"
c="$("${S}" --repo "${D}" --cached 2>&1)"
ck "cached_searches_index_not_worktree" "$(grep -qx $'2\ttwo.txt' <<< "${c}"; echo $?)"
w="$("${S}" --repo "${D}" 2>&1)"
ck "default_searches_worktree" "$(! grep -q 'two.txt' <<< "${w}"; echo $?)"
E="$(mktemp -d)"
"${S}" --repo "${E}" > /dev/null 2>&1; rc=$?
ck "non_repo_refused_exit_2" "$([ ${rc} = 2 ]; echo $?)"
"${S}" --bogus > /dev/null 2>&1; rc=$?
ck "bad_option_exit_2" "$([ ${rc} = 2 ]; echo $?)"
rmdir "${E}"
for f in two.txt mac.md clean.txt blob.bin untracked.txt; do rm -f "${D}/${f}"; done
# the synthetic .git was created by this run (empty template) inside its own mktemp dir: delete its files one by one,
# then rmdir its directories deepest first (rmdir refuses a non-empty directory)
find "${D}/.git" -type f -exec rm -f {} +; find "${D}/.git" -depth -type d -exec rmdir {} +; rmdir "${D}"
# QNX guest-path exemption (PROMPT 23-B D1): exactly /data/home/root and /data/home/qnxuser (word boundary) are guest
# paths, not host paths; a host path, another /data/home/<name>, a longer name or a prefixed path still count.
G="$(mktemp -d)"
case "${G}" in "${TMPDIR:-/tmp}"/tmp.*) ;; *) echo "unexpected temp dir"; exit 1 ;; esac
git -C "${G}" init -q --template=
dh="/data/${h}"
printf '%s/root/x\n%s/qnxuser/.ssh/k\nends %s/root\n%s/root:/bin/sh\n' "${dh}" "${dh}" "${dh}" "${dh}" > "${G}/guest.txt"
printf 'a /%s/%s/x\n' "${h}" "${n1}" > "${G}/host.txt"
printf '%s/root/x and /%s/%s/y\n' "${dh}" "${h}" "${n1}" > "${G}/mixed.txt"
printf '%s/%s/x\n%s/rootkit/x\n%s/qnxuser2/x\n/mnt%s/root/x\n' "${dh}" "${n2}" "${dh}" "${dh}" "${dh}" > "${G}/other.txt"
git -C "${G}" add guest.txt host.txt mixed.txt other.txt
g="$("${S}" --repo "${G}" 2>&1)"; rc=$?
echo "${g}" | sed 's/^/    | /'
ck "guest_exit_0" "$([ ${rc} = 0 ]; echo $?)"
ck "guest_root_and_qnxuser_exempt" "$(! grep -q 'guest.txt' <<< "${g}"; echo $?)"
ck "guest_host_path_still_counts" "$(grep -qx $'1\thost.txt' <<< "${g}"; echo $?)"
ck "guest_line_with_a_host_path_still_counts" "$(grep -qx $'1\tmixed.txt' <<< "${g}"; echo $?)"
ck "guest_other_names_and_prefixes_still_count" "$(grep -qx $'4\tother.txt' <<< "${g}"; echo $?)"
ck "guest_total_line" "$(grep -qx 'TOTAL text_files=3 lines=6 binary_files=0' <<< "${g}"; echo $?)"
ck "guest_matched_text_never_printed" "$(! grep -q -e "${n1}" -e "${n2}" <<< "${g}"; echo $?)"
for f in guest.txt host.txt mixed.txt other.txt; do rm -f "${G}/${f}"; done
find "${G}/.git" -type f -exec rm -f {} +; find "${G}/.git" -depth -type d -exec rmdir {} +; rmdir "${G}"
echo "tests/scripts/test-find-personal-paths.sh: ${checks} checks, ${fails} failed"
[ "${fails}" = 0 ]
