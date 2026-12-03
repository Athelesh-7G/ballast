#!/bin/sh
# Target-side keep-hot idle spinners and readbacks (A8e; copied to /tmp/ballast_a8e/ and run as root; QNX sh).
#   keephot.sh hold RUN PRIO MAXS CPU...   start one spinhot per CPU (FIFO PRIO, self-stop after MAXS s), write
#                                          $D/RUN.hot.pids, read each back, print "keephot ready", then wait for all
#                                          of them and print each exit status ("keephot hold done"). Guest CPU 0 is
#                                          refused. The host keeps this ssh session open for the whole hold.
#   keephot.sh readback RUN PRIO           pidin readback of every spinner of RUN: priority/policy and runmask
#   keephot.sh stop RUN                    SIGTERM every spinner of RUN, then verify with pidin (bounded, 10 s)
#   keephot.sh harness LKA GW PLANT        readback of the harness processes: "NAME:PRIO:POLICY:RUNMASK" expected
#                                          for thread 1 of each; every thread printed; verdict per process
#   keephot.sh check | clean               list (clean: kill -9) spinhot processes
D=/tmp/ballast_a8e
spinners() { pidin -f an 2>/dev/null | grep spinhot | grep -v grep; }
# thread lines of one pid: "tid prio runmask" (prio like 60f); pidin -F prints the runmask on the following lines
threads() {
  pidin -p "$1" -F '%a %b %N %p %J %i' 2>/dev/null | awk '
    $1 ~ /^[0-9]+$/ && NF >= 4 { if (tid != "") print tid, prio, rm; tid=$2; prio=$4; rm="?" }
    /Runmask/ { rm=$NF }
    END { if (tid != "") print tid, prio, rm }'
}
case "${1:-}" in
  hold)
    [ $# -ge 5 ] || { echo "usage: keephot.sh hold RUN PRIO MAXS CPU..."; exit 2; }
    RUN=$2; PRIO=$3; MAXS=$4; shift 4
    for c in "$@"; do
      case "$c" in 1 | 2 | 3) ;; 0) echo "REFUSED: guest CPU 0 is never used for keep-hot"; exit 2 ;; *) echo "REFUSED: bad CPU $c"; exit 2 ;; esac
    done
    if spinners; then echo "REFUSED: spinhot already running"; exit 4; fi
    : > "$D/$RUN.hot.pids"
    for c in "$@"; do
      "$D/spinhot" --cpu "$c" --prio "$PRIO" --max-s "$MAXS" > "$D/$RUN.hot$c.out" 2>&1 &
      echo "$! $c" >> "$D/$RUN.hot.pids"
    done
    sleep 1
    echo "keephot started: $(tr '\n' ' ' < "$D/$RUN.hot.pids")"
    while read -r p c; do echo "spinhot cpu$c pid $p self-report: $(cat "$D/$RUN.hot$c.out")"; done < "$D/$RUN.hot.pids"
    sh "$0" readback "$RUN" "$PRIO"
    echo "keephot ready"
    while read -r p c; do
      wait "$p"; echo "spinhot cpu$c pid $p exit=$?"; cat "$D/$RUN.hot$c.out"; rm -f "$D/$RUN.hot$c.out"
    done < "$D/$RUN.hot.pids"
    rm -f "$D/$RUN.hot.pids"
    echo "keephot hold done"
    exit 0 ;;
  readback)
    [ $# -eq 3 ] || { echo "usage: keephot.sh readback RUN PRIO"; exit 2; }
    RUN=$2; PRIO=$3; bad=0
    [ -s "$D/$RUN.hot.pids" ] || { echo "readback: no pid file for $RUN"; exit 3; }
    while read -r p c; do
      want_rm=$(printf '0x%08x' $((1 << c)))
      t=$(threads "$p")
      if [ -z "$t" ]; then echo "readback spinner cpu$c pid $p: NOT RUNNING"; bad=1; continue; fi
      echo "$t" | while read -r tid pr rm; do echo "readback spinner cpu$c pid $p tid $tid prio $pr runmask $rm (want ${PRIO}f $want_rm)"; done
      echo "$t" | awk -v w="${PRIO}f" -v r="$want_rm" '$2 != w || $3 != r { bad=1 } END { exit bad }' || bad=1
    done < "$D/$RUN.hot.pids"
    [ "$bad" = 0 ] && echo "keephot readback OK" || echo "keephot readback MISMATCH"
    exit "$bad" ;;
  stop)
    [ $# -eq 2 ] || { echo "usage: keephot.sh stop RUN"; exit 2; }
    RUN=$2
    if [ -s "$D/$RUN.hot.pids" ]; then
      while read -r p c; do kill -TERM "$p" 2>/dev/null && echo "stop: SIGTERM spinhot cpu$c pid $p"; done < "$D/$RUN.hot.pids"
    else
      echo "stop: no pid file for $RUN (already stopped)"
    fi
    i=0
    while spinners > /dev/null && [ $i -lt 20 ]; do sleep 0.5; i=$((i + 1)); done
    if spinners; then echo "keephot stop: SPINHOT LEFT"; exit 3; fi
    echo "keephot stop: pidin shows no spinhot"
    exit 0 ;;
  harness)
    [ $# -eq 4 ] || { echo "usage: keephot.sh harness LKA GW PLANT   (each NAME:PRIO:POLICY:RUNMASK)"; exit 2; }
    shift; bad=0
    for spec in "$@"; do
      n=${spec%%:*}; r=${spec#*:}; pr=${r%%:*}; r=${r#*:}; po=${r%%:*}; rm=${r#*:}
      p=$(pidin -f an 2>/dev/null | awk -v n="$n" '$2 ~ ("/" n "$") || $2 == n { print $1; exit }')
      if [ -z "$p" ]; then echo "harness readback $n: NOT RUNNING"; bad=1; continue; fi
      t=$(threads "$p")
      echo "$t" | while read -r tid tp trm; do echo "harness readback $n pid $p tid $tid prio $tp runmask $trm"; done
      first=$(echo "$t" | awk '$1 == 1 { print $2, $3 }')
      if [ "$first" = "$pr$po $rm" ]; then echo "harness readback $n thread 1: OK ($first)"; else echo "harness readback $n thread 1: MISMATCH (got '$first', want '$pr$po $rm')"; bad=1; fi
    done
    [ "$bad" = 0 ] && echo "harness readback OK" || echo "harness readback MISMATCH"
    exit "$bad" ;;
  check) echo "check: spinhot:"; spinners || echo "  none"; exit 0 ;;
  clean)
    echo "clean: spinhot:"; spinners || echo "  none"
    for p in $(spinners | awk '{print $1}'); do kill -9 "$p" && echo "  killed $p"; done
    exit 0 ;;
  *) echo "usage: keephot.sh hold|readback|stop|harness|check|clean ..."; exit 2 ;;
esac
