#!/bin/sh
# image/bootid/test_bootid_init.sh: behaviour tests for ballast_bootid_init (plan §7.1).
#   test_bootid_init.sh <path-to-binary> <scratch-dir>
# POSIX sh so the same script runs on the Linux host (host build) and on QNX (qcc build).
# Every case uses throwaway paths inside <scratch-dir>; nothing else is touched.
# Exit 0 only if every case passes.
set -u
BIN="$1"; DIR="$2"
[ -x "$BIN" ] && [ -d "$DIR" ] || { echo "usage: $0 <binary> <scratch-dir>"; exit 2; }
pass=0; failn=0
ok()  { pass=$((pass + 1)); echo "PASS $*"; }
bad() { failn=$((failn + 1)); echo "FAIL $*"; }
wellformed() { # file exists, 33 bytes, mode r--r--r--, 32 lowercase hex + newline, not all zero
  [ -f "$1" ] || return 1
  [ "$(wc -c < "$1" | tr -d ' ')" = 33 ] || return 1
  case "$(ls -l "$1")" in -r--r--r--*) ;; *) return 1 ;; esac
  [ "$(head -c 32 "$1" | tr -d '0-9a-f' | wc -c | tr -d ' ')" = 0 ] || return 1
  [ "$(head -c 32 "$1" | tr -d '0' | wc -c | tr -d ' ')" != 0 ] || return 1
  [ "$(tail -c 1 "$1" | od -An -c | tr -d ' ')" = '\n' ] || return 1
}
run() { "$BIN" "$@" 2>"$DIR/ballast_test_aux_stderr"; echo $?; }

O="$DIR/ballast_test_id"; rm -f "$O"
rc=$(run --out "$O"); if [ "$rc" = 0 ] && wellformed "$O"; then ok "create: exit 0, well-formed ($(cat "$O" | head -c 8)...)"; else bad "create: exit $rc"; fi
cp "$O" "$DIR/ballast_test_aux_copy"
rc=$(run --out "$O"); if [ "$rc" = 0 ] && cmp -s "$O" "$DIR/ballast_test_aux_copy"; then ok "idempotent: exit 0, byte-identical"; else bad "idempotent: exit $rc"; fi

N="$DIR/ballast_test_nosrc"; rm -f "$N"
rc=$(run --out "$N" --source "$DIR/ballast_test_aux_does-not-exist"); if [ "$rc" = 3 ] && [ ! -e "$N" ]; then ok "nonexistent source: exit 3, no file ($(cat "$DIR/ballast_test_aux_stderr"))"; else bad "nonexistent source: exit $rc, file $( [ -e "$N" ] && echo exists || echo absent)"; fi

printf 'short' > "$DIR/ballast_test_aux_short.src"; S="$DIR/ballast_test_short"; rm -f "$S"
rc=$(run --out "$S" --source "$DIR/ballast_test_aux_short.src"); if [ "$rc" = 3 ] && [ ! -e "$S" ]; then ok "short source: exit 3, no file"; else bad "short source: exit $rc"; fi

head -c 16 /dev/zero > "$DIR/ballast_test_aux_zero.src"; Z="$DIR/ballast_test_zero"; rm -f "$Z"
rc=$(run --out "$Z" --source "$DIR/ballast_test_aux_zero.src"); if [ "$rc" = 3 ] && [ ! -e "$Z" ]; then ok "all-zero source: exit 3, no file"; else bad "all-zero source: exit $rc"; fi

M="$DIR/ballast_test_malformed"; rm -f "$M"; printf 'not-a-boot-id\n' > "$M"; cp "$M" "$DIR/ballast_test_aux_mcopy"
rc=$(run --out "$M"); if [ "$rc" = 4 ] && cmp -s "$M" "$DIR/ballast_test_aux_mcopy"; then ok "malformed existing: exit 4, unchanged"; else bad "malformed existing: exit $rc"; fi

W="$DIR/ballast_test_wrongmode"; rm -f "$W"; printf '0123456789abcdef0123456789abcdef\n' > "$W"; chmod 644 "$W"; cp "$W" "$DIR/ballast_test_aux_wcopy"
rc=$(run --out "$W"); if [ "$rc" = 4 ] && cmp -s "$W" "$DIR/ballast_test_aux_wcopy"; then ok "right content, mode 0644: exit 4, unchanged"; else bad "wrong mode: exit $rc"; fi

U="$DIR/ballast_test_upper"; rm -f "$U"; printf '0123456789ABCDEF0123456789abcdef\n' > "$U"; chmod 444 "$U"
rc=$(run --out "$U"); if [ "$rc" = 4 ]; then ok "uppercase hex: exit 4"; else bad "uppercase hex: exit $rc"; fi

X="$DIR/ballast_test_extra"; rm -f "$X"; printf '0123456789abcdef0123456789abcdef\n\n' > "$X"; chmod 444 "$X"
rc=$(run --out "$X"); if [ "$rc" = 4 ]; then ok "two trailing newlines: exit 4"; else bad "extra newline: exit $rc"; fi

rc=$(run --bogus); if [ "$rc" = 2 ]; then ok "unknown option: exit 2"; else bad "unknown option: exit $rc"; fi
rc=$(run --out); if [ "$rc" = 2 ]; then ok "missing value: exit 2"; else bad "missing value: exit $rc"; fi

rm -f "$O" "$N" "$S" "$Z" "$M" "$W" "$U" "$X" "$DIR/ballast_test_aux_copy" "$DIR/ballast_test_aux_mcopy" "$DIR/ballast_test_aux_wcopy" "$DIR/ballast_test_aux_short.src" "$DIR/ballast_test_aux_zero.src" "$DIR/ballast_test_aux_stderr"
left=$(ls "$DIR" | grep -c 'ballast_test_' || true)
[ "$left" = 0 ] && ok "cleanup: no ballast_test_* left" || bad "cleanup: $left left"
echo "RESULT: $pass passed, $failn failed"
[ "$failn" = 0 ]
