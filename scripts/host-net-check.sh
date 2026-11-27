#!/usr/bin/env bash
# scripts/host-net-check.sh: READ-ONLY check of the HOST network setup that
# mkqnximage's QEMU runner needs in its default mode (OPT_NETWORK unset -> nat,
# no virbr0 -> own br0). Changes nothing.
#
# Every requirement is taken from the SDP's own scripts (paths relative to
# ~/qnx805/host/common/mkqnximage/):
#   qemu/check-net:18-19   OPT_NETWORK defaults to nat
#   qemu/check-net:33-43   brctl must be in PATH (or /sbin/brctl)
#   qemu/check-net:50-69   qemu-bridge-helper found via `qemu --help`, owned by root, setuid
#   qemu/check-net:56      bridge.conf path read from the helper's strings
#   qemu/check-net:73-98   no virbr0 -> 'allow br0' in bridge.conf and br0 must exist
#   qemu/check-net:100     a dnsmasq process with 'interface=br0'
#   qemu/net.sh:70         br0 address 172.31.1.1/24, up
#   qemu/net.sh:76         dnsmasq --interface=br0 ... --dhcp-range=172.31.1.2,172.31.1.254
#   getip:28-42            arp and ping are needed by `mkqnximage --getip`
# qcmgrbr0 is the guest's container bridge inside QNX and is not a host concern.
#
# Exit 0 if every required item is OK, 1 otherwise.
set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OPTIONS="${REPO}/qnx-vm/local/options"
BR="br0"
BR_ADDR="172.31.1.1/24"
missing=0

ok()   { printf 'OK       %s\n' "$*"; }
miss() { printf 'MISSING  %s\n' "$*"; missing=$((missing + 1)); }
info() { printf 'INFO     %s\n' "$*"; }

echo "# host-net-check $(date -Iseconds)  (HOST side; read only)"

# Network mode (check-net:18-24)
opt_net=""
if [ -f "${OPTIONS}" ]; then
  opt_net="$(sed -n "s/^OPT_NETWORK='\{0,1\}\([^']*\)'\{0,1\}$/\1/p" "${OPTIONS}" | head -n1)"
fi
info "OPT_NETWORK in ${OPTIONS}: ${opt_net:-<unset> -> nat (check-net:18-19)}"
if [ -n "${opt_net}" ] && [ "${opt_net%%:*}" != "nat" ]; then
  miss "this script only covers nat mode; OPT_NETWORK=${opt_net}"
  exit 1
fi

# QEMU binary (check-net:26-30)
QEMU="$(command -v qemu-system-x86_64 || true)"
if [ -n "${QEMU}" ]; then ok "qemu-system-x86_64: ${QEMU}"; else miss "qemu-system-x86_64 not in PATH"; fi

# brctl (check-net:33-43)
BRCTL="$(command -v brctl || true)"
[ -z "${BRCTL}" ] && [ -x /sbin/brctl ] && BRCTL=/sbin/brctl
if [ -n "${BRCTL}" ]; then ok "brctl: ${BRCTL}"; else miss "brctl not found (package bridge-utils)"; fi

# Bridge helper and bridge.conf (check-net:50-69)
HELPER=""; CONF=""
if [ -n "${QEMU}" ]; then
  HELPER="$("${QEMU}" --help 2>/dev/null | grep qemu-bridge-helper | head -n 1 | sed 's/.*default=\([^)]*\)).*/\1/' || true)"
fi
if [ -n "${HELPER}" ] && [ -e "${HELPER}" ]; then
  ok "qemu-bridge-helper: ${HELPER}"
  if [ "$(stat -c %u "${HELPER}")" = "0" ]; then ok "helper owned by root"; else miss "helper not owned by root"; fi
  if [ -u "${HELPER}" ]; then ok "helper is setuid"; else miss "helper not setuid"; fi
  CONF="$(strings "${HELPER}" | grep /bridge.conf | head -n1 || true)"
else
  miss "qemu-bridge-helper not found"
fi

# virbr0 present? (check-net:73) If so, mkqnximage uses it instead of br0.
brshow=""
[ -n "${BRCTL}" ] && brshow="$("${BRCTL}" show 2>/dev/null || true)"
if grep -q '^virbr0' <<< "${brshow}"; then
  info "virbr0 exists: mkqnximage will use virbr0, not br0 (check-net:73-83)"
  BR="virbr0"
else
  info "virbr0 absent: mkqnximage will use br0 (check-net:84-98)"
fi

if [ -n "${CONF}" ]; then
  if [ -r "${CONF}" ]; then
    if grep -qs "^allow ${BR}" "${CONF}"; then ok "${CONF} has 'allow ${BR}'"; else miss "${CONF} lacks 'allow ${BR}'"; fi
  else
    miss "${CONF} absent or unreadable"
  fi
else
  miss "bridge.conf path could not be read from the helper"
fi

if [ "${BR}" = "br0" ]; then
  # br0 exists (check-net:93)
  if grep -q '^br0' <<< "${brshow}"; then
    ok "br0 exists"
    link="$(ip -br link show br0 2>&1 || true)"
    info "ip -br link show br0: ${link}"
    # Admin state: an empty bridge reports operstate DOWN/NO-CARRIER until QEMU's tap joins.
    if ip link show br0 2>/dev/null | head -n1 | grep -q '[<,]UP[,>]'; then ok "br0 administratively UP"; else miss "br0 not administratively UP (net.sh:70)"; fi
    addrs="$(ip -4 -br addr show br0 2>/dev/null || true)"
    if grep -qw "${BR_ADDR}" <<< "${addrs}"; then ok "br0 has ${BR_ADDR} (net.sh:70)"; else miss "br0 lacks ${BR_ADDR} (net.sh:70); has: ${addrs:-none}"; fi
  else
    miss "br0 does not exist (check-net:93-98)"
  fi
  # dnsmasq on br0 (check-net:100, same test)
  procs="$(ps -elf || true)"
  if grep dnsmasq <<< "${procs}" | grep -q 'interface=br0'; then
    ok "dnsmasq running with interface=br0 (check-net:100)"
    grep dnsmasq <<< "${procs}" | grep 'interface=br0' | grep -v grep | sed 's/^/         /' || true
  else
    miss "no dnsmasq with interface=br0 (check-net:100; started by net.sh:76)"
  fi
fi

# getip dependencies (getip:28-42)
if command -v arp > /dev/null 2>&1 || [ -x /usr/sbin/arp ]; then ok "arp present (getip)"; else miss "arp missing (getip:28-35; package net-tools)"; fi
if command -v ping > /dev/null 2>&1; then ok "ping present (getip)"; else miss "ping missing (getip:38-42)"; fi

# Informational only: things that could interfere.
info "host bridges: $(ip -br link show type bridge 2>/dev/null | awk '{print $1 "(" $2 ")"}' | tr '\n' ' ')"
other="$(ip -4 -br addr 2>/dev/null | grep -v '^br0 ' | grep '172\.31\.1\.' || true)"
if [ -n "${other}" ]; then info "WARNING: 172.31.1.0/24 address on another interface: ${other}"; else info "172.31.1.0/24 not used by any other interface"; fi
info "dnsmasq system service: $(systemctl is-active dnsmasq 2>/dev/null || true)"

echo "# result: ${missing} missing"
[ "${missing}" -eq 0 ]
