#!/usr/bin/env bash
# scripts/env-check.sh: READ-ONLY host environment report for Ballast.
#
# Never starts or stops QEMU, builds anything, or changes the power profile,
# CPU affinity or network. It only reads files and runs query commands.
# Usage: scripts/env-check.sh > results/logs/env-check-$(date +%F).txt
set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SDP_ENV="${HOME}/qnx805/qnxsdp-env.sh"

# Locate the mkqnximage target dir: plan path first, then the gate dir.
QNX_VM="unknown"
for cand in "${REPO}/qnx-vm" "${REPO}/ballast-feasibility-gate/qnx-vm"; do
  if [ -d "${cand}" ]; then QNX_VM="${cand}"; break; fi
done

hdr() { printf '\n===== %s =====\n' "$1"; }
kv()  { printf '%-34s %s\n' "$1:" "$2"; }
run() { printf '$ %s\n' "$*"; "$@" 2>&1 || printf '(exit %s)\n' "$?"; }

# Expand a kernel CPU list such as "0-7,9" into space-separated numbers.
expand_cpulist() {
  local list="$1" part a b out=""
  IFS=',' read -ra parts <<< "${list}"
  for part in "${parts[@]}"; do
    if [[ "${part}" == *-* ]]; then
      a="${part%-*}"; b="${part#*-}"
      for ((i = a; i <= b; i++)); do out+="${i} "; done
    elif [ -n "${part}" ]; then
      out+="${part} "
    fi
  done
  printf '%s' "${out}"
}

hdr "0. Run metadata"
kv "date" "$(date -Iseconds)"
kv "kernel" "$(uname -srm)"
kv "repo" "${REPO}"
kv "repo git HEAD" "$(git -C "${REPO}" rev-parse --short HEAD 2>/dev/null || echo 'no commits yet')"
kv "mkqnximage target dir" "${QNX_VM}"
kv "CPU model" "$(lscpu | sed -n 's/^Model name:[[:space:]]*//p' | head -n1)"

hdr "1. QNX SDP"
if [ -f "${SDP_ENV}" ]; then
  kv "qnxsdp-env.sh" "present (${SDP_ENV})"
  # Subshell: the environment never leaks into this script or the user's shell.
  (
    set +u
    # shellcheck disable=SC1090
    source "${SDP_ENV}" > /dev/null 2>&1 || true
    kv "QNX_HOST" "${QNX_HOST:-<unset>}"
    kv "QNX_TARGET" "${QNX_TARGET:-<unset>}"
    for tool in qcc mkqnximage ntox86_64-objdump; do
      p="$(command -v "${tool}" 2>/dev/null || true)"
      if [ -n "${p}" ]; then kv "${tool}" "$(readlink -f "${p}")"; else kv "${tool}" "NOT FOUND"; fi
    done
  )
else
  kv "qnxsdp-env.sh" "MISSING (${SDP_ENV})"
fi

hdr "2. Docker"
if command -v docker > /dev/null 2>&1; then
  kv "docker --version" "$(docker --version 2>&1)"
  if docker buildx version > /dev/null 2>&1; then
    kv "docker buildx" "available: $(docker buildx version 2>&1 | head -n1)"
  else
    kv "docker buildx" "ABSENT ($(docker buildx version 2>&1 | head -n1))"
  fi
else
  kv "docker" "NOT FOUND"
fi

hdr "3. KVM"
if [ -e /dev/kvm ]; then
  kv "/dev/kvm" "present"
  kv "permissions" "$(stat -c '%A %U:%G' /dev/kvm)"
  if [ -r /dev/kvm ] && [ -w /dev/kvm ]; then kv "rw for $(id -un)" "yes"; else kv "rw for $(id -un)" "no"; fi
else
  kv "/dev/kvm" "ABSENT"
fi
kv "qemu-system-x86_64" "$(qemu-system-x86_64 --version 2>/dev/null | head -n1 || echo 'NOT FOUND')"

