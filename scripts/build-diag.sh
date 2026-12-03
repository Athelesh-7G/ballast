#!/usr/bin/env bash
# scripts/build-diag.sh: cross-build the A8b diagnostics (hiccup detector, calibration probe) for QNX 8.0.5 x86_64
# into build/a8b/ with the same compiler flags as scripts/build-qnx.sh, and write build/a8b/SHA256SUMS.
# The A8 harness binaries (build/a8/) are not touched. Build outputs are never tracked (.gitignore build/).
set -euo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT="${REPO}/build/a8b"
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
        vehicle/common/bv_lka.c vehicle/common/bv_rec.c vehicle/common/bv_mode.c vehicle/common/bv_qnx.c)
"${QCC[@]}" -o "${OUT}/hiccup.tmp" vehicle/diag/hiccup.c vehicle/diag/hc_logic.c "${COMMON[@]}" -lm && mv "${OUT}/hiccup.tmp" "${OUT}/hiccup"
"${QCC[@]}" -o "${OUT}/calprobe.tmp" vehicle/diag/calprobe.c "${COMMON[@]}" -lm && mv "${OUT}/calprobe.tmp" "${OUT}/calprobe"
echo "qcc: $(qcc -V gcc_ntox86_64 --version 2>/dev/null | head -1)" > "${OUT}/BUILDINFO"
echo "repo HEAD: $(git rev-parse --short HEAD); uncommitted or untracked paths under vehicle/: $(git status --porcelain -- vehicle | wc -l)" >> "${OUT}/BUILDINFO"
(cd "${OUT}" && sha256sum hiccup calprobe > SHA256SUMS)
cat "${OUT}/BUILDINFO" "${OUT}/SHA256SUMS"
