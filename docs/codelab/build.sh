#!/usr/bin/env bash
# build.sh: cross-compile the codelab programs for QNX 8.0 x86_64 with the SDP 8.0.5 qcc.
#   ./build.sh            -> build/victim, build/spinner, build/contain (static binaries)
# Needs the SDP environment: set QNX_SDP_ENV, or it uses ~/qnx805/qnxsdp-env.sh.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"
SDP_ENV="${QNX_SDP_ENV:-${HOME}/qnx805/qnxsdp-env.sh}"
if ! command -v qcc > /dev/null; then
  [ -f "${SDP_ENV}" ] || { echo "error: qcc not on PATH and no ${SDP_ENV}" >&2; exit 1; }
  set +u
  # shellcheck disable=SC1090
  source "${SDP_ENV}" > /dev/null
  set -u
fi
mkdir -p build
CC=(qcc -V gcc_ntox86_64 -std=gnu11 -O2 -Wall -Wextra -Werror -static)
"${CC[@]}" -o build/victim src/victim.c src/status_rm.c
"${CC[@]}" -o build/spinner src/spinner.c
"${CC[@]}" -o build/contain src/contain.c
ls -l build/victim build/spinner build/contain
