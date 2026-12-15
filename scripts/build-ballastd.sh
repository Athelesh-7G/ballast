#!/usr/bin/env bash
# scripts/build-ballastd.sh: cross-build the live supervisor (supervisor/ballastd.c) for QNX 8.0.5 x86_64 into
# build/dlive/ with the unchanged core (core/src), parsers (parse/src), the simulator id table (sim/src) and the
# vehicle telemetry-ring reader (vehicle/common), plus the /dev/ballast client tools/ballastctl.c. Writes BUILDINFO and SHA256SUMS. Host only; never touches the target.
set -euo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT="${REPO}/build/dlive"
SDP_ENV="${HOME}/qnx805/qnxsdp-env.sh"
[ -f "${SDP_ENV}" ] || { echo "error: missing qnxsdp-env.sh under ~/qnx805" >&2; exit 1; }
mkdir -p "${OUT}"
cd "${REPO}"
set +u
# shellcheck disable=SC1090
source "${SDP_ENV}" > /dev/null
set -u
SRC=(supervisor/ballastd.c supervisor/ballast_rm.c core/src/*.c parse/src/*.c sim/src/*.c
     vehicle/common/bv_tring.c vehicle/common/bv_tring_qnx.c vehicle/common/bv_qnx.c vehicle/common/bv_params.c
     vehicle/common/bv_model.c vehicle/common/bv_shm.c vehicle/common/bv_gw.c vehicle/common/bv_lka.c
     vehicle/common/bv_rec.c vehicle/common/bv_mode.c)
CMD=(qcc -V gcc_ntox86_64 -std=gnu11 -O2 -Wall -Wextra -Werror -Icore/include -Iparse/include -Isim/include
     -o "${OUT}/ballastd.tmp" "${SRC[@]}" -lsocket -lm)
"${CMD[@]}"
mv "${OUT}/ballastd.tmp" "${OUT}/ballastd"
HCMD=(qcc -V gcc_ntox86_64 -std=gnu11 -O2 -Wall -Wextra -Werror -o "${OUT}/ham_launch" supervisor/ham_launch.c -lham)
"${HCMD[@]}"
BCMD=(qcc -V gcc_ntox86_64 -std=gnu11 -O2 -Wall -Wextra -Werror -o "${OUT}/ballastctl" tools/ballastctl.c)
"${BCMD[@]}"
cp supervisor/ballast-eff.sh "${OUT}/ballast-eff.sh"
{ echo "qcc: $(qcc -V gcc_ntox86_64 --version 2>/dev/null | head -1)"; echo "repo HEAD: $(git rev-parse --short HEAD)"
  echo "cmd: ${CMD[*]/#${REPO}\//}"; echo "cmd: ${HCMD[*]/#${REPO}\//}"; echo "cmd: ${BCMD[*]/#${REPO}\//}"; } > "${OUT}/BUILDINFO"
(cd "${OUT}" && sha256sum ballastd ballast-eff.sh ham_launch ballastctl > SHA256SUMS)
cat "${OUT}/SHA256SUMS"
