#!/bin/sh
# Target-side A10 functional runs (copied to /tmp/ballast_a10/ and run as root by scripts/run-a10.sh; QNX sh).
#   a10-run.sh mirror RUN DUR CPU                 mirror_ctl alone on CPU for DUR s; pidin readback at ~DUR/2
#   a10-run.sh harness RUN DUR TELE HOST PORT     plant, gw, lka (R-A), mirror_ctl on CPU 3, and with TELE=1
#                                                 ballast_telemetry on CPU 2 streaming to HOST:PORT; readback at ~DUR/2
#   a10-run.sh check | clean                      list (clean: kill -9) A10/harness processes; region and rings
# Functional only. Every process is waited for; outputs listed with openssl sha256; the region and the telemetry rings
# are removed at the end. Process names are matched on pidin's name field with trailing padding stripped.
D=/tmp/ballast_a10
P=$D/a8.params
REGION=/dev/shmem/ballast_a8_vehicle
TELE='/dev/shmem/ballast_tele_lka /dev/shmem/ballast_tele_gw /dev/shmem/ballast_tele_plant /dev/shmem/ballast_tele_mirror'
procs() { pidin -f an 2>/dev/null | awk '{n=$2; sub(/ +$/,"",n)} n ~ /(^|\/)(lka_steer|actuator_gw|vehicle_plant|vmode|mirror_ctl|ballast_telemetry)$/ {print $1, n}'; }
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
  mirror)
    [ $# -eq 4 ] || { echo "usage: a10-run.sh mirror RUN DUR CPU"; exit 2; }
    RUN=$2; DUR=$3; CPU=$4
    if procs | grep -q .; then echo "REFUSED: processes already running"; procs; exit 4; fi
    if objs | grep -q .; then echo "REFUSED: stale objects"; objs; exit 4; fi
    echo "a10 mirror run $RUN dur ${DUR}s cpu $CPU; boot_id $(cat /dev/shmem/ballast_boot_id 2>/dev/null || echo NONE)"
    $D/mirror_ctl --cpu "$CPU" --run-id "$RUN" --duration-s "$DUR" --status off > $D/$RUN.mirror.out 2>&1 &
    MP=$!
    sleep $((DUR / 2)); echo "--- readback at ~DUR/2"; readback $MP
    wait $MP; echo "mirror_ctl exit=$?"
    echo "--- mirror output"; cat $D/$RUN.mirror.out; rm -f $D/$RUN.mirror.out
    rm -f /dev/shmem/ballast_tele_mirror && echo "mirror ring removed"
    echo "--- leftovers (listing 1)"; procs | grep . || echo "no processes"; objs | grep . || echo "no objects"
    sleep 1; echo "--- leftovers (listing 2)"; procs | grep . || echo "no processes"
    echo "--- outputs"; outputs "$RUN"
    exit 0 ;;
  harness)
    [ $# -eq 6 ] || { echo "usage: a10-run.sh harness RUN DUR TELE HOST PORT"; exit 2; }
    RUN=$2; DUR=$3; TELEON=$4; HOST=$5; PORT=$6
    if procs | grep -q .; then echo "REFUSED: processes already running"; procs; exit 4; fi
    if objs | grep -q .; then echo "REFUSED: stale objects"; objs; exit 4; fi
    echo "a10 harness run $RUN dur ${DUR}s telemetry $TELEON; boot_id $(cat /dev/shmem/ballast_boot_id 2>/dev/null || echo NONE)"
    TP=""
    if [ "$TELEON" = 1 ]; then
      $D/ballast_telemetry --host "$HOST" --port "$PORT" --cpu 2 --duration-s $((DUR + 8)) > $D/$RUN.tele.out 2>&1 &
      TP=$!; echo "telemetry pid $TP"
    fi
    $D/vehicle_plant --params $P --run-id $RUN --duration-s $DUR > $D/$RUN.plant.out 2>&1 &
    PP=$!
    $D/actuator_gw --params $P --run-id $RUN --duration-s $DUR > $D/$RUN.gw.out 2>&1 &
    GP=$!
    $D/lka_steer --params $P --run-id $RUN --duration-s $DUR > $D/$RUN.lka.out 2>&1 &
    LP=$!
    $D/mirror_ctl --cpu 3 --run-id $RUN --duration-s $DUR --params $P > $D/$RUN.mirror.out 2>&1 &
    MP=$!
    echo "started plant=$PP gw=$GP lka=$LP mirror=$MP telemetry=${TP:-none}"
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
  *) echo "usage: a10-run.sh mirror|harness|check|clean ..."; exit 2 ;;
esac
