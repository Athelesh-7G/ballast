#!/bin/sh
# Target-side A8c/A8d/A8e wake diagnostics (copied to /tmp/ballast_a8c/ and run as root by scripts/run-wake.sh; QNX sh).
#   a8c-wake.sh probe RUN CPU PRIO DUR PERIOD LEAD CAP [HOTCPU HOTPRIO HOTMAX]
#        wakeprobe on CPU; with HOT*: spinhot on HOTCPU at FIFO HOTPRIO (self-stops after HOTMAX s) during it
#   a8c-wake.sh check     diag/harness processes and /dev/shmem diag files
#   a8c-wake.sh clean     list, then kill leftover wakeprobe/spinhot processes
# Every process is waited for (or stopped and waited for); exit statuses and openssl sha256 of outputs are printed.
D=/tmp/ballast_a8c
NAMES='wakeprobe|spinhot|hiccup|calprobe|lka_steer|actuator_gw|vehicle_plant|vmode'
leftovers() { pidin -f an 2>/dev/null | grep -E "$NAMES" | grep -v grep; }
case "${1:-}" in
  check)
    echo "check: processes:"; leftovers || echo "  none"
    echo "check: /dev/shmem diag files:"; ls /dev/shmem | grep -E 'ballast_diag_a8[cde]' || echo "  none"
    exit 0 ;;
  clean)
    echo "clean: processes:"; leftovers || echo "  none"
    for p in $(pidin -f an 2>/dev/null | grep -E 'wakeprobe|spinhot' | grep -v grep | awk '{print $1}'); do kill -9 "$p" && echo "  killed $p"; done
    exit 0 ;;
  probe)
    [ $# -ge 8 ] || { echo "usage: a8c-wake.sh probe RUN CPU PRIO DUR PERIOD LEAD CAP [HOTCPU HOTPRIO HOTMAX]"; exit 2; }
    RUN=$2; CPU=$3; PRIO=$4; DUR=$5; PER=$6; LEAD=$7; CAP=$8
    if leftovers; then echo "REFUSED: diag or harness processes already running"; exit 4; fi
    echo "probe run $RUN cpu $CPU prio $PRIO dur ${DUR}s period ${PER}us; boot_id $(cat /dev/shmem/ballast_boot_id 2>/dev/null || echo NONE)"
    HP=""
    if [ $# -ge 11 ]; then
      $D/spinhot --cpu "$9" --prio "${10}" --max-s "${11}" > $D/$RUN.hot.out 2>&1 &
      HP=$!
      sleep 1
      echo "spinhot pid $HP:"; cat $D/$RUN.hot.out
      kill -0 "$HP" 2>/dev/null && echo "spinhot running" || echo "SPINHOT NOT RUNNING"
    fi
    $D/wakeprobe --run-id "$RUN" --cpu "$CPU" --prio "$PRIO" --duration-s "$DUR" --period-us "$PER" --lead-us "$LEAD" --capacity "$CAP"
    echo "wakeprobe exit=$?"
    if [ -n "$HP" ]; then
      kill -TERM "$HP" 2>/dev/null; wait "$HP"; echo "spinhot exit=$?"; cat $D/$RUN.hot.out; rm -f $D/$RUN.hot.out
    fi
    echo "--- leftovers"; leftovers && echo "LEFTOVER PROCESSES" || echo "no diag processes"
    echo "--- outputs"; for f in /dev/shmem/ballast_diag_"$RUN"_*; do [ -e "$f" ] && openssl dgst -sha256 "$f"; done
    exit 0 ;;
  *) echo "usage: a8c-wake.sh probe|check|clean ..."; exit 2 ;;
esac
