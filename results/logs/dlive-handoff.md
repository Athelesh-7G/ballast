# PROMPT 28 handoff (keep current at every checkpoint)

## Done
- Supervisor `supervisor/ballastd.c` (QNX, FIFO 70 on CPU 2, abilities PRIORITY/SCHEDULE/SIGNAL locked; real core step;
  journal on /data with fsync; evidence from the actuator_gw telemetry ring), helper `supervisor/ballast-eff.sh`
  (qcmctl at SCHED_OTHER 10), build `scripts/build-ballastd.sh` -> build/dlive/.
- Runner `scripts/dlive-run.sh setup|run`, replay builder `scripts/dlive-replay.py RAWDIR OUT.json`.
- R1 matched pairs m1, m2; R2 cpu1 (rolled back) and cpu3 (promoted, WATCH); R3 rejected; R4 two failed attempts
  (evidence kept). Table: results/qnx/dlive-summary.md (scripts/dlive-summary.py).

## Pending
- R4 stopped (two attempts). Possible next try (needs approval): CONDDEATH in supervisor/ham_launch.c.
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
- Harness duration must stay <= 63 s (record capacity); --dur 100 makes every harness process exit 2.
- Readiness-only arm never reaches COMMITTED inside the run: the manifest template has hold_down_s 10, rollback_window_s 60.
- MODE samples are often ignored as mode_stale (journal NOTE); harmless, not investigated.
- route_switch and remove_previous are SIMULATED (no proxy); labelled in log, journal trace and replay JSON.
