#!/bin/sh
# Target-side A11 Task 7 vehicle-mode source check (copied to /tmp/ballast_a11/ and run as root by scripts/a11-vmode.sh;
# QNX sh). Functional only: no timing claim.
#   a11-vmode.sh run RUN DUR HOST PORT   telemetry (CPU 2) -> HOST:PORT, plant, gw, lka (R-A placement from a8.params),
#                                        mirror_ctl (CPU 3, status section on); then, with ~1 s gaps:
#                                        S0 vmode get + vstatus; S1 vmode set PARKED, get, vstatus x2; S2 vmode set DRIVE,
#                                        get, vstatus x2; S3 vstatus x2 1 s apart (mirror running); S4 SIGTERM mirror_ctl,
#                                        wait, vstatus x2 1 s apart (mirror stopped). Every process is waited for.
#   a11-vmode.sh check | clean           list (clean: kill -9) harness processes; region and telemetry rings
# Process names are matched on pidin's name field with trailing padding stripped.
D=/tmp/ballast_a11
P=$D/a8.params
REGION=/dev/shmem/ballast_a8_vehicle
TELE='/dev/shmem/ballast_tele_lka /dev/shmem/ballast_tele_gw /dev/shmem/ballast_tele_plant /dev/shmem/ballast_tele_mirror'
procs() { pidin -f an 2>/dev/null | awk '{n=$2; sub(/ +$/,"",n)} n ~ /(^|\/)(lka_steer|actuator_gw|vehicle_plant|vmode|vstatus|mirror_ctl|ballast_telemetry)$/ {print $1, n}'; }
objs() { for f in $REGION $TELE; do [ -e "$f" ] && echo "$f"; done; }
outputs() { for f in /dev/shmem/ballast_run_${1}_*; do [ -e "$f" ] && openssl dgst -sha256 "$f"; done; }
vs() { echo "vstatus at $(date +%s)"; $D/vstatus --params $P; echo "vstatus exit=$?"; }
case "${1:-}" in
  check) echo "check: processes:"; procs | grep . || echo "  none"; echo "check: objects:"; objs | grep . || echo "  none"; exit 0 ;;
  clean)
    echo "clean: processes:"; procs | grep . || echo "  none"
    for p in $(procs | awk '{print $1}'); do kill -9 "$p" && echo "  killed $p"; done
    for f in $(objs); do rm -f "$f" && echo "  removed $f"; done
    exit 0 ;;
  run)
    [ $# -eq 5 ] || { echo "usage: a11-vmode.sh run RUN DUR HOST PORT"; exit 2; }
    RUN=$2; DUR=$3; HOST=$4; PORT=$5
    if procs | grep -q .; then echo "REFUSED: processes already running"; procs; exit 4; fi
    if objs | grep -q .; then echo "REFUSED: stale objects"; objs; exit 4; fi
    echo "a11 vmode run $RUN dur ${DUR}s; boot_id $(cat /dev/shmem/ballast_boot_id 2>/dev/null || echo NONE)"
    $D/ballast_telemetry --host "$HOST" --port "$PORT" --cpu 2 --duration-s $((DUR + 8)) > $D/$RUN.tele.out 2>&1 &
    TP=$!
    $D/vehicle_plant --params $P --run-id $RUN --duration-s $DUR > $D/$RUN.plant.out 2>&1 &
    PP=$!
    $D/actuator_gw --params $P --run-id $RUN --duration-s $DUR > $D/$RUN.gw.out 2>&1 &
    GP=$!
    $D/lka_steer --params $P --run-id $RUN --duration-s $DUR > $D/$RUN.lka.out 2>&1 &
    LP=$!
    $D/mirror_ctl --cpu 3 --run-id $RUN --duration-s $DUR --params $P > $D/$RUN.mirror.out 2>&1 &
    MP=$!
    echo "started plant=$PP gw=$GP lka=$LP mirror=$MP telemetry=$TP"
    sleep 3
    echo "--- S0 initial"; $D/vmode --params $P get; echo "vmode get exit=$?"; vs
    echo "--- S1 set PARKED"; $D/vmode --params $P set PARKED; echo "vmode set exit=$?"; $D/vmode --params $P get; echo "vmode get exit=$?"
    sleep 1; vs; sleep 1; vs
    echo "--- S2 set DRIVE"; $D/vmode --params $P set DRIVE; echo "vmode set exit=$?"; $D/vmode --params $P get; echo "vmode get exit=$?"
    sleep 1; vs; sleep 1; vs
    echo "--- S3 mirror running"; vs; sleep 1; vs
    echo "--- S4 stop mirror_ctl (SIGTERM $MP)"; kill -TERM $MP; wait $MP; echo "mirror_ctl exit=$?"
    vs; sleep 1; vs
    echo "--- end of steps"
    wait $LP; echo "lka_steer exit=$?"
    wait $GP; echo "actuator_gw exit=$?"
    wait $PP; echo "vehicle_plant exit=$?"
    wait $TP; echo "ballast_telemetry exit=$?"
    for f in plant gw lka mirror tele; do [ -e $D/$RUN.$f.out ] && { echo "--- $f output"; cat $D/$RUN.$f.out; rm -f $D/$RUN.$f.out; }; done
    for f in $(objs); do rm -f "$f"; done; echo "region and telemetry rings removed"
    echo "--- leftovers (listing 1)"; procs | grep . || echo "no processes"; objs | grep . || echo "no objects"
    sleep 1; echo "--- leftovers (listing 2)"; procs | grep . || echo "no processes"
    echo "--- outputs"; outputs "$RUN"
    exit 0 ;;
  *) echo "usage: a11-vmode.sh run|check|clean ..."; exit 2 ;;
esac
