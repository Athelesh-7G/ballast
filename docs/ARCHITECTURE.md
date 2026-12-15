# Ballast architecture on the QNX target

This page shows the processes that actually run in the QNX 8.0.5 guest (QEMU x86_64 with KVM, 4 vCPUs), with their
CPU, scheduling policy and priority. Each value cites the file it comes from. The design contract is
`PROJECT_PLAN.md` §5 and §5.2; measured platform facts are in `docs/PLATFORM_FACTS.md`.

The supervisor in the live runs is `supervisor/ballastd.c`, built by `scripts/build-ballastd.sh` into `build/dlive/`
and run by `scripts/dlive-run.sh`. It runs as root and places itself on CPU 2 at FIFO 70 with the same readback helper
as the harness (`bvq_place`). At startup it allows and locks `PROCMGR_AID_PRIORITY`, `PROCMGR_AID_SCHEDULE` and
`PROCMGR_AID_SIGNAL` with one `procmgr_ability()` call. It reads `lka_steer`'s evidence read-only from the gateway's
telemetry ring (`/dev/shmem/ballast_tele_gw`) on a 5 ms tick. Its `qcmctl` calls go through `supervisor/ballast-eff.sh`,
spawned at SCHED_OTHER priority 10. HAM registration is `supervisor/ham_launch.c` (`CONDDEATH` → restart); one live HAM restart
with journal recovery is recorded (R4 attempt 3, `results/qnx/dlive-summary.md`).

```mermaid
flowchart LR
  subgraph host["Host (Ubuntu 24.04): QEMU process mask = host CPUs 0,2,4,6"]
    cockpit["Ballast Cockpit (replay)"]
    recv["telemetry receiver<br/>scripts/telemetry-recv.py"]
  end
  subgraph guest["QNX 8.0.5 guest (QEMU x86_64, KVM, 4 vCPUs)"]
    subgraph cpu0["CPU 0: system"]
      ham["ham + Guardian<br/>runmask 0x1 (RR 10, two threads RR 253)"]
      daemons["qcmgr, qrunc, io-sock, devb-eide, sshd …<br/>not pinned: runmask 0xf, float over all CPUs"]
    end
    subgraph cpu1["CPU 1: steering core"]
      lka["lka_steer<br/>FIFO 60, period 10 ms, deadline 5 ms, warn 3100 µs"]
      candS["candidate container<br/>(only when its manifest says CPU 1, mask 0x2)"]
    end
    subgraph cpu2["CPU 2: control plane and vehicle twin"]
      sup["Ballast supervisor<br/>root, FIFO 70, abilities locked at startup"]
      gw["actuator_gw<br/>FIFO 64"]
      plant["vehicle_plant<br/>FIFO 20"]
      tele["ballast-telemetry<br/>FIFO 10"]
    end
    subgraph cpu3["CPU 3: comfort / apps core"]
      mirror["mirror_ctl<br/>FIFO 50, period 50 ms"]
      candC["candidate container<br/>(default home, mask 0x8)"]
    end
    shm[("shared region<br/>/dev/shmem, seqlock status")]
    journal[("journal on /data<br/>append-only, CRC-chained, fsync")]
  end
  lka -- "command pulse (MsgSendPulse)" --> gw
  lka --- shm
  gw --- shm
  plant --- shm
  mirror --- shm
  sup -- "reads timing + heartbeat" --> shm
  sup -- "write + fsync" --> journal
  sup -- "qcmctl import / create / start / stop" --> daemons
  daemons -- "QNX Containers 1.0<br/>cpu_affinity hex runmask" --> candS
  daemons --> candC
  ham -.->|"restarts on death (live in R4 and R6)"| sup
  tele -- "TCP" --> recv
  recv --> cockpit
```

## CPUs, priorities and privileges

