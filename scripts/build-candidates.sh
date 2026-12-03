#!/usr/bin/env bash
# scripts/build-candidates.sh: build the four A9 telematics-agent candidate images through the UNCHANGED A5/A7 pipeline
# (scripts/build-container-image.sh: qcc dynamic-sdp layout, deterministic rootfs tar, docker import/save, pin in
# workloads/images.lock.json) and render the test container configurations (scripts/lib/candidate-configs.py).
#   scripts/build-candidates.sh            build what is missing; an existing pinned archive is kept (never rebuilt)
# Idempotent: a variant whose archive exists with the locked SHA-256 is skipped. Outputs stay in the ignored build/
# (build/images/*.tar, build/a9/); binaries and tars are never committed. Prints a JSON line per variant with the
# archive name, size, image ID, binary SHA-256 and the source commit (git SHA) recorded in the lock.
set -euo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "${REPO}"
NAMES="telematics-agent-140 telematics-agent-150 telematics-agent-150rc2 telematics-agent-150rc3"
for n in ${NAMES}; do
  a="$(python3 -c "import json,sys; e=json.load(open('workloads/images.lock.json'))['images'].get(sys.argv[1]); print(e['archive'] + ' ' + e['archive_sha256'] if e else '')" "${n}")"
  if [ -n "${a}" ] && [ -f "build/images/${a% *}" ] && [ "$(sha256sum "build/images/${a% *}" | cut -d' ' -f1)" = "${a#* }" ]; then
    echo "skip ${n}: build/images/${a% *} present with the locked SHA-256"
  else
    scripts/build-container-image.sh "${n}" > /dev/null
    echo "built ${n}"
  fi
done
python3 - ${NAMES} <<'PY'
import json, os, sys
L = json.load(open("workloads/images.lock.json"))["images"]
for n in sys.argv[1:]:
    e = L[n]
    print(json.dumps({"name": n, "image_ref": e["image_ref"], "archive": e["archive"], "archive_bytes": os.path.getsize("build/images/" + e["archive"]),
                      "archive_sha256": e["archive_sha256"], "image_id": e["image_id"], "binary_sha256": e["binary_sha256"],
                      "source": e["source"], "source_commit": e["source_commit"], "link": e["link"], "needed": e["needed"]}, sort_keys=True))
PY
python3 scripts/lib/candidate-configs.py --out build/a9/configs --pod-id 0000000000000000000000000000000000000000000000000000000000000000   # placeholder pod id (64 zeros) for the example files; real runs render with the real pod id
