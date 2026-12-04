#!/usr/bin/env bash
# scripts/make-manifests.sh: fill the committed manifest templates (config/manifests/*.json) with package.file and
# package.sha256 of the image archives pinned in workloads/images.lock.json, into the ignored build/a10/manifests/.
# Refuses if an archive is missing or its sha256 differs from the lock (never rebuilds). Generated manifests are never
# committed (the archives are not reproducible). Existing outputs are never overwritten: pass --clean to remove the
# previous build/a10/manifests/*.json first (rm -f of those files only).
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
  python3 scripts/lib/manifest_check.py fill "${t}" "build/images/${arc}" "${OUT}/$(basename "${t}")"
done
python3 scripts/lib/manifest_check.py check "${OUT}"/*.json
