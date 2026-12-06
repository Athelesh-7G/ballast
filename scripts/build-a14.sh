#!/usr/bin/env bash
# scripts/build-a14.sh: cross-build the A14/A15 probes for QNX 8.0.5 x86_64 into build/a14/ with the flags of
# scripts/build-qnx.sh (PROMPT 24): p0stub (E2 P0 reaction probe) and, when its source exists, contain_probe (E3
# containment probe). Writes BUILDINFO (toolchain line and the exact compile commands) and SHA256SUMS. build/a8/ and
# every other build directory are not touched.
set -euo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT="${REPO}/build/a14"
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
CMDS=()
cc1() { # name sources...
  local name="$1"; shift
  CMDS+=("${QCC[*]} -o build/a14/${name} $* -lm")
  "${QCC[@]}" -o "${OUT}/${name}.tmp" "$@" -lm && mv "${OUT}/${name}.tmp" "${OUT}/${name}"
}
cc1 p0stub vehicle/diag/p0stub.c vehicle/diag/p0_logic.c "${COMMON[@]}"
TOOLS="p0stub"
if [ -f vehicle/diag/contain_probe.c ]; then
  cc1 contain_probe vehicle/diag/contain_probe.c vehicle/diag/cp_logic.c "${COMMON[@]}"
  TOOLS="p0stub contain_probe"
fi
{
  echo "qcc: $(qcc -V gcc_ntox86_64 --version 2>/dev/null | head -1)"
  echo "repo HEAD: $(git rev-parse --short HEAD); uncommitted or untracked paths under vehicle/: $(git status --porcelain -- vehicle | wc -l)"
  for c in "${CMDS[@]}"; do echo "cmd: ${c}"; done
} > "${OUT}/BUILDINFO"
# shellcheck disable=SC2086
(cd "${OUT}" && sha256sum ${TOOLS} > SHA256SUMS)
cat "${OUT}/BUILDINFO" "${OUT}/SHA256SUMS"