hdr "4. HOST network interface used by mkqnximage QEMU"
echo "(HOST side only. qcmgrbr0 is the guest's container bridge inside QNX and is not checked here.)"
HOST_INTF="unknown"
HOST_INTF_SOURCE="could not be determined"
QEMU_PID=""
PIDFILE="${QNX_VM}/output/qemu.pid"
if [ -f "${PIDFILE}" ]; then
  QEMU_PID="$(tr -dc '0-9' < "${PIDFILE}")"
  if [ -n "${QEMU_PID}" ] && ! kill -0 "${QEMU_PID}" 2> /dev/null; then QEMU_PID=""; fi
fi
if [ -n "${QEMU_PID}" ] && [ -r "/proc/${QEMU_PID}/cmdline" ]; then
  br="$(tr '\0' '\n' < "/proc/${QEMU_PID}/cmdline" | sed -n 's/.*bridge,br=\([^,]*\).*/\1/p' | head -n1)"
  if [ -n "${br}" ]; then
    HOST_INTF="${br}"; HOST_INTF_SOURCE="observed: live QEMU command line (pid ${QEMU_PID})"
  fi
fi
if [ "${HOST_INTF}" = "unknown" ] && [ "${QNX_VM}" != "unknown" ]; then
  RUNIMAGE=""
  [ -f "${SDP_ENV}" ] && RUNIMAGE="$(dirname "${SDP_ENV}")/host/common/mkqnximage/qemu/runimage"
  opt_net=""
  for f in "${QNX_VM}/local/options" "${QNX_VM}/output/options"; do
    [ -f "${f}" ] && v="$(sed -n "s/^OPT_NETWORK='\{0,1\}\([^']*\)'\{0,1\}$/\1/p" "${f}" | head -n1)" && [ -n "${v}" ] && opt_net="${v}"
  done
  kv "OPT_NETWORK in options files" "${opt_net:-<not set>}"
  if [ -n "${RUNIMAGE}" ] && [ -f "${RUNIMAGE}" ]; then
    echo "runimage selection logic (${RUNIMAGE}):"
    grep -n 'OPT_NETWORK=nat\|NET_TYPE}" = \|INTF=\|brctl show' "${RUNIMAGE}" | head -n 8 | sed 's/^/    /'
    net_type="${opt_net:-nat}"; net_type="${net_type%%:*}"
    if [ "${net_type}" = "nat" ]; then
      if command -v brctl > /dev/null 2>&1; then
        kv "brctl" "$(command -v brctl)"
        if brctl show 2> /dev/null | grep -q '^virbr0'; then HOST_INTF="virbr0"; else HOST_INTF="br0"; fi
      else
        kv "brctl" "NOT FOUND (runimage's 'brctl show | grep ^virbr0' then fails, so it selects br0)"
        HOST_INTF="br0"
      fi
      HOST_INTF_SOURCE="derived: OPT_NETWORK=${opt_net:-<unset, runimage default nat>} + runimage logic + host bridge state (QEMU not running; not observed)"
    elif [ "${net_type}" = "bridge" ]; then
      HOST_INTF="${opt_net#*:}"; [ "${HOST_INTF}" = "${opt_net}" ] && HOST_INTF="br1"
      HOST_INTF_SOURCE="derived: OPT_NETWORK=${opt_net} (QEMU not running; not observed)"
    fi
  fi
fi
kv "HOST interface" "${HOST_INTF}"
kv "determined by" "${HOST_INTF_SOURCE}"
echo "Host bridges present:"
ip -br link show type bridge 2>&1 | sed 's/^/    /' || true
if [ "${HOST_INTF}" != "unknown" ]; then
  run ip -br link show "${HOST_INTF}"
  run ip -br addr show "${HOST_INTF}"
fi
if [ -r /etc/qemu/bridge.conf ]; then
  echo "/etc/qemu/bridge.conf allow lines:"; grep '^allow' /etc/qemu/bridge.conf | sed 's/^/    /' || echo "    (none)"
else
  kv "/etc/qemu/bridge.conf" "not readable or absent"
fi

