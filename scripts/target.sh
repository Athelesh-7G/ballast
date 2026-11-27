#!/usr/bin/env bash
# scripts/target.sh: key-based access to the Ballast QNX target (A3; CLAUDE.md §6).
#
#   scripts/target.sh ssh <root|qnxuser> '<command>'
#   scripts/target.sh put <root|qnxuser> <local-file> <remote-path>    (host -> QNX)
#   scripts/target.sh [--force] get <root|qnxuser> <remote-path> <local-file>   (QNX -> host)
#
# The guest IP is resolved with `mkqnximage --getip` on every call (G5; never stored).
# Auth: ~/.ssh/ballast_qnx_ed25519 only, BatchMode=yes (never prompts), host key checked
# against mkqnximage's known-hosts file qnx-vm/local/ssh-ident (StrictHostKeyChecking=yes).
# Exit: 2 usage error; 3 QEMU not running; 4 IP not found; otherwise ssh/scp's own status.
set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
VM="${REPO}/qnx-vm"
SDP_ENV="${HOME}/qnx805/qnxsdp-env.sh"
KEY="${BALLAST_SSH_KEY:-${HOME}/.ssh/ballast_qnx_ed25519}"
KNOWN="${VM}/local/ssh-ident"

usage() {
  sed -n '4,6p' "$0" | sed 's/^# *//' >&2
  [ -n "${1:-}" ] && echo "error: $1" >&2
  exit 2
}

FORCE=0; args=()
for a in "$@"; do
  if [ "${a}" = "--force" ]; then FORCE=1; else args+=("${a}"); fi
done
[ "${#args[@]}" -ge 1 ] || usage "missing subcommand"
sub="${args[0]}"
case "${sub}" in
  ssh) [ "${#args[@]}" -eq 3 ] || usage "ssh takes exactly: <user> '<command>'" ;;
  put | get) [ "${#args[@]}" -eq 4 ] || usage "${sub} takes exactly: <user> <src> <dst>" ;;
  *) usage "unknown subcommand '${sub}'" ;;
esac
user="${args[1]}"
case "${user}" in root | qnxuser) ;; *) usage "unknown user '${user}' (root|qnxuser)" ;; esac
[ "${FORCE}" -eq 0 ] || [ "${sub}" = "get" ] || usage "--force only applies to get"
if [ "${sub}" = "put" ]; then
  [ -f "${args[2]}" ] || usage "local file '${args[2]}' does not exist or is not a regular file"
fi
if [ "${sub}" = "get" ] && [ -e "${args[3]}" ] && [ "${FORCE}" -eq 0 ]; then
  usage "local destination '${args[3]}' exists (use --force to overwrite)"
fi
[ "${sub}" = "ssh" ] && [ -z "${args[2]}" ] && usage "empty command"

# QEMU must be running.
qpid=""
[ -f "${VM}/output/qemu.pid" ] && qpid="$(tr -dc '0-9' < "${VM}/output/qemu.pid")"
if [ -z "${qpid}" ] || ! kill -0 "${qpid}" 2> /dev/null; then
  echo "error: QEMU is not running (no live pid in ${VM}/output/qemu.pid)" >&2
  exit 3
fi
for p in "${KEY}" "${KNOWN}" "${SDP_ENV}"; do [ -e "${p}" ] || { echo "error: missing ${p}" >&2; exit 1; }; done

ip="$(
  set +u
  # shellcheck disable=SC1090
  source "${SDP_ENV}" > /dev/null 2>&1
  cd "${VM}" && mkqnximage --getip 2> /dev/null
)" || true
if ! [[ "${ip}" =~ ^[0-9]+\.[0-9]+\.[0-9]+\.[0-9]+$ ]]; then
  echo "error: mkqnximage --getip did not return an IP (got: '${ip}')" >&2
  exit 4
fi

OPTS=(-i "${KEY}" -o IdentitiesOnly=yes -o BatchMode=yes -o StrictHostKeyChecking=yes
      -o "UserKnownHostsFile=${KNOWN}" -o ConnectTimeout=10 -o LogLevel=ERROR)
case "${sub}" in
  ssh) exec ssh "${OPTS[@]}" "${user}@${ip}" "${args[2]}" ;;
  put) exec scp -q "${OPTS[@]}" "${args[2]}" "${user}@${ip}:${args[3]}" ;;
  get) exec scp -q "${OPTS[@]}" "${user}@${ip}:${args[2]}" "${args[3]}" ;;
esac
