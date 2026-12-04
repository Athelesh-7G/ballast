#!/usr/bin/env bash
# tests/scripts/test-make-tampered.sh: scripts/make-tampered.sh on a synthetic archive (A11 Task 3.3): positive run
# (one byte, VERIFY OK), second run does not rewrite, a wrong pinned digest is refused and creates nothing.
set -uo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
D="$(mktemp -d)"; checks=0; fails=0
ck() { checks=$((checks + 1)); if [ "$2" = 0 ]; then echo "ok   $1"; else echo "FAIL $1"; fails=$((fails + 1)); fi; }
python3 - "${D}" <<'PY'
import io, sys, tarfile
def add(t, n, b):
    i = tarfile.TarInfo(n); i.size = len(b); i.mtime = 0; t.addfile(i, io.BytesIO(b))
inner = io.BytesIO()
with tarfile.open(fileobj=inner, mode="w", format=tarfile.GNU_FORMAT) as t:
    add(t, "telematics_agent", bytes(range(256)) * 20)
with tarfile.open(sys.argv[1] + "/a.tar", "w", format=tarfile.GNU_FORMAT) as t:
    add(t, "blobs/sha256/layer", inner.getvalue()); add(t, "manifest.json", b"{}")
PY
S="$(sha256sum "${D}/a.tar" | cut -d' ' -f1)"
out="$("${REPO}/scripts/make-tampered.sh" --archive "${D}/a.tar" --sha256 "${S}" --out "${D}/t.tar" 2>&1)"; rc=$?
ck "positive_run_verify_ok" "$([ ${rc} = 0 ] && grep -q '^VERIFY: OK' <<< "${out}" && grep -q '1 byte(s) differ' <<< "${out}"; echo $?)"
ck "pristine_unchanged" "$([ "$(sha256sum "${D}/a.tar" | cut -d' ' -f1)" = "${S}" ]; echo $?)"
m1="$(stat -c %Y.%i "${D}/t.tar")"
out2="$("${REPO}/scripts/make-tampered.sh" --archive "${D}/a.tar" --sha256 "${S}" --out "${D}/t.tar" 2>&1)"; rc=$?
ck "second_run_not_rewritten" "$([ ${rc} = 0 ] && grep -q '^exists:' <<< "${out2}" && [ "$(stat -c %Y.%i "${D}/t.tar")" = "${m1}" ]; echo $?)"
"${REPO}/scripts/make-tampered.sh" --archive "${D}/a.tar" --sha256 0000 --out "${D}/u.tar" > "${D}/neg.txt" 2>&1; rc=$?
ck "wrong_pinned_digest_refused" "$([ ${rc} != 0 ] && grep -q REFUSED "${D}/neg.txt" && [ ! -e "${D}/u.tar" ]; echo $?)"
for f in a.tar t.tar t.json neg.txt; do rm -f "${D}/${f}"; done; rmdir "${D}"
echo "tests/scripts/test-make-tampered.sh: ${checks} checks, ${fails} failed"
[ "${fails}" = 0 ]
