#!/usr/bin/env bash
# tests/scripts/test_fuzz.sh: tests of the fuzz harness itself (B2 Task 6, docs/FUZZ.md).
#   tests/scripts/test_fuzz.sh [FUZZ_SAN_BINARY]   (default build/host/fuzz-san/fuzz; build it first)
# Checks: (1) an oracle failure writes <fail-dir>/fuzz-fail-<target>-s<seed>-i<iter>.hex (header with seed and
# iteration, then hex) and exits 1; (2) a crash caught by ASan writes the same kind of file and exits non-zero;
# (3) the same seed and iteration count give the same summary line (determinism); a different seed gives another;
# (4) a usage error exits 2; (5) --corpus-out refuses a non-empty directory (exit 2).
# Stops at the first failed step. Temporary files live in one mktemp directory, removed file by file.
set -u
ulimit -c 0 2>/dev/null   # the crash selftest aborts on purpose: no core file
BIN=${1:-build/host/fuzz-san/fuzz}
T=$(mktemp -d)
pass=0
fail() { echo "FAIL $1"; echo "tests/scripts/test_fuzz.sh: $((pass + 1)) checks, 1 failed"; exit 1; }
ok() { echo "ok   $1"; pass=$((pass + 1)); }
cleanup() { find "$T" -type f -delete 2>/dev/null; find "$T" -depth -type d -exec rmdir {} \; 2>/dev/null; }
trap cleanup EXIT

[ -x "$BIN" ] || fail "binary_exists ($BIN)"
ok binary_exists

"$BIN" --target manifest --seed 3 --iters 5 --fail-dir "$T" --selftest-oracle >"$T/o1.txt" 2>&1
rc=$?
f="$T/fuzz-fail-manifest-s3-i0.hex"
{ [ "$rc" = 1 ] && [ -f "$f" ] && grep -q '^# target=manifest seed=3 iter=0 oracle=selftest' "$f" &&
  grep -qE '^[0-9a-f]+$' "$f"; } || fail "oracle_failure_writes_hex_and_exits_1 (rc=$rc)"
ok oracle_failure_writes_hex_and_exits_1

"$BIN" --target journal --seed 4 --iters 5 --fail-dir "$T" --selftest-crash >"$T/o2.txt" 2>&1
rc=$?
f="$T/fuzz-fail-journal-s4-i0.hex"
{ [ "$rc" != 0 ] && [ -f "$f" ] && grep -q '^# target=journal seed=4 iter=0 oracle=crash' "$f"; } ||
  fail "crash_writes_hex_and_exits_nonzero (rc=$rc)"
ok crash_writes_hex_and_exits_nonzero

a=$("$BIN" --target all --seed 7 --iters 300 --fail-dir "$T" | grep '^# fuzz:')
b=$("$BIN" --target all --seed 7 --iters 300 --fail-dir "$T" | grep '^# fuzz:')
c=$("$BIN" --target all --seed 8 --iters 300 --fail-dir "$T" | grep '^# fuzz:')
{ [ -n "$a" ] && [ "$a" = "$b" ] && [ "$a" != "$c" ]; } || fail "same_seed_same_summary"
ok same_seed_same_summary

"$BIN" --no-such-option >"$T/o3.txt" 2>&1
rc=$?
[ "$rc" = 2 ] || fail "usage_error_exits_2 (rc=$rc)"
"$BIN" --iters x >"$T/o3.txt" 2>&1
rc=$?
[ "$rc" = 2 ] || fail "bad_number_exits_2 (rc=$rc)"
ok usage_error_exits_2

mkdir -p "$T/corp/manifest"
echo "# keep" >"$T/corp/manifest/keep.hex"
"$BIN" --target manifest --seed 1 --iters 10 --fail-dir "$T" --corpus-out "$T/corp" >"$T/o4.txt" 2>&1
rc=$?
{ [ "$rc" = 2 ] && [ "$(cat "$T/corp/manifest/keep.hex")" = "# keep" ]; } || fail "corpus_out_refuses_non_empty_dir (rc=$rc)"
ok corpus_out_refuses_non_empty_dir

echo "tests/scripts/test_fuzz.sh: $pass checks, 0 failed"
