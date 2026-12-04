#!/usr/bin/env bash
# scripts/make-manifests.sh: fill the committed manifest templates (config/manifests/*.json) with package.file and
# package.sha256 of the image archives pinned in workloads/images.lock.json, into the ignored build/a10/manifests/.
# Refuses if an archive is missing or its sha256 differs from the lock (never rebuilds). Generated manifests are never
# committed (the archives are not reproducible). Existing outputs are never overwritten: pass --clean to remove the
# previous build/a10/manifests/*.json first (rm -f of those files only).
# A11: the tampered template (*-tampered.json) gets package.file = the tampered archive name (scripts/make-tampered.sh)
# and package.sha256 = the PRISTINE archive's digest. After filling, every manifest is verified against its archive
# (manifest_check.py verify): all must pass except the tampered one, which must FAIL (fail closed); otherwise exit 1.
set -euo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "${REPO}"
OUT=build/a10/manifests
case "${1:-}" in
  "") ;;
  --clean) rm -f "${OUT}"/*.json ;;
  *) echo "usage: $0 [--clean]" >&2; exit 2 ;;
esac
mkdir -p "${OUT}"
python3 scripts/lib/manifest_check.py check config/manifests/*.json
for t in config/manifests/*.json; do
  ref="$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["package"]["image_ref"])' "${t}")"
  read -r arc lsha < <(python3 -c '
import json, sys
m = [v for v in json.load(open("workloads/images.lock.json"))["images"].values() if v["image_ref"] == sys.argv[1]]
if len(m) != 1: sys.exit(f"error: {len(m)} lock entries for {sys.argv[1]}")
print(m[0]["archive"], m[0]["archive_sha256"])' "${ref}")
  [ -f "build/images/${arc}" ] || { echo "error: build/images/${arc} missing (build with scripts/build-container-image.sh)" >&2; exit 1; }
  got="$(sha256sum "build/images/${arc}" | cut -d' ' -f1)"
  [ "${got}" = "${lsha}" ] || { echo "error: build/images/${arc} sha256 ${got} differs from the lock ${lsha}" >&2; exit 1; }
  if [[ "$(basename "${t}")" == *-tampered.json ]]; then
    tarc="$(python3 -c 'import importlib.util,sys; s=importlib.util.spec_from_file_location("m","scripts/lib/manifest_check.py"); m=importlib.util.module_from_spec(s); s.loader.exec_module(m); print(m.tampered_archive_name(sys.argv[1]))' "${arc}")"
    python3 scripts/lib/manifest_check.py fill "${t}" "build/images/${arc}" "${OUT}/$(basename "${t}")" --file "${tarc}"
  else
    python3 scripts/lib/manifest_check.py fill "${t}" "build/images/${arc}" "${OUT}/$(basename "${t}")"
  fi
done
python3 scripts/lib/manifest_check.py check "${OUT}"/*.json
rc=0
for m in "${OUT}"/*.json; do
  f="$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["package"]["file"])' "${m}")"
  if [[ "$(basename "${m}")" == *-tampered.json ]]; then
    [ -f "build/tampered/${f}" ] || { echo "error: build/tampered/${f} missing (scripts/make-tampered.sh)" >&2; rc=1; continue; }
    if python3 scripts/lib/manifest_check.py verify "${m}" "build/tampered/${f}"; then echo "ERROR: tampered package verified OK"; rc=1
    else echo "tampered package REFUSED as required (fail closed)"; fi
  else
    python3 scripts/lib/manifest_check.py verify "${m}" "build/images/${f}" || rc=1
  fi
done
exit "${rc}"
