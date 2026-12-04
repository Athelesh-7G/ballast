#!/usr/bin/env bash
# scripts/make-tampered.sh: A11 Task 3.3. Creates a tampered COPY of the built telematics-agent 1.5.0 archive for the
# fail-closed digest test (manifest telematics-1.5.0-tampered). Host only: it never imports or starts the copy.
#   scripts/make-tampered.sh [--archive PATH --sha256 HEX --out PATH]   (defaults: the lock entry telematics-agent-150
#                                and build/tampered/telematics-agent-150-1.5.0-tampered.tar)
# Steps: verify the pristine archive against its pinned SHA-256 (refuse on mismatch); copy and flip exactly ONE byte
# (XOR 0x01) inside file payload data at a deterministic offset (scripts/lib/tamper.py: middle byte of the largest
# member, the layer blob; inside it, of its largest file if the blob is an uncompressed tar); verify with cmp -l that exactly one byte differs, at the recorded offset, and that the
# digests differ; print the offset, old/new byte and both digests. An existing output is never rewritten: it is
# re-verified instead (idempotent). Outputs stay in the ignored build/.
set -euo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "${REPO}"
LOCKN=telematics-agent-150
ARCH=""; SHA=""; OUT=""
while [ $# -gt 0 ]; do
  case "$1" in
    --archive) ARCH="$2"; shift 2 ;;
    --sha256) SHA="$2"; shift 2 ;;
    --out) OUT="$2"; shift 2 ;;
    *) echo "usage: $0 [--archive PATH --sha256 HEX --out PATH]" >&2; exit 2 ;;
  esac
done
if [ -z "${ARCH}" ]; then
  read -r a s < <(python3 -c "import json; e=json.load(open('workloads/images.lock.json'))['images']['${LOCKN}']; print(e['archive'], e['archive_sha256'])")
  ARCH="build/images/${a}"; SHA="${SHA:-${s}}"; OUT="${OUT:-build/tampered/${a%.tar}-tampered.tar}"
fi
[ -n "${SHA}" ] && [ -n "${OUT}" ] || { echo "error: --archive needs --sha256 and --out" >&2; exit 2; }
[ -f "${ARCH}" ] || { echo "error: pristine archive ${ARCH} missing (scripts/build-candidates.sh)" >&2; exit 1; }
got="$(sha256sum "${ARCH}" | cut -d' ' -f1)"
[ "${got}" = "${SHA}" ] || { echo "REFUSED: ${ARCH} sha256 ${got} != pinned ${SHA}" >&2; exit 1; }
echo "pristine: ${ARCH} sha256 ${got} (matches the pinned digest)"
mkdir -p "$(dirname "${OUT}")"
REC="${OUT%.tar}.json"
if [ -e "${OUT}" ]; then
  [ -f "${REC}" ] || { echo "error: ${OUT} exists without its record ${REC}; not touching it" >&2; exit 1; }
  echo "exists: ${OUT} (not rewritten; re-verifying)"
else
  python3 scripts/lib/tamper.py "${ARCH}" "${OUT}" > "${REC}.part" && mv "${REC}.part" "${REC}"
fi
off="$(python3 -c "import json,sys; print(json.load(open(sys.argv[1]))['offset'])" "${REC}")"
CMPL="$(cmp -l "${ARCH}" "${OUT}" || true)"   # cmp exits 1 when the files differ (expected here)
n="$(printf '%s' "${CMPL}" | grep -c . || true)"
first="$(printf '%s\n' "${CMPL}" | awk 'NR==1 && NF {print $1 - 1}')"
tsha="$(sha256sum "${OUT}" | cut -d' ' -f1)"
python3 - "${REC}" "${n}" "${first}" "${tsha}" "${got}" <<'PY'
import json, sys
r = json.load(open(sys.argv[1])); n, first, tsha, psha = int(sys.argv[2]), int(sys.argv[3] or -1), sys.argv[4], sys.argv[5]
ok = n == 1 and first == r["offset"] and tsha == r["tampered_sha256"] and psha == r["pristine_sha256"] and tsha != psha
print(f"offset {r['offset']} (0x{r['offset']:x}): member {r['outer_member']} (first bytes {r.get('outer_magic')}), inner file {r['inner_member']} (inner size {r['inner_size']})")
print(f"byte 0x{r['old_byte']:02x} -> 0x{r['new_byte']:02x}; cmp: {n} byte(s) differ, first at offset {first}")
print(f"pristine sha256 {psha}")
print(f"tampered sha256 {tsha}")
print("VERIFY: " + ("OK (exactly one byte, at the recorded offset; digests differ)" if ok else "FAILED"))
sys.exit(0 if ok else 1)
PY
