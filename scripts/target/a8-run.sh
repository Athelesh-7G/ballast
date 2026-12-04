#!/bin/sh
# Target-side A8 run (copied to /tmp/ballast_a8/ and run as root by scripts/run-harness.sh; QNX sh).
#   a8-run.sh RUN_ID SCENARIO DURATION_S      SCENARIO: RA baseline | RB kill lka at ~10 s |
#                                             RC PARKED at ~5 s, DRIVE at ~12 s | RD injected dup/dec/late
#   a8-run.sh --clean                         list, then remove a stale region and leftover harness processes
# Start order plant -> gw -> lka (each later one waits, bounded, for the earlier). The region is removed
# only here: at the end of a run, or with --clean.
D=/tmp/ballast_a8
REGION=/dev/shmem/ballast_a8_vehicle
NAMES='lka_steer|actuator_gw|vehicle_plant|vmode'
TELE='/dev/shmem/ballast_tele_lka /dev/shmem/ballast_tele_gw /dev/shmem/ballast_tele_plant' # P-A10-1 telemetry rings
leftovers() { pidin -f an 2>/dev/null | grep -E "$NAMES" | grep -v grep; }
if [ "${1:-}" = "--clean" ]; then
  echo "clean: region:"; ls -l "$REGION" 2>/dev/null || echo "  none"
  echo "clean: processes:"; leftovers || echo "  none"
  for p in $(leftovers | awk '{print $1}'); do kill -9 "$p" && echo "  killed $p"; done
  [ -e "$REGION" ] && rm -f "$REGION" && echo "  removed $REGION"
  for t in $TELE; do [ -e "$t" ] && rm -f "$t" && echo "  removed $t"; done
  exit 0
fi
[ $# -eq 3 ] || { echo "usage: a8-run.sh RUN_ID RA|RB|RC|RD DURATION_S | --clean"; exit 2; }
RUN=$1; SC=$2; DUR=$3
P=$D/a8.params
if [ -e "$REGION" ]; then echo "REFUSED: stale region $REGION present (run-harness.sh --clean)"; exit 4; fi
for t in $TELE; do if [ -e "$t" ]; then echo "REFUSED: stale telemetry ring $t present (run-harness.sh --clean)"; exit 4; fi; done
if leftovers; then echo "REFUSED: harness processes already running"; exit 4; fi
LKA=$D/lka_steer; INJ=""
if [ "$SC" = RD ]; then LKA=$D/lka_steer_test; INJ="--inject-dup-at 300 --inject-dec-at 600 --inject-late-at 900"; fi
echo "run $RUN scenario $SC duration ${DUR}s; boot_id $(cat /dev/shmem/ballast_boot_id 2>/dev/null || echo NONE)"
$D/vehicle_plant --params $P --run-id $RUN --duration-s $DUR > $D/$RUN.plant.out 2>&1 &
PP=$!
$D/actuator_gw --params $P --run-id $RUN --duration-s $DUR > $D/$RUN.gw.out 2>&1 &
GP=$!
$LKA --params $P --run-id $RUN --duration-s $DUR $INJ > $D/$RUN.lka.out 2>&1 &
LP=$!
echo "started plant=$PP gw=$GP lka=$LP ($LKA $INJ)"
case $SC in
  RB) sleep 10; kill -9 $LP && echo "scenario: kill -9 lka_steer ($LP) sent" ;;
  RC) sleep 5; $D/vmode --params $P set PARKED; echo "vmode PARKED exit=$?"
      sleep 7; $D/vmode --params $P set DRIVE; echo "vmode DRIVE exit=$?" ;;
esac
wait $LP; echo "lka_steer exit=$?"
wait $GP; echo "actuator_gw exit=$?"
wait $PP; echo "vehicle_plant exit=$?"
for f in plant gw lka; do echo "--- $f output"; cat $D/$RUN.$f.out; rm -f $D/$RUN.$f.out; done
rm -f "$REGION" && echo "region removed"
for t in $TELE; do [ -e "$t" ] && rm -f "$t"; done; echo "telemetry rings removed (P-A10-1)"
echo "--- leftovers"; leftovers && echo "LEFTOVER PROCESSES" || echo "no harness processes"
ls "$REGION" 2>/dev/null && echo "LEFTOVER REGION" || echo "no region"
echo "--- outputs"
for f in /dev/shmem/ballast_run_${RUN}_*; do [ -e "$f" ] && openssl dgst -sha256 "$f"; done
