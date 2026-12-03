#!/usr/bin/env bash
# Regression test (A8e Task 2): "newest pin log" lookups must not die from SIGPIPE under `set -o pipefail` once the
# directory listing exceeds one stdout buffer (found when results/logs/ held 181 pin-*-verify-*.txt files:
# `ls -t ... | head -1` exited 141 and scripts/run-harness.sh stopped before its run). The scripts use
# `ls -t ... | sed -n 1p`, which reads the whole listing.
set -u
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
checks=0; fails=0
check() { checks=$((checks + 1)); if [ "$2" = 0 ]; then echo "ok   $1"; else echo "FAIL $1"; fails=$((fails + 1)); fi; }
D="$(mktemp -d)"; trap 'rm -rf "${D}"' EXIT
# The listing must be much larger than the pipe buffer (64 KiB): then `ls` is still writing when `head` exits, and
# the SIGPIPE is certain. A smaller listing (A8e: 400 names, about 30 KB) only fails when `head` wins a race; that
# fixture was flaky (exit 0 in A9) although the expected result (141) is the same.
PAD="$(printf "p%.0s" $(seq 1 120))"
for i in $(seq -w 1 3000); do : > "${D}/pin-20261203-0000${i}-verify-${PAD}.txt"; done
touch -d '2030-01-01' "${D}/pin-20261203-000999-verify-newest.txt"
bash -c "set -euo pipefail; x=\"\$(ls -t ${D}/pin-*-verify-*.txt 2> /dev/null | head -1)\"; echo \"\$x\"" > /dev/null 2>&1
old=$?
check "old_form_fails_with_sigpipe_on_large_listing (exit ${old})" "$([ "${old}" = 141 ] && echo 0 || echo 1)"
got="$(bash -c "set -euo pipefail; x=\"\$(ls -t ${D}/pin-*-verify-*.txt 2> /dev/null | sed -n 1p)\"; echo \"\$x\"" 2>&1)"; new=$?
check "new_form_succeeds" "${new}"
check "new_form_returns_the_newest_file" "$([ "${got}" = "${D}/pin-20261203-000999-verify-newest.txt" ] && echo 0 || echo 1)"
left="$(grep -n "ls -t results/logs/pin.*| head" "${REPO}"/scripts/*.sh "${REPO}"/scripts/lib/*.sh 2> /dev/null | wc -l)"
check "no_script_uses_ls_pipe_head_for_pin_logs (${left} left)" "$([ "${left}" = 0 ] && echo 0 || echo 1)"
echo "tests/scripts/test-latest-log-sigpipe.sh: ${checks} checks, ${fails} failed"
[ "${fails}" = 0 ]
