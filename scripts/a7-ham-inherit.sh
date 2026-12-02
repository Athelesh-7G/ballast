#!/usr/bin/env bash
# scripts/a7-ham-inherit.sh: A7 S4 (closes R-A4-1): do processes started by HAM inherit ham's CPU-0
# runmask and inherit mask, for the first victim and for the restarted ones?
#
#   scripts/a7-ham-inherit.sh
#
# Uses the uploaded /data/var/ballast_probe/ham_probe (A7 build: the victim logs its own runmask and
# inherit mask twice with the get-only ThreadCtl _NTO_TCTL_RUNMASK_GET_AND_SET_INHERIT, and its ppid).
# Runs `ham_probe run --n 3` once (HAM starts the first victim and restarts each killed one). While it
# runs, a SEPARATE ssh session polls the victim log and records `pidin -p <pid> rmasks` and
# `pidin -p <pid> family` for every victim it can catch alive (victims live about 1 ms between kills, so
# the cross-check is "where possible"). Also records ham's own masks. Post-checks: the entity is gone,
# no victim is running; the victim log is removed. Informal E-Q facts, not R4.
set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
source "${REPO}/scripts/lib/log.sh"
ORIG_ARGS=("$@")
T="${REPO}/scripts/target.sh"
D=/data/var/ballast_probe
HP="${D}/ham_probe"
VLOG="${D}/a7_victim.log"
PLOG="${D}/a7_poll.txt"
ENT=ballast_a7_ham
LOG="${REPO}/results/logs/a7-ham-inherit-$(date +%Y%m%d-%H%M%S).txt"
log_init "${LOG}" "$0" "${ORIG_ARGS[@]+"${ORIG_ARGS[@]}"}"
q() { "${T}" ssh root "$@"; }

cleanup() {
  local rc=$?
  log_protect_cleanup; set +e
  echo "-- cleanup"
  q "${HP} cleanup --entity ${ENT} --log ${VLOG} 2>&1 | tail -2" || true
  q "cat /proc/ham/.info | grep -a -E 'Num Entities'; pidin ar | grep -v grep | grep -a 'ham_probe victim' || echo 'no victim running'; rm -f ${VLOG} ${PLOG}; ls ${D}"
  echo "a7-ham-inherit exit=${rc} (log ${LOG#"${REPO}"/})"
  exit "${rc}"
}
trap cleanup EXIT
log_on_signal

echo "# a7-ham-inherit boot $(q 'cat /dev/shmem/ballast_boot_id')"
q "[ -x ${HP} ]" || { echo "FAIL: ${HP} missing"; exit 1; }
echo "## ham before"; q "cat /proc/ham/.info | grep -a -E 'Ham Pid|Guardian Pid|Num Entities'; pidin -p ham rmasks | head -12"
q "rm -f ${VLOG} ${PLOG}"
# separate ssh session: poll for victims and inspect each one it can catch
q "i=0; seen=''; while [ \$i -lt 120 ]; do if [ -f ${VLOG} ]; then for p in \$(awk '{print \$1}' ${VLOG}); do case \" \$seen \" in *\" \$p \"*) ;; *) seen=\"\$seen \$p\"; { echo \"== victim \$p\"; pidin -p \$p rmasks 2>&1; pidin -p \$p family 2>&1; } >> ${PLOG};; esac; done; fi; sleep 0.05; i=\$((i+1)); done" &
POLL=$!
sleep 0.5
echo "## ham_probe run --n 3"
q "${HP} run --entity ${ENT} --cmd '${HP} victim --log ${VLOG}' --log ${VLOG} --n 3; echo ham_probe-exit=\$?"
wait "${POLL}" || true
echo "## victim log (pid boot_id ts rc runmask inherit, read twice, ppid)"
q "cat ${VLOG}"
echo "## separate-session pidin of victims (caught alive or not)"
q "cat ${PLOG} 2>/dev/null || echo 'poller recorded nothing'"
exit 0
