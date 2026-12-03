#!/usr/bin/env bash
# scripts/build-wake.sh [a8c|a8d|a8e]: cross-build the wake diagnostics for QNX 8.0.5 x86_64 with the flags of
# scripts/build-qnx.sh and write SHA256SUMS. a8c (default): wakeprobe, spinhot into build/a8c/. a8d: wakeprobe,
# spinhot and tickset (A8d guest tick tool) into build/a8d/. a8e: wakeprobe, spinhot and calprobe (A8b calibration
# probe, unchanged source) into build/a8e/. build/a8/ and build/a8b/ are not touched.
set -euo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
STUDY="${1:-a8c}"
case "${STUDY}" in a8c | a8d | a8e) ;; *) echo "usage: $0 [a8c|a8d|a8e]" >&2; exit 2 ;; esac
OUT="${REPO}/build/${STUDY}"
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
TOOLS="wakeprobe spinhot"
if [ "${STUDY}" = a8d ]; then
  "${QCC[@]}" -o "${OUT}/tickset.tmp" vehicle/diag/tickset.c vehicle/diag/ts_logic.c && mv "${OUT}/tickset.tmp" "${OUT}/tickset"
  TOOLS="wakeprobe spinhot tickset"
fi
if [ "${STUDY}" = a8e ]; then
  "${QCC[@]}" -o "${OUT}/calprobe.tmp" vehicle/diag/calprobe.c "${COMMON[@]}" -lm && mv "${OUT}/calprobe.tmp" "${OUT}/calprobe"
  TOOLS="wakeprobe spinhot calprobe"
fi
echo "qcc: $(qcc -V gcc_ntox86_64 --version 2>/dev/null | head -1)" > "${OUT}/BUILDINFO"
echo "repo HEAD: $(git rev-parse --short HEAD); uncommitted or untracked paths under vehicle/: $(git status --porcelain -- vehicle | wc -l)" >> "${OUT}/BUILDINFO"
# shellcheck disable=SC2086
(cd "${OUT}" && sha256sum ${TOOLS} > SHA256SUMS)
cat "${OUT}/BUILDINFO" "${OUT}/SHA256SUMS"
