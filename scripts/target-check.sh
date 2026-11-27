#!/usr/bin/env bash
# scripts/target-check.sh: READ-ONLY health check of the Ballast QNX target, run after every boot.
#
#   scripts/target-check.sh
#
# One ssh session (scripts/target.sh, root, key-only) collects raw facts; this script judges them:
#   sshd       effective sshd -T: permitrootlogin is not "yes"; passwordauthentication is "no"
#   ham        /proc/ham/.info names a live Ham Pid and a live Guardian Pid (both shown by pidin)
#   boot_id    /dev/shmem/ballast_boot_id exists, mode 0444, exactly 33 bytes: 32 lowercase hex + "\n"
#   qcmgr      a /system/bin/qcmgr process is running
# Nothing on the target is changed. Exit 0 only if every item is PASS. Bounded: target.sh refuses
# at once when QEMU is down, ssh uses ConnectTimeout=10, and the whole call is capped by `timeout`.
set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
LIMIT=90
[ "$#" -eq 0 ] || { echo "usage: $0   (no arguments)" >&2; exit 2; }

REMOTE='
echo "@SSHD"; /system/bin/sshd -T -f /system/etc/ssh/sshd_config 2>&1 | grep -E "^(permitrootlogin|passwordauthentication) "
echo "@HAMINFO"; cat /proc/ham/.info 2>&1
echo "@PIDIN"; pidin ar 2>&1
echo "@BOOTID_LS"; ls -l /dev/shmem/ballast_boot_id 2>&1
echo "@BOOTID_HEX"; od -An -tx1 -v /dev/shmem/ballast_boot_id 2>&1
echo "@END"'

fails=0
pass() { printf 'PASS  %-8s %s\n' "$1" "$2"; }
fail() { printf 'FAIL  %-8s %s\n' "$1" "$2"; fails=$((fails + 1)); }

echo "# target-check $(date -Iseconds)"
set +e
raw="$(timeout "${LIMIT}" "${REPO}/scripts/target.sh" ssh root "${REMOTE}" 2>&1)"
rc=$?
set -e
if [ "${rc}" -ne 0 ] || ! grep -q '^@END$' <<< "${raw}"; then
  for item in sshd ham boot_id qcmgr; do fail "${item}" "target not reachable (target.sh exit ${rc}: $(head -n 1 <<< "${raw}"))"; done
  echo "RESULT: ${fails} FAIL"
  exit 1
fi
section() { awk -v s="@$1" '$0 == s {on = 1; next} /^@/ {on = 0} on' <<< "${raw}"; }

# sshd
sshd="$(section SSHD)"
prl="$(awk '$1 == "permitrootlogin" {print $2}' <<< "${sshd}")"
pwa="$(awk '$1 == "passwordauthentication" {print $2}' <<< "${sshd}")"
if [ -n "${prl}" ] && [ "${prl}" != "yes" ] && [ "${pwa}" = "no" ]; then
  pass sshd "permitrootlogin=${prl} passwordauthentication=${pwa}"
else
  fail sshd "permitrootlogin=${prl:-?} passwordauthentication=${pwa:-?}"
fi

# ham + Guardian
info="$(section HAMINFO)"
pidin="$(section PIDIN)"
hp="$(sed -n 's/^Ham Pid *: *\([0-9][0-9]*\).*/\1/p' <<< "${info}" | head -n1)"
gp="$(sed -n 's/^Guardian Pid *: *\([0-9][0-9]*\).*/\1/p' <<< "${info}" | head -n1)"
alive() { awk -v p="$1" '$1 == p {found = 1} END {exit !found}' <<< "${pidin}"; }
if [ -n "${hp}" ] && [ -n "${gp}" ] && alive "${hp}" && alive "${gp}"; then
  pass ham "Ham Pid ${hp} ($(awk -v p="${hp}" '$1 == p {print $2}' <<< "${pidin}")), Guardian Pid ${gp} ($(awk -v p="${gp}" '$1 == p {print $2}' <<< "${pidin}"))"
else
  fail ham "Ham Pid '${hp:-none}' Guardian Pid '${gp:-none}' (/proc/ham/.info: $(head -n 1 <<< "${info}"))"
fi

# boot ID
ls_line="$(section BOOTID_LS)"
hexdump="$(section BOOTID_HEX | tr -s ' \n' ' ' | sed 's/^ //; s/ $//')"
read -r -a bytes <<< "${hexdump}"
why=""
case "${ls_line}" in -r--r--r--*) ;; *) why="mode/type not -r--r--r--: '${ls_line}'" ;; esac
if [ -z "${why}" ] && [ "${#bytes[@]}" -ne 33 ]; then why="size ${#bytes[@]} bytes, want 33"; fi
if [ -z "${why}" ] && [ "${bytes[32]}" != "0a" ]; then why="last byte ${bytes[32]}, want 0a"; fi
if [ -z "${why}" ]; then
  allzero=1
  for ((i = 0; i < 32; i++)); do
    b="${bytes[i]}"
    case "${b}" in 3[0-9] | 6[1-6]) ;; *) why="byte $((i + 1)) is 0x${b}, not lowercase hex"; break ;; esac
    [ "${b}" = "30" ] || allzero=0
  done
  [ -z "${why}" ] && [ "${allzero}" -eq 1 ] && why="all-zero ID"
fi
if [ -z "${why}" ]; then
  id="$(printf '%s' "${bytes[@]:0:32}" | sed 's/../\\x&/g')"
  pass boot_id "$(printf '%b' "${id}") (mode 0444, 33 bytes)"
else
  fail boot_id "${why}"
fi

# qcmgr
if awk '$2 == "/system/bin/qcmgr" {found = 1} END {exit !found}' <<< "${pidin}"; then
  pass qcmgr "pid $(awk '$2 == "/system/bin/qcmgr" {print $1; exit}' <<< "${pidin}")"
else
  fail qcmgr "no /system/bin/qcmgr in pidin ar"
fi

echo "RESULT: $((4 - fails)) PASS, ${fails} FAIL"
[ "${fails}" -eq 0 ]
