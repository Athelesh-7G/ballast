#!/bin/sh
# Target-side A8b diagnostics (copied to /tmp/ballast_a8b/ and run as root by scripts/run-diag.sh; QNX sh).
#   a8b-diag.sh hiccup RUN DUR THR CAP BINS TOL PRIO CPU...      one hiccup detector per CPU, all at once
#   a8b-diag.sh cal RUN PARAMS REPS EXECN LPRIO LDUR THR CAP BINS TOL LCPU...
#                                                               calprobe C-idle, then C-load with hiccup spinners
#                                                               (LDUR s, FIFO LPRIO) on LCPU... during it
#   a8b-diag.sh check                                           diag/harness processes and /dev/shmem diag files
#   a8b-diag.sh clean                                           list, then kill leftover diag processes
# Every started process self-terminates; this script waits for each one, prints its exit status, then prints
# openssl sha256 of every output file. Guest CPU 0 is never used by a spinner.
D=/tmp/ballast_a8b
NAMES='hiccup|calprobe|lka_steer|actuator_gw|vehicle_plant|vmode'
leftovers() { pidin -f an 2>/dev/null | grep -E "$NAMES" | grep -v grep; }
outputs() { for f in /dev/shmem/ballast_diag_"$1"_*; do [ -e "$f" ] && openssl dgst -sha256 "$f"; done; }
case "${1:-}" in
  check)
    echo "check: processes:"; leftovers || echo "  none"
    echo "check: /dev/shmem diag files:"; ls /dev/shmem | grep ballast_diag_ || echo "  none"
    echo "check: region:"; ls /dev/shmem | grep ballast_a8_vehicle || echo "  none"
    exit 0 ;;
  clean)
    echo "clean: processes:"; leftovers || echo "  none"
    for p in $(pidin -f an 2>/dev/null | grep -E 'hiccup|calprobe' | grep -v grep | awk '{print $1}'); do kill -9 "$p" && echo "  killed $p"; done
    exit 0 ;;
  hiccup)
    [ $# -ge 9 ] || { echo "usage: a8b-diag.sh hiccup RUN DUR THR CAP BINS TOL PRIO CPU..."; exit 2; }
    RUN=$2; DUR=$3; THR=$4; CAP=$5; BINS=$6; TOL=$7; PRIO=$8; shift 8
    if leftovers; then echo "REFUSED: diag or harness processes already running"; exit 4; fi
    echo "hiccup run $RUN dur ${DUR}s thr ${THR}us prio $PRIO cpus $*; boot_id $(cat /dev/shmem/ballast_boot_id 2>/dev/null || echo NONE)"
    PIDS=""
    for c in "$@"; do
      [ "$c" = 0 ] && { echo "REFUSED: CPU 0 stays free"; exit 2; }
      $D/hiccup --run-id "$RUN" --cpu "$c" --prio "$PRIO" --duration-s "$DUR" --threshold-us "$THR" --capacity "$CAP" --hist-bins "$BINS" --tolerance "$TOL" > $D/$RUN.cpu$c.out 2>&1 &
      PIDS="$PIDS $!:$c"
    done
    echo "started$PIDS"
    for pc in $PIDS; do p=${pc%%:*}; c=${pc##*:}; wait "$p"; echo "hiccup cpu$c exit=$?"; cat $D/$RUN.cpu$c.out; rm -f $D/$RUN.cpu$c.out; done
    echo "--- leftovers"; leftovers && echo "LEFTOVER PROCESSES" || echo "no diag processes"
    echo "--- outputs"; outputs "$RUN"
    exit 0 ;;
  cal)
    [ $# -ge 12 ] || { echo "usage: a8b-diag.sh cal RUN PARAMS REPS EXECN LPRIO LDUR THR CAP BINS TOL LCPU..."; exit 2; }
    RUN=$2; PRM=$3; REPS=$4; EXN=$5; LPRIO=$6; LDUR=$7; THR=$8; CAP=$9; shift 9; BINS=$1; TOL=$2; shift 2
    if leftovers; then echo "REFUSED: diag or harness processes already running"; exit 4; fi
    echo "cal run $RUN reps $REPS exec_n $EXN; load cpus $* FIFO $LPRIO ${LDUR}s; boot_id $(cat /dev/shmem/ballast_boot_id 2>/dev/null || echo NONE)"
    echo "C-idle start $(date)"
    $D/calprobe --params "$PRM" --run-id "$RUN" --set C-idle --reps "$REPS" --exec-n "$EXN"; echo "calprobe C-idle exit=$?"
    PIDS=""
    for c in "$@"; do
      [ "$c" = 0 ] && { echo "REFUSED: CPU 0 stays free"; exit 2; }
      $D/hiccup --run-id "$RUN" --cpu "$c" --prio "$LPRIO" --duration-s "$LDUR" --threshold-us "$THR" --capacity "$CAP" --hist-bins "$BINS" --tolerance "$TOL" > $D/$RUN.cpu$c.out 2>&1 &
      PIDS="$PIDS $!:$c"
    done
    echo "load spinners started$PIDS"
    sleep 1
    echo "C-load start $(date)"
    $D/calprobe --params "$PRM" --run-id "$RUN" --set C-load --reps "$REPS" --exec-n "$EXN"; echo "calprobe C-load exit=$?"
    for pc in $PIDS; do p=${pc%%:*}; c=${pc##*:}; wait "$p"; echo "load hiccup cpu$c exit=$?"; cat $D/$RUN.cpu$c.out; rm -f $D/$RUN.cpu$c.out; done
    echo "--- leftovers"; leftovers && echo "LEFTOVER PROCESSES" || echo "no diag processes"
    echo "--- outputs"; outputs "$RUN"
    exit 0 ;;
  *) echo "usage: a8b-diag.sh hiccup|cal|check|clean ..."; exit 2 ;;
esac
