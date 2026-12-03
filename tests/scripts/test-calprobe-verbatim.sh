#!/usr/bin/env bash
# tests/scripts/test-calprobe-verbatim.sh: proves that vehicle/diag/calprobe.c contains lka_steer's spin() and
# calibration code byte for byte (A8b Task 5.5 "the SAME calibration code"), and that a changed copy is detected.
set -uo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
T="$(mktemp -d)"; trap 'rm -rf "${T}"' EXIT
pass=0; fail=0
ok() { if eval "$2"; then echo "ok   $1"; pass=$((pass + 1)); else echo "FAIL $1"; fail=$((fail + 1)); fi; }
# source blocks (lka_steer.c) and copies (calprobe.c)
src_spin() { awk '/^static volatile uint64_t sink;/{f=1} f{print} /^}$/ && f{exit}' "$1"; }
src_calib() { awk '/Calibrate the synthetic work under the run/{f=1} f{print} /int64_t best = calib_med\[2\];/{exit}' "$1"; }
copy_block() { awk -v b="/* BEGIN VERBATIM $2 " -v e="/* END VERBATIM $2 */" 'index($0,e)==1{f=0} f{print} index($0,b)==1{f=1}' "$1"; }
compare() { # lka_steer.c calprobe.c
  [ -n "$(src_spin "$1")" ] && [ -n "$(src_calib "$1")" ] &&
  [ "$(src_spin "$1")" = "$(copy_block "$2" spin)" ] && [ "$(src_calib "$1")" = "$(copy_block "$2" calibration)" ]
}
L="${REPO}/vehicle/lka_steer/lka_steer.c"; C="${REPO}/vehicle/diag/calprobe.c"
ok "spin_block_found" "[ \$(src_spin '${L}' | wc -l) -ge 5 ]"
ok "calibration_block_found" "[ \$(src_calib '${L}' | wc -l) -ge 15 ]"
ok "calprobe_copy_is_verbatim" "compare '${L}' '${C}'"
# negative: one changed character in the copy, and a changed source, are both detected
sed 's/calib_med\[round\] = dur\[4\];/calib_med[round] = dur[5];/' "${C}" > "${T}/c1.c"
ok "changed_copy_detected" "! compare '${L}' '${T}/c1.c'"
sed 's/uint64_t work_iters = 2000000;/uint64_t work_iters = 2000001;/' "${L}" > "${T}/l1.c"
ok "changed_source_detected" "! compare '${T}/l1.c' '${C}'"
grep -v 'BEGIN VERBATIM calibration' "${C}" > "${T}/c2.c"
ok "missing_marker_detected" "! compare '${L}' '${T}/c2.c'"
echo "tests/scripts/test-calprobe-verbatim.sh: $((pass + fail)) checks, ${fail} failed"
[ "${fail}" -eq 0 ]
