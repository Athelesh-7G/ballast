# Plan change proposals: proposed changes to the frozen `PROJECT_PLAN.md`, each with evidence, impact and options, awaiting approval.

All proposals below are from A6 (27 Nov 2026). None is applied; each awaits approval. Evidence pointers are rows in `docs/PLATFORM_FACTS.md` and logs under `results/logs/`.

## P-A6-1: CPU 0 is not where the system daemons run (plan §5.2 topology table)

- **Evidence:** `results/logs/a6-task3e-residents-raw-2026-11-27.txt` and the A6 "System residents" row. Only `ham` and its Guardian have runmask 0x1 (we start them with `on -C 0`). `io-sock` (49 threads, RR 21), `devb-eide` (RR 10/21), `pci-server`/`io-usb-otg` (RR 21), `qcmgr`, `qrunc`, `slogger2`, `pipe`, `sshd`, shells and `dumper` (one thread at RR 253) all have runmask 0xf, i.e. they can run on CPU 1 (`lka_steer`) and CPU 2 (control plane).
- **Plan text affected:** §5.2 "CPU 0: kernel services, io-sock, qcmgr, qrunc, ham + Guardian, shell/ssh".
- **Impact:** nothing is broken today. A lower-priority thread cannot delay a higher-priority one through CPU time, so at their base priorities (RR ≤ 21) these daemons do not preempt `lka_steer` (FIFO 60). But the topology table overstates the isolation. `dumper`'s RR 253 thread can preempt anything when it runs, and server threads usually take on a client's priority while serving a message, so a FIFO 65 client's request can be served on any CPU at 65 [UNVERIFIED].
- **Options:** (a) pin the daemons we start ourselves (`qrunc`, `qcmgr`) with `on -C 0` in `image/snippets/post_start.custom`, and pin SDP-started daemons at boot with `slay -C 0 <name>` (the `on` doc says "to change the masks for threads that are already running, use slay"; the exact `slay` flags and their effect are [UNVERIFIED]); (b) keep the measured placement and restate §5.2 as "system daemons float on all CPUs; protection relies on priority ordering", with R0/R1 measuring the effect; (c) (a) for qcmgr/qrunc only, plus (b) for the SDP-started drivers.
- **Recommendation:** (c), then measure in R0 (A13) whether `lka_steer` misses change.

## P-A6-2: inspection abilities and runmask evidence (plan §5.2 "Two separate verifications"; table row "Supervisor monitor … may then drop UID")

- **Evidence:** A6 "Thread inspection matrix" and "Runmask readback conclusion" rows (`results/logs/a6-task3-probes-2026-11-27.txt`). The plan says inspecting another UID's process needs `PROCMGR_AID_SCHEDULE`. Measured with secure procfs on: `SchedGet` works with SCHEDULE alone, but enumerating threads via `/proc/<pid>/as` + `DCMD_PROC_TIDSTATUS` **also needs `PROCMGR_AID_XPROCESS_MEM_READ`**, even for a process with the same UID. The per-thread runmask is readable cross-process with `ThreadCtlExt(pid, tid, _NTO_TCTL_RUNMASK_GET_AND_SET, &0)` **as root**, but **not** as non-root even with SCHEDULE + XPROCESS_MEM_READ + XPROCESS_DEBUG (EPERM).
- **Impact:** if the supervisor drops UID as §5.2 allows, it can still read policy and priority (with SCHEDULE + XPROCESS_MEM_READ), but it **cannot** produce `inspected` placement evidence. Placement would then fall back to `declared` + `self_reported`. Together with R-A5-2 (qcmctl needs root), this argues for keeping a root component.
- **Options:** (a) the supervisor monitor/inspection stays root, keeping `PROCMGR_AID_PRIORITY` and denying unneeded abilities instead of dropping UID; (b) the supervisor drops UID, and a small root helper serves the runmask reads and qcmctl calls over a local channel; (c) the supervisor drops UID, and placement is reported as `declared` + `self_reported` only (the plan's fallback).
- **Recommendation:** (a) for the hackathon scope (least new code; keeps `inspected` evidence possible). Add `PROCMGR_AID_XPROCESS_MEM_READ` to the abilities list in §5.2 in any case.

## P-A6-3: fsync cost and where its work runs (plan §7.2, §7.5 step 4, §5.2 "Supervisor I/O thread FIFO 65")

- **Evidence:** A6 "fsync cost" row (`results/raw/a6/*.csv`, `results/logs/a6-task4-fsync-2026-11-27.txt`). With nothing else writing: p50 6.7 ms, p99 8.5 ms, max 16 ms. With a background writer: pooled p95 21 ms, p99 23 ms, max 109 ms, and one trial had p50 19 ms. The `devb-eide` threads that do the disk work run with runmask 0xf (P-A6-1).
- **Impact:** the plan already keeps fsync out of the rollback path (§7.2), and no §4A.7 bound includes a sync, so no bound is violated. Two points need decisions: (1) forward actions pay two fsyncs (INTENT and DONE), so expect about 14 ms idle and up to about 45 ms (p95) under write load per forward action, with outliers near 100 ms; (2) §7.5 step 4 "keep the supervisor's journal writes off the protected CPU" is not achieved just by pinning the supervisor I/O thread, because the driver threads servicing the fsync are not pinned and may run at the client's priority on CPU 1 [UNVERIFIED].
- **Options:** (a) measure (2) directly: run `fsync_probe` at FIFO 65 on CPU 2 while `lka_steer` runs (fold into R0/A13), and decide from data; (b) pin `devb-eide` away from CPU 1 at boot (`slay -C`, see P-A6-1); (c) run the journal I/O thread below the protected priorities (e.g. FIFO 55) so any priority it lends to the driver stays below `lka_steer`, which changes the §5.2 priority table.
- **Recommendation:** (a) first, then (b) or (c) from the result.

## P-A6-4 (documentation only): O_SYNC on the Power-Safe filesystem (plan §7.5 step 2)

- **Evidence:** plan §7.5 step 2 says "`O_SYNC` is ignored". `io-blk.so.html` ("Controlling writing operations") says "If you open a file with O_SYNC, the synchronous format is always used", and `fs-qnx6.so.html` does not mention O_SYNC (A6 "/data filesystem" row).
- **Impact:** none on the design, because the journal uses `write()` + `fsync()` and does not rely on O_SYNC. Only the stated reason is in doubt.
- **Option:** reword the sentence to "O_SYNC is not relied on" when the plan is next revised. No test is needed for the current design.
