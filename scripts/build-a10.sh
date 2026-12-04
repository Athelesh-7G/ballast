#!/usr/bin/env bash
# scripts/build-a10.sh: cross-build the A10 native processes mirror_ctl and ballast_telemetry for QNX 8.0.5 x86_64 with the
# flags and common sources of scripts/build-qnx.sh, into build/a10/ (ignored), and write SHA256SUMS and BUILDINFO (git SHA).
# The harness (lka_steer, actuator_gw, vehicle_plant, vmode) is built by scripts/build-qnx.sh into build/a8/.
set -euo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT="${REPO}/build/a10"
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
        vehicle/common/bv_lka.c vehicle/common/bv_rec.c vehicle/common/bv_mode.c vehicle/common/bv_qnx.c vehicle/common/bv_tring.c vehicle/common/bv_tring_qnx.c
        vehicle/common/bv_status.c)
"${QCC[@]}" -o "${OUT}/mirror_ctl.tmp" vehicle/mirror_ctl/mirror_ctl.c vehicle/mirror_ctl/mc_logic.c "${COMMON[@]}" -lm && mv "${OUT}/mirror_ctl.tmp" "${OUT}/mirror_ctl"
"${QCC[@]}" -o "${OUT}/ballast_telemetry.tmp" vehicle/telemetry/telemetry.c vehicle/telemetry/tl_logic.c "${COMMON[@]}" -lm -lsocket && mv "${OUT}/ballast_telemetry.tmp" "${OUT}/ballast_telemetry"
echo "qcc: $(qcc -V gcc_ntox86_64 --version 2>/dev/null | head -1)" > "${OUT}/BUILDINFO"
echo "repo HEAD: $(git rev-parse --short HEAD); uncommitted or untracked paths under vehicle/ config/: $(git status --porcelain -- vehicle config | wc -l)" >> "${OUT}/BUILDINFO"
(cd "${OUT}" && sha256sum mirror_ctl ballast_telemetry > SHA256SUMS)
cat "${OUT}/BUILDINFO" "${OUT}/SHA256SUMS"
(cd "${OUT}" && ls -l mirror_ctl ballast_telemetry | awk '{print $5, $NF}')
