Ballast stages QNX container updates beside a critical native real-time application, promotes a candidate only while declared health criteria hold, and automatically aborts or rolls back when monitored timing or readiness limits are breached.

**The vehicle story.** Lane Keeping (`lka_steer`) runs on the same domain controller as a telematics service. A
`telematics-agent` 1.5.0 update arrives as a QNX container. It answers its health check, so a readiness-only rollout
ships it. Ballast also watches the steering loop's timing, and rolls the update back when that timing breaks.
Everything below runs on QNX 8.0.5 with QNX Containers 1.0, emulated on QEMU x86_64. It is one target: a local staged
blue-green rollout, not a fleet canary.

Evidence classes used on this page: **E-Q** measured in the QNX 8.0.5 guest on QEMU (emulated timing, not hard
real-time proof); **E-H** host build and tests; **SIM** the deterministic simulator. Every claim is registered with its
evidence file in [`docs/CLAIMS.md`](docs/CLAIMS.md).

- Replay the recorded runs in the **Ballast Cockpit**: [`cockpit/dist/index.html`](cockpit/dist/index.html) (source [`cockpit/`](cockpit/)) (data: [`replay/runs/`](replay/runs/)
  live E-Q, [`replay/fixtures/`](replay/fixtures/) pilot and SIM; format: [`docs/REPLAY_SCHEMA.md`](docs/REPLAY_SCHEMA.md))
  Serve the repo root (`python3 -m http.server 8080`), then open `http://localhost:8080/cockpit/dist/index.html` with:
  - `?story=r1`: same rc2 update, readiness-only vs Ballast on CPU 1 (about 27 s of autoplay, then a summary card)
  - `?story=r2`: rc2 beside steering on CPU 1, then beside the mirror on CPU 3 (about 21 s)
  - `?story=r3`: tampered package rejected at CHECK (about 4 s)
  - `?story=r4`: supervisor killed, HAM restart, recovery rollback (about 15 s)
  - `?story=r5`: healthy update COMMITTED with demo windows (about 16 s)
  - `?story=r6`: second crash during recovery, three supervisor generations (about 10 s)
  - `?present=1`: presentation mode for screen recording at 1920x1080
- Project site: [`site/`](site/)
- Engineering contract: [`PROJECT_PLAN.md`](PROJECT_PLAN.md); feasibility gate: [`docs/gate/`](docs/gate/)

## Architecture

```mermaid
flowchart LR
  subgraph guest["QNX 8.0.5 guest (QEMU x86_64, KVM, 4 vCPUs)"]
    subgraph c0["CPU 0 system"]
      ham["ham + Guardian (0x1)"]
    end
    subgraph c1["CPU 1 steering"]
      lka["lka_steer FIFO 60<br/>10 ms period, 5 ms deadline"]
    end
    subgraph c2["CPU 2 control plane"]
      sup["Ballast supervisor<br/>root, FIFO 70<br/>core/ (pure C11) + adapters"]
      gw["actuator_gw FIFO 64"]
      plant["vehicle_plant FIFO 20"]
      tele["ballast-telemetry FIFO 10"]
    end
    subgraph c3["CPU 3 comfort"]
      mir["mirror_ctl FIFO 50"]
    end
    qcm["qcmgr / qrunc<br/>QNX Containers 1.0"]
    cand["candidate container<br/>uid 10, cpu_affinity 0x2 or 0x8"]
    j[("journal on /data<br/>CRC-chained, fsync")]
  end
  lka -- pulse --> gw
  lka -- "timing + heartbeat (shared memory)" --> sup
  mir -- "timing + heartbeat" --> sup
  sup -- "qcmctl" --> qcm --> cand
  sup -- "SchedSet containment" --> cand
  sup --> j
  ham -.->|"restart on death (R4, shown once)"| sup
  tele -- TCP --> cockpit["host: Cockpit replay"]
```

