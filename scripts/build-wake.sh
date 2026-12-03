#!/usr/bin/env bash
# scripts/build-wake.sh: cross-build the A8c diagnostics (wakeprobe, spinhot) for QNX 8.0.5 x86_64 into build/a8c/
# with the flags of scripts/build-qnx.sh, and write build/a8c/SHA256SUMS. build/a8/ and build/a8b/ are not touched.
set -euo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT="${REPO}/build/a8c"
SDP_ENV="${HOME}/qnx805/qnxsdp-env.sh"
[ -f "${SDP_ENV}" ] || { echo "error: missing qnxsdp-env.sh under ~/qnx805" >&2; exit 1; }
mkdir -p "${OUT}"
cd "${REPO}"
set +u
# shellcheck disable=SC1090
source "${SDP_ENV}" > /dev/null
set -u
QCC=(qcc -V gcc_ntox86_64 -std=gnu11 -O2 -Wall -Wextra -Werror)
COMMON=(vehicle/common/bv_params.c vehicle/common/bv_model.c vehicle/common/bv_shm.c vehicle/common/bv_gw.c
        vehicle/common/bv_lka.c vehicle/common/bv_rec.c vehicle/common/bv_mode.c vehicle/common/bv_qnx.c)
"${QCC[@]}" -o "${OUT}/wakeprobe.tmp" vehicle/diag/wakeprobe.c vehicle/diag/wp_logic.c "${COMMON[@]}" -lm && mv "${OUT}/wakeprobe.tmp" "${OUT}/wakeprobe"
"${QCC[@]}" -o "${OUT}/spinhot.tmp" vehicle/diag/spinhot.c "${COMMON[@]}" -lm && mv "${OUT}/spinhot.tmp" "${OUT}/spinhot"
echo "qcc: $(qcc -V gcc_ntox86_64 --version 2>/dev/null | head -1)" > "${OUT}/BUILDINFO"
echo "repo HEAD: $(git rev-parse --short HEAD); uncommitted or untracked paths under vehicle/: $(git status --porcelain -- vehicle | wc -l)" >> "${OUT}/BUILDINFO"
(cd "${OUT}" && sha256sum wakeprobe spinhot > SHA256SUMS)
cat "${OUT}/BUILDINFO" "${OUT}/SHA256SUMS"
