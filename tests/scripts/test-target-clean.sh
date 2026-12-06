#!/usr/bin/env bash
# Smoke test of scripts/lib/target-clean.sh (PROMPT 24 rerun-2 stop): the block-start cleanliness check must fail when
# ANY section (processes, objects, spinhot) lists something; the earlier count test (>= 2 "  none" lines) passed with
# 5 stale /dev/shmem objects. Written before the function.
set -u
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
# shellcheck source=scripts/lib/target-clean.sh
source "${REPO}/scripts/lib/target-clean.sh" 2> /dev/null || true
n=0 f=0
t() { n=$((n + 1)); local want="$1" name="$2"; shift 2; local got=0; target_clean_ok "$@" > /dev/null 2>&1 || got=1
  if [ "${got}" = "${want}" ]; then echo "ok   ${name}"; else echo "FAIL ${name} (rc ${got}, want ${want})"; f=$((f + 1)); fi; }
H=(processes objects spinhot)
clean=$'check: processes:\n  none\ncheck: objects:\n  none\ncheck: spinhot:\n  none'
stale=$'check: processes:\n  none\ncheck: objects:\n/dev/shmem/ballast_a8_vehicle\n/dev/shmem/ballast_tele_lka\ncheck: spinhot:\n  none'
procs=$'check: processes:\n1234 lka_steer\ncheck: objects:\n  none\ncheck: spinhot:\n  none'
spin=$'check: processes:\n  none\ncheck: objects:\n  none\ncheck: spinhot:\n99 spinhot cpu1'
missing=$'check: processes:\n  none\ncheck: spinhot:\n  none'
extra=$'check: processes:\n  none\n5 vmode\ncheck: objects:\n  none\ncheck: spinhot:\n  none'
t 0 all_sections_none "${H[@]}" <<< "${clean}"
t 1 stale_objects_refused "${H[@]}" <<< "${stale}"
t 1 process_refused "${H[@]}" <<< "${procs}"
t 1 spinhot_refused "${H[@]}" <<< "${spin}"
t 1 missing_section_refused "${H[@]}" <<< "${missing}"
t 1 none_plus_entry_refused "${H[@]}" <<< "${extra}"
t 1 empty_input_refused "${H[@]}" <<< ""
echo "tests/scripts/test-target-clean.sh: ${n} checks, ${f} failed"
[ "${f}" = 0 ]