The detailed process, CPU and priority map with sources is in [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md).
The decision logic is `core/`: pure C11 with no clock, I/O, allocation or OS call. The same source runs in the
supervisor, the simulator (`sim/`) and the host tests; effects (qcmctl, journal, containment) live only in adapters.

## What QNX Containers already does, and what Ballast adds

| QNX Containers 1.0 provides (plan §4, measured in step A) | Ballast adds |
|---|---|
| image import (`qcmctl image import`) | CHECK before anything is staged: package digest, target, running version, vehicle mode, placement and run-as user; a mismatch is REJECTED, nothing staged |
| pod and container create / start / stop / status / logs | a rollout state machine: CHECK → IMPORT → STAGE → START → VALIDATE (hold-down) → PROMOTE → WATCH → COMMITTED, or ROLLED_BACK |
| chroot and network-jail isolation | promotion gated on declared health: readiness probe **and** the timing of the protected functions (`lka_steer`, `mirror_ctl`) |
| `cpu_affinity`: a starting runmask, not a quota and not a boundary | placement read from the deployment manifest and checked (allowed candidate CPUs 1 and 3); thread priority and placement inspected |
| per-process rlimits, no aggregate container cap | a warning threshold below the deadline (can abort before a miss) and an observed deadline miss (triggers rollback after it) |
| `postStart` failures only warn | missing or stale evidence is UNKNOWN and blocks promotion; it is never treated as healthy |
| — | containment of a misbehaving candidate with `SchedSet` from a FIFO 70 root process, independent of `qcmgr` |
| — | a write-ahead journal on `/data` with CRC-32C chaining and `fsync`, and recovery after a supervisor crash, restarted by QNX HAM |

## Demonstrations and results

### Live scenarios on the QNX target (E-Q)

All rows below are from `results/qnx/dlive-summary.md` (generated by `scripts/dlive-summary.py` from `replay/runs/*.json`); per-run logs
are `results/logs/dlive-<run_id>.txt`. Every run was on one guest boot, TIMING-READY before and after, host turbo off,
on AC with the performance profile, and thermal-throttle delta 0. The previous version 1.4.0 kept running unchanged
in every run. "late" means the gateway saw no fresh steering command by the 5000 µs deadline; "warn" means e2e > 3100 µs.

