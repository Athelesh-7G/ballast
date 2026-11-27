#!/usr/bin/env bash
# scripts/run-qemu.sh: start the Ballast QNX target in THIS terminal (interactive console).
# Run by the user. Refuses unless the host network is ready (scripts/host-net-check.sh) and the
# generated snippet copy matches image/snippets/ (mkqnximage --run may rebuild from it).
# After "Startup complete", run scripts/pin-qemu.sh in another terminal (G4; timing is invalid until then).
set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SDP_ENV="${HOME}/qnx805/qnxsdp-env.sh"

[ "$#" -eq 0 ] || { echo "usage: $0   (no arguments)" >&2; exit 2; }

if ! "${REPO}/scripts/host-net-check.sh"; then
  echo "REFUSED: host network requirements missing (see above). Run: sudo ${REPO}/scripts/host-net-up.sh --apply" >&2
  exit 1
fi
if ! diff -r "${REPO}/image/snippets" "${REPO}/qnx-vm/local/snippets" > /dev/null 2>&1; then
  echo "REFUSED: qnx-vm/local/snippets/ differs from image/snippets/; run scripts/build-image.sh first." >&2
  exit 1
fi
if pgrep -f '^qemu-system-x86_64( |$)' > /dev/null 2>&1; then
  echo "REFUSED: a QEMU process is already running: $(pgrep -a -f '^qemu-system-x86_64( |$)' | cut -c1-80)" >&2
  exit 1
fi
[ -f "${SDP_ENV}" ] || { echo "MISSING: ${SDP_ENV}" >&2; exit 1; }

echo "Starting QEMU (exit: Ctrl+A then x). Then, in another terminal: ${REPO}/scripts/pin-qemu.sh"
set +u
# shellcheck disable=SC1090
source "${SDP_ENV}" > /dev/null
set -u
cd "${REPO}/qnx-vm"
exec mkqnximage --run
