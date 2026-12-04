#!/usr/bin/env bash
# scripts/build-candidates.sh: build the telematics-agent candidate images (A9: 1.4.0, 1.5.0, rc2, rc3; A11: rc4, rc5,
# 2.0.0) through the A5/A7 pipeline (A11: source_commit over the include closure)
# (scripts/build-container-image.sh: qcc dynamic-sdp layout, deterministic rootfs tar, docker import/save, pin in
# workloads/images.lock.json) and render the test container configurations (scripts/lib/candidate-configs.py).
#   scripts/build-candidates.sh            build what is missing; an existing pinned archive is kept (never rebuilt)
#   scripts/build-candidates.sh --rebuild-stale NAME...   also rebuild these names IF they are stale (below); the old
#                                          archive is kept by build-container-image.sh in build/images/old/
# Idempotent: a variant whose archive exists with the locked SHA-256 is skipped. A pinned variant is STALE when a commit
# after its lock source_commit changed its variant file, agent.c or ta_logic.{h,c}; stale variants are reported and
# rebuilt only when named with --rebuild-stale (A11: 1.4.0 and 1.5.0 for the deterministic v1 cache; closure from scripts/lib/include-closure.py). Outputs stay in the ignored build/
# (build/images/*.tar, build/a9/); binaries and tars are never committed. Prints a JSON line per variant with the
# archive name, size, image ID, binary SHA-256 and the source commit (git SHA) recorded in the lock.
set -euo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "${REPO}"
NAMES="telematics-agent-140 telematics-agent-150 telematics-agent-150rc2 telematics-agent-150rc3 telematics-agent-150rc4 telematics-agent-150rc5 telematics-agent-200"
REBUILD_STALE=" "
if [ "${1:-}" = --rebuild-stale ]; then
  shift; [ $# -ge 1 ] || { echo "usage: $0 [--rebuild-stale NAME...]" >&2; exit 2; }
  for n in "$@"; do [[ " ${NAMES} " == *" ${n} "* ]] || { echo "error: unknown name ${n}" >&2; exit 2; }; REBUILD_STALE+="${n} "; done
elif [ $# -ne 0 ]; then echo "usage: $0 [--rebuild-stale NAME...]" >&2; exit 2; fi
stale() { # stale NAME: 0 if a commit after the lock's source_commit changed the variant file or its include closure
  local src lc last deps
  src="$(awk -v n="$1" '$1 == n {print $2}' workloads/images.def)"
  mapfile -t deps < <(python3 scripts/lib/include-closure.py "${src}")
  lc="$(python3 -c "import json,sys; print(json.load(open('workloads/images.lock.json'))['images'][sys.argv[1]]['source_commit'])" "$1")"
  last="$(git log -1 --format=%H -- "${deps[@]}")"
  ! git merge-base --is-ancestor "${last}" "${lc}"
}
for n in ${NAMES}; do
  a="$(python3 -c "import json,sys; e=json.load(open('workloads/images.lock.json'))['images'].get(sys.argv[1]); print(e['archive'] + ' ' + e['archive_sha256'] if e else '')" "${n}")"
  if [ -n "${a}" ] && [ -f "build/images/${a% *}" ] && [ "$(sha256sum "build/images/${a% *}" | cut -d' ' -f1)" = "${a#* }" ]; then
    if stale "${n}"; then
      if [[ "${REBUILD_STALE}" == *" ${n} "* ]]; then
        scripts/build-container-image.sh "${n}" --rebuild > /dev/null
        echo "rebuilt ${n} (stale; old archive kept in build/images/old/)"
      else
        echo "STALE ${n}: build/images/${a% *} is pinned at an older agent source (kept; rebuild with --rebuild-stale ${n})"
      fi
    else
      echo "skip ${n}: build/images/${a% *} present with the locked SHA-256"
    fi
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