| # | Scenario | Result | Evidence | Class |
|---|---|---|---|---|
| R1 | Same bad update `telematics-agent` 1.5.0-rc2 on CPU 1, two matched pairs (same `match_key`): readiness-only policy vs Ballast policy | **Readiness-only** promoted rc2 and never aborted: 560 and 430 late of 2000 `lka_steer` cycles each in the 20 s after candidate start, Lane Keeping went ACTIVE → DEGRADED → UNAVAILABLE at the gateway. **Ballast** rolled back 100.8 ms and 120.0 ms after candidate start (`rollback:evidence_fail`): 2 and 0 late of 2000 cycles each in the 20 s after candidate start; 0 late of 4587 and 4582 cycles in the 45.87 and 45.81 s after containment, Lane Keeping stayed ACTIVE; containment 61 and 71 µs, forced kill 1904 and 1889 µs | `results/qnx/dlive-summary.md`; `replay/runs/dl-r1-rdy-c1-m1-140023.json`, `dl-r1-rdy-c1-m2-140941.json`, `dl-r1-bal-c1-m1-140151.json`, `dl-r1-bal-c1-m2-141108.json` | E-Q |
| R2 | Same rc2 image under the Ballast policy, two placement manifests: beside `lka_steer` on CPU 1 vs beside `mirror_ctl` on CPU 3 | CPU 1: rolled back 101.9 ms after start (0 late, 7 warn of 10 cycles in the 0.1 s decision window; 0 late of 4588 cycles in the 45.87 s after containment). CPU 3: promoted after 27651.9 ms with 0 late and 0 warn of 2000 `lka_steer` cycles in the 20 s after candidate start; the 10 s hold-down restarted after short UNKNOWN (incomplete-window) episodes. The run ended in WATCH, not COMMITTED | `results/qnx/dlive-summary.md`; `replay/runs/dl-r2-bal-c1-m1-140714.json`, `dl-r2-bal-c3-m2-141336.json` | E-Q |
| R3 | Tampered 1.5.0 package | REJECTED at CHECK, reason `digest_mismatch`; nothing imported or staged | `results/qnx/dlive-summary.md`; `replay/runs/dl-r3-bal-c3-m1-140827.json` | E-Q |
| R4 | Supervisor killed (SIGKILL) right after it started rc2 on CPU 1, restarted by QNX HAM, recovers | **Shown live in attempt 3, one run.** HAM (`CONDDEATH` → restart) started the supervisor again 11.9 ms after the kill. The new process read the journal, ran `core_recover`, wrote NOTE `recovery` and DECISION `rollback` reason `recovery` 83.9 ms after the kill, contained rc2 at 84.0 ms and reached ROLLED_BACK at 1117.7 ms (graceful stop timed out, then SIGKILL). 1.4.0 kept its container id. `lka_steer`: 0 late, 3 warn of 2000 cycles in the 20 s after candidate start. Earlier attempts failed: attempt 1 `ham_attach` EINVAL (command line too long); attempt 2 used the abnormal-death condition and HAM did not restart after SIGKILL (432 late of 2000 cycles in 20 s while rc2 ran unsupervised) | `results/qnx/dlive-summary.md` (R4 table); `replay/runs/dl-r4-bal-c1-a3-145352.json`, `dl-r4-bal-c1-a2-142056.json`; `results/logs/dlive-dl-r4-bal-c1-a1-141459.txt`, `…-a2-142056.txt`, `…-a3-145352.txt` | E-Q |
| R5 | Healthy update reaches COMMITTED: rc2 beside `mirror_ctl` on CPU 3, Ballast policy | **COMMITTED**: PROMOTE 5.77 s and COMMITTED 15.89 s after candidate start, 0 late and 0 warn of 2000 `lka_steer` cycles in the 20 s after start. **Demo values set in the manifest only:** `hold_down_s` 5 and `rollback_window_s` 10 (plan defaults 10 s and 60 s), so the rollout fits inside one harness run (≤ 63 s). `route_switch` and `remove_previous` are simulated; 1.4.0 kept running with the same container id | `results/qnx/dlive-summary.md` (R5 table); `replay/runs/dl-r5-bal-c3-m1-145523.json` (`run.policy_values`, `run.manifest_override`); `results/logs/dlive-dl-r5-bal-c3-m1-145523.txt` | E-Q |
| R6 | Second crash during recovery: as R4, then the HAM-restarted supervisor is SIGKILLed again after its CONTAIN, while the stop is in progress | **Shown live once (attempt 1).** Times after kill 1: restart 14.1 ms; DECISION `rollback` reason `recovery` 73.6 ms; CONTAIN 73.7 ms; kill 2 at 253.4 ms; restart 260.6 ms; the third process re-issued CONTAIN at 298.5 ms and the stop (its DONE was missing), and wrote ROLLED_BACK at 325.5 ms. The journal holds exactly one NOTE `recovery`, one DECISION `rollback` and one terminal record (RV-10); 1.4.0 kept its container id | `results/qnx/dlive-summary.md` (R6 table); `results/logs/r6-a1-journal-records.txt`; `replay/runs/dl-r6-bal-c1-a1-162858.json` | E-Q |
| E1 | `/dev/ballast` check: R1 Ballast arm (same manifest, CPU 1, worker period) while `ballastctl poll 10 …` read `/dev/ballast/status` on the target | ROLLED_BACK 126.9 ms after candidate start (earlier R1 Ballast runs: 100.8 and 120.0 ms); 10 late, 0 warn of 12 cycles before the decision; 0 late, 0 warn of 4566 cycles in the 45.65 s after containment; 215 status reads while the supervisor ran (read p50 121 µs, p99 505 µs). Tick overruns and decision-to-contain stayed in the range of the earlier runs, but VALIDATE-to-decision took 41.6 ms because no new gateway sample arrived for about 41 ms; the reader's share in that is not known, so the resource manager is opt-in (`--resmgr`) | `results/qnx/dlive-summary.md`; `results/logs/e1-decision-path.txt`; `replay/runs/dl-r1-bal-c1-e1rm-162547.json` | E-Q |