hdr "5. CPU layout and core type"
run lscpu -e
P_LIST=""; E_LIST=""
[ -r /sys/devices/cpu_core/cpus ] && P_LIST="$(cat /sys/devices/cpu_core/cpus)"
[ -r /sys/devices/cpu_atom/cpus ] && E_LIST="$(cat /sys/devices/cpu_atom/cpus)"
kv "/sys/devices/cpu_core/cpus (P)" "${P_LIST:-<absent>}"
kv "/sys/devices/cpu_atom/cpus (E)" "${E_LIST:-<absent>}"
P_SET=" $(expand_cpulist "${P_LIST}")"; E_SET=" $(expand_cpulist "${E_LIST}")"
printf '%-4s %-4s %-7s %-10s %-10s %-12s %-8s %s\n' cpu pkg core_id siblings core_type max_khz class evidence
for d in /sys/devices/system/cpu/cpu[0-9]*; do
  n="${d##*cpu}"
  t="${d}/topology"
  pkg="$(cat "${t}/physical_package_id" 2>/dev/null || echo '?')"
  cid="$(cat "${t}/core_id" 2>/dev/null || echo '?')"
  sib="$(cat "${t}/thread_siblings_list" 2>/dev/null || echo '?')"
  ctype="$(cat "${t}/core_type" 2>/dev/null || echo '-')"
  fmax="$(cat "${d}/cpufreq/cpuinfo_max_freq" 2>/dev/null || echo '?')"
  class="unknown"; ev="no P/E evidence"
  if [[ "${P_SET} " == *" ${n} "* ]]; then class="P-core"; ev="in cpu_core/cpus"
  elif [[ "${E_SET} " == *" ${n} "* ]]; then class="E-core"; ev="in cpu_atom/cpus"
  elif [ "${ctype}" != "-" ]; then class="${ctype}"; ev="topology/core_type"; fi
  printf '%-4s %-4s %-7s %-10s %-10s %-12s %-8s %s\n' "${n}" "${pkg}" "${cid}" "${sib}" "${ctype}" "${fmax}" "${class}" "${ev}"
done | sort -n
echo "Distinct physical cores for logical CPUs 0,2,4,6 (key = package:core_id, plus sibling list):"
keys=""
for n in 0 2 4 6; do
  t="/sys/devices/system/cpu/cpu${n}/topology"
  k="$(cat "${t}/physical_package_id" 2>/dev/null || echo '?'):$(cat "${t}/core_id" 2>/dev/null || echo '?')"
  printf '    cpu%s -> %s siblings=%s\n' "${n}" "${k}" "$(cat "${t}/thread_siblings_list" 2>/dev/null || echo '?')"
  keys+="${k}"$'\n'
done
nuniq="$(printf '%s' "${keys}" | sort -u | grep -c . || true)"
if [ "${nuniq}" = "4" ] && [[ "${keys}" != *"?"* ]]; then
  kv "0,2,4,6 on distinct cores" "YES (4 distinct package:core_id keys)"
else
  kv "0,2,4,6 on distinct cores" "NO or undetermined (${nuniq} distinct keys)"
fi

hdr "6. Power profile (read only)"
if command -v powerprofilesctl > /dev/null 2>&1; then
  kv "powerprofilesctl" "$(command -v powerprofilesctl)"
  kv "current profile" "$(powerprofilesctl get 2>&1)"
else
  kv "powerprofilesctl" "NOT FOUND"
fi

hdr "7. Disk"
run df -h /
if [ "${QNX_VM}" != "unknown" ] && [ -d "${QNX_VM}/output" ]; then
  kv "qnx-vm/output size" "$(du -sh "${QNX_VM}/output" 2>/dev/null | cut -f1) (${QNX_VM}/output)"
else
  kv "qnx-vm/output size" "no output dir"
fi

hdr "8. QEMU"
if [ -n "${QEMU_PID}" ]; then
  kv "running" "yes (pid ${QEMU_PID} from ${PIDFILE})"
  run taskset -a -p "${QEMU_PID}"
else
  if [ -f "${PIDFILE}" ]; then kv "running" "no (stale pidfile ${PIDFILE})"; else kv "running" "no (no pidfile at ${PIDFILE})"; fi
fi
others="$(pgrep -a qemu-system 2>/dev/null || true)"
kv "other qemu-system processes" "${others:-none}"

hdr "end"
