# Ballast

**Real-time-aware container updates for software-defined vehicles on QNX: Ballast judges each update by
the real-time loops it shares a computer with (lane-keeping steering in the demonstration), and on evidence contains the candidate in microseconds and rolls it back.**

[![License: Apache-2.0](https://img.shields.io/badge/license-Apache--2.0-blue.svg)](LICENSE)
[![QNX SDP 8.0.5](https://img.shields.io/badge/QNX%20SDP-8.0.5-0f766e.svg)](#run-it)
[![QNX Containers 1.0](https://img.shields.io/badge/QNX%20Containers-1.0-0f766e.svg)](#built-on-qnx)

[![Ballast Cockpit, run R1: the same update under Ballast and under readiness-only](docs/img/r1-hero.png)](https://ballast-qnx.vercel.app/cockpit/dist/index.html?story=r1)

**Live Cockpit:** <https://ballast-qnx.vercel.app/cockpit/dist/index.html?story=r1>, a browser replay of runs recorded
on QNX 8.0.5. A short guided tour starts on the first visit.

## Start here

1. Open the [Cockpit, run R1](https://ballast-qnx.vercel.app/cockpit/dist/index.html?story=r1) and press Play: two
   identical updates, two policies, two outcomes.
2. Read [The problem](#the-problem) and [What Ballast does](#what-ballast-does).
3. Check the numbers: [Evidence at a glance](#evidence-at-a-glance) and the claims register
   [`docs/CLAIMS.md`](docs/CLAIMS.md).
4. Reproduce it: `make verify-host` on any Linux host, then the [QNX build and run](#run-it).

## The problem

Vehicles now receive software over the air, and the computer that installs an update often runs safety-relevant
control loops too.

- Software fixes made up 82 of 356 US vehicle recalls in 2023, in an analysis of a decade of NHTSA recall data
  ([source](https://tech.slashdot.org/story/24/09/25/0018219/car-software-patches-are-over-20-of-recalls-study-finds)).
- Driver-assistance and steering software is recalled and repaired over the air: NHTSA campaign 23V838 covered
  2,031,220 vehicles (driver-assistance software) and campaign 23V085 covered 362,758 vehicles (automated steering),
  both with an over-the-air remedy
  ([23V838](https://api.nhtsa.gov/recalls/campaignNumber?campaignNumber=23V838),
  [23V085](https://api.nhtsa.gov/recalls/campaignNumber?campaignNumber=23V085)).
- A defect can be tied to one installed software version: NHTSA campaign 21V846 covered 11,728 vehicles on one
  software release, with false forward-collision warnings or unexpected automatic braking
  ([21V846](https://api.nhtsa.gov/recalls/campaignNumber?campaignNumber=21V846)).
- UN Regulation No. 156 requires a software update management system for new EU vehicle type approvals from
  7 July 2024 and for new complete vehicles from 7 July 2026
  ([UK Vehicle Certification Agency](https://www.vehicle-certification-agency.gov.uk/connected-and-automated-vehicles/cyber-security-and-software-updating/)).

An update can look healthy to the platform, started and answering its health check, while it starves
the real-time loops it shares a computer with (lane-keeping steering in the demonstration) of CPU time. Sources and retrieval dates: [`docs/PROBLEM_SOURCES.md`](docs/PROBLEM_SOURCES.md).

## What Ballast does

Ballast is a QNX-native rollout supervisor on QNX SDP 8.0.5 and QNX Containers 1.0. It installs a container update and
judges it by the real-time loops it shares a computer with (lane-keeping steering in the demonstration: `lka_steer`, 10 ms period, 5 ms deadline). It checks the package first
(digest, target, running version, vehicle mode, placement), stages and starts the candidate with QNX Containers, and
reads every steering cycle's verdict from the actuator gateway. When the evidence fails, a deterministic C11 core
decides, the decision is journaled with `fsync`, and the supervisor contains the candidate (`SchedSet` of every
candidate thread to priority 1), stops it and rolls back; the previous version keeps serving throughout. When the
evidence holds through hold-down and the rollback window, the candidate is promoted and committed. If the supervisor
is killed mid-update, QNX HAM restarts it and it recovers from the journal.

In run R1 the same bad update ran beside the steering loop under two policies: **readiness-only promoted it and Lane
Keeping degraded; Ballast rolled it back and Lane Keeping stayed active.** The
generated numbers are in [Evidence at a glance](#evidence-at-a-glance).

## The six recorded runs

| Run | What it shows | Cockpit |
|---|---|---|
| **R1 Matched pair** | Same update on the steering core under two policies: Ballast (judges by steering-loop timing) and readiness-only (judges by container readiness) | [open R1](https://ballast-qnx.vercel.app/cockpit/dist/index.html?story=r1) |
| **R2 Core placement** | The same update on CPU 1 (steering core) and on CPU 3 | [open R2](https://ballast-qnx.vercel.app/cockpit/dist/index.html?story=r2) |
| **R3 Tampered package** | A modified package is rejected at the first check, before anything starts | [open R3](https://ballast-qnx.vercel.app/cockpit/dist/index.html?story=r3) |
| **R4 Crash mid-update** | The supervisor is killed during the update; HAM restarts it and Ballast recovers and rolls back | [open R4](https://ballast-qnx.vercel.app/cockpit/dist/index.html?story=r4) |
| **R5 Update on CPU 3** | The same update placed away from the steering core is committed | [open R5](https://ballast-qnx.vercel.app/cockpit/dist/index.html?story=r5) |
| **R6 Double crash** | A second crash during recovery still ends in one rollback decision and one outcome | [open R6](https://ballast-qnx.vercel.app/cockpit/dist/index.html?story=r6) |

Every run was recorded on the QNX 8.0.5 target and replays in the Cockpit from [`replay/runs/`](replay/runs/)
(format: [`docs/REPLAY_SCHEMA.md`](docs/REPLAY_SCHEMA.md)). `?present=1` gives the layout for screen recording.

## Built on QNX

| QNX technology | How Ballast uses it | File or function |
|---|---|---|
| QNX SDP 8.0.5, `qcc` | every target binary is built static with `qcc -V gcc_ntox86_64` | [`scripts/build-ballastd.sh`](scripts/build-ballastd.sh), [`scripts/build-qnx.sh`](scripts/build-qnx.sh) |
| QNX Containers 1.0 (`qcmgr`, `qrunc`, `qcmctl`) | image import, pod and container lifecycle for the candidate and the previous version | [`supervisor/ballast-eff.sh`](supervisor/ballast-eff.sh), [`scripts/import-images.sh`](scripts/import-images.sh) |
| `cpu_affinity` runmask placement | the deployment manifest places the candidate on CPU 1 (`0x2`) or CPU 3 (`0x8`); CHECK verifies the placement | [`workloads/templates/`](workloads/templates/), [`scripts/lib/render-config.py`](scripts/lib/render-config.py) |
| `SCHED_FIFO` priorities and runmasks | `lka_steer` FIFO 60 on CPU 1, supervisor FIFO 70 on CPU 2; runmask and inherit mask read back | [`vehicle/common/bv_qnx.c`](vehicle/common/bv_qnx.c) |
| Process abilities, `procmgr_ability()` | the supervisor keeps `PROCMGR_AID_PRIORITY`, `PROCMGR_AID_SCHEDULE`, `PROCMGR_AID_SIGNAL` and locks them at startup | [`supervisor/ballastd.c`](supervisor/ballastd.c) |
| Thread inspection and `SchedSet` | containment: every candidate thread found through `/proc/<pid>/as` and `DCMD_PROC_TIDSTATUS`, lowered to priority 1 | [`supervisor/ballastd.c`](supervisor/ballastd.c), [`vehicle/diag/contain_probe.c`](vehicle/diag/contain_probe.c) |
| High Availability Manager | `ham_attach` with `CONDDEATH` and a restart action; the restarted supervisor recovers from the journal (runs R4, R6) | [`supervisor/ham_launch.c`](supervisor/ham_launch.c) |
| Resource manager (`dispatch`, `iofunc`) | `/dev/ballast/{status,journal,events}`, read-only and opt-in, with the client `ballastctl` | [`supervisor/ballast_rm.c`](supervisor/ballast_rm.c), [`tools/ballastctl.c`](tools/ballastctl.c) |
| Native IPC: shared memory, pulses | `lka_steer` pulses the actuator gateway; per-cycle verdicts reach the supervisor through a shared-memory ring | [`vehicle/common/bv_shm.c`](vehicle/common/bv_shm.c), [`vehicle/actuator_gw/actuator_gw.c`](vehicle/actuator_gw/actuator_gw.c) |
| `fsync` on `/data`, `mlockall` | write-ahead journal with CRC-32C chaining | [`supervisor/ballastd.c`](supervisor/ballastd.c), [`parse/src/journal.c`](parse/src/journal.c) |
| `mkqnximage` | the QEMU x86_64 target image with the container runtime and HAM | [`scripts/build-image.sh`](scripts/build-image.sh), [`image/snippets/`](image/snippets/) |

Every QNX feature with its measured behaviour, command and raw output: [`docs/PLATFORM_FACTS.md`](docs/PLATFORM_FACTS.md).
`scripts/proof-card.sh` prints one screen of it from the running target.

<!-- term-proof-card: add docs/img/term-proof-card.png here (terminal screenshot of scripts/proof-card.sh) -->

## Architecture

[![Ballast: every update judged by the real-time loops it shares a computer with](docs/img/architecture.png)](docs/img/architecture.svg)

The update lands on the vehicle computer beside the lane-keeping loop it could hurt; the candidate shares CPU 1 with
`lka_steer`. The numbered steps follow one update: (1) CHECK of the package; (2) stage and start with `qcmctl`;
(3) the steering gateway's verdict for every cycle reaches the supervisor's evidence window; (4) the core decides and
the decision is journaled first; (5) on failed evidence, containment with `SchedSet` and stop; (6) rolled back, or
promoted and committed. The decision logic in [`core/`](core/) is pure C11 with no clock, I/O,
allocation or OS call: `step(state, event, now)`. The same source runs in the supervisor, the simulator
([`sim/`](sim/)) and the host tests; effects live in adapters. Process, CPU and priority map with sources:
[`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md); specification: [`docs/SPEC.md`](docs/SPEC.md).

## Evidence at a glance

Generated by [`scripts/readme-glance.py`](scripts/readme-glance.py) from
[`results/qnx/dlive-summary.md`](results/qnx/dlive-summary.md). The *readiness-only* arm models the health gating QNX
Containers provides today: the update is gated on its own health check (`postStart` failures warn, and
`cpu_affinity` is a placement mask).

<!-- glance:begin -->
| Run | What happened on the QNX target (E-Q, from [`results/qnx/dlive-summary.md`](results/qnx/dlive-summary.md)) | Replay |
|---|---|---|
| R1 | Same bad update rc2 beside `lka_steer` on CPU 1, two matched pairs. Readiness-only: promoted, 560 late of 2000 cycles and 430 late of 2000 cycles in the 20 s after start. Ballast: ROLLED_BACK 100.8 ms and 120.0 ms after start, 2 late of 2000 cycles and 0 late of 2000 cycles in the same window | [`?story=r1`](https://ballast-qnx.vercel.app/cockpit/dist/index.html?story=r1) |
| R2 | Same rc2, Ballast policy: on CPU 1 ROLLED_BACK 101.9 ms after start; on CPU 3 (beside `mirror_ctl`) promoted after 27651.9 ms with 0 late of 2000 cycles, run ended in WATCH | [`?story=r2`](https://ballast-qnx.vercel.app/cockpit/dist/index.html?story=r2) |
| R3 | Tampered package: REJECTED at CHECK (`digest_mismatch`); nothing imported or staged | [`?story=r3`](https://ballast-qnx.vercel.app/cockpit/dist/index.html?story=r3) |
| R4 | Supervisor SIGKILLed after starting rc2; QNX HAM restarted it 11.9 ms after the kill; recovery rollback, ROLLED_BACK at 1117.7 ms (attempt 3; attempts 1 and 2 failed and are kept) | [`?story=r4`](https://ballast-qnx.vercel.app/cockpit/dist/index.html?story=r4) |
| R5 | Same rc2 placed on CPU 3, away from steering: PROMOTE 5.77 s and COMMITTED 15.89 s after start, **demo timers** hold_down_s 5, rollback_window_s 10 (plan: 10, 60); simulated: route_switch, remove_previous; `mirror_ctl` not judged live | [`?story=r5`](https://ballast-qnx.vercel.app/cockpit/dist/index.html?story=r5) |
| R6 | Second SIGKILL during recovery (253.4 ms after kill 1); third process finished: ROLLED_BACK at 325.5 ms, 1 rollback DECISION and 1 terminal record in the journal | [`?story=r6`](https://ballast-qnx.vercel.app/cockpit/dist/index.html?story=r6) |

Project history (from `git log`): first commit on 27 Nov 2026.
<!-- glance:end -->

<!-- hero:begin -->
| R4: supervisor killed, HAM restart, recovery | R5: committed on CPU 3 |
|---|---|
| [![R4 replay](docs/img/r4-recovered.png)](https://ballast-qnx.vercel.app/cockpit/dist/index.html?story=r4) | [![R5 replay](docs/img/r5-committed.png)](https://ballast-qnx.vercel.app/cockpit/dist/index.html?story=r5) |

Renders of the Cockpit from the replay files in [`replay/runs/`](replay/runs/).
<!-- hero:end -->

<!-- term-demo-live: add docs/img/term-demo-live.png here (terminal screenshot of scripts/demo-live.sh ballast) -->

### Full results on the QNX target (E-Q)

Every row is from [`results/qnx/dlive-summary.md`](results/qnx/dlive-summary.md) (generated by
`scripts/dlive-summary.py` from `replay/runs/*.json`); per-run logs are `results/logs/dlive-<run_id>.txt`. Every run
was TIMING-READY before and after (QEMU pinned to host CPUs 0,2,4,6, turbo off, performance profile, thermal-throttle
delta 0), and the previous version 1.4.0 kept running in every run. "late" means the gateway saw no fresh steering
command by the 5000 µs deadline; "warn" means e2e > 3100 µs. Every "x of 2000 cycles" count is the real number of
`lka_steer` cycles (one per 10 ms) in the 20 s after candidate start, recounted from the raw files by
`scripts/dlive-denominators.py` ([`results/logs/dlive-denominators.txt`](results/logs/dlive-denominators.txt)).

| # | Scenario | Result | Evidence | Class |
|---|---|---|---|---|
| R1 | Same bad update `telematics-agent` 1.5.0-rc2 on CPU 1, two matched pairs (same `match_key`): readiness-only policy vs Ballast policy | **Readiness-only** promoted rc2 and never aborted: 560 and 430 late of 2000 `lka_steer` cycles each in the 20 s after candidate start, Lane Keeping went ACTIVE → DEGRADED → UNAVAILABLE at the gateway. **Ballast** rolled back 100.8 ms and 120.0 ms after candidate start (`rollback:evidence_fail`): 2 and 0 late of 2000 cycles each in the 20 s after candidate start; 0 late of 4587 and 4582 cycles in the 45.87 and 45.81 s after containment, Lane Keeping stayed ACTIVE; containment 61 and 71 µs, forced kill 1904 and 1889 µs | `results/qnx/dlive-summary.md`; `replay/runs/dl-r1-rdy-c1-m1-140023.json`, `dl-r1-rdy-c1-m2-140941.json`, `dl-r1-bal-c1-m1-140151.json`, `dl-r1-bal-c1-m2-141108.json` | E-Q |
| R2 | Same rc2 image under the Ballast policy, two placement manifests: beside `lka_steer` on CPU 1 vs beside `mirror_ctl` on CPU 3 | CPU 1: rolled back 101.9 ms after start (0 late, 7 warn of 10 cycles in the 0.1 s decision window; 0 late of 4588 cycles in the 45.87 s after containment). CPU 3: promoted after 27651.9 ms with 0 late and 0 warn of 2000 `lka_steer` cycles in the 20 s after candidate start; the 10 s hold-down restarted after short UNKNOWN (incomplete-window) episodes. The run ended in WATCH, not COMMITTED. An earlier CPU 3 attempt (`dl-r2-bal-c3-m1-140515`) is invalid: the harness refused its 100 s duration and the supervisor failed closed (ROLLED_BACK, `offcpu_protected_unknown`; `results/logs/dlive-progress.txt`) | `results/qnx/dlive-summary.md`; `replay/runs/dl-r2-bal-c1-m1-140714.json`, `dl-r2-bal-c3-m2-141336.json` | E-Q |
| R3 | Tampered 1.5.0 package | REJECTED at CHECK, reason `digest_mismatch`; nothing imported or staged | `results/qnx/dlive-summary.md`; `replay/runs/dl-r3-bal-c3-m1-140827.json` | E-Q |
| R4 | Supervisor killed (SIGKILL) right after it started rc2 on CPU 1, restarted by QNX HAM, recovers | **Shown live in attempt 3, one run.** HAM (`CONDDEATH` → restart) started the supervisor again 11.9 ms after the kill. The new process read the journal, ran `core_recover`, wrote NOTE `recovery` and DECISION `rollback` reason `recovery` 83.9 ms after the kill, contained rc2 at 84.0 ms and reached ROLLED_BACK at 1117.7 ms (graceful stop timed out, then SIGKILL). 1.4.0 kept its container id. `lka_steer`: 0 late, 3 warn of 2000 cycles in the 20 s after candidate start. Earlier attempts failed: attempt 1 `ham_attach` EINVAL (command line too long); attempt 2 used the abnormal-death condition and HAM did not restart after SIGKILL (432 late of 2000 cycles in 20 s while rc2 ran unsupervised) | `results/qnx/dlive-summary.md` (R4 table); `replay/runs/dl-r4-bal-c1-a3-145352.json`, `dl-r4-bal-c1-a2-142056.json`; `results/logs/dlive-dl-r4-bal-c1-a1-141459.txt`, `…-a2-142056.txt`, `…-a3-145352.txt` | E-Q |
| R5 | An update reaches COMMITTED: the same rc2 placed beside `mirror_ctl` on CPU 3, away from steering, Ballast policy | **COMMITTED**: PROMOTE 5.77 s and COMMITTED 15.89 s after candidate start, 0 late and 0 warn of 2000 `lka_steer` cycles in the 20 s after start. **Demo values set in the manifest only:** `hold_down_s` 5 and `rollback_window_s` 10 (plan defaults 10 s and 60 s), so the rollout fits inside one harness run (≤ 63 s). `route_switch` and `remove_previous` are simulated; 1.4.0 kept running with the same container id | `results/qnx/dlive-summary.md` (R5 table); `replay/runs/dl-r5-bal-c3-m1-145523.json` (`run.policy_values`, `run.manifest_override`); `results/logs/dlive-dl-r5-bal-c3-m1-145523.txt` | E-Q |
| R6 | Second crash during recovery: as R4, then the HAM-restarted supervisor is SIGKILLed again after its CONTAIN, while the stop is in progress | **Shown live once (attempt 1).** Times after kill 1: restart 14.1 ms; DECISION `rollback` reason `recovery` 73.6 ms; CONTAIN 73.7 ms; kill 2 at 253.4 ms; restart 260.6 ms; the third process re-issued CONTAIN at 298.5 ms and the stop (its DONE was missing), and wrote ROLLED_BACK at 325.5 ms. The journal holds exactly one NOTE `recovery`, one DECISION `rollback` and one terminal record (RV-10); 1.4.0 kept its container id | `results/qnx/dlive-summary.md` (R6 table); `results/logs/r6-a1-journal-records.txt`; `replay/runs/dl-r6-bal-c1-a1-162858.json` | E-Q |
| E1 | `/dev/ballast` check: R1 Ballast arm (same manifest, CPU 1, worker period) while `ballastctl poll 10 …` read `/dev/ballast/status` on the target | ROLLED_BACK 126.9 ms after candidate start (earlier R1 Ballast runs: 100.8 and 120.0 ms); 10 late, 0 warn of 12 cycles before the decision; 0 late, 0 warn of 4566 cycles in the 45.65 s after containment; 215 status reads while the supervisor ran (read p50 121 µs, p99 505 µs). Tick overruns and decision-to-contain stayed in the range of the earlier runs, but VALIDATE-to-decision took 41.6 ms because no new gateway sample arrived for about 41 ms; the reader's share in that is not known, so the resource manager is opt-in (`--resmgr`). Lane Keeping went briefly DEGRADED and UNAVAILABLE at the gateway in this run (10 late of 2000 cycles in the 20 s after start); the read counts and times are in the replay file's `resmgr_reader` block | `results/qnx/dlive-summary.md`; `results/logs/e1-decision-path.txt`; `replay/runs/dl-r1-bal-c1-e1rm-162547.json` | E-Q |

In the live runs the supervisor [`supervisor/ballastd.c`](supervisor/ballastd.c) (root, FIFO 70 on CPU 2) drives the
unchanged `core/` with real events. When the evidence already fails at VALIDATE entry, the core decides almost at
once ([`results/logs/e1-decision-path.txt`](results/logs/e1-decision-path.txt): VALIDATE to decision 0.1 ms and 8.1 ms
in the R1 Ballast runs, 41.6 ms in E1). A `demo-live.sh ballast` run rolls back with `evidence_fail` when a
steering-loop warning is already in the evidence window at the decision, and with `protected_evidence_unknown` when
the steering loop's unknown-evidence timer (`unknown_reaction_ms`) expires first ([`docs/SPEC.md`](docs/SPEC.md) §7.4).

### Platform measurements behind the runs (E-Q, PILOT where marked)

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
post-promotion failure, vehicle mode change) are covered by the simulator and the host verification (E-H/SIM).

## Engineering rigor

| Check | Result | Evidence |
|---|---|---|
| Reference model: the core re-derived from [`docs/SPEC.md`](docs/SPEC.md) in Python, compared trace for trace with the real core | 41 input files, **0 divergences** | [`results/logs/stepc-q57-refcheck.txt`](results/logs/stepc-q57-refcheck.txt), [`docs/REFMODEL.md`](docs/REFMODEL.md) |
| Bounded explorer: every sequence of up to 3 events from 35 abstract symbols | **713891 sequences**, 740918 explored events, core and model identical, 0 invariant failures | [`results/logs/stepc-q57-refcheck.txt`](results/logs/stepc-q57-refcheck.txt) |
| Mutant bench: 19 mutants of `core/`, listed before they were run | **19 of 19 killed** by the existing tests | [`tests/ref/MUTANTS.md`](tests/ref/MUTANTS.md), [`results/logs/stepc-c6-mutants.txt`](results/logs/stepc-c6-mutants.txt) |
| Journal replay: each live QNX journal's recorded core inputs fed to the real core on the host | **14 of 16 runs identical** record for record; the other two have identical decision sequences (an older configuration digest; one timer value 30000754 µs live vs 30000752 µs on the host) | [`results/qnx/journal-replay-check.md`](results/qnx/journal-replay-check.md) |
| Journal durability cost: `write()` then `fsync()` of a 256 B record on `/data`, 10 Hz, idle | pooled n=1797: p50 6744 µs, p99 8468 µs, max 16125 µs | [`docs/PLATFORM_FACTS.md`](docs/PLATFORM_FACTS.md) (A6 row), raw [`results/raw/a6/`](results/raw/a6/) |
| Line coverage (gcov) | core 1893 of 1912 lines (99.01%), parsers 1109 of 1116 (99.37%); every line never executed is classified | [`docs/COVERAGE.md`](docs/COVERAGE.md), [`docs/COVERAGE_CLASSIFICATION.md`](docs/COVERAGE_CLASSIFICATION.md) |
| Invariants and safety concept | 13 executable invariants BI-1 to BI-13, each mapped to its check; hazards and mitigations mapped to invariants and tests | [`docs/INVARIANTS.md`](docs/INVARIANTS.md), [`docs/TRACE.md`](docs/TRACE.md), [`docs/SAFETY_CONCEPT.md`](docs/SAFETY_CONCEPT.md) |
| Simulator properties, seeds 1 to 100 | invariant FAIL 0 | [`results/logs/stepc-q57-verify-host-clone.txt`](results/logs/stepc-q57-verify-host-clone.txt) |
| Fresh-clone `make verify-host` at f0b5af9 (13 steps: purity, spec trace, unit tests strict and ASan+UBSan, parser differential, journal, fuzz, simulator, scenarios, properties, coverage, reference model) | `# verify-host: PASS`, wall 886.5 s | [`results/logs/p31-verify-host-clone.txt`](results/logs/p31-verify-host-clone.txt), [`docs/VERIFY.md`](docs/VERIFY.md) |

The 16 replayed journals are the 12 runs in `replay/runs/` plus 4 runs without a replay file: the trials `t1` and `p1`,
the `demo` run, and the invalid R2 attempt `dl-r2-bal-c3-m1-140515` (its harness refused a 100 s duration).

Every public claim is registered with its evidence file in [`docs/CLAIMS.md`](docs/CLAIMS.md); numbers come from
scripts and result files under `results/`. Evidence classes: **E-Q** measured in the QNX 8.0.5 guest, **E-H** host
build and tests, **SIM** the deterministic simulator. The engineering contract is
[`PROJECT_PLAN.md`](PROJECT_PLAN.md); the feasibility gate is in [`docs/gate/`](docs/gate/).

## Codelab

A stand-alone QNX 8.0 codelab walks through the same techniques step by step: [`docs/codelab/`](docs/codelab/README.md).

## Run it

**Host quick start** (no QNX needed):

```bash
make verify-host                      # the 13 host checks
python3 -m http.server 8080           # then open http://localhost:8080/cockpit/dist/index.html?story=r1
```

**On QNX:**

- **QNX version:** QNX SDP 8.0.5 with QNX Containers 1.0 (and the HAM package
  `com.qnx.qnx800.target.os_services.ham`, which `scripts/build-image.sh` checks for), installed at `~/qnx805`.
- **Target:** QEMU x86_64 under KVM, 4 vCPUs, 4 GB RAM, built with `mkqnximage`.
- **Toolchain:** `qcc -V gcc_ntox86_64`, static binaries (`-static`).
- **Host:** Ubuntu 24.04 with KVM; Docker (only `docker import` / `docker save`, no buildx, no base image); gcc and
  Python 3 for the host tests.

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

## Repository map

| Path | Contents |
|---|---|
| [`core/`](core/) | deterministic rollout core, pure C11 |
| [`parse/`](parse/) | manifest and journal parsers |
| [`sim/`](sim/) | seeded simulator around the same core |
| [`supervisor/`](supervisor/) | `ballastd` (QNX supervisor), HAM launcher, `/dev/ballast` resource manager |
| [`vehicle/`](vehicle/) | `lka_steer`, `actuator_gw`, `vehicle_plant`, `mirror_ctl`, diagnostics |
| [`workloads/`](workloads/) | candidate images (`telematics-agent`), container templates, platform probes |
| [`tools/`](tools/) | `ballastctl`, journal dump and journal replay check |
| [`config/`](config/) | function profiles and deployment manifests |
| [`image/`](image/) | `mkqnximage` snippets for the target |
| [`scripts/`](scripts/) | build, target, run, replay and report scripts |
| [`tests/`](tests/) | unit, property, fuzz, reference-model and mutant tests |
| [`replay/`](replay/), [`cockpit/`](cockpit/), [`site/`](site/) | recorded runs, the Cockpit replay UI, the project site |
| [`results/`](results/) | measured results, logs and summaries |
| [`docs/`](docs/) | specification, architecture, claims, traceability, coverage, platform facts, codelab |

## Limits

The results are recorded on QNX 8.0.5 in QEMU x86_64 under KVM on a laptop, so the timing shows behaviour on an
emulated target and is no hard-real-time proof. Ballast covers timing and resource interference and failed health;
other kinds of bad update are out of its scope. It follows UN R156 and ISO 24089 concepts and carries no safety
certification or compliance claim. It is one target: a local staged blue-green rollout on one ECU.
<!-- limit:begin -->
Ballast acts on evidence, so late cycles before the decision are included in the numbers: in R1 pair 1 the Ballast run had 2 late of 2000 cycles in the 20 s after start.
<!-- limit:end -->
Each live scenario is one or two runs on two guest boots: R1 has two matched pairs, HAM crash recovery was shown in one
run (R4) and a second crash during recovery in one run (R6). Route switching and removal of the previous version are
simulated (there is no traffic proxy in this build). The one committed run (R5) used shortened demo values for
hold-down and rollback window (5 s and 10 s; plan 10 s and 60 s), because a harness run lasts at most about 63 s;
with the plan values, promoted runs end in WATCH. The plan's full crash-point and fault-matrix campaigns (CP-1 to CP-18, F-01 to F-21, 30 trials per scenario) are
the next step; R4 and R6 exercise supervisor-kill recovery live on QNX, and the simulator covers the sim-injectable
faults on the host. `lka_steer` is judged live; `mirror_ctl` is not monitored live
(the simulator judges it). `/dev/ballast` is opt-in and read-only and was checked in one live run. The reference model shares a model
family with the core's author, so a mistake in the SPEC itself is outside what it can catch. The decision path is
AI-free by design: no LLM or other non-deterministic component is in the promote or rollback path.

## Built with

Built with Claude Code and Claude, directed by the author; commits carry a `Co-Authored-By` trailer.

## License

Apache License 2.0, see [`LICENSE`](LICENSE).