Host replay of the live journals (E-H on E-Q data): `tools/journal-replay-check.py results/raw/dlive` feeds each live
run's recorded core inputs (the canonical trace, one sequence per supervisor process) to the real core on the host and
compares every state transition, action and journal record: 14 of 16 runs are identical; the other two have identical
decision sequences (an early trial with an older configuration, and one timer value 2 µs apart).
See `results/qnx/journal-replay-check.md`.

In the live runs the supervisor `supervisor/ballastd.c` (root, FIFO 70 on CPU 2) drives the unchanged `core/` with
real events. Its CHECK verifies the package SHA-256, the target and the running 1.4.0 version. It stages and starts
the candidate with `qcmctl`, and judges `lka_steer` from the gateway's telemetry ring over the last 100 cycles. Its
rollback contains the candidate first (`SchedSet` of every candidate thread to priority 1), then stops it
(`qcmctl stop`, then `SIGKILL`). Route switching is simulated (no proxy in this build) and is labelled so in every log
and replay file. With the plan's hold-down (10 s) and rollback window (60 s) promoted runs end in WATCH, because a
harness run lasts at most about 63 s; only R5, with shorter demo values in its manifest, reached COMMITTED.
Every "x of 2000 cycles" count is the real number of `lka_steer` cycles (one per 10 ms, rows of `actuator_gw.csv`)
in the 20 s after candidate start, recounted from the raw files by `scripts/dlive-denominators.py`
(`results/logs/dlive-denominators.txt`); it is not a cap of the replay series. When the evidence already fails, the core leaves VALIDATE within about
0.1 ms, so the rollback decisions happen at VALIDATE entry.

### Measured platform results behind the scenarios (E-Q, PILOT where marked)

| What was measured | Result | Evidence | Class |
|---|---|---|---|
| rc2 (FIFO 60 worker) on CPU 1 beside `lka_steer` vs no candidate (6 trials each, 36000 cycles) | misses 8662 / 36000 with rc2 on CPU 1; 0 / 36000 with no candidate; 0 / 36000 for the same rc2 on CPU 3 (where `mirror_ctl` p99 rose from 1939 to 7980 µs, late 0 / 7200) | `results/qnx/a13-pilot.md` (groups C2, C0, R0-cpu3) | E-Q, PILOT |
| Containment: `SchedSet` lowers rc2's threads from a root FIFO 70 process on CPU 2 | OK in 34 of 34 attempts (op p50 46 µs, max 73 µs); no late `lka_steer` cycle in the 2 s after it in 30 of 30 slots; fails with `PROCMGR_AID_SCHEDULE` denied | `results/qnx/a15-containment.md` | E-Q, PILOT |
| Reaction probe: FIFO 70 thread on CPU 2 while rc2 runs on CPU 1 | wake latency p50 212 µs, max 1655 µs (no candidate: p50 174, max 858 µs) | `results/qnx/a14-p0.md`; `docs/PLATFORM_FACTS.md` A14 row | E-Q, PILOT |
| Consequence when the steering command stops (`kill -9 lka_steer`) | `actuator_gw` DEGRADED after 20 ms, UNAVAILABLE after 90 ms; the modelled car left the lane at +1214.2 ms | `results/qnx/a8/summary.md` (R-B) | E-Q, one run, illustrative plant |
| HAM restarts a killed process | 10 of 10 restarts | `results/logs/a4-bootid-ham-tests-2026-11-27.txt` | E-Q, informal |
| A package one payload byte different from the pinned one | refused: recomputed sha256 differs from the manifest digest | `results/logs/a11-tamper.txt` | E-H |
| Feasibility gate M5: declared interference beside the critical app | deadline misses 0 → 272 of 1000 cycles in the interference phase (about 10 s; the gate also ran 3000 cycles in 30 s) → 0 after the interferer stopped | `docs/gate/Ballast_Feasibility_Gate_Report_2026-11-27.md` §4 | E-Q, single run |