| Guest CPU | Process | Policy / priority | Runs as | Source |
|---|---|---|---|---|
| 0 | `ham` + Guardian | runmask 0x1; ham threads RR 10, two threads RR 253; Guardian RR 10 | root | `docs/PLATFORM_FACTS.md` (A4 rows; `results/logs/a4-bootid-ham-tests-2026-11-27.txt`) |
| all (0xf) | `qcmgr` (10 threads RR 10), `qrunc` (8 threads RR 10), `io-sock`, `devb-eide` and the other daemons | not pinned | root | `docs/PLATFORM_FACTS.md` A6 residents row (`results/logs/a6-task3e-residents-raw-2026-11-27.txt`) |
| 1 | `lka_steer` (Lane Keeping, safety-relevant) | FIFO 60; period 10 ms, deadline 5 ms | root (fallback P-A8-2) | `config/functions.json`; `docs/VEHICLE_HARNESS.md` §2 |
| 1 | candidate container, when placed here | worker FIFO 60 (rc2) | uid 10 | `config/a13.json` C2; `config/manifests/telematics-1.5.0-rc2.steering.json` |
| 2 | Ballast supervisor | FIFO 70 | root | plan §5.2; FIFO 70 on CPU 2 measured for the probes `vehicle/diag/p0stub.c` and `vehicle/diag/contain_probe.c` (`results/qnx/a14-p0.md`, `results/qnx/a15-containment.md`) |
| 2 | `actuator_gw` | FIFO 64 | root | `config/functions.json`; `docs/VEHICLE_HARNESS.md` §2 |
| 2 | `vehicle_plant` | FIFO 20 | root (fallback P-A8-2) | `config/functions.json`; `docs/VEHICLE_HARNESS.md` §2 |
| 2 | `ballast-telemetry` | FIFO 10 (default `--prio`) | root | `docs/PLATFORM_FACTS.md` A10 placement row; `vehicle/telemetry/telemetry.c` header |
| 3 | `mirror_ctl` (comfort) | FIFO 50; period 50 ms, deadline 40 ms | root | `config/functions.json`; `docs/VEHICLE_HARNESS.md` §17 |
| 3 | candidate container, default placement | as its image | uid 10 | `config/manifests/telematics-1.5.0-rc2.comfort.json` |

Notes, each from the cited file:

- **Measured placement.** A native root `pidin` readback during A10 found `lka_steer` FIFO 60 runmask 0x2,
  `actuator_gw` FIFO 64 0x4, `vehicle_plant` FIFO 20 0x4, `mirror_ctl` FIFO 50 0x8 and `ballast_telemetry` FIFO 10 0x4
  (inherit masks equal) (`docs/PLATFORM_FACTS.md` A10 placement row; `results/qnx/a10/summary.json`).
- **Warning threshold.** The 3100 µs warning threshold was frozen from measured baseline data before any rc3 trial
  (`results/qnx/a13-warn-us.md`). The earlier A8 harness runs used 3 ms (`config/functions.json` `warn_ms`,
  `docs/VEHICLE_HARNESS.md` §1.1).
- **Placement is a hex runmask.** The container's `config.qnx.resources.cpu_affinity` holds a hex mask string:
  `0x2` = CPU 1, `0x4` = CPU 2, `0x8` = CPU 3 (plan §5.2, measured in A7: `scripts/a7-config-probe.sh`,
  `scripts/a7-placement.sh`). Normal manifests may place a candidate only on CPU 1 or 3
  (`config/functions.json` `allowed_candidate_cpus`); `0x4` is used only by the diagnostic manifest
  `config/diag-p0-rc2-cpu2.json`. Placement is a starting point, not a boundary: a contained process can change its own
  runmask (A7, `docs/PLATFORM_FACTS.md`). The OS-enforced boundary is priority: a non-root candidate is refused FIFO 70
  (EPERM) (`docs/PLATFORM_FACTS.md` A6 priority-abilities row).
- **Native processes pin themselves.** Every harness process sets its runmask and inherit mask, then its FIFO
  priority, and reads both back; it refuses to run on a mismatch (`vehicle/common/bv_qnx.c`, `docs/VEHICLE_HARNESS.md` §2).
- **HAM restart (shown live in R4, one restart, and R6, two restarts; one run each).** `ham_launch` attaches the supervisor with `ham_attach(…, pid -1, wrapper, 0)`,
  `CONDDEATH` and a restart action, both `HREARMAFTERRESTART`; CONDABNORMALDEATH did not fire on SIGKILL (attempt 2).
  CONDDEATH also restarts after a normal exit, so `ham_launch` detaches once the supervisor logs `ev=EXIT`; a restart
  that finds a terminal journal record exits with `recovery_refused` and changes nothing. `ham` starts at boot under `on -C 0` (`image/snippets/post_start.custom`). A process HAM starts
  inherits runmask 0x1, also after a restart (`results/logs/a7-ham-inherit-20261202-202228.txt`), so the supervisor
  re-pins itself to CPU 2 and reads the mask back before it raises its priority (plan §5.2).
