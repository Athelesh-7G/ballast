#!/usr/bin/env bash
# scripts/host-net-up.sh: create exactly the HOST network setup that mkqnximage's
# QEMU runner needs in its default mode (nat, no virbr0 -> br0), and nothing more.
#
# Default: DRY RUN, prints the commands it would run. With --apply it runs them;
# --apply needs root (run it yourself with sudo). Idempotent: each step runs only
# if its check fails. Not persistent: br0 and dnsmasq are gone after a reboot.
# Touches only br0, the bridge helper's ownership/mode, one 'allow br0' line in
# bridge.conf, and one dnsmasq process bound to br0. Never touches docker0 or any
# other interface.
#
# Each step mirrors ~/qnx805/host/common/mkqnximage/qemu/net.sh (the SDP's own setup):
#   net.sh:21-28  helper owned by root and setuid
#   net.sh:50-55  'allow br0' in bridge.conf
#   net.sh:57-67  create br0 if absent
#   net.sh:70     br0 172.31.1.1/24 up
#   net.sh:73-77  dnsmasq on br0 with --dhcp-range=172.31.1.2,172.31.1.254
# net.sh:35-39 also appends 'allow virbr0'; that is only needed when virbr0 exists
# (check-net:77), so it is not done here.
set -euo pipefail

APPLY=0
case "${1:-}" in
  --apply) APPLY=1 ;;
  "" | --dry-run) APPLY=0 ;;
  *) echo "usage: $0 [--dry-run|--apply]" >&2; exit 2 ;;
esac

BR="br0"
BR_ADDR="172.31.1.1/24"
DNSMASQ_ARGS=(--interface=br0 --bind-interfaces --except-interface=lo0 --dhcp-range=172.31.1.2,172.31.1.254)

if [ "${APPLY}" -eq 1 ] && [ "${EUID}" -ne 0 ]; then
  echo "--apply must run as root: sudo $0 --apply" >&2
  exit 1
fi

step() {
  if [ "${APPLY}" -eq 1 ]; then printf '+ %s\n' "$*"; "$@"; else printf 'would run: %s\n' "$*"; fi
}
skip() { printf 'ok, skip:  %s\n' "$*"; }

echo "# host-net-up $(date -Iseconds) mode=$([ "${APPLY}" -eq 1 ] && echo APPLY || echo DRY-RUN)"

QEMU="$(command -v qemu-system-x86_64 || true)"
BRCTL="$(command -v brctl || true)"; [ -z "${BRCTL}" ] && [ -x /sbin/brctl ] && BRCTL=/sbin/brctl
DNSMASQ="$(command -v dnsmasq || true)"; [ -z "${DNSMASQ}" ] && [ -x /usr/sbin/dnsmasq ] && DNSMASQ=/usr/sbin/dnsmasq
for t in QEMU BRCTL DNSMASQ; do
  if [ -z "${!t}" ]; then echo "required tool missing: ${t} (install it; this script does not install packages)" >&2; exit 1; fi
done
HELPER="$("${QEMU}" --help 2>/dev/null | grep qemu-bridge-helper | head -n 1 | sed 's/.*default=\([^)]*\)).*/\1/' || true)"
if [ -z "${HELPER}" ] || [ ! -e "${HELPER}" ]; then echo "qemu-bridge-helper not found" >&2; exit 1; fi
CONF="$(strings "${HELPER}" | grep /bridge.conf | head -n1 || true)"
if [ -z "${CONF}" ]; then echo "cannot read bridge.conf path from ${HELPER}" >&2; exit 1; fi

brshow="$("${BRCTL}" show 2>/dev/null || true)"
if grep -q '^virbr0' <<< "${brshow}"; then
  echo "virbr0 exists: mkqnximage uses virbr0, so br0 is not needed. Nothing to do."
  exit 0
fi

# Safety: refuse if 172.31.1.0/24 is already on another interface.
other="$(ip -4 -br addr 2>/dev/null | grep -v '^br0 ' | grep '172\.31\.1\.' || true)"
if [ -n "${other}" ]; then echo "refusing: 172.31.1.0/24 already in use: ${other}" >&2; exit 1; fi

# 1. Helper ownership and setuid (net.sh:21-28)
if [ "$(stat -c %u "${HELPER}")" != "0" ]; then step chown 0 "${HELPER}"; else skip "${HELPER} owned by root"; fi
if [ ! -u "${HELPER}" ]; then step chmod u+s "${HELPER}"; else skip "${HELPER} is setuid"; fi

# 2. bridge.conf allows br0 (net.sh:50-55)
if grep -qs '^allow br0' "${CONF}"; then
  skip "${CONF} has 'allow br0'"
else
  step mkdir -p "$(dirname "${CONF}")"
  if [ "${APPLY}" -eq 1 ]; then printf '+ append "allow br0" to %s\n' "${CONF}"; (umask 0022; echo "allow br0" >> "${CONF}"); else printf 'would run: echo "allow br0" >> %s\n' "${CONF}"; fi
fi

# 3. br0 exists (net.sh:57-67)
if grep -q '^br0' <<< "${brshow}"; then skip "br0 exists"; else step "${BRCTL}" addbr "${BR}"; fi

# 4. br0 address and up (net.sh:70: 'ifconfig br0 172.31.1.1/24 up'; iproute2 equivalent, idempotent)
if ip -4 -br addr show "${BR}" 2>/dev/null | grep -qw "${BR_ADDR}"; then skip "${BR} has ${BR_ADDR}"; else step ip addr replace "${BR_ADDR}" dev "${BR}"; fi
if ip link show "${BR}" 2>/dev/null | head -n1 | grep -q '[<,]UP[,>]'; then skip "${BR} is up"; else step ip link set "${BR}" up; fi

# 5. dnsmasq for DHCP on br0 (net.sh:73-77, same arguments; daemonizes, not persistent)
procs="$(ps -elf || true)"
if grep dnsmasq <<< "${procs}" | grep -q 'interface=br0'; then
  skip "dnsmasq already running on br0"
else
  step "${DNSMASQ}" "${DNSMASQ_ARGS[@]}"
fi

echo "# done. Verify with: $(dirname "$0")/host-net-check.sh"