The other plan §15 scenarios (startup crash, readiness failure, UNKNOWN blocking, crash at each journal point,
post-promotion failure, vehicle mode change) are covered by the simulator and the host verification below (E-H/SIM).

## Verification summary (E-H, host)

| Check | Result | Evidence | Reproduce |
|---|---|---|---|
| Reference model: an independent re-derivation of the core from the SPEC text (Python), compared trace for trace with the real core | 41 input files, **0 divergences**, 0 excluded | `results/logs/stepc-q57-refcheck.txt`; `docs/REFMODEL.md` | `make ref-check` |
| Bounded explorer: every sequence of up to 3 events from 35 abstract symbols below 12 reached prefixes, 5 roots | 713891 sequences, 740918 explored events, core vs model identical, invariant failures 0 | `results/logs/stepc-q57-refcheck.txt`; `docs/REFMODEL.md` | `make ref-check` |
| Mutant bench: 19 mutants of `core/`, fixed in a list before they were run (`tests/ref/MUTANTS.md`) | **19 of 19 killed**, no survivor: every one by the existing tests, and every one by the model comparison (for 9 of them that second kill was measured before the explorer gained its boundary symbols and not re-run) | `results/logs/stepc-c6-mutants.txt`; `tests/ref/MUTANTS.md` | `python3 tests/ref/mutants.py OUT` |
| Fresh-clone `make verify-host` at 473c450 (13 steps: purity, spec trace, unit tests strict and ASan+UBSan, parser differential, journal, fuzz, simulator, scenarios, properties, coverage, reference model) | `# verify-host: PASS`, wall 244.1 s | `results/logs/stepc-q57-verify-host-clone.txt`; `docs/VERIFY.md` | `make verify-host` |
| Properties over the simulator campaigns (seeds 1..100) | invariant FAIL 0 (`P-1=0`); 31 runs with an unconfirmed rollback item, counted apart (`P-1_pass_with_unknown=31`) | `results/logs/stepc-q57-verify-host-clone.txt` | `make props` |

The reference model shares a model family with the core's author, so a mistake in the SPEC itself is not caught
(`docs/REFMODEL.md`). Each verify-host step and what it does not prove: [`docs/VERIFY.md`](docs/VERIFY.md).

## Proof of QNX use