- **Rollback order in the live supervisor.** First containment (`SchedSet` of every candidate thread to priority
  1), then `qcmctl container stop` with a 1.5 s deadline, then `kill(SIGKILL)`. The dying threads are lifted to
  priority 10, still below `lka_steer`'s 60, so the exit completes behind the FIFO 1 keep-hot load. The previous
  version 1.4.0 keeps running in its own container throughout (`results/qnx/dlive-summary.md`, column "1.4.0 unchanged").
- **Containment without `qcmgr`.** Lowering the rc2 worker's threads with `SchedSet` from a root FIFO 70 process on
  CPU 2 worked in 34 of 34 planned attempts and needs `PROCMGR_AID_SCHEDULE`
  (`results/qnx/a15-containment.md`).
- **Journal.** The supervisor's journal is a file on `/data`, written with `write` + `fsync`; its record format is
  `docs/JOURNAL_FORMAT.md`.
- **Route switch.** The plan's `ballast-proxy` is not part of the live runs; route switching is simulated and is
  listed in each replay file's `run.simulated` (`docs/REPLAY_SCHEMA.md`): `route_switch` in every live run
  (`results/qnx/dlive-summary.md`).
- **Shared region and pulses.** `lka_steer` publishes commands through a shared-memory ring in `/dev/shmem` and
  pulses `actuator_gw` with `MsgSendPulse` (`vehicle/lka_steer/lka_steer.c`, `vehicle/common/bv_qnx.c`). The status
  sections use a seqlock that readers open read-only (`docs/VEHICLE_HARNESS.md` §3, §17).
- **Telemetry.** `ballast-telemetry` reads the producer rings read-only and sends records over TCP (port 18300,
  `config/a10.json`) to the host receiver `scripts/telemetry-recv.py`.

## /dev/ballast: the supervisor's read-only resource manager (PROMPT 30, E1)

`supervisor/ballast_rm.c` adds a QNX resource manager to the supervisor (`ChannelCreate` + `dispatch_create_channel`,
`resmgr_attach`, `iofunc_func_init` / `iofunc_attr_init`, an extended OCB through `iofunc_funcs_t`). It is **opt-in**
(`ballastd --resmgr`; `scripts/dlive-run.sh --reader` passes it) because the one live check run could not rule out an
effect on the evidence path (see `results/qnx/dlive-summary.md` and `results/logs/e1-decision-path.txt`).

| Path | Content |
|---|---|
| `/dev/ballast/status` | one JSON object: run id, policy, core state, terminal and recovered flags, candidate and previous (name, version, previous container id), placement CPU and runmask, simulated route backend, last decision with its reason, `lka_steer` counts, durable journal record, supervisor pid and clock |
| `/dev/ballast/journal` | the last 64 journal records as text: the core's canonical-trace `AC … J` lines, the same records the supervisor writes to `/data` with `fsync`, with the durable record number |
| `/dev/ballast/events` | the supervisor's event-log lines; a read blocks until a new line exists (`O_NONBLOCK`: `EAGAIN`); the client's Ctrl-C is honoured through the unblock handler |

There is **no write path**: the core has no operator-abort event (`docs/SPEC.md` §4 lists START, CHECK, CMP, JD, JF,
SMP, MODE, TICK, CUNAV), so there is no `/dev/ballast/ctl`; a write returns `EROFS`. The client is `tools/ballastctl.c`
(`status`, `journal`, `events`, `wait` with exit codes 0 COMMITTED, 1 ROLLED_BACK, 2 REJECTED, 3 error, and `poll HZ S`).

Thread layout of the supervisor process (all on CPU 2: the runmask and inherit mask are set before any thread is created):

| Thread | Policy / priority | Blocks on |
|---|---|---|
| main: 5 ms tick, core step, effects, journal | FIFO 70 | its own absolute-time sleep; `fsync` after the effects of a step |
| evidence (candidate /health, alive, priority) | SCHED_OTHER 10 | HTTP with 300 ms timeouts; shares one record with main under a mutex |
| resource manager (`--resmgr`) | SCHED_OTHER 10; channel `_NTO_CHF_FIXED_PRIORITY`, so a client cannot raise it | `dispatch_block` with a 100 ms timeout |

Sharing rule (the decision path never waits for the resource manager): the main thread appends status and lines to a
ring only it touches, and once per tick calls `pthread_mutex_trylock` on a `PTHREAD_PRIO_INHERIT` mutex; if the lock is
busy it skips that tick's publication (counted as `rm_publish_skipped` in the status) and keeps the lines for the next
tick. The resource-manager thread holds the mutex only for a `memcpy` of the snapshot. Blocked `events` readers are
served when the 100 ms dispatch timeout fires, so the main thread never signals or waits for a reader.
