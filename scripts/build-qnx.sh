#!/usr/bin/env bash
# scripts/build-qnx.sh: cross-build the A8 vehicle harness for QNX 8.0.5 x86_64 into build/a8/ (CLAUDE.md §6).
#   scripts/build-qnx.sh            build, write build/a8/SHA256SUMS, print it
# Binaries: lka_steer, actuator_gw, vehicle_plant, vmode (production) and lka_steer_test (test build with the
# fault-injection flags --inject-dup-at/--inject-dec-at/--inject-late-at; never used for baseline runs).
# Also renders build/a8/a8.params from config/functions.json. Build outputs are never tracked (.gitignore build/).
set -euo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT="${REPO}/build/a8"
SDP_ENV="${HOME}/qnx805/qnxsdp-env.sh"
[ -f "${SDP_ENV}" ] || { echo "error: missing ${SDP_ENV}" >&2; exit 1; }
mkdir -p "${OUT}"
cd "${REPO}"
set +u
# shellcheck disable=SC1090
source "${SDP_ENV}" > /dev/null
set -u
QCC=(qcc -V gcc_ntox86_64 -std=gnu11 -O2 -Wall -Wextra -Werror)
COMMON=(vehicle/common/bv_params.c vehicle/common/bv_model.c vehicle/common/bv_shm.c vehicle/common/bv_gw.c
        vehicle/common/bv_lka.c vehicle/common/bv_rec.c vehicle/common/bv_mode.c vehicle/common/bv_qnx.c vehicle/common/bv_tring.c vehicle/common/bv_tring_qnx.c
        vehicle/common/bv_status.c)
build() { # name source [extra flags]
  local name="$1" src="$2"; shift 2
  "${QCC[@]}" "$@" -o "${OUT}/${name}.tmp" "${src}" "${COMMON[@]}" -lm
  mv "${OUT}/${name}.tmp" "${OUT}/${name}"
}
build lka_steer vehicle/lka_steer/lka_steer.c
build lka_steer_test vehicle/lka_steer/lka_steer.c -DBV_TEST_BUILD
build actuator_gw vehicle/actuator_gw/actuator_gw.c
build vehicle_plant vehicle/vehicle_plant/vehicle_plant.c
build vmode vehicle/vmode/vmode.c
build vstatus vehicle/vstatus/vstatus.c
python3 scripts/lib/a8-params.py render config/functions.json > "${OUT}/a8.params"
echo "qcc: $(qcc -V gcc_ntox86_64 --version 2>/dev/null | head -1)" > "${OUT}/BUILDINFO"
dirty="$(git status --porcelain -- vehicle config scripts/lib/a8-params.py | wc -l)"
echo "repo HEAD: $(git rev-parse --short HEAD); uncommitted or untracked paths under vehicle/ config/ a8-params.py: ${dirty}" >> "${OUT}/BUILDINFO"
(cd "${OUT}" && sha256sum lka_steer lka_steer_test actuator_gw vehicle_plant vmode vstatus a8.params > SHA256SUMS)
cat "${OUT}/BUILDINFO" "${OUT}/SHA256SUMS"