| QNX feature | Where it is used |
|---|---|
| QNX Containers 1.0: `qcmgr`, `qrunc`, `qcmctl` (image import, pod/container create, start, stop, status) | `supervisor/ballast-eff.sh` (the supervisor's `qcmctl` helper); `image/snippets/system_files.custom`, `image/snippets/post_start.custom`; `scripts/import-images.sh`; `scripts/lib/a7ctr.sh`; `scripts/run-conditions.sh` |
| Container placement by `config.qnx.resources.cpu_affinity` hex runmask (0x2, 0x8) | `workloads/templates/`, `scripts/lib/render-config.py`; `config/manifests/telematics-1.5.0-rc2.steering.json`, `…comfort.json`; `scripts/a7-placement.sh` |
| Container image pipeline (static `qcc` binary, no base image) | `scripts/build-container-image.sh`, `workloads/images.def`, `workloads/images.lock.json` |
| `SCHED_FIFO` priorities and runmask + inherit mask with readback (`ThreadCtl(_NTO_TCTL_RUNMASK_GET_AND_SET_INHERIT)`) | `vehicle/common/bv_qnx.c`; `workloads/probes/wlat_probe.c`, `workloads/probes/fsync_probe.c` |
| `procmgr_ability()` (`PROCMGR_AID_PRIORITY`, `PROCMGR_AID_SCHEDULE`, `PROCMGR_AID_SIGNAL`, `AOP_LOCK`) | `supervisor/ballastd.c` (allowed and locked at startup); `vehicle/diag/contain_probe.c`; `workloads/probes/prio_probe.c` |
| Thread inspection and containment: `/proc/<pid>/as` + `devctl(DCMD_PROC_TIDSTATUS)`, `SchedGet` / `SchedSet` | `supervisor/ballastd.c`; `vehicle/diag/contain_probe.c`; `workloads/probes/inspect_probe.c` |
| QNX High Availability Manager (`ham_attach`, `ham_condition`, `ham_action_restart`, `HREARMAFTERRESTART`) | `workloads/probes/ham_probe.c`; `supervisor/ham_launch.c` (supervisor registration with `CONDDEATH`; live restart shown once, R4); `image/snippets/post_start.custom` (`on -C 0 ham`) |
| Native IPC: shared memory (`shm_open` in `/dev/shmem`), pulses (`MsgSendPulse`) | `vehicle/common/bv_qnx.c`, `vehicle/common/bv_shm.c`, `vehicle/lka_steer/lka_steer.c`, `vehicle/actuator_gw/actuator_gw.c` |
| Clock and timers: `clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME)`, `ClockPeriod`, `ClockCycles` | `vehicle/common/bv_qnx.c`; `vehicle/diag/wakeprobe.c`, `vehicle/diag/hiccup.c`, `vehicle/diag/tickset.c` |
| `mlockall`, `fsync` on `/data` | `supervisor/ballastd.c` (journal); `vehicle/common/bv_qnx.c`; `workloads/probes/fsync_probe.c` |
| Resource manager `/dev/ballast` (`ChannelCreate(_NTO_CHF_FIXED_PRIORITY)`, `dispatch_create_channel`, `resmgr_attach`, `iofunc_func_init`, `iofunc_attr_init`, extended OCB, deferred reply with `MsgReply` for blocking `events` reads, unblock handling) and its client `ballastctl` | `supervisor/ballast_rm.c` (opt-in with `ballastd --resmgr`; thread layout in `docs/ARCHITECTURE.md`); `tools/ballastctl.c` |
| `mkqnximage` target build and the `on -C` launcher | `scripts/build-image.sh`; `image/snippets/` |

Measured platform behaviour (with commands and raw outputs) is recorded in
[`docs/PLATFORM_FACTS.md`](docs/PLATFORM_FACTS.md). `scripts/proof-card.sh` prints one screen of it from the running
target (`uname -a`, `qcmctl container list`, the supervisor and vehicle processes with priority and CPU, the abilities
the supervisor locked, the last run's journal records); smoke output: `results/logs/proof-card-smoke.txt`.

## Build and run

Requirements: Ubuntu 24.04 host with KVM; **QNX SDP 8.0.5** installed at `~/qnx805` with QNX Containers and the HAM
package `com.qnx.qnx800.target.os_services.ham` (`scripts/build-image.sh` checks for it); QEMU x86_64; Docker (only
`docker import` / `docker save`, no buildx, no base image). Toolchain: `qcc -V gcc_ntox86_64` from the SDP; host
tests use gcc and Python 3.

```bash
# every terminal (never in ~/.bashrc)
source ~/qnx805/qnxsdp-env.sh

# host verification (no QNX needed)
make verify-host

# 1. build the QNX 8.0.5 target image (mkqnximage --type=qemu --arch=x86_64 --cpu=4 --ram=4G --data-size=4096)
scripts/build-image.sh
# 2. start QEMU in its own terminal
scripts/run-qemu.sh
# 3. after every QEMU start: restrict QEMU to host CPUs 0,2,4,6 and set the performance profile
scripts/pin-qemu.sh
scripts/pin-qemu.sh --verify          # must print TIMING-READY before any timing run
# 4. container images: static qcc -> tar --numeric-owner -> docker import -> docker save (pinned in a lock file)
scripts/build-container-image.sh telematics-agent-140
scripts/build-container-image.sh telematics-agent-150rc2
# 5. copy and import into the target (scp + qcmctl image import), idempotent
scripts/import-images.sh --all
scripts/import-images.sh --all --verify-only
# 6. native vehicle harness (lka_steer, actuator_gw, vehicle_plant)
scripts/build-qnx.sh
# target shell (key-only; the guest IP is resolved on every call)
scripts/target.sh ssh root 'qcmctl image list'
```

Live rollouts (supervisor and scenarios):

```bash
scripts/build-ballastd.sh                       # cross-build supervisor/ballastd.c into build/dlive/
scripts/dlive-run.sh setup                      # once per boot: copy binaries, start the previous version 1.4.0
scripts/dlive-run.sh run --scenario R1 --policy readiness_only --cpu 1
scripts/dlive-run.sh run --scenario R1 --policy ballast --cpu 1
scripts/dlive-run.sh run --scenario R2 --policy ballast --cpu 3
scripts/dlive-run.sh run --scenario R3 --policy ballast --cpu 3 --tampered
scripts/dlive-run.sh run --scenario R4 --policy ballast --cpu 1 --kill-in-validate --max-s 52   # HAM restart
scripts/dlive-run.sh run --scenario R5 --policy ballast --cpu 3 --dur 58 --max-s 50 --observe-s 5 \
    --hold-down-s 5 --rollback-window-s 10      # demo values in the manifest only (plan: 10 s, 60 s)
scripts/dlive-replay.py results/raw/dlive/<run_id> replay/runs/<run_id>.json   # one run's raw files -> replay JSON
scripts/dlive-summary.py                        # replay/runs/*.json -> results/qnx/dlive-summary.md
scripts/dlive-denominators.py                   # recount the 20 s cycle windows from the raw CSVs

# demo video helpers
scripts/proof-card.sh                           # one screen of QNX evidence from the target
scripts/demo-live.sh ballast                    # one R1 arm live, events only (or: readiness-only)
```

Every image rebuild wipes `/data`; run `scripts/import-images.sh --all` again afterwards.

## Next

- Real route proxy: switch traffic between 1.4.0 and the candidate instead of simulating `route_switch`.
- Wider crash matrix: supervisor kills at every journal boundary, not only the shown points (R4, R6).
- 30-trial campaign per scenario with the same preconditions, instead of one or two runs per scenario.
- Ballast Lab: a page to build a manifest, run it in the simulator and compare with the live replays.
- `acc_long`: a second protected function (longitudinal control) with its own profile and evidence.

## Limits

This is an emulated QEMU x86_64 target, not real automotive hardware, and QEMU timing is not hard-real-time proof.
Ballast covers timing and resource interference and failed health; it does not catch every kind of bad update. It is
not a safety certification; it is aligned with UN R156 / ISO 24089 concepts, not compliant with them. In the live runs
route switching and removal of the previous version are simulated (there is no traffic proxy), the one COMMITTED run
(R5) used shortened demo values for hold-down and rollback window, and every live scenario is one or two runs on one
guest boot (HAM crash recovery was shown once, R4, and a second crash during recovery once, R6). `/dev/ballast` is
opt-in and read-only, and was checked in one live run.

## Claims discipline

Numbers on this page are copied from script output under `results/` and cited by path. A claim not in
[`docs/CLAIMS.md`](docs/CLAIMS.md) is not made. No LLM or other non-deterministic component is in the promote or
rollback path.

## License

Apache License 2.0, see [`LICENSE`](LICENSE).
