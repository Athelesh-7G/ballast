#!/bin/sh
# Target-side trial of the plan 10.2 protocol (copied to /tmp/ballast_a13/ and run as root by scripts/run-conditions.sh;
# QNX sh; derived from scripts/target/a10-run.sh harness mode).
#   cond-trial.sh trial RUN DUR TELE HOST PORT   fresh start of plant, gw, lka (placement from a8.params) and mirror_ctl
#                                                (CPU 3, status on); TELE=1: ballast_telemetry on CPU 2 streaming to
#                                                HOST:PORT; TELE=0: --no-tele-ring on every producer, no telemetry.
#                                                Readback (pidin) of every process at ~DUR/2. Every process is waited
#                                                for; outputs listed with openssl sha256; region and rings removed.
#   cond-trial.sh env                            kernel and boot facts for the environment snapshot
#   cond-trial.sh check | clean                  list (clean: kill -9) harness processes; region and rings
D=/tmp/ballast_a13
P=$D/a8.params
REGION=/dev/shmem/ballast_a8_vehicle
TELE='/dev/shmem/ballast_tele_lka /dev/shmem/ballast_tele_gw /dev/shmem/ballast_tele_plant /dev/shmem/ballast_tele_mirror'
procs() { pidin -f an 2>/dev/null | awk '{n=$2; sub(/ +$/,"",n)} n ~ /(^|\/)(lka_steer|actuator_gw|vehicle_plant|vmode|vstatus|mirror_ctl|ballast_telemetry)$/ {print $1, n}'; }
objs() { for f in $REGION $TELE; do [ -e "$f" ] && echo "$f"; done; }
readback() { for p in "$@"; do pidin -p "$p" -F '%a %b %N %p %J %i' 2>/dev/null; done; }
outputs() { for f in /dev/shmem/ballast_run_${1}_*; do [ -e "$f" ] && openssl dgst -sha256 "$f"; done; }
case "${1:-}" in
  check) echo "check: processes:"; procs | grep . || echo "  none"; echo "check: objects:"; objs | grep . || echo "  none"; exit 0 ;;
  clean)
    echo "clean: processes:"; procs | grep . || echo "  none"
    for p in $(procs | awk '{print $1}'); do kill -9 "$p" && echo "  killed $p"; done
    for f in $(objs); do rm -f "$f" && echo "  removed $f"; done
    exit 0 ;;
  env)
    echo "uname=$(uname -a)"
    echo "boot_id=$(cat /dev/shmem/ballast_boot_id 2>/dev/null || echo NONE)"
    echo "cpus=$(pidin info 2>/dev/null | grep -c '^ *CPU')"
    pidin info 2>/dev/null | sed -n '1,3p' | sed 's/^/pidin_info: /'
    exit 0 ;;
  trial)
    [ $# -eq 6 ] || { echo "usage: cond-trial.sh trial RUN DUR TELE HOST PORT"; exit 2; }
    RUN=$2; DUR=$3; TELEON=$4; HOST=$5; PORT=$6
    if procs | grep -q .; then echo "REFUSED: processes already running"; procs; exit 4; fi
    if objs | grep -q .; then echo "REFUSED: stale objects"; objs; exit 4; fi
    NT=""; [ "$TELEON" = 1 ] || NT="--no-tele-ring"
    echo "trial $RUN dur ${DUR}s telemetry $TELEON; boot_id $(cat /dev/shmem/ballast_boot_id 2>/dev/null || echo NONE)"
    TP=""
    if [ "$TELEON" = 1 ]; then
      $D/ballast_telemetry --host "$HOST" --port "$PORT" --cpu 2 --duration-s $((DUR + 8)) > $D/$RUN.tele.out 2>&1 &
      TP=$!; echo "telemetry pid $TP"
    fi
    $D/vehicle_plant --params $P --run-id $RUN --duration-s $DUR $NT > $D/$RUN.plant.out 2>&1 &
    PP=$!
    $D/actuator_gw --params $P --run-id $RUN --duration-s $DUR $NT > $D/$RUN.gw.out 2>&1 &
    GP=$!
    $D/lka_steer --params $P --run-id $RUN --duration-s $DUR $NT > $D/$RUN.lka.out 2>&1 &
    LP=$!
    $D/mirror_ctl --cpu 3 --run-id $RUN --duration-s $DUR --params $P $NT > $D/$RUN.mirror.out 2>&1 &
    MP=$!
    echo "started plant=$PP gw=$GP lka=$LP mirror=$MP telemetry=${TP:-none} flags='${NT}'"
    sleep $((DUR / 2)); echo "--- readback at ~DUR/2"; readback $LP $GP $PP $MP $TP
    wait $LP; echo "lka_steer exit=$?"
    wait $GP; echo "actuator_gw exit=$?"
    wait $PP; echo "vehicle_plant exit=$?"
    wait $MP; echo "mirror_ctl exit=$?"
    if [ -n "$TP" ]; then wait $TP; echo "ballast_telemetry exit=$?"; fi
    for f in plant gw lka mirror tele; do [ -e $D/$RUN.$f.out ] && { echo "--- $f output"; cat $D/$RUN.$f.out; rm -f $D/$RUN.$f.out; }; done
    for f in $(objs); do rm -f "$f"; done; echo "region and telemetry rings removed"
    echo "--- leftovers (listing 1)"; procs | grep . || echo "no processes"; objs | grep . || echo "no objects"
    sleep 1; echo "--- leftovers (listing 2)"; procs | grep . || echo "no processes"
    echo "--- outputs"; outputs "$RUN"
    exit 0 ;;
  *) echo "usage: cond-trial.sh trial|env|check|clean ..."; exit 2 ;;
esac
