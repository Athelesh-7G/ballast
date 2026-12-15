#!/usr/bin/env bash
# scripts/proof-card.sh: one screen (<= 40 lines, <= 100 columns) of evidence that Ballast runs on QNX, for the demo
# video (PROMPT 29, T3). Read-only; every target fact comes through scripts/target.sh (one ssh call as root).
#   scripts/proof-card.sh
# Shows: uname -a and the OS release string, the boot id, qcmctl container list, the Ballast supervisor, vehicle and
# candidate processes (thread, priority+policy, last CPU; pidin), the supervisor's runmask (pidin rmasks), the
# abilities call the supervisor logged at startup, and the tail of the last run's journal records (as the core emitted
# them into the run trace; the journal file on /data itself is binary). Processes appear only while a run is active.
# PROMPT 30: `ls /dev/ballast` and `ballastctl status` (the supervisor's read-only resource manager; present only while
# a supervisor started with --resmgr runs, e.g. scripts/dlive-run.sh ... --reader).
set -uo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "${REPO}"
OUT="$(timeout 40 scripts/target.sh ssh root '
echo "== QNX target ($(date -u +%Y-%m-%dT%H:%M:%SZ) UTC)"
uname -a
echo "release $(uname -r)  machine $(uname -m)  boot_id $(cat /dev/shmem/ballast_boot_id 2>/dev/null)"
echo "== qcmctl container list"
qcmctl container list 2>&1 | head -5
echo "== processes (pidin: pid tid name prio+policy last-cpu)"
pidin -F "%a %b %N %p %l" 2>/dev/null | awk "NR==1 || /ballastd|lka_steer|actuator_gw|vehicle_plant|mirror_ctl|telematics/ || (\$3==\"ham\" && \$2==1)" | head -12
P=$(pidin -f an 2>/dev/null | awk "\$2 ~ /ballastd\$/ {print \$1}" | head -1)
if [ -n "$P" ]; then pidin -p "$P" rmasks 2>/dev/null | sed -n "2,4p" | tr -s "\t " " " | paste -sd" " -
else echo "(ballastd not running now: start scripts/demo-live.sh to see it)"; fi
L=$(ls -t /tmp/ballast_dlive/dl-*.ballastd.log 2>/dev/null | head -1)
echo "== supervisor startup (last run log: ${L##*/})"
[ -n "$L" ] && grep -m2 -E "ev=(PLACEMENT|ABILITIES)" "$L" | sed "s/^t_us=[0-9]* mono_us=[0-9]* //"
T=${L%.ballastd.log}.trace
echo "== journal records of the last run (tail; route_switch/remove_previous are SIMULATED)"
[ -f "$T" ] && grep -E "^AC [0-9]+ [0-9]+ J rec=" "$T" | grep -v -E "type=NOTE name=(mode_stale|stale_sample)" | tail -5 | sed "s/^AC [0-9]* [0-9]* J //"
echo "== /dev/ballast (resource manager in the supervisor, read-only; only while ballastd --resmgr runs)"
if ls /dev/ballast > /dev/null 2>&1; then ls /dev/ballast | paste -sd" " -
  /tmp/ballast_dlive/ballastctl status 2>&1 | tr "," "\n" | grep -E "\"(run_id|state|last_decision|name|reason|container_id|runmask)\"" | paste -d" " - - -
else echo "(absent now: no supervisor with --resmgr running)"; fi
' 2>&1)"
rc=$?
printf '%s\n' "${OUT}" | cut -c1-100 | head -38
echo "Ballast proof card | QNX 8.0.5 SDP image in QEMU x86_64 (emulated, not vehicle HW) | ssh rc=${rc}"
