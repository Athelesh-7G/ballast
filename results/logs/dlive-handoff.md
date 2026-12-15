# PROMPT 28 handoff (keep current at every checkpoint)

## Done
- Supervisor `supervisor/ballastd.c` (QNX, FIFO 70 on CPU 2, abilities PRIORITY/SCHEDULE/SIGNAL locked; real core step;
  journal on /data with fsync; evidence from the actuator_gw telemetry ring), helper `supervisor/ballast-eff.sh`
  (qcmctl at SCHED_OTHER 10), build `scripts/build-ballastd.sh` -> build/dlive/.
- Runner `scripts/dlive-run.sh setup|run`, replay builder `scripts/dlive-replay.py RAWDIR OUT.json`.
- R1 matched pair m1 (replay/runs/dl-r1-*-m1-*.json).

## Pending
- R2 (rc2 on CPU 3 vs CPU 1), R3 (tampered), R4 (HAM: needs supervisor/ham_launch.c), second R1 pair if time.
- Send replay/runs to subagent "cockpit" (owns cockpit/, site/, replay/fixtures/, scripts/make-replay-from-pilot.py);
  final facts to subagent "docs" (owns README.md, docs/CLAIMS.md, docs/ARCHITECTURE.md, docs/REPLAY_SCHEMA.md).
- Final: fresh-clone `make verify-host`.

## Exact next commands
    scripts/pin-qemu.sh --verify                    # must say TIMING-READY
    scripts/build-ballastd.sh && scripts/dlive-run.sh setup
    scripts/dlive-run.sh run --scenario R2 --policy ballast --cpu 3 --tag m1
    scripts/dlive-run.sh run --scenario R2 --policy ballast --cpu 1 --tag m1
    scripts/dlive-run.sh run --scenario R3 --policy ballast --cpu 3 --tampered --tag m1
    python3 -I scripts/dlive-replay.py results/raw/dlive/<run_id> replay/runs/<run_id>.json

## Setup state on the target (per boot)
- Previous version: pod ballast-dl-pod-prev + container ballast-dl-prev140 (1.4.0, mask 0x8), created with
  scripts/lib/a7ctr.sh helpers (a7_pod_create / a7_ctr_create, args from candidate-configs.py --args 140 0x8 POD_ID),
  then `qcmctl container start ballast-dl-prev140`. Never removed by the runner.

## Known issues
- Readiness-only arm never reaches COMMITTED inside the run: the manifest template has hold_down_s 10, rollback_window_s 60.
- MODE samples are often ignored as mode_stale (journal NOTE); harmless, not investigated.
- route_switch and remove_previous are SIMULATED (no proxy); labelled in log, journal trace and replay JSON.
