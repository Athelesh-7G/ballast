# Ballast: Project Plan

**A QNX-native, real-time-aware container rollout supervisor for software-defined vehicles**

| | |
|---|---|
| Event | QNX Global Hackathon 2026 (Devpost), category **Automotive & Mobility** |
| Author | Athelesh Balachandran |
| Plan version | **v13.9**, 3 Dec 2026 (supersedes v13.8 and earlier); **architecture frozen**; v13.3 applied measured platform facts from steps A4-A7, v13.4 corrected statements the v13.3 evidence audit did not support and added the RAM-first crash points, v13.5 corrected what the v13.4 audit found (a bounded safety path, recovery that never waits for `/data`, and wording), v13.6 removed the remaining blocking calls from the safety path (`qcmctl` and recovery's reads), v13.7 gave the safety path a bounded-operation rule, a separate request ring, a timeout contract and a checked candidate identity, v13.8 fixes the ring producers, the meaning of cancelling `qcmctl`, helper lifetime, identity checks on the live path and the degraded-identity recovery state, v13.9 resolves three internal contradictions the v13.8 audit found (the forward-action thread, how the live identity read is bounded, and when the candidate identity is recorded) |
| Platform | QNX SDP **8.0.5** + QNX Containers 1.0, QEMU x86_64 (KVM), software-only |
| Host | MSI GF63 Thin 12VE, Ubuntu 24.04 native, `~/qnx805` |
| Deadline | 15 Dec 2026, 2:00 PM EST (16 Dec 00:30 IST) |
| Status | **Feasibility gate PASSED (M1-M5, 27 Nov 2026). Build is authorised.** |
| Input to | Claude Code (VS Code, Ubuntu). This file is the engineering contract; read it fully before writing code |

**Tags used below:** `[GATE]` measured in the gate. `[PLATFORM]` measured in step A on the target (class E-Q, recorded in `docs/PLATFORM_FACTS.md`; a number measured in the QNX guest is E-Q even when computed on the host). `[VERIFIED]` confirmed from QNX docs. `[VERIFY]` must be confirmed on the live system before relying on it. `[ASSUMPTION]` a working choice that can be changed. Nothing tagged `[VERIFY]` or `[ASSUMPTION]` may appear in the README as fact.

---

### Changes in v13.9 (corrections from the audit of v13.8; architecture unchanged)
- **The forward-action thread exists (§5.2, §7.2).** v13.8 named the forward-request ring's only producer as "the supervisor's forward-action thread", but the thread table had no such thread, and the forward-action text said the monitor thread (which is the rollback thread) requests forward actions, which would give that ring a second producer. §5.2 now has the thread, at a priority **below `actuator_gw`** (a protected function on the same CPU), so it can never delay it; the monitor/rollback thread requests nothing on the forward path. The forward path's journal requests and completions between the forward-action, I/O and control threads use channels the rollback thread never touches (protocol: A8 design obligation).
- **The live identity read follows the bounded-operation rule (§7.2).** v13.8 called `SchedSet` a non-blocking call in one place and a bounded message to the process manager in another, and put a `/proc` read on the rollback thread while the rule forbids it. `SchedSet` and `kill()` stay non-blocking calls (`[VERIFY]`, containment probe). The single identity read is either one `TimerTimeout()`-bounded call on a handle opened by the forward path after START (`[VERIFY]`), or a helper thread with a new deadline `D_ident`. Its time counts in the measured containment latency.
- **The candidate identity is recorded after START (§7.2).** v13.8 said the descriptor was written after `DONE(route)` and COMMITTED only, and listed different fields in different places, so a rollback during VALIDATE would find no identity and skip containment and the direct kill. The descriptor now holds the full identity (pid, uid, start time, executable path, container id) and is written after START has returned as well. The live path compares against a supervisor in-memory copy of the same fields; the `/dev/shmem` descriptor serves recovery only.

### Changes in v13.8 (corrections from review of v13.7; architecture unchanged)
- **Every ring has exactly one producer (§7.2).** The control-request ring had two possible producers (rollback and monitor threads), which is not SPSC. There are now three rings, each strictly SPSC: the **decision ring** (rollback thread to I/O thread), the **rollback-request ring** (rollback thread only, to the container-control thread) and the **forward-request ring** (the supervisor's forward-action thread only, to the container-control thread). The control thread polls the rollback-request ring first.
- **Killing a `qcmctl` child is not cancellation (§5.2, §7.2).** It ends only the local client; whether `qcmgr` already accepted or completed the request is unknown. The supervisor never treats it as cancellation: before any conflicting operation it reads state back and reconciles (forward actions are idempotent INTENT/DONE actions), and the rollback safety actions do not depend on that readback.
- **Helper lifetime is bounded (§7.2).** At most one outstanding helper per operation class; helpers are never cancelled; a new helper of a class is not started while one is outstanding (the source stays unavailable and flagged); results carry a generation number and a late result is discarded; the number of blocked helpers is therefore bounded by the number of classes, and a persistent hang is reported.
- **Identity is checked on the live rollback path too (§7.2).** The same field-by-field check precedes `SchedSet` and `kill()` during a normal rollback; if the check cannot complete, containment and the direct kill are skipped and reported, and route restore and the stop request proceed.
- **Degraded-identity recovery is an explicit state (§7.4).** With no valid descriptor, the first action is to close the proxy (needs no identity), no action is taken on any pid, and the identity comes from the journal or a `qcmctl` status read on the control thread. The plan states that containment is **not guaranteed** until identity is verified and that the candidate may keep running at its priority meanwhile; the time to verified identity is measured and reported.

### Changes in v13.7 (corrections from review of v13.6; architecture unchanged)
- **Two separate rings (§7.2).** The decision ring stays single-producer (rollback thread), single-consumer (I/O thread). v13.6 also routed the stop request through it, which broke that. (Split into two rings in v13.8.) A second fixed-size, lock-free SPSC **control-request ring** (producer: rollback/monitor thread; consumer: container-control thread) carries stop requests. Neither ring ever makes its producer wait; a full request ring means the request was not accepted and the rollback thread goes straight to its own `kill()` escalation.
- **Bounded-operation rule and timeout contract (§7.2).** A deadline around an operation does not make the operation bounded. An operation may sit on the safety path only if it is non-blocking by construction, or a single kernel call bounded by `TimerTimeout()` (`[VERIFY]` per call); everything else (opening or mapping `/dev/shmem`, `/proc` reads, any `qcmctl` call, any message not so bounded) runs on a helper thread, the deciding thread waits on a helper only until its deadline, and an overdue helper is **abandoned** and its source treated as unavailable. A table gives the contract for every step; values are measured in step A and recorded, not assumed.
- **Candidate identity is checked before any action by process ID (§7.2, §7.4).** The descriptor stores (pid, uid, process start time, executable path, container id). Before `SchedSet` or `kill()` the process information is re-read and every field must match; a mismatch (exited or reused pid) means no action on that pid. The `/proc` scan for UID 10 added in v13.6 is **withdrawn**: UID 10 identifies an owner, not a candidate, and the previous (last-known-good) version also runs as a non-root container, so a scan could name the wrong process. With no valid descriptor, recovery takes no pid-based action; the descriptor is expected to be present except when `/dev/shmem` fails.
- **Missing direct-kill ability (§4A.7).** If containment works but the supervisor cannot signal a container process, the stop depends on `qcmctl` through the container-control thread, and the stop bound is a **measured, not guaranteed** quantity, stated as such in the README. Containment and route restore are the safety claims; the stop is cleanup (§4A.7 table).
- **Control-thread contract (§5.2, §7.2).** The container-control thread runs each `qcmctl` as a child process with a timeout and kills the child at expiry; a rollback request makes the control thread abandon its wait for any forward `qcmctl` and is served first; killing the child ends only the local client and is **not** cancellation of what `qcmgr` already accepted (before any conflicting operation the supervisor reads state back and reconciles); the rollback thread's own deadline does not depend on the control thread.

### Changes in v13.6 (corrections from the v13.5 evidence audit, `docs/PLAN_V13_5_TRACE.md`; one thread added, architecture otherwise unchanged)
- **The rollback thread never calls `qcmctl` (§5.2, §7.2, §4A.7).** v13.5 said stop runs "without waiting for the I/O thread", but `qcmctl` was assigned to the I/O thread, which also waits on `fsync()` for tens of milliseconds, so a stop request would have queued behind a disk wait. A **container-control thread** (FIFO 65, no `/data` access, bounded timeouts) now runs every `qcmctl` call, and the journal thread keeps the name "I/O thread" and is the only thread that touches `/data`. The rollback thread posts the stop request through the ring without waiting and, on its own deadline checked at its 5 ms tick, escalates with a direct `kill()` by process ID, a non-blocking system call (`[VERIFY]` signalling ability, step A containment probe).
- **Recovery's pre-action reads are bounded (§7.4).** The common recovery order no longer reads container state through `qcmctl`/`qcmgr` before acting (that contradicted the R3b premise that the stop path depends on `qcmgr`). It maps and validates the ring, slots and descriptor against a fixed deadline (a region not mapped in time counts as absent), and reads only bounded sources: the proxy's backend query with a timeout, the candidate's process ID from the descriptor (now written after START) (and, if that is absent, no pid-based action: the v13.6 `/proc` UID scan was withdrawn in v13.7), and per-thread priorities from the process status. `qcmctl` container state is read on the container-control thread and never gates contain, route restore or stop.
- **Smaller gaps closed (§7.2).** A dropped ring record is journaled as `NOTE:ring_overflow` with counters and never blocks anything; the record's timestamp is the monitor thread's tick index (no system call) and the I/O thread adds the drain time, labelled as such; when both `/dev/shmem` slots hold unpersisted records the mirror is skipped and flagged.
- **Explorer description (§9).** The L2 row now lists crashes at every act step and at every mirror and drain step, as the model table already did.

### Changes in v13.5 (corrections from the v13.4 evidence audit, `docs/PLAN_V13_4_TRACE.md`; architecture unchanged)
- **The `/dev/shmem` publish is off the safety path (§7.2, §7.4).** v13.4 published the decision to `/dev/shmem` before containment with no bound and no failure rule. Now the rollback thread's only step before containment is a write to a preallocated, locked, pre-touched, lock-free in-memory ring (fixed-size record, CRC over a fixed byte count, one release store, no system call, no lock, no allocation, never waits; a full ring drops the record and sets a flag). Contain, route restore and stop follow immediately and never depend on `/dev/shmem`, the I/O thread or any disk operation. The I/O thread (FIFO 65) polls the ring and mirrors it into `/dev/shmem` best effort (a failure can block only that thread), then journals. If the record cannot be published the reason is reported as unavailable, never invented. Recovery follows the same rule and writes its fresh record to the other of two slots, so it cannot overwrite a record whose reason is not yet persisted. All of this is DESIGN until measured on the target (P-A7-4).
- **Recovery never waits for `/data` before a safety action (§7.3, §7.4).** §7.3 steps 1 and 5 no longer imply a journal read first. The last-known-good identity for a same-boot route restore comes from a small `/dev/shmem` descriptor written by the forward path, and only if that is missing from the journal (I/O thread); until the identity is known the proxy is held closed (fail closed), while containment and stop proceed.
- **The common recovery order is reconciled with the same-boot restart rule (§7.4).** The act steps run when a rollback is known (a valid record, or the route already on last-known-good while the candidate runs); otherwise the same-boot rule applies and recovery changes no route by itself. CP-18(b) no longer reads `/data`.
- **Journal-tail states reduced to the two that are knowable (§7.4).** A record found after a supervisor kill is durable only after an `fsync()` that returned in the recovering process; "a later record proves it" is removed because a later record can itself be unsynced (BI-6).
- **"`/dev/shmem` record is still there" made conditional (§7.2).** It survives a supervisor kill only if it was published.
- **Explorer model (§9).** The model state now includes the ring, the two `/dev/shmem` slots, the descriptor and crash points at every act and drain step.
- **Wording.** The refused mask string in A7 was `"3"` (mask value 3, CPUs 0 and 1), never `"0x3"`. The non-root FIFO 70 refusal is no longer listed as unmeasured and is attributed to A7, not A6.

### Changes in v13.4 (corrections from the v13.3 evidence audit, `docs/PLAN_V13_3_TRACE.md`; architecture unchanged)
- **Crash-point matrix rewritten for the RAM-first rollback (§7.4, §7.2).** v13.3 made rollback act-first but left CP-9 ("after INTENT(rollback route)") and the claim that CP-9/CP-10 cover the crash points; a rollback no longer writes an INTENT before acting, so that row described a sequence that does not exist. CP-9 is redefined and CP-12 to CP-18 are added for each point of the RAM-first sequence (decision record, containment, route restore, stop, the concurrent drain on the I/O thread, a kernel reboot before the drain, and an unavailable `/dev/shmem` record, with the supervisor-survives and supervisor-killed cases kept apart). Each row states what happens to the candidate, the route, the decision reason and the durable journal, and a same-boot restart rule resolves CP-8/CP-9, which the journal cannot distinguish. Containment applied by a dead supervisor is never assumed to hold, because a non-root candidate can raise its own priority to 63. Recovery follows the same act-first rule as the live path: contain, restore the route and stop without waiting for `/data`, with the I/O thread persisting asynchronously; and it distinguishes an invalid journal tail, a complete CRC-valid but unsynced DECISION (fsynced, never duplicated, not durable until the call returns) and a known-synced one. These rows are DESIGN requirements until step A/E tests them.
- **`cpu_affinity` refusal corrected (§5.2).** The mask string refused at start in A7 was `"3"` (mask value 3, written without a `0x` prefix), which covers existing CPUs 0 and 1; it was refused because it does not match a CPU cluster, not because it matches no CPU. `CHECK` therefore also rejects any mask that is not a valid cluster mask, not only an empty list or an unknown CPU.
- **Priority ability wording corrected (§5.2, §18).** Priorities above 63 need the `PROCMGR_AID_PRIORITY` ability. Root holds it by default; in A6 a root process with the ability denied was refused (EPERM).
- **Image ownership rule relabelled (§17).** "Image contents' ownership and permissions must match the configured UID/GID" is a QNX documentation requirement, not a measured container rule; it is moved out of the `[PLATFORM]` list.
- **The roughly 10 s `/data` stall wording corrected (header block, §7.2, §18).** In the A7 sample 8 of 13 intervals between consecutive stalls were 10.0 to 10.06 s; the others were 3.0, 3.47, 13.53, 13.59 and 26.67 s. A periodic mechanism is therefore not established; the cause stays `[VERIFY]`.
- **Runmask readback scope corrected (§5.2).** The `ThreadCtlExt` readback was exercised on the 32 threads of the P/D/A/O matrix. The HAM-started test processes were verified from the process's own read of its mask and from `pidin`, not with `ThreadCtlExt`.
- **Supervisor restart wording corrected (§7.1).** The same boot ID after a HAM restart was measured for a HAM-restarted test process; no supervisor exists yet, so the supervisor behaviour is a requirement to verify.
- **Understated items updated.** `qcmgr`/`qrunc` run at RR priority 10 (A6); whether it can be raised stays `[VERIFY]`. A non-root container is refused FIFO 70 (A7); the step-A list no longer shows it as unmeasured.
- **Open proposal P-A7-4 (DESIGN, not a measurement):** the rollback-path `/dev/shmem` record must be bounded and preallocated (§7.2); `/dev/shmem` being RAM-backed does not make every operation on it non-blocking, and A7 measured nothing about its latency.

### Changes in v13.3 (measured platform facts from step A4-A7 only; architecture unchanged)
Each change below names the measurement that caused it (`docs/PLATFORM_FACTS.md`, `docs/PLAN_CHANGE_PROPOSALS.md`).
- **CPU topology corrected (P-A6-1, A6).** Only `ham` and its Guardian are pinned to CPU 0 (runmask 0x1). Every other system daemon floats (runmask 0xf). The v13.2 table that put `io-sock`, `qcmgr`, `qrunc` on CPU 0 is replaced; no claim that CPU 1 is isolated from system daemons or from server threads running at client priority is made until the R0 A/B experiment (floating vs pinned) measures it. R3a/R3b are reworded because `qcmgr` is not pinned to CPU 0.
- **Supervisor stays root (P-A6-2, A5/A6).** `qcmctl` needs root and the runmask readback needs root; the "drop UID after startup" idea is removed. Startup self-test of the readback against a known process; on failure placement evidence is labelled `declared`/`self_reported`, never `inspected`. The readback call can write, so tests verify the mask is unchanged after every read.
- **HAM-started processes inherit CPU 0 (A7 S4, closes R-A4-1).** A process started or restarted by `ham` runs with runmask and inherit mask 0x1. The supervisor's first action is to set its own runmask and inherit mask to CPU 2 and verify by readback, before arming anything (§5.2, §5.4).
- **Placement is a default, not an enforcement boundary (P-A7-2, A7).** The container field is `config.qnx.resources.cpu_affinity`, a hex mask string that sets runmask and inherit mask; a contained thread can move its own runmask away from it; the supervisor scan's ability to detect that is a requirement to verify in step E, not a measured fact. Candidates run non-root with no abilities (a non-root container can set FIFO <= 63 and its own runmask; FIFO 70 is refused), but a **root** container can set FIFO 70, so `CHECK` rejects any candidate with `run_as_user` 0 (§5.2).
- **Journal rollback path is RAM-first (P-A7-3, A7).** A plain `write()` to a file on `/data` waited for another file's `fsync()` and also stalled with no `fsync` (8 of 13 intervals between consecutive stalls were 10.0 to 10.06 s, the others 3.0 to 26.7 s; worst observed 53.9 ms in the sample, against 0.18 ms on `/dev/shmem`). The rollback and proxy threads therefore never touch `/data`; the DECISION is recorded in RAM and `/dev/shmem` first and persisted by the I/O thread (§7.2). BI-6 is unchanged: nothing is reported as a terminal decision before its record is durable.
- **Journal wording (P-A6-4).** The journal uses `write()` plus `fsync()` and does not rely on `O_SYNC` behaviour either way (the QNX documents conflict).
- **Networking facts (A7).** Native root and non-root processes reach a container's pod IP; the IP is new for every pod and stable across a container restart inside one pod; a stopped container refuses quickly, a removed pod hangs until the caller times out, and `pod remove` is refused while a container runs (§5.5).
- **Container image rules (A5, A7).** Networked images are dynamic and follow QNX's documented layout (libraries from the SDP under `/proc/boot`, a loader symlink, `LD_LIBRARY_PATH`); no base image is needed. `/dev/socket` must be mounted; config mounts are process-manager symlinks with no read-only option. Process arguments need `config.command` plus `config.args`, because `config.args` alone drops the image entrypoint. The `qcmctl` status `user` field is unreliable (§17).
- **Boot ID publication (A4).** `/dev/shmem` has no rename: the boot ID is published with `O_EXCL`, one full write and `fchmod`; readers validate it (§7.1).
- **Resolved `[VERIFY]` items** are retagged `[PLATFORM]`; the remaining open items are in §18.

### Changes in v13.2 (specification consistency only)
- §9.1 timer abstraction: order-preserving ranks for every timing class (LKA, mirror, WATCH, hold-down, VALIDATE/readiness/off-CPU, rollback window, precondition), generated from config; doubled-constants equivalence check kept.
- Stale boundary inclusive (`≥`); 5 ms evaluation window applied to F-05a, F-05b, F-06, F-21.
- F-05 split into F-05a (LKA) and F-05b (mirror) everywhere.
- §18 additions queue replaced by the freeze rule; gate report action 3 and sketch updated.

### Changes in v13.1 (final consistency corrections; architecture unchanged)
- Off-CPU protected-function UNKNOWN: bounded in VALIDATE (ROLLBACK after `evidence_timeout_s`), informational in WATCH; candidate-relevant evidence set defined for COMMITTED; PROMOTE still requires all protected functions PASS.
- Timer origin for a never-published signal is its subscription time `t_sub`.
- Step A containment probe (`SchedSet` on another UID's threads, direct kill, abilities, latency).
- F-05 parameterized for LKA and mirror; F-06c (off-CPU silent) and F-21 (never publishes) added; explorer events and liveness, step E exit updated.

### Changes in v13 (consistency pass; architecture frozen)
- `telematics-agent` 2.0.0 added as a real package (data migration into a versioned directory, PARKED-only manifest) with build and test steps; vehicle-mode source (`vehicle_plant` + `vmode`) defined.
- §4A.8 UNKNOWN timers: measured from the last fresh sample; LKA 30/50 ms, mirror 150/500 ms; every UNKNOWN has a bounded outcome in VALIDATE and WATCH (`watch_evidence_timeout_s` added; `evidence_timeout_s` placed in the manifest). F-05, F-06 rewritten; F-06b added.
- §4A.7 bounds re-derived against both UNAVAILABLE triggers (earliest: 10 late in 50 at 90 ms worst case); containment first (p95 ≤ 40 ms, max ≤ 80 ms); DEGRADED not claimed to be prevented; UNAVAILABLE avoidance claimed only per trial that meets the bound.
- R3 split into R3a (normal topology) and R3b (diagnostic CPU 0 load).
- Placement evidence classes `inspected` / `declared` / `self_reported` in journal and Cockpit.
- PROMOTE uses check–act–recheck on the vehicle mode; exposure window measured; F-19b.

### Changes in v12
- §4A.2 `actuator_gw` checks each cycle at release + 5 ms; Ballast's deadline evidence is the actuator-side fresh/late verdict and `e2e_us`; controller `compute_us` kept separately.
- Vehicle modes per update class: telematics 1.5.x stays PARKED/DRIVE (hot update beside steering is the core case); scenario 13 uses a PARKED-only 2.0.0 package. Mode read in the same step as the route switch; WATCH rolls back a PARKED-only update if the mode leaves PARKED.
- Timeouts split: candidate `readiness_timeout_s` 30 s; protected-function `max_age_ms` and `unknown_reaction_ms` per profile (LKA 30 ms / 50 ms) → ROLLBACK.
- §5.2 priority inspection and runmask verification separated; weaker labelled evidence if runmask cannot be read; 100 ms sampling stated as such.
- R2 uses a diagnostic-only manifest; CHECK rejects normal placements on CPU 0/2.
- §4A.7 reaction budgets: detection ≤ 20 ms, route restored p95 ≤ 50 ms, candidate stopped/contained p95 ≤ 200 ms (max 250 ms), derived from the LKA degradation thresholds; containment via `SchedSet` and direct kill if `qcmgr` is too slow.
- BI-1 CLOSED state defined as a fail-closed exception.
- §4A.3 plant model specified (state, equations, units, parameters); bounded catch-up, `plant_ts_us`/`plant_age_ms`, stale input flagged.
- Step E exit covers F-01…F-20 and R1–R4.

### Changes in v11
- §5.2 topology: one protected function per CPU (`lka_steer` CPU 1, `mirror_ctl` CPU 3); candidate placement from deployment manifests, never hard-coded; scenario 12 now possible. HAM on CPU 0. `vehicle_plant` best-effort (FIFO 20, elapsed-time integration); `actuator_gw` WCET measured.
- §5.2 priority: OS enforcement (no `PROCMGR_AID_PRIORITY` for candidates) vs declared cap vs observation (`contention_risk`) separated; per-thread inspection method and `PROCMGR_AID_SCHEDULE`.
- §4A: fixed-duration windows with denominators; `actuator_gw` DEGRADED/UNAVAILABLE/recovery thresholds; `δ_lka` is the lane-assist contribution, no driver model; rc3 vs rc2 claims separated; scenario 12 expected outcome based on deadlines; Cockpit causal timeline; A/B only for matched runs (`match_key`).
- §7.1/7.3 boot ID created once per boot by an initializer; after a reboot the proxy starts closed, routes to last-known-good, candidate re-validated.
- §7.2 forward actions write-ahead; rollback actions act first, then sync (no `fsync` in front of safety).
- §6.3 vehicle-mode precondition rechecked at START and PROMOTE; F-19, F-20; scenario 13.
- §13 step A C3 is a scripted stop; R1–R4 in step E; ordering inside steps; video trimmed to three beats.
- Containerized proxy no longer a committed fallback. Related work moved to `docs/RELATED_WORK.md` (not part of the plan).

### Changes in v10
- §4A **Vehicle realism**: protected-function profiles (`lka_steer`, `mirror_ctl`; `acc_long` extension), vehicle-side supervision (`actuator_gw`), consequence twin (`vehicle_plant`), realistic update packages (`telematics-agent` 1.4.0 → 1.5.0 and rc builds), Ballast Cockpit with live, replay and A/B modes. Criticality-aware policy: scenario 12.
- §13 reordered: no step depends on a later one. P0 reaction probe and platform facts in A; R1–R3 moved to E; D+ submittable-skeleton checkpoint; WASM Lab now an extension.
- §5.2 QEMU CPU wording corrected (process-wide mask, not per-vCPU pinning); `PROCMGR_AID_PRIORITY` required and tested; declared candidate priority cap and `candidate_priority` signal.
- §5.4 supervisor restart by QNX HAM; §5.5 proxy fallback chain decided.
- §7.1/7.3 `boot_id` and cross-boot recovery rule (`CLOCK_MONOTONIC` restarts each boot). CP-8 updated.
- §7.5 journal uses `fsync()` (Power-Safe snapshot; `O_SYNC` ignored); durability claimed only after FM tests.
- §6.5/BI-1: one authoritative backend for new connections; bounded drain.
- Manifest: per-window miss and warning counts by criticality (replacing ppm), `precondition_timeout_s`, `priority_cap`.
- L3b reference model written from `SPEC.md` only; independence stated.
- Prize rule resolved (one bonus max); weak source replaced.

### Changes in v9
- §2 Ambre: canonical repo `Tradoooo/ambre`; every figure now carries its scope (full single-scenario vs multi-scenario campaign vs PC vs QEMU) and Ambre's disclosed gaps.
- §3 Automotive update lifecycle (six stages), concrete vehicle story, manifest with version, digest, target and precondition fields; R156 date corrected (in force 22 Jan 2021).
- §5.2 Explicit CPU allocation and priority table; experiments R0-R3 separate interference from supervisor resilience; G6 clarified.
- §6 New CHECK state (compatibility, digest, precondition) before IMPORT; BI-13.
- §7.5 Journal durability per failure model (process kill ≠ reboot ≠ guest power cut ≠ hardware).
- §9.1 Explorer finite model: bounds, state identity, safety vs terminal vs liveness properties, counterexample-to-regression path, exhausted vs depth-bounded.
- §9 L3b Python reference model with byte-identical decision traces; WASM conformance.
- §10.2 Benchmark statistics: longer trials, warm-up, randomized order, trial-level (cluster) bootstrap, p99.9 pooled only with sample counts.

## 0. How to read this plan (for Claude Code)

1. Sections 1-3 say what exists and what was proven. Section 4 says what Ballast is.
2. Sections 5-9 are the engineering contract: architecture, state machine, journal, invariants, verification.
3. Section 10 is the benchmark protocol. Section 11 is the evidence system.
4. Section 12 is the repo layout. Section 13 is the order of work with exit criteria.
5. Sections 14-16 cover presentation, claims discipline and the working agreement.
6. **Standing rules:** no invented numbers anywhere; rules decide and AI only narrates; no feature is done until its positive and negative tests pass and the claims register is updated; every result is labelled by evidence class (section 11). Platform behaviour is never assumed: it is measured once and recorded in `docs/PLATFORM_FACTS.md`.

---

## 1. Feasibility gate results (27 Nov 2026)

The gate asked one question: *can a container run on QNX 8.0.5 on QEMU beside a native real-time app, can that container measurably hurt the app, and can stopping it restore health?* **All five milestones passed.** The full report is `docs/gate/Ballast_Feasibility_Gate_Report_2026-11-27.md`.

| M | Result | Evidence |
|---|---|---|
| M1 | Native Ubuntu 24.04 host, KVM, QNX 8.0.5 target boots | `Startup complete`; QEMU runs `--enable-kvm --cpu host` |
| M2 | Container runtime on the target and auto-started at boot | `qrunc`, `qcmgr`, `qcmctl`, `jail`, `tar` in `/system/bin`; bridge `qcmgrbr0` created at boot |
| M3 | QNX container image imported and running | `local/hello-qnx v0 463.47kB`; pod Ready; container Running; log `tick=0` |
| M4 | Native RT app beside a container, live deadline-miss counter | `crit` (10 ms period, 5 ms deadline): pinned, 3000 cycles, **0 misses**, max ~1.45 ms |
| M5 | Declared interference degrades the app; stopping it restores it | 0/1000 → **272/1000 (27.2%)**, max ~7.8 ms → 0/1000 with a benign container still running |

### 1.1 Findings that shape the design `[GATE]`

| # | Finding | Consequence for the build |
|---|---|---|
| G1 | Container runtime needs 5 binaries and 4 libs added to the image; boot-time start order is `qrunc` then bridge then `qcmgr` | Image config lives in `image/`; never hand-edit the VM |
| G2 | `docker buildx` is absent, and no base image is needed: static QNX binary → `tar` → `docker import` → `docker save` → `scp` → `qcmctl image import` works | The brief's "SDP ships a base-image script" is **wrong**; remove it. Static-first image pipeline |
| G3 | Default `/data` was 61 MB; `--data-size=4096` fixed it | Image build flags are part of the repo |
| G4 | **Unpinned QEMU vCPUs on this hybrid CPU gave ~3% false deadline misses** (87/3000). Pinning to P-core threads `0,2,4,6` plus the performance profile gave 0 | Pinning is a **mandatory, scripted precondition** of every timing run, recorded in the run metadata |
| G5 | Guest IP changes each boot | All scripts resolve it with `mkqnximage --getip`; never hard-code |
| G6 | Root containers can set `SCHED_FIFO` priority 60 and pin a CPU via `ThreadCtl(_NTO_TCTL_RUNMASK)` | The declared interference mechanism is **same-priority contention on one CPU**, stated openly. This says nothing about the supervisor out-ranking interference; that is proven separately by R1/R2 (§5.2) |
| G7 | POSIX shm created by a native process is **not visible** inside a container (ENOENT) | Native↔container sharing is unproven. Health channel is native↔native; container interaction is TCP only. Shared-mutex priority inversion stays an extension |
| G8 | `qcmctl container logs` takes a name; pod ID comes from `qcmctl pod create -I` | Driver code uses names and parses IDs once |
| G9 | Containers with no `USER` in the image need `run_as_user`/`run_as_group` in config | Manifest schema includes `security_context` |
| G10 | Interference effect is large and clean (0% vs 27%) | A threshold gate has a wide margin; calibrate from baseline data (section 10) |

### 1.2 What the gate did **not** prove (now first-class build work)
- The supervisor keeps working while the critical loop is starved (must be shown before the engine is trusted).
- A real versioned rollout (stop v1, start v2, roll back by restarting v1) rather than "stop the bad container".
- Routing through a native proxy to a container's pod IP: reachability from a native process is now `[PLATFORM]` (A7, §5.5); the proxy itself is still to be built.
- Repeated trials: the gate results are single runs.
- Behaviour when the supervisor dies mid-transition.

---

## 2. Why rigor is the differentiator (benchmark: Ambre)

A fellow Automotive & Mobility entry, **Ambre** (QNX 8.0 event data recorder that survives power loss), sets the quality bar. Canonical repo: `github.com/Tradoooo/ambre` (the earlier `BaptisteFaisy/ambre` link resolves to it; not a fork). Site: `tradoooo.github.io/ambre/`. Related repo by the same author: `Tradoooo/relais`.

### 2.1 What Ambre actually reports (read from its README on 27 Nov 2026, not independently re-run)

Each figure has a different scope. Never quote one without its scope.

| Figure | Scope stated in the README | Where it ran |
|---|---|---|
| 48,936 checks, 0 failures | 23 unit/integration suites (+162 Python tests) | PC |
| 64,591 states, 0 violations of I1-I8 | **full** exploration of the 30 s reference scenario (`make explore-full`) | PC |
| 1,379,264 states, 2,567,421 acquisitions, 0 violations | "campaign of record" over **18 scenarios** | PC |
| 10,000 scenarios, byte-identical decisions | C implementation vs a **Python twin** of the trigger logic | PC |
| 98.40% line coverage (1,349/1,371) | its portable `fmt/` library only | PC |
| 200/200 QEMU power cuts OK | power cut of the QNX 8.0 guest under QEMU | QEMU |
| 500 forced process kills: 498 OK, **2 unresolved I7 verdicts published** | POSIX `SIGKILL`, not power cuts | PC |

Ambre's own disclosed gaps: latency was measured on PC/POSIX only ("nothing measured on QNX"); several latency targets are marked not met; its security policy compiles but is not applied; kernel trace and priority inheritance on target were not run; HAM supervision is missing; the product image was statically checked but never booted; hardware cuts are blocked. Its browser emulator runs the same explorer code compiled to WebAssembly, with a machine-checked native/browser conformance file.

Earlier summaries treated "1.37M states" as a single headline. It is a multi-scenario campaign figure; the exhaustive single-scenario figure is 64,591. **Our own competitive claims must meet the same scoping discipline we demand of our evidence.**

### 2.2 Practices we adopt, adapted to Ballast

| Ambre / relais practice | Ballast adaptation |
|---|---|
| Portable core shared by target, simulator, explorer and browser | `core/`: pure C11 policy + state machine + invariants; same source in the QNX supervisor, host simulator and explorer (and the optional WASM Lab) |
| Full exploration of a defined scenario + multi-scenario campaign | Explorer over a **defined finite rollout model** (section 9.1): exhaustive per scenario, then a scenario campaign; each result reported with its model |
| Invariants I1-I8 on every explored state | **BI-1...BI-13** (section 8) on every state, in tests, simulator, explorer and as runtime assertions |
| C vs Python twin, byte-identical decisions | **Python reference model** of the policy; differential testing with byte-identical decision traces (section 9, L3b) |
| Native vs browser conformance file | for the optional Ballast Lab extension: `make web-conformance` (not a core exit gate) |
| Mutant bench, per-line coverage with justified gaps | Mutant bench (9.6); `docs/COVERAGE.md` explains every uncovered line |
| Publishing unresolved findings | Any unexplained result goes in `docs/CLAIMS.md` as **open**, not hidden |
| QEMU power cuts of the guest | Guest power-cut test of the journal (7.5), labelled separately from supervisor-kill tests |

### 2.3 What does not transfer
Ambre's numbers belong to its storage problem. Ballast reports its own numbers for its own model: transitions, partial deployment, routing consistency, scheduling interference and recovery.

### 2.4 Where Ballast can stand apart
- **Real-time evidence measured on QNX itself.** Ambre's latency evidence is PC-only; Ballast's core claim (a candidate's effect on a critical loop's deadlines) is measured on QNX 8.0.5 under QEMU, multi-trial, with raw data (class E-Q, emulated timing).
- **QNX Containers 1.0**, QNX's newest capability, driven end to end.
- **Decisions under missing evidence and under supervisor failure**, proven by exploration and by fault injection on the target.

---

## 3. Automotive update lifecycle and where Ballast sits

Ballast must read as a vehicle software-update component, not a generic deployment tool. Use these anchors in the README and video **as vocabulary alignment, never as compliance claims**.

### 3.1 Regulatory and engineering context
- **UN Regulation No. 156** (software update and Software Update Management System, SUMS) entered into force on **22 January 2021** (EUR-Lex). It requires manufacturers to run a SUMS so updates are safe, traceable and identifiable by software version.
- For OTA updates R156 also expects that a failed or interrupted update can restore the previous version or bring the system to a safe state, and that update preconditions are checked. Ballast's retained last-known-good version, rollback window and CHECK stage are its target-side counterparts.
- **ISO 24089** (Road vehicles, software update engineering) is the engineering standard commonly used to implement R156 requirements at organisational and project level.
- Wording rule: "Ballast demonstrates target-side update behaviour **aligned with concepts** from R156 / ISO 24089 (version identification, integrity check, preconditions, rollback target and window, traceable results)." Never "compliant", "certified" or "homologated".

### 3.2 Illustrative in-vehicle update lifecycle

| Stage | Real-world meaning | Ballast (prototype) | Status |
|---|---|---|---|
| 1 Acquisition | package delivered to the ECU | image tar copied to the target (`scp`) | out of scope: transport, campaigns, backend |
| 2 Identification & compatibility | right ECU, current version, hw/sw compatibility, preconditions | manifest `target` and `requires` checked against target facts; **vehicle-mode precondition** from a simulated signal | in scope; vehicle signal is **simulated** |
| 3 Integrity & staging | verify package identity/integrity; stage without destroying the previous version | **SHA-256 digest** of the image tar checked before import; candidate staged beside the active version | digest: in scope; **signature verification: extension** |
| 4 Activation & validation | activate, check readiness, watch the system | START, readiness probe, critical-loop deadline evidence, hold-down | core of Ballast |
| 5 Commit or rollback | confirm or restore the previous version | PROMOTE → WATCH (rollback window) → COMMITTED, or ROLLBACK | core of Ballast |
| 6 Result & traceability | record outcome and evidence | CRC-chained journal + update result record (version from → to, outcome, measured evidence) | core of Ballast |

**Scope sentence (README):** Ballast is the local, target-side part of an update: compatibility and integrity check, staging, activation, real-time-aware validation, promotion, rollback and traceability on one ECU. It is not a cloud OTA backend, a campaign manager or a fleet system.

### 3.3 The concrete vehicle story (use in README, site, video)
A software-defined vehicle's domain controller runs a **protected native vehicle-control loop** (10 ms period, 5 ms deadline) beside a **non-critical containerized telemetry/diagnostics service**. A new service version arrives. Ballast checks it is for this ECU and software baseline, verifies the package digest, confirms the vehicle-mode precondition, stages the new version beside the running one, starts it, watches the control loop's deadlines and the service's readiness, then promotes it through the stable endpoint, or keeps the previous version serving. Every step is recorded with the numbers that justified it.

### 3.4 Manifest (update package descriptor) `[ASSUMPTION]` field names
```json
{
  "update_id": "upd-0042",
  "service": "telemetry",
  "version": { "from": "1.4.0", "to": "1.5.0" },
  "package": { "file": "telemetry-1.5.0.tar", "sha256": "<hex>", "image_ref": "local/telemetry:1.5.0" },
  "target": { "ecu_id": "dc-sim-01", "arch": "x86_64", "qnx": "8.0.5", "baseline": "ballast-ref-1" },
  "requires": { "running_version": "1.4.0", "vehicle_mode": ["PARKED", "DRIVE"] },
  "placement": { "cpu_affinity": [3], "priority_cap": 60, "security_context": { "run_as_user": 10, "run_as_group": 10 } },
  "readiness": { "port": 8080, "path": "/health", "probe_timeout_ms": 2000, "readiness_timeout_s": 30 },
  "policy": { "window_ms": 1000, "precondition_timeout_s": 120, "precondition_recheck": ["START", "PROMOTE"],
              "hold_down_s": 10, "rollback_window_s": 60,
              "evidence_timeout_s": 30, "watch_evidence_timeout_s": 5 }
}
```
Thresholds (`warn_us`, deadline) and per-window budgets come from each protected function's profile in `config/functions.json` (§4A.1), not from the manifest. All functions are judged over the same fixed-duration window (`window_ms`), and every count is stored with its sample denominator. Safe and unsafe placement are distinct manifests and never mixed.

**Vehicle modes per update class.** `telematics-agent` 1.5.x is a non-critical, hot-updatable service: its manifest allows `PARKED` and `DRIVE`, which is exactly the mixed-criticality case Ballast exists for (updating a service while steering runs beside it). Updates that must not activate while driving (scenario 13: `telematics-agent` 2.0.0 with a data-format migration) declare `["PARKED"]` only. Allowing only PARKED for every update would make the steering scenarios impossible, because Lane Keeping is inactive when parked.

---

## 4. Product definition

**One line (use verbatim in README line 1):**
> Ballast stages QNX container updates beside a critical native real-time application, promotes a candidate only while declared health criteria hold, and automatically aborts or rolls back when monitored timing or readiness limits are breached.

**Core proposition:** updating a non-critical workload must never silently compromise the critical system beside it. QNX Containers provides lifecycle plumbing (`qcmgr`/`qcmctl`/`qrunc`); Ballast adds the real-time-aware promotion policy and **treats missing evidence as a reason to withhold promotion, never as health**.

**Two distinct honest mechanisms (never merge them):**
- a **warning threshold below the deadline** can abort a rollout *before* a miss;
- an **observed deadline miss** triggers recovery *after* the violation. This is detection, not prevention.

**Terminology:** one QEMU target means *local staged blue-green rollout*, not a fleet canary. QEMU timing is *emulated-system results*, not hard-real-time proof; say so wherever a number appears.

**Boundary with QNX Containers `[VERIFIED]`:** QNX already provides image import, pod/container create/start/stop/status/logs, chroot + network-jail isolation, `cpu_affinity` (placement runmask, **not** a quota), per-process rlimits (**no** aggregate container cap), and `postStart` failures only warn. Therefore readiness must be an explicit bounded TCP probe, and Ballast adds: policy, health gating, proxy switching, hold-down, rollback, journal, recovery.

## 4A. Vehicle realism: protected functions, update services and the consequence twin

Judges should see **what a late control loop means for the car**, not just a miss counter. The rule: **every vehicle effect shown is computed from timing measured on QNX**. Nothing is a scripted animation. The models are deliberately simple and labelled as such.

### 4A.1 Protected vehicle functions (replace the generic `crit`)

The gate's `crit` (10 ms period, 5 ms deadline) becomes a real-looking vehicle function. Each function has a **profile** in `config/functions.json`: period, deadline, warning threshold, criticality class and budget. Ballast judges a candidate against the profiles of the functions on the **CPU the candidate is placed on** (§5.2). This idea of per-component timing contracts follows research such as DLR's contract-based update work (see `docs/RELATED_WORK.md`).

| Function (process, CPU) | What it does | Period / deadline | Class `[ASSUMPTION]` | Ballast budget per 1 s window | Order |
|---|---|---|---|---|---|
| `lka_steer` (CPU 1) | Lane Keeping Assist steering controller | 10 ms / 5 ms (warn 3 ms) | safety-relevant | 0 misses, 0 warnings (100 samples) | first |
| `mirror_ctl` (CPU 3) | Exterior mirror fold / adjust | 50 ms / 40 ms (warn 30 ms) | comfort | ≤ 2 misses (20 samples); response increase recorded | second |
| `acc_long` | Adaptive cruise longitudinal control | 20 ms / 10 ms | safety-relevant | strict | extension |

Class labels are design labels for this prototype. **Ballast makes no ISO 26262 or ASIL claim**; this sentence accompanies the word "safety-relevant" in the README, Cockpit legend and video.

Each profile also carries `max_age_ms` and `unknown_reaction_ms` (§4A.7) and the list of CPUs on which candidates may be placed.

**Windows are fixed in time, not in samples.** All functions are judged over the same `window_ms` (1000 ms). The journal and Cockpit always show the count **and its denominator** (e.g. "0 / 100 late" for LKA, "1 / 20 late" for the mirror).

**What scenario 12 is expected to show, and how it is confirmed:** the rc2 worker (6 ms busy per 10 ms at FIFO 60) beside `lka_steer` (FIFO 60, 5 ms deadline) produced 27% misses in the gate. Beside `mirror_ctl` (FIFO 50, 40 ms deadline) it should raise the mirror's response time by a few ms with no misses, because each burst is far shorter than the 40 ms deadline. The tolerated decision therefore journals the **measured cost** (response-time increase, warnings, 0 misses), not invented misses. R0 in step A measures both placements before scenario 12 is scripted; if the measured mirror effect differs, the plan follows the measurement.

### 4A.2 Vehicle-side protection, modelled on real practice
Real ECUs supervise timing themselves (the AUTOSAR Watchdog Manager defines alive, deadline and logical supervision). The prototype's native **`actuator_gw`** is the vehicle's own protection, separate from Ballast.

**Signal semantics.** `lka_steer` outputs the **lane-assist steering contribution** `δ_lka` (a road-wheel angle request added by the assist function). It is **not** the steering-wheel angle, and there is **no driver model**: nobody else steers.

**Per cycle:** a command carries a sequence counter and its release time. Release times follow a fixed schedule published by `lka_steer` in shared memory, so `actuator_gw` arms an **absolute timer at release + 5 ms** for every cycle. A command is *fresh* if it arrives by that timer; fresh commands are applied. If the timer fires first, the cycle is **late**: the last applied value is held for that cycle and the late count increases. A command arriving after its timer is discarded.

**Which timing Ballast judges.** Two measurements are kept separate:
- `compute_us` = controller finished − release (inside `lka_steer`; diagnostic only);
- `e2e_us` = command received by `actuator_gw` − release, plus `fresh`/`late` per cycle (end to end, **this is the `fn_deadline` evidence**).

The 3 ms warning and 5 ms deadline apply to `e2e_us`. A controller that finished on time but whose command reached the gateway late counts as late.

**State machine `[ASSUMPTION]` thresholds:**

| From | Condition | To | Applied `δ_lka` |
|---|---|---|---|
| ACTIVE | ≥ 3 late in the last 10 cycles (100 ms) | DEGRADED | fresh commands still applied; amber telltale; driver message "Lane Keeping limited" |
| DEGRADED | ≥ 10 late in the last 50 cycles (500 ms) **or** DEGRADED for > 300 ms | UNAVAILABLE | ramps linearly to 0 over 200 ms, then 0; grey telltale; "Lane Keeping unavailable, take over" |
| DEGRADED | 0 late in the last 50 cycles | ACTIVE | normal |
| UNAVAILABLE | 0 late in the last 200 cycles (2 s) | ACTIVE | ramps back in over 200 ms |

**The two honest demonstrations, kept separate:**
- **rc3 (warning-only):** response time crosses the 3 ms warning line with **no** deadline misses. Ballast aborts on the warning budget **before any miss**, and `actuator_gw` stays ACTIVE. This is the only case where "before the car notices" may be said, and only if the recorded actuator state and trajectory show it.
- **rc2 (severe):** the first observed miss breaches the 0-miss budget and Ballast rolls back. This is **detection and recovery after a violation, not prevention**. Whether LKA reached DEGRADED or UNAVAILABLE before recovery is whatever was measured (rollback latency vs the thresholds above), and the video states it as measured.
- **Readiness-only baseline with rc2:** nothing intervenes; LKA goes UNAVAILABLE and the car drifts in the bend.

### 4A.3 Consequence twin (`vehicle_plant`): minimal, deterministic, documented

**Process and timing.** Native QNX process on CPU 2 at best-effort priority (§5.2). On each wake it integrates the elapsed monotonic time in fixed 1 ms sub-steps, **at most 20 sub-steps per wake**. If more time has elapsed, it advances the state over the remaining interval in a single analytic step, sets `plant_lag = true` and records the lag in ms (no unbounded backlog). Every published state carries `plant_ts_us`; consumers compute `plant_age_ms`. `lka_steer` treats plant input older than 20 ms as stale (it holds its last command and flags the cycle), and the Cockpit greys out the vehicle pane while `plant_lag` is set. So a stale simulation is never shown as a real deviation.

**Model (lane-frame kinematic bicycle, SI units):**
| Symbol | Meaning | Value |
|---|---|---|
| `v` | speed (constant) | 20 m/s (72 km/h) |
| `L` | wheelbase | 2.7 m |
| `κ(s)` | road curvature along the path | 0 for the first 100 m, then 1/250 m⁻¹ (radius 250 m) |
| `e_y` | lateral offset from lane centre (left positive) | state, m |
| `e_ψ` | heading error relative to the road | state, rad |
| `δ` | applied road-wheel angle = `δ_lka` from `actuator_gw` | input, rad, clamped to ±0.10 |

Equations (1 ms explicit Euler):
- `ė_y = v · sin(e_ψ)`
- `ė_ψ = (v / L) · tan(δ) − v · κ`
- `ṡ = v` (distance along the road)

**Controller in `lka_steer` (feed-forward + feedback):** `δ_lka = L·κ − k_y·e_y − k_ψ·e_ψ`, with `k_y = 0.1 rad/m` and `k_ψ = 0.8 rad/rad` `[ASSUMPTION]`, tuned in step A for a well-damped response, then fixed.

**Lane geometry and outputs:** lane half-width 1.75 m, vehicle half-width 0.90 m, so **lane departure** when `|e_y| > 0.85 m`. Time to lane crossing: `TLC = (0.85 − |e_y|) / |ė_y|` when `|ė_y| > 0`.

**Expected scale, for sanity only (the Cockpit shows measured runs):** with no assist in the bend (`δ = 0`), `ë_y ≈ −v²κ = −1.6 m/s²`, so the car leaves the lane about **1.0 s** after assist is lost. That is visible on screen and matches the time scale of `actuator_gw`'s thresholds.

`mirror_ctl` drives a one-axis mirror model (angle follows the commanded rate, 30°/s, limits ±30°); late commands only slow the motion.

Labels everywhere: "illustrative consequence model; simplified kinematics; lane-assist contribution only; no driver model; not validated vehicle dynamics".

### 4A.4 Update services with real-world names
| Package | What it represents | Used for |
|---|---|---|
| `telematics-agent` 1.4.0 | connected-services telemetry uploader, current version | previous / known-good |
| `telematics-agent` 1.5.0 | benign feature update | clean rollout |
| `telematics-agent` 1.5.0-rc2 | **regression:** new compression worker at `SCHED_FIFO` 60; its core comes from the deployment manifest (CPU 1 in the misconfigured manifest, CPU 3 in the comfort manifest) | deadline violations (C2); scenario 12 |
| `telematics-agent` 1.5.0-rc3 | milder variant of the same worker (lower duty cycle), tuned from C0 data | **warning crossings without misses** (F-07) |
| `telematics-agent` 1.5.0-rc4 | crashes on start | scenario 2 |
| `telematics-agent` 1.5.0-rc5 | never reports ready | scenario 3 |
| tampered 1.5.0 tar | digest mismatch | scenario 11 |
| `telematics-agent` 2.0.0 | major release with a **data-format migration**: on first start it converts the service's cache to a new format in a **new versioned directory** (`/data/telematics/v2/`), never in place, so 1.4.0's data stays intact for rollback. Manifest `telematics-2.0.0.parked.json`: source `running_version` 1.4.0, `vehicle_mode ["PARKED"]`, placement CPU 3 | scenario 13 |

The regressions are real code in declared test builds; the README states exactly what each does. Implementation note: under `SCHED_FIFO`, equal-priority threads are not time-sliced, so the rc2/rc3 worker must explicitly busy-wait then block (`clock_nanosleep`) in each period; a continuously runnable loop would behave differently from the declared pattern. A misconfigured priority and placement in deployment configuration is a realistic bug class and is the declared interference mechanism (G6).

### 4A.5 Ballast Cockpit (the visual layer)
A 2D web app (React/TS, Canvas/SVG; **no 3D**):

| Pane | Shows | Data source |
|---|---|---|
| **Vehicle** | top-down road with the bend, car, lane lines, `δ_lka`, lateral-offset trace, TLC, LKA telltale; mirror angle | `vehicle_plant`, `actuator_gw` |
| **ECU** | the 4 guest cores as lanes with their residents (from the deployment placement); oscilloscope strip of each protected function's response time with warning and deadline lines; counts with denominators | function cycle records |
| **Update** | OTA timeline CHECK → … → COMMITTED / ROLLED_BACK / REJECTED, version badge 1.4.0 → 1.5.0, placement, evidence lights, `contention_risk` line, BI-1…BI-13 status, journal tail | supervisor events, journal |
| **Driver HMI strip** | "Telematics update installing in background", "Lane Keeping limited / unavailable, take over", "Update reverted, previous version restored" | derived from the above |

**Causal timeline (the spine of the Cockpit).** One horizontal, timestamp-aligned track joining, on a single clock: candidate version and placement → first response-time warning/miss → `actuator_gw` rejections and state changes → Ballast DECISION → route restored → candidate stopped → vehicle lateral offset and TLC. Clicking any event shows the underlying record.

Modes:
- **Replay** (built first): from recorded runs in `results/raw/`. Every frame comes from a recorded QNX run. This powers the video and the static site with no QEMU needed.
- **A/B split:** readiness-only vs Ballast. Allowed only for **matched runs**: same starting vehicle state, same seed, same candidate image digest and placement, same interference pattern, same environment snapshot; only the policy differs. Each run carries a `match_key` hash of these inputs and the Cockpit refuses to pair runs whose keys differ.
- **Live:** from the target over the telemetry socket.

### 4A.6 Telemetry data contract
Every record carries `boot_id`, `ts_monotonic_us` (one guest clock for all sources), `txid`, `candidate_version`, `placement_cpu` and `run_id`.
- Function cycle: `fn, cycle, release_us, compute_us, cmd_seq`.
- Gateway verdict: `fn, cycle, e2e_us, fresh, late, warn`.
- Actuator: `cmd_seq, fresh, applied_delta, fn_state`.
- Plant: `plant_ts_us, plant_age_ms, plant_lag, e_y, e_psi, s, delta_applied, tlc_ms`.
- Rollout events: journal `seq` and type, mirrored into the stream.

A native `ballast-telemetry` process reads shared memory and streams to the host at the lowest priority, never on a protected CPU. The same records go to `results/raw/` for the benchmark and replay.

### 4A.7 Reaction budgets and the R1/R2 acceptance bounds (derived, then measured)

**Key fact:** restoring the **route** restores the service, but only **containing or stopping the candidate** removes CPU interference from `lka_steer`. So the vehicle-relevant bound is on removing interference, and route restore has its own bound.

**Rollback order:** (1) **contain**: lower every candidate thread to priority 1 with `SchedSet` (microseconds; `[VERIFY]` the ability to change another UID's threads: step A containment probe), (2) restore the route, (3) stop the candidate (a `qcmctl` stop run by the container-control thread, escalating on the rollback thread's own deadline to a direct `kill()`, `[VERIFY]` signalling ability). Each step is journaled separately. If step A shows containment is not available, step (1) is skipped and the containment bound below becomes a **measured, not guaranteed** quantity (stated as such in the README). If containment works but direct signalling does not, the stop goes only through `qcmctl` (container-control thread), the stop bound is likewise **measured, not guaranteed**, and the README says so; containment and route restore remain the claims and the stop is cleanup.

**Derivation against both UNAVAILABLE triggers (§4A.2):** UNAVAILABLE fires at whichever comes first:
- **T1:** ≥ 10 late cycles in the last 50. Worst case, every cycle late from the first miss: the 10th late cycle falls **90 ms** after the first (9 more periods of 10 ms).
- **T2:** > 300 ms in DEGRADED. DEGRADED starts at the 3rd late cycle in 10, at the earliest **20 ms** after the first miss, so T2 cannot fire before **320 ms**.

The earliest applicable trigger is **T1 at 90 ms** (worst case). For the declared rc2 pattern (≈ 27% late cycles in the gate), T1 would take roughly 35–40 cycles (≈ 350–400 ms), and T2 (≈ 320 ms) comes first. The bound is set against the **worst case**, not the favourable measured pattern.

| Quantity (from the first late cycle) | Bound `[ASSUMPTION]` | Relation to the triggers |
|---|---|---|
| Detection (supervisor DECISION) | ≤ 10 ms | lateness is known at release + 5 ms; supervisor monitor tick 5 ms |
| **Interference removed (containment)** | p95 ≤ 40 ms, **max ≤ 80 ms** | below the earliest UNAVAILABLE trigger (90 ms): avoidance of UNAVAILABLE is **claimed only for trials that meet this bound** |
| Route restored to last-known-good | p95 ≤ 50 ms, max ≤ 100 ms | service continuity; no `/data` write, open or `fsync` on the rollback thread or the proxy (§7.2; A7 measured `/data` writes stalling for tens of milliseconds) |
| Candidate fully stopped | p95 ≤ 200 ms, max ≤ 250 ms | cleanup after containment |

**What is and is not claimed:** DEGRADED can occur before Ballast acts, because detection needs at least one late cycle and DEGRADED needs only three; it is **not** claimed to be prevented. Avoidance of UNAVAILABLE is claimed only where containment met its bound, per trial, and the Cockpit shows the LKA state reached in every run. Bounds are never loosened after measurement; a miss is published as a failed bound with its cause.

### 4A.8 UNKNOWN evidence: timer definitions (one rule for all signals)

- **Clock origin:** every UNKNOWN timer runs from the timestamp of the **last fresh sample** of that signal (not from the moment it was classified stale).
- **Signal that has never produced a fresh sample:** its origin is the **subscription time** `t_sub`, the moment the supervisor starts requiring that signal (entry into the state that needs it, e.g. START for `candidate_alive`, VALIDATE for `candidate_priority`, the supervisor's start for protected functions). The rule is then identical: `last_fresh := t_sub` until a first fresh sample arrives. So a silent-from-birth signal is UNKNOWN after `max_age_ms` and reaches its outcome after the same reaction limit as one that stopped.
- **Stale:** a signal is UNKNOWN once `now − last_fresh ≥ max_age_ms` (inclusive, same comparison as the reaction limit).
- **Observation:** the supervisor evaluates every 5 ms, so a threshold `X` is observed within `[t₀ + X, t₀ + X + 5 ms]`. All test expectations use this window.
- **Reaction:** the outcome fires once `now − last_fresh ≥ reaction limit`; the supervisor evaluates every 5 ms, so the decision lands within `limit + 5 ms`. Constraint: `max_age_ms < unknown_reaction_ms`.

| Signal class | `max_age_ms` | Reaction limit (from last fresh) | Outcome | Where configured |
|---|---|---|---|---|
| Protected function **on the candidate's CPU** (LKA) | 30 (3 periods) | `unknown_reaction_ms` 50 (5 periods) | ROLLBACK, `protected_evidence_unknown` | `config/functions.json` |
| Protected function on the candidate's CPU (mirror) | 150 (3 periods) | 500 (10 periods) | ROLLBACK | `config/functions.json` |
| Protected function **not** on the candidate's CPU | as above | VALIDATE: `evidence_timeout_s` 30 s; WATCH: none | **VALIDATE:** HOLD (no promotion while any protected function's health is unknown), then ROLLBACK `offcpu_protected_unknown` at the limit. **WATCH:** not part of the candidate-relevant set; journal `NOTE` and Cockpit warning only, commit is not blocked | `config/functions.json`; limit from manifest `policy` |
| Candidate readiness (VALIDATE) | probe interval | `readiness_timeout_s` 30 s | ROLLBACK, `readiness_timeout` | manifest `readiness` |
| Other non-protected signals in VALIDATE (`candidate_alive`, `candidate_priority`, `route_confirmed`) | 1000 | `evidence_timeout_s` 30 s | ROLLBACK, `evidence_unavailable` | manifest `policy` |
| Other non-protected signals in WATCH | 1000 | `watch_evidence_timeout_s` 5 s | ROLLBACK, `watch_evidence_unavailable` | manifest `policy` |

**Candidate-relevant evidence set (used by PROMOTE and COMMITTED).** `candidate_ready`, `candidate_alive`, `candidate_priority`, `route_confirmed`, and the protected functions **on the candidate's CPU** (by its placement). PROMOTE additionally requires every protected function, on any CPU, to be PASS (promotion only into a healthy vehicle). COMMITTED requires only the candidate-relevant set to be PASS for the rollback window, because a fault in a function on another CPU is not attributed to the candidate under the declared CPU-interference model. This is a stated assumption: interference paths other than shared CPU (memory, I/O, `io-sock`) are not modelled, and off-CPU UNKNOWN during WATCH is journaled so it is visible.

Every UNKNOWN therefore has a bounded outcome in VALIDATE (ROLLBACK at its limit) and in WATCH (ROLLBACK at its limit for candidate-relevant signals; NOTE for off-CPU protected functions, which also cannot block COMMITTED), so no state can wait forever. The explorer's liveness property (§9.1) uses exactly these timers.

---

## 5. Architecture

Everything except the console runs on the QNX target.

```
manifest.json ─▶ ┌────────────────────────── QNX target (QEMU x86_64) ─────────────────────────┐
                 │  ballast-supervisor (native, priority above interference, own CPU)          │
                 │   ├─ core/  (pure C11: policy, state machine, invariants)   ◀── same source ─┼─ sim / explorer / WASM
                 │   ├─ adapter-qcmctl   fork/exec qcmctl, timeouts, idempotent                │
                 │   ├─ adapter-health   reads fn metrics; TCP readiness probe                 │
                 │   ├─ adapter-proxy    control socket to ballast-proxy                       │
                 │   └─ adapter-journal  append-only, CRC-chained, durable                     │
                 │  ballast-proxy   (native TCP proxy: stable endpoint → active container)     │
                 │  lka_steer/mirror_ctl (native FIFO, CPU 1) · actuator_gw · vehicle_plant    │
                 │  candidate v1/v2 (QNX containers, pod network, TCP health + version)        │
                 └──────────────┬──────────────────────────────────────────────────────────────┘
                                │ socket (events, journal tail)
                 Host: Ballast Cockpit (live + replay) · scripts · results/          
```

### 5.1 Components

| Component | Where | Responsibility |
|---|---|---|
| `lka_steer` (was `crit`) | native | protected function, 10 ms period, 5 ms deadline, `SCHED_FIFO`; publishes timing + heartbeat via native shared memory (seqlock); `mirror_ctl` likewise (§4A.1) |
| `actuator_gw` | native | vehicle-side freshness check and degradation state machine (§4A.2) |
| `vehicle_plant` | native | consequence twin (§4A.3) |
| `ballast-telemetry` | native | streams per-cycle records to the host; low priority |
| `ham` + Guardian | native, CPU 0 | restarts the supervisor on death (§5.4) |
| `ballast-supervisor` | native | Runs the core; effects only through adapters; never depends on the candidate |
| `ballast-proxy` | native | Stable endpoint; control socket `SET_BACKEND`, `GET_BACKEND`; declared drain policy |
| Candidate | container | Two versions; each exposes `/health` and `/version` on its TCP port |
| Journal | native file on `/data` | Append-only, CRC-chained, durable (section 7) |
| Console | host | Thin client; no decisions |

### 5.2 CPU topology, priorities and privileges `[ASSUMPTION]`; P0/R0 in step A, R1–R4 in step E

QEMU runs with 4 vCPUs (the `mkqnximage` maximum). **All QEMU threads are restricted to the host P-core logical CPUs 0, 2, 4 and 6** (`taskset -a`). This is a CPU mask for the whole QEMU process, not a one-to-one vCPU-to-host-CPU mapping; per-vCPU pinning is claimed only if separately configured and verified.

**Topology: one protected function per CPU, so placement decides exposure.** CPU 1 is **not** claimed to be free of system-daemon activity: only `ham`/Guardian are pinned, and `io-sock` and `devb-eide` run with many threads at RR priorities that can run on any CPU. Whether a server thread runs at its client's priority (so work done for supervisor threads at FIFO 65/66 could run above `lka_steer` on CPU 1) is `[VERIFY]` and is an R0 A/B question (floating daemons vs daemon threads pinned to CPU 0 by a boot-time root helper). The helper is not part of this plan until that measurement justifies it.

| Guest CPU | Residents | Role |
|---|---|---|
| CPU 0 | `ham` + Guardian (the only pinned system processes, runmask 0x1 `[PLATFORM]`); other system daemons (`io-sock`, `qcmgr`, `qrunc`, `devb-eide`, shell/ssh) are **not** pinned and float over all CPUs (runmask 0xf) `[PLATFORM]` | system |
| CPU 1 | `lka_steer` (safety-relevant); a candidate **only** when its deployment placement puts it here | steering core |
| CPU 2 | `ballast-supervisor`, `ballast-proxy`, `actuator_gw`, `vehicle_plant`, `ballast-telemetry` | control plane and vehicle twin |
| CPU 3 | `mirror_ctl` (comfort); default home of non-critical services such as `telematics-agent` | comfort / apps core |

**Placement comes from deployment configuration, never from code.** Every candidate build reads its CPU placement from the container configuration (`config.qnx.resources.cpu_affinity` in the container JSON `[PLATFORM]`: a string holding a **hex mask** such as `"0x8"` for CPU 3, never a CPU list; it sets the main thread's runmask **and** inherit mask; a mask that does not match a CPU cluster is accepted at create and refused at start: in A7 the string `"3"` (mask value 3), covering the existing CPUs 0 and 1, was refused at start) and, for the declared interference worker, from an argument passed in that configuration. Nothing in rc2 or rc3 hard-codes a core. The same image is deployed with two manifests:
- `telematics-1.5.0-rc2.steering.json`: placement CPU 1 (mask `0x2`; the misconfiguration that puts the worker beside `lka_steer`);
- `telematics-1.5.0-rc2.comfort.json`: placement CPU 3 (mask `0x8`; beside `mirror_ctl`).

The manifest's `placement.cpu_affinity` is a **list of CPU numbers** (§3.4); the adapter converts it to the hex mask, and `CHECK` fails closed on an empty list, an unknown CPU, a conversion mismatch or a mask that is not a valid cluster mask (a list such as `[1,3]` converts to `0xa`, a non-cluster mask of the same kind as the refused value 3; the value `0xa` itself was not tested `[ASSUMPTION]`). The container configuration never carries a list.

| Actor | CPU | Policy / priority | Privilege | Note |
|---|---|---|---|---|
| Supervisor monitor + rollback thread | 2 | FIFO 70 | **stays root** `[PLATFORM]` (also required by `qcmctl` and by the runmask readback); keeps `PROCMGR_AID_PRIORITY` and `PROCMGR_AID_SCHEDULE` explicitly via `procmgr_ability()` | never blocks on the candidate, console or filesystem (no `/data` access at all, §7.2), **and never calls `qcmctl`** (stop requests go to the container-control thread; its own deadline escalates to a direct `kill()`). **First action after every start, including a `ham` restart:** a process started by `ham` inherits runmask and inherit mask 0x1 `[PLATFORM]`, so the supervisor sets its own runmask and inherit mask to CPU 2, verifies them by readback, and only then sets FIFO 70 and arms |
| `ballast-proxy` | 2 | FIFO 66 | `PROCMGR_AID_PRIORITY` | route switch must not wait on qcmgr |
| Supervisor container-control thread (every `qcmctl` call: import, create, start, stop, status) | 2 | FIFO 65 | as supervisor (root) | each `qcmctl` runs as a child process killed at its timeout (§7.2 contract); **no `/data` access**; a rollback request makes the control thread abandon its wait for any forward `qcmctl` (the local child is killed) and serves the rollback request first; killing the child is **not** cancellation of the runtime-side operation (§7.2); it consumes the rollback-request ring (polled first) and the forward-request ring |
| Supervisor forward-action thread (runs the §7.2 forward steps: import, create, start, PROMOTE, COMMITTED) | 2 | FIFO below 64 and above 20 (value fixed in A8) | as supervisor | the **only producer of the forward-request ring**; below `actuator_gw` so it can never delay it; never calls `qcmctl` itself (requests go to the control thread), never touches `/data` (journal steps go to the I/O thread); may wait for completions, because it is not on the safety path; a rollback decision preempts it (act-first); it also writes the last-known-good descriptor and the in-memory copy of it (§7.2) |
| Supervisor I/O thread (journal `write` + `fsync`, ring poll, `/dev/shmem` mirror, DECISION drain) | 2 | FIFO 65 | as supervisor | bounded timeouts; the **only** thread that touches `/data` |
| `actuator_gw` | 2 | FIFO 64 | `PROCMGR_AID_PRIORITY` | event-driven per LKA command plus an absolute timer at each release + 5 ms (§4A.2); **WCET measured** in step A and kept far below 1 ms |
| `vehicle_plant` | 2 | FIFO 20 | none | best-effort: integrates **elapsed monotonic time** in fixed 1 ms sub-steps, so preemption delays its output but does not change the physics; never preempts the control plane |
| `ballast-telemetry` | 2 | FIFO 10 | none | lowest |
| `lka_steer` | 1 | FIFO 60 `[GATE]` | none needed (≤ 63) | |
| `mirror_ctl` | 3 | FIFO 50 | none | comfort function sits below safety functions |
| Candidate services | 1 or 3 by placement | ≤ `priority_cap` | **no `PROCMGR_AID_PRIORITY`**; always non-root (`run_as_user` 10) `[PLATFORM]`: a non-root container can set FIFO ≤ 63 and its own runmask, and FIFO 70 is refused (EPERM). **No candidate runs as root:** a root container can set FIFO 70 `[PLATFORM]`, so `CHECK` rejects `run_as_user` 0 for every candidate, rc2 included | |
| `qcmgr` / `qrunc` | floating (0xf) `[PLATFORM]` | RR 10 `[PLATFORM]` (A6); can it be raised `[VERIFY]` | root | container stop depends on qcmgr (R3) |
| `ham` + Guardian | 0 (0x1) `[PLATFORM]` | 10r and two threads at 253r `[PLATFORM]` | root | supervisor restart on ham (R4); the restarted process inherits CPU 0 until it re-pins itself |

**Priority privilege (QNX 8.0 docs):** unprivileged threads may use priorities 1–63; priorities above 63 need `PROCMGR_AID_PRIORITY`. Root holds the ability by default; UID 0 alone is not treated as proof: A6 measured that a root process with the ability denied is refused (EPERM) and that a non-root process is refused; the supervisor checks its own effective priority at startup and refuses to run without it.

**Three separate things, never confused:**
1. **OS enforcement:** candidates run without `PROCMGR_AID_PRIORITY`, so the kernel refuses priorities above 63. This is the only hard boundary; step A verifies it from inside a candidate container.
2. **Declared policy:** `placement.priority_cap` in the manifest (60 for this deployment). A candidate thread above the cap makes `candidate_priority` **FAIL** (rollback).
3. **Observation:** every candidate thread is inspected, and a thread at or above the priority of a protected function **on the same CPU** is recorded as `contention_risk` with tid, policy, priority and the thread's placement **tagged with its evidence class**: `inspected` (runmask read by the supervisor), `declared` (from the manifest) or `self_reported` (from the candidate). The journal stores the class with every placement value, and the Cockpit shows `declared` and `self_reported` in a distinct style with that label; neither is ever shown or described as inspected. It does not decide on its own; the measured deadline evidence decides. It is the root-cause line in the journal and the Cockpit.

**Placement is a default, not a boundary `[PLATFORM]`.** The container's `cpu_affinity` sets where a process starts. A contained process can change its own main-thread runmask, overriding the configured placement (A7: configured CPU 1, process sets CPU 3, the main thread moves; threads it spawns keep the configured inherit mask). Therefore placement is **never** described as enforced, anywhere in the README or Cockpit. The only OS-enforced boundary stays priority (item 1, valid only for non-root candidates). A candidate that moves itself onto a protected CPU is **required** to be caught by the 100 ms thread scan (item 3, evidence class `inspected`) and, independently, by the deadline evidence. A7 showed only that the relocation is possible; the scan's detection of it is a requirement `[VERIFY]` until the self-relocation test in step E (below) passes, and is not stated as fact before that. Whether `secpol` can deny a container's runmask changes is `[VERIFY]` and is not relied on.

Why observation does not decide: on QNX a lower-priority thread cannot delay a higher-priority one through CPU time alone, so the real risk is equal-or-higher priority on a shared core (rc2) or causes the inspection cannot see. The timing gate catches the **effect** whatever the cause; the inspection **explains** it.

**Two separate verifications (step A results marked; the rest stays `[VERIFY]`):**
- **Priority and policy:** `sched_getparam(pid)` reports only one thread, so it is not used. The supervisor enumerates all threads of each candidate process (iterating thread status through `/proc/<pid>/as` with `devctl(DCMD_PROC_TIDSTATUS)`) and reads each thread's policy and priority with `SchedGet(pid, tid, …)` or from that status. Inspecting another UID's process needs `PROCMGR_AID_SCHEDULE`; non-root enumeration of another process's threads also needs the `XPROCESS_MEM_READ` ability, and secure procfs blocks an ordinary user from `/proc/<pid>/as` entirely `[PLATFORM]`, which is moot because the supervisor is root. The qcmctl status field `user` is unreliable (it shows 0 for a uid-10 container) `[PLATFORM]`: the container's uid always comes from native inspection, never from that field.
- **Placement (runmask) `[PLATFORM]`:** as root, the `ThreadCtlExt` readback (which also reports the inherit mask) and the `pidin` runmask output both report a thread's placement, and they agreed for every thread tested (A6, A7); the readback call (GET_AND_SET with 0) can write, so the supervisor verifies the mask is unchanged after each read and self-tests against a known process at startup. The `ThreadCtlExt` readback was exercised on the 32 threads of the P/D/A/O matrix; the HAM-started test processes were verified from their own read of the mask and from `pidin`, not with `ThreadCtlExt`. It is therefore not claimed to work for arbitrary processes. `SchedGet` and `sched_getparam` do not report the runmask; the readback above does. **Fallback, kept:** if the startup self-test fails, or any readback cannot be verified unchanged, placement evidence is recorded as two weaker, separately labelled items: the placement in the deployment manifest (`declared`) and the candidate's own report of the runmask it set (`self_reported`). The README then says placement is declared and self-reported, not supervisor-verified.

**Sampling, not an instantaneous cap:** the scan runs every 100 ms during VALIDATE and WATCH. A priority change is detected on the next scan, within 100 ms; it is not prevented between scans. Only the OS limit (no `PROCMGR_AID_PRIORITY`) is instantaneous.

**Gate finding G6 is about the interferer, not the supervisor.** It shows a container can run at FIFO 60 on a chosen CPU; it does **not** show the supervisor will out-rank everything. That is what P0, R1 and R2 prove.

**Experiments (each repeated ≥ 30 times).** P0 and R0 need no supervisor and run in step A; R1–R4 need the real supervisor, proxy and HAM and run in step E (§13).
- **P0, reaction probe (step A):** a stub thread at FIFO 70 on CPU 2 records its own wake-up latency while an rc2 worker runs on CPU 2 and on CPU 1.
- **R0, interference (step A):** rc2 on CPU 1 vs `lka_steer`; rc2 on CPU 3 vs `mirror_ctl` (scenario 12 inputs).
- **R1, resilience by placement (step E):** interference on CPU 1; supervisor on CPU 2 detects, restores the route, stops the candidate. Route-restore and candidate-stop latency reported separately, judged against §4A.7.
- **R2, resilience by priority (step E):** an rc2 worker also on CPU 2 via the **diagnostic-only manifest `diag-r2-cpu2.json`**; the supervisor at FIFO 70 must still act within the bounds in §4A.7. CHECK rejects any normal manifest that places a candidate on CPU 0 or CPU 2 (allowed candidate CPUs come from `config/functions.json`); the diagnostic manifest is accepted only with an explicit `--diagnostic` flag, is journaled as diagnostic, and never appears in a demonstration of normal deployment.
- **R3, dependency check (step E), two conditions reported separately:**
  - **R3a, normal topology:** stop latency through `qcmgr` (not pinned: it floats over all CPUs `[PLATFORM]`; unstressed) while the candidate interferes on CPU 1; the trial records `qcmgr`'s actual runmask and where it ran (`pidin`). This is the system-level latency of a normal rollback.
  - **R3b, diagnostic:** the same, with an additional diagnostic-only load on CPU 0 (`diag-r3-cpu0.json`, `--diagnostic` flag) to show how much the stop path depends on `qcmgr` being scheduled. Because `qcmgr` is not pinned to CPU 0, a CPU 0 load may not slow it at all; that is reported as measured, with `qcmgr`'s actual placement recorded, and a load on every CPU is the further diagnostic option if the CPU 0 load shows no effect. It informs the design (containment and route restore must not depend on `qcmgr`); it is not a normal deployment.
- **R4, restart path (step E):** supervisor killed while rc2 runs; time until HAM has restarted it, the supervisor has re-pinned itself to CPU 2 and verified it, and recovery has reconciled.
- **Concurrent journal activity (R1–R3):** every R1–R3 trial runs with the I/O thread persisting journal records (`fsync` per journaled action), so any `/data` stall that reaches the rollback path shows up in the measurement. The bounds are not relaxed to absorb it.
- **Self-relocation (step E, with the containment probe):** a candidate worker moves itself onto CPU 1 during WATCH; record the scan latency to `contention_risk` with class `inspected` and the effect on `lka_steer`.

### 5.3 Real-time metric definitions (fixed before code)
- **Release time** = absolute start of each period (`CLOCK_MONOTONIC`, `clock_nanosleep` absolute).
- **Response time** = completion − release. **Deadline miss** = response > 5 ms.
- **Warning** = response > `warn_us` (calibrated from baseline distribution, section 10.3; initial `[ASSUMPTION]` 3000 µs).
- **Windowed miss rate** over the last `N` cycles (default 100 = 1 s). Staleness: sample older than `max_age_ms` ⇒ `UNKNOWN`.
- Values are integers in microseconds; no floating-point in `core/`.

### 5.4 Supervisor restart: QNX High Availability Manager
QNX 8.0 ships `ham`, a self-monitoring "smart watchdog" with a Guardian process that can restart a process on death. The supervisor is registered with HAM (death condition → restart action). This makes the crash-point tests realistic (the system restarts the supervisor, not the test script) and uses a QNX-specific technology. `ham` and its Guardian are in the target image and start at boot `[PLATFORM]`; a killed test process was restarted 10 of 10 times with an unchanged boot ID `[PLATFORM]` (informal latencies in `PLATFORM_FACTS.md`, not a claim). `ham` itself runs with runmask 0x1, and a process it starts inherits that mask `[PLATFORM]`: the supervisor therefore re-pins itself to CPU 2 before doing anything else (§5.2). Restart latency for the real supervisor is measured in R4.

### 5.5 Proxy path and fallbacks (decided now, tested in step A)
1. **Primary:** native `ballast-proxy` connects to the active container's pod IP and port (POD mode). `[PLATFORM]` reachability confirmed in A7: a native root process and a native non-root process both connected 3 of 3 times. The pod IP is read from `qcmctl pod status -O json` (`status.network.ip`) after every pod create and **never cached across a pod re-create**: each new pod got a new IP, while the IP was stable across a container stop and start inside the same pod. A stopped container refuses connections within about 0.1 ms; a connection to the IP of a **removed pod hangs until the caller's timeout** (still waiting at the 10 s bound). The proxy and every route-confirm probe therefore use non-blocking connects with deadlines far below 10 s and never block a FIFO 66/70 thread. `qcmctl pod remove` is refused while a container runs, so teardown is stop, then remove.
2. **Fallback 1:** container network mode that shares the host stack. The pod config documents `network_namespace` 0 = POD, 2 = HOST, 4 = NONE `[VERIFIED]`; the HOST mode was **not tested** because the primary path works. Each version would listen on its own port and the proxy would target `127.0.0.1:<port>`.
3. **Not adopted by default:** a containerized proxy. It would put the rollback route behind the container runtime. It may only be considered if the supervisor-to-proxy control channel and its failure behaviour are demonstrated and BI-10 (rollback independent of the candidate and runtime) still holds; otherwise the native proxy remains the only route switch.
Whichever path works is recorded in `PLATFORM_FACTS.md` and the README; BI-1 and the route-confirm probe apply unchanged.

---

## 6. Rollout state machine (specification)

### 6.1 Evidence is tri-state, per signal
`PASS | FAIL | UNKNOWN`. Signals: `fn_heartbeat`, `fn_deadline` (per co-located protected function, from the **actuator-side** fresh/late verdicts and `e2e_us`, judged against its profile budget), `candidate_ready`, `candidate_alive`, `candidate_priority`, `route_confirmed`. Aggregate: any `FAIL` ⇒ FAIL; else any `UNKNOWN` ⇒ UNKNOWN; else PASS. Missing heartbeat, stale sample and probe timeout are **distinct reasons**, all `UNKNOWN`.

### 6.2 States
`IDLE → CHECK → IMPORT → STAGE → START → VALIDATE (incl. hold-down) → PROMOTE → WATCH (rollback window) → COMMITTED`
Rejection path: `CHECK → REJECTED` (nothing changed). Failure path: `ROLLBACK → ROLLED_BACK`. If rollback itself cannot complete: `ATTENTION` (terminal, fail-closed, reports exactly what is and is not restored).

### 6.3 Transition rules (core)

| From | Event / condition | To | Action |
|---|---|---|---|
| IDLE | `start(manifest)` parses | CHECK | journal update request (update_id, version from → to) |
| CHECK | target matches, running version = `requires.running_version`, SHA-256 matches, vehicle mode allowed | IMPORT | journal check results |
| CHECK | any check fails | REJECTED (terminal) | nothing staged; reason journaled |
| CHECK | vehicle mode not allowed | CHECK (wait) | `HOLD:precondition`; after `precondition_timeout_s`, REJECTED |
| IMPORT | imported | STAGE | |
| IMPORT/STAGE/START | failure or timeout | ROLLBACK | reason recorded |
| START | candidate running | VALIDATE | begin evidence collection |
| START, VALIDATE→PROMOTE boundary | vehicle mode now outside `requires.vehicle_mode` (rechecked at each stage in `precondition_recheck`) | HOLD (previous version keeps serving) | `HOLD:precondition_changed`; if not restored within `precondition_timeout_s`, ROLLBACK (candidate stopped, nothing promoted) |
| PROMOTE | mode read (value + sequence counter) immediately before the route switch; the switch is performed; the mode is **re-read** right after | WATCH, or ROLLBACK | if the sequence counter changed and the new mode is not allowed, the route is switched straight back to last-known-good and the transaction rolls back. This is a **sampled precondition with check–act–recheck**, not an atomic guarantee: the candidate can be exposed for at most the duration of one switch (measured in step D, expected < 1 ms), and that window is reported |
| WATCH | vehicle mode leaves the allowed set (mode is sampled every evidence cycle) | ROLLBACK | for a PARKED-only update the candidate must not keep serving in DRIVE |
| VALIDATE | any FAIL | ROLLBACK | reason = failing signal + measured values |
| VALIDATE | any UNKNOWN | VALIDATE (hold) | promotion blocked; journal `HOLD:unknown:<reason>` |
| VALIDATE / WATCH | **co-located protected function**: time since its last fresh sample ≥ `unknown_reaction_ms` (LKA 50 ms, mirror 500 ms; §4A.8) | ROLLBACK | reason `protected_evidence_unknown`; missing evidence from a function sharing the candidate's CPU is treated as possible harm |
| VALIDATE | candidate not ready within `readiness_timeout_s` (30 s) | ROLLBACK | reason `readiness_timeout` |
| VALIDATE | other non-protected evidence: time since last fresh ≥ `evidence_timeout_s` (30 s) | ROLLBACK | reason `evidence_unavailable` |
| VALIDATE | candidate-relevant set **and all protected functions** PASS continuously for `hold_down` | PROMOTE | journal DECISION promote with numbers |
| VALIDATE | an off-CPU protected function's evidence UNKNOWN ≥ `evidence_timeout_s` from its last fresh sample (or `t_sub`) | ROLLBACK | reason `offcpu_protected_unknown` |
| PROMOTE | route confirmed | WATCH | journal DONE route; only now is promotion "successful" |
| PROMOTE | route switch fails | HOLD then ROLLBACK | **do not** journal promotion as successful |
| WATCH | FAIL, or co-located protected evidence past `unknown_reaction_ms` | ROLLBACK | restore retained previous version |
| WATCH | other non-protected evidence: time since last fresh ≥ `watch_evidence_timeout_s` (5 s) | ROLLBACK | reason `watch_evidence_unavailable` |
| WATCH | window elapsed with the **candidate-relevant set** PASS (§4A.8) | COMMITTED | previous version may now be removed; any off-CPU NOTEs from the window are listed in the commit record |
| ROLLBACK | previous routed + candidate stopped (graceful → forced, bounded) | ROLLED_BACK | |
| ROLLBACK | cannot restore | ATTENTION | fail closed |

`core` is a pure function: `step(state, event, now) → (state', actions[])`. It performs no I/O.

### 6.4 Rollback is two observable operations
Restoring the route and terminating the candidate are **separate journaled actions with separate confirmation**, so partial rollback is visible and recoverable. Stop uses bounded escalation (graceful, then forced) and reports whether recovery actually completed.

### 6.5 Proxy drain policy `[ASSUMPTION]`
New connections go to the active backend. On PROMOTE, in-flight connections on the old backend continue until close or `drain_ms`, then are closed. On ROLLBACK, connections to the candidate are closed immediately. A failed backend switch leaves the previous backend authoritative. The proxy reports, per backend, `authoritative` (bool) and `open_connections`; BI-1 is checked against exactly these fields, and a drain longer than `drain_ms` is a violation.

---

## 7. Journal and recovery protocol

### 7.1 Record format `[ASSUMPTION]`
`seq (monotonic), txid, type {INTENT|DONE|DECISION|HOLD|NOTE}, state, action, params, measured values, boot_id, ts_monotonic_us, prev_crc, crc`. `CLOCK_MONOTONIC` restarts at each kernel boot, so timestamps are comparable **only within one `boot_id`**. The boot identifier is a random 128-bit value created **once per kernel boot by a boot-time initializer** (`post_start`, before `ham` and the supervisor start) and stored at a RAM-only path (e.g. `/dev/shmem/ballast_boot_id`). `/dev/shmem` has no `rename()` (it returns ENOSYS) `[PLATFORM]`, so the initializer publishes with `open(O_CREAT|O_EXCL)`, one complete write of 32 hex characters plus a newline, and `fchmod` to 0444; readers validate the length and the character set and treat anything else as absent. The supervisor only reads it; a HAM-restarted test process saw the same ID `[PLATFORM]` (A4); no supervisor exists yet, so the same behaviour for the supervisor is a requirement to verify, while a reboot clears the path and the initializer creates a new one. A guest-internal reboot keeps the same QEMU process. If the supervisor finds no ID, it treats the boot as new and journals that. CRC-chained; a truncated or invalid tail is discarded on recovery and noted. Append-only; no record is ever modified.

### 7.2 Journal discipline: write-ahead forward, act-first backward

Two kinds of action need different ordering, because `fsync()` on the Power-Safe filesystem can be slow (§7.5), and A7 showed that even a plain `write()` to `/data` can wait: a write to one file waited for a concurrent `fsync()` of another file (exactly one write per `fsync` exceeded 1 ms), and `/data` writes also stalled with no `fsync` (class E-Q, sample; 8 of 13 intervals between consecutive stalls were 10.0 to 10.06 s and the others 3.0 to 26.7 s, so a fixed period is not established; `[VERIFY]` cause; worst observed 53.9 ms among 6052 overlapping writes, against 0.18 ms for the same loop on `/dev/shmem`). A finite sample cannot bound the stall. **No safety path, and no thread at FIFO 66 or 70, ever calls `write()`, `open()` or `fsync()` on `/data`.**

**Forward actions** (import, create, start, PROMOTE route switch, removing the previous version at COMMITTED):
1. `write()` + `fsync()` of `INTENT(action)` **before** the side effect.
2. Perform the action (idempotent).
3. Observe the actual effect (read back from `qcmctl` / proxy / probe).
4. `write()` + `fsync()` of `DONE(action, result)`.

The `qcmctl` calls of a forward action run on the container-control thread and its journal steps on the I/O thread: the forward-action thread requests the action, while the monitor/rollback thread keeps its 5 ms monitoring tick and requests nothing on the forward path, and the `fsync` completes asynchronously, so a rollback decision taken during a forward action is never queued behind a disk wait (the act-first path below preempts the forward action). Crash points: forward actions are covered by CP-1 to CP-8, the RAM-first rollback sequence by the rollback crash points CP-9, CP-10 and CP-12 to CP-18 (§7.4), with CP-11 for a crash during recovery.

**Safety actions toward the last-known-good version** (ROLLBACK containment, route restore, candidate stop and its escalation): RAM-first.
1. The rollback thread writes `DECISION(rollback, reason, measured values)` into a preallocated in-memory ring that is locked in RAM and pre-touched before arming. The ring is single-producer, single-consumer and lock-free: a fixed-size record, a CRC over a fixed number of bytes, one release store of the index; **no system call, no lock, no allocation, and the rollback thread never waits**; if the ring is full the record is dropped and a flag is set. This is the only step that precedes the safety actions. It is a **requirement** whose cost is measured under load in step A/E (P-A7-4); until then it is DESIGN, not a measured bound.
2. Contain, restore the route, then stop the candidate, **immediately**, without waiting for the I/O thread, for `/dev/shmem` or for any disk operation, and independently of whether anything below succeeds. Containment is `SchedSet` calls by the rollback thread; the route restore is a message to `ballast-proxy` with its own timeout; the stop is a **request written to the rollback-request ring** (an SPSC ring, below) without waiting (the rollback thread never calls `qcmctl`), and if the candidate is not stopped by the rollback thread's own deadline (checked at its 5 ms tick), the rollback thread escalates with a direct `kill()` by the candidate's process ID, a non-blocking system call (`[VERIFY]` ability).
3. The I/O thread (FIFO 65) polls the ring at its own period (the rollback thread sends no wake-up) and: (i) mirrors the record into the `/dev/shmem` record, best effort (the region is validated at arming; if it is absent, inaccessible, invalid, torn or cannot be published, the mirror is skipped, `NOTE:shm_record_unavailable` is journaled, and a blocked or slow publish can delay only this thread, never a safety action); (ii) `write()` + `fsync()` of the `DECISION`; (iii) then the `DONE` records, on `/data`. Rollback latency is measured without steps (i) to (iii), and the persistence delay is reported separately. The `/dev/shmem` region is two fixed-size slots (A and B), mapped, locked and pre-touched before arming, no `open()`, allocation or `ftruncate()` after arming; one release store publishes a slot. A separate fixed **last-known-good descriptor** (txid; the candidate's identity: process ID, uid, process start time, executable path and container id, once START has returned; last-known-good id and backend; current route backend) is written by the forward path (never by the rollback thread) **after START has returned**, after each `DONE(route)` and after COMMITTED, and is journaled as well. The forward-action thread also publishes the same fields as a supervisor **in-memory copy** for the live rollback path (single writer, a release store; a copy that cannot be validated counts as identity unavailable); the live path never reads `/dev/shmem`, and the descriptor serves recovery. If the reason cannot be recovered it is reported as **unavailable**; it is never invented. A record dropped because the ring was full is journaled by the I/O thread as `NOTE:ring_overflow` with the drop counters; it never blocks or delays anything. The record carries the monitor thread's tick index (no system call); the I/O thread adds the drain time, labelled as the drain time. If both slots hold records not yet persisted, the mirror is skipped and flagged, never overwritten.

**Rings.** There are exactly three rings, each fixed-size, preallocated, locked, pre-touched, lock-free and **strictly single-producer single-consumer**, and none ever makes its producer wait: the **decision ring** (producer: rollback thread; consumer: I/O thread), the **rollback-request ring** (producer: the rollback thread only; consumer: container-control thread) and the **forward-request ring** (producer: the supervisor's forward-action thread only; consumer: container-control thread). The monitor logic that decides a rollback runs on the rollback thread, so no ring has a second producer. The forward path's journal requests (forward-action thread to I/O thread) and completions (back to the forward-action thread) use separate channels; the rollback thread is neither producer nor consumer of any of them, and any wait on them happens only on the forward-action thread (their protocol is an A8 design obligation). The control thread polls the rollback-request ring first. A full decision ring drops the record and sets a flag. A full rollback-request ring means the request was not accepted: the rollback thread then goes straight to its own `kill()` escalation and sets a flag.

**Killing a `qcmctl` child is not cancellation.** It ends only the local client process. Whether `qcmgr` had already accepted, or later completes, the request is unknown. The supervisor therefore never treats the kill as cancelling the operation: before any conflicting operation on the same object it reads state back (`qcmctl status`, on the control thread) and reconciles, which the idempotent INTENT/DONE forward actions (§7.2) already require; the rollback safety actions (contain, route restore, direct kill) do not depend on that readback.

**Bounded-operation rule.** A deadline around an operation does not make the operation bounded. An operation may run on the rollback thread (or, during recovery, on the deciding thread) only if it is non-blocking by construction (plain access to pre-touched locked memory, a ring store, `SchedSet`, `kill()`) or is a single kernel call bounded with `TimerTimeout()` (`[VERIFY]` for that call and that state, step A). Everything else (opening or mapping `/dev/shmem`, `/proc` reads other than the single bounded identity call described under candidate identity, any `qcmctl` call, any message not so bounded) runs on a **helper thread**. The deciding thread waits on a helper only until the helper's deadline; an overdue helper is **abandoned** (its result, if it ever arrives, is discarded) and its source is treated as unavailable. **Helper lifetime is bounded:** helpers are never cancelled (a blocked system call cannot be safely cancelled); there is at most **one outstanding helper per operation class**, and a new helper of that class is not started while one is outstanding (the source stays unavailable and the condition is flagged); every helper result carries a generation number and a result from an older generation is discarded; the number of blocked helpers is therefore bounded by the number of operation classes, and a helper that never returns is reported.

**Timeout contract (values are measured in step A/R3 and recorded, not assumed; until then DESIGN).**

| Step | Bound | If it is exceeded or fails |
|---|---|---|
| Decision-ring write | non-blocking, a fixed number of stores | full: drop and flag |
| Rollback-request ring write (stop request) | non-blocking | full: go straight to `kill()` |
| Control-thread pickup | one poll period `T_poll` of the control thread | the rollback thread does not depend on it |
| One `qcmctl` call | `T_qc`, enforced by killing the child process | the call fails; reported as a stop failure |
| Rollback thread's stop deadline `D_stop` | measured from the request post: the manifest grace period, checked at the 5 ms tick | `kill()` by pid after the identity check (below); if unavailable, the stop bound is measured, not guaranteed |
| `kill()` / `SchedSet` | non-blocking system calls (`[VERIFY]`: containment probe) | failure is recorded and the next action proceeds |
| Live-path identity read | one `TimerTimeout()`-bounded call on a handle opened after START if verified, else a helper thread with a deadline `D_ident` | the check fails: containment and the direct kill are skipped and reported; route restore and the stop request proceed |
| Control thread stuck in an earlier call | the child is killed at `T_qc`; a rollback request makes the control thread abandon its wait for a forward call (not a cancellation of the runtime-side operation) | the rollback thread's deadline above is independent of it |
| Proxy route message | `TimerTimeout()` if verified, else a helper thread with a deadline `D_route` | route unknown; the proxy is held closed if last-known-good is unknown |

**Candidate identity (live rollback and recovery).** The descriptor stores (pid, uid, process start time, executable path, container id), written after START has returned. Before `SchedSet` or `kill()` by pid, the process information is re-read (on a helper thread during recovery) and **every** field must equal the descriptor; a mismatch (the process exited or the pid was reused) means **no action on that pid**. The same field-by-field check precedes `SchedSet` and `kill()` on the **live** rollback path, not only in recovery. On the live path the comparison is made against the supervisor's in-memory copy, never against `/dev/shmem`, and the process information is read by **one** bounded call: a single `TimerTimeout()`-bounded call on a process-information handle that the forward-action thread opens right after START returns (`[VERIFY]` that the call is bounded and which of the fields it returns, step A; a field it cannot return is checked at START only and recorded as such), or, if that is not verified, a helper thread with the deadline `D_ident` (an overdue helper is abandoned, §7.2 bounded-operation rule). `SchedSet` and `kill()` remain non-blocking system calls (`[VERIFY]`). If the check cannot complete in time or fails, containment and the direct kill are **skipped and reported**, and the route restore and the stop request proceed. The time of the identity read is part of the measured containment latency (P-A7-4). During recovery the same reads run on a helper thread (§7.4). The last-known-good version also runs as a non-root container, so owner UID alone never identifies a candidate and no scan by UID is used. If the descriptor is absent, invalid, or was not yet updated after START, no pid-based action is taken; containment and the direct kill wait for the identity from the journal (I/O thread) or from a `qcmctl` status read on the control thread, and the containment bound is not claimed for that case.

Why this is safe: the rollback direction is also the direction recovery takes by default whenever intent is unknown (§7.3), so a crash between act and sync can only be reconciled toward the same outcome. The `/dev/shmem` record carries the reason across a supervisor kill **only if it was published**; the in-memory ring is lost with the process. If neither the disk nor `/dev/shmem` holds the reason (a reboot or power cut before the drain, or a kill before the I/O thread mirrored it), recovery journals `NOTE:recovery:rollback_reason_unsynced` with the observed state; it never invents the reason.

Every terminal decision has a durable record **before** it is shown to the console or Cockpit (BI-6).

RAM-first changes **when the action is taken**, not **when a decision may be reported**. The in-memory ring and the `/dev/shmem` record are an act-first aid and never count as the durable record. The console and Cockpit show a decision as terminal only after the I/O thread's `fsync()` of its `DECISION` record has returned; until then they may show "rollback in progress" without presenting it as a recorded terminal decision. BI-6 is not weakened to make the asynchronous design easier.

### 7.3 Recovery on supervisor restart
1. Replay the journal to the last consistent `seq` and txid. Replay runs on the I/O thread; the rollback safety actions of §7.4 do not wait for it.
2. For each `INTENT` without `DONE`: query **actual** container state and proxy backend; never assume where the supervisor was. (The container query runs on the container-control thread; it applies to forward actions and never gates a rollback safety action, §7.4.)
3. Reconcile: complete the action if safe, otherwise compensate toward the last-known-good version (fail closed).
4. Journal `NOTE:recovery` with what was found and decided (written by the I/O thread; the rollback safety actions of §7.2 and the crash-point table in §7.4 do not wait for it).
5. **Cross-boot rule:** if the journal's last `boot_id` differs from the current one, every time-based quantity from the old boot (hold-down progress, rollback-window remaining, evidence age) is **UNKNOWN**, and the deterministic policy is:
   - **Routing first:** after a reboot `ballast-proxy` starts **closed** (no backend) and the supervisor sets it to the **last-known-good** version (the last COMMITTED one) before anything else. After a reboot the identity comes from the journal, because the `/dev/shmem` slots are gone; the proxy stays closed until it is known, so nothing is exposed meanwhile. A same-boot restart takes the identity from the last-known-good descriptor (§7.2) first and from the journal only if the descriptor is absent or invalid; until it is known the proxy is held closed (fail closed), while containment and stop do not wait for it. A candidate is never exposed on the strength of an old-boot journal entry.
   - Transaction in IMPORT…VALIDATE or PROMOTE: roll back to last-known-good.
   - Transaction in WATCH: route stays on last-known-good; the candidate (if still present) returns to **VALIDATE** with fresh evidence and a full hold-down, and is re-promoted only if it passes again; otherwise ROLLBACK. The old window is never treated as expired or as still running.
   - Journaled as `NOTE:recovery:cross_boot` with the observed state.
6. Recovery must be **idempotent**: running it twice equals running it once (BI-7), including a crash *during* recovery.

### 7.4 Crash-point matrix (supervisor killed at each point)

| CP | Kill point | Expected after restart |
|---|---|---|
| CP-1 | after INTENT(import), before effect | re-run or abandon; no half state; candidate absent or imported, consistent with journal |
| CP-2 | after import effect, before DONE | detect image present, record DONE, continue or rollback |
| CP-3 | after INTENT(start), before start | detect not running, decide per policy; never assume running |
| CP-4 | VALIDATE with partial evidence | evidence restarts as UNKNOWN; promotion blocked until fresh evidence |
| CP-5 | after DECISION(promote), before INTENT(route) | no route change; re-evaluate with fresh evidence |
| CP-6 | after INTENT(route), before proxy switch | read proxy backend; if unchanged, retry or roll back; never report success |
| CP-7 | after proxy switch, before DONE(route) | read proxy backend = candidate and probe confirms ⇒ DONE; else compensate |
| CP-8 | after DONE(route), in WATCH | same boot (HAM restart): window remaining recomputed from journal, candidate stays routed only under the same-boot restart rule below (a rollback known from a valid record or an observed route on last-known-good follows the common order instead); new boot: route to last-known-good, candidate back to VALIDATE (§7.3 step 5); previous version retained either way |
| CP-11 | during recovery itself | recovery resumes; result identical (idempotent) |

#### Rollback crash points (RAM-first sequence of §7.2)

Sequence on the rollback thread: (1) record in the ring, (2) **contain** the candidate (lower every thread to priority 1), (3) restore the route, (4) stop the candidate. The I/O thread runs **concurrently**: (i) mirror to `/dev/shmem`, (ii) `write()` and `fsync()` of the DECISION, (iii) DONE records. The I/O thread can run before, between or after the act steps, so the kill points below can coincide.

**Common recovery order (same boot).** Safety actions never wait for `/data`, `/dev/shmem` publication, the I/O thread, the container-control thread or any `qcmctl`/`qcmgr` call. (a) Re-pin to CPU 2 and verify. (a') On a **helper thread**, open, map and validate the ring, slots A and B and the descriptor; the deciding thread waits until the fixed deadline `D_recover` (value fixed in A8) and proceeds with whatever has returned; anything not returned is **abandoned** and treated as absent (§7.2 bounded-operation rule). (b) Read the actual state **only through bounded means**: the route backend from `ballast-proxy` (a message bounded as in the §7.2 contract; if it does not return, the route is treated as unknown); the candidate's identity from the descriptor, re-checked field by field before use (§7.2); and, only after the identity matches, every candidate thread's priority from the process status on a helper thread. There is no scan by UID. Containment applied by the dead supervisor is **never assumed to hold**: a non-root candidate can raise its own priority to 63 (§5.2), so priorities are re-read and containment re-applied. Container state through `qcmctl` is requested on the container-control thread and never gates contain, route restore or stop. (c) Validate slots A and B (CRC, boot ID, txid). (d) Decide whether a rollback is **known**: a valid record exists, or the observed route backend already equals the last-known-good backend (from the descriptor, not the journal) while a candidate process, identified by a matching descriptor, still exists. If it is known, go to (e). If not, the **same-boot restart rule** applies and nothing in (e) runs unless that rule later gives ROLLBACK. (e) Write the recovery decision into the ring (§7.2 step 1; the mirror goes to the **other** slot, and the old slot is retired only after its content has been journaled and the `fsync()` returned), then contain, restore the route (an idempotent message to the proxy), and stop (a request to the container-control thread plus the rollback thread's own deadline and direct `kill()`), exactly as in §7.2. If the last-known-good identity is not yet known, the proxy is held closed and containment and stop proceed. (f) The I/O thread replays and validates the journal tail and persists the DECISION and DONE records asynchronously; recovery steps that genuinely need the journal (reconciling forward-action INTENTs, §7.3) wait for it, the rollback safety actions do not. BI-6 is unchanged: nothing is shown as a terminal decision until the `fsync()` of its DECISION has returned. If containment fails (the `[VERIFY]` ability to lower another UID's threads, step A containment probe), record the failure and continue with route and stop.

**Degraded-identity recovery (no valid descriptor, or no process ID recorded yet).** This is an explicit state, not a normal recovery. Its first action is to **close the proxy** (it needs no identity, and a candidate then receives no new connections); no action is taken on any pid; the identity comes from the journal (I/O thread) or from a `qcmctl status` read on the control thread; the route is then restored when the last-known-good identity is known, and containment and the direct kill follow once the candidate's identity is verified. In this state the **candidate may keep running at its priority until identity is verified, and candidate containment is not guaranteed**; this is a stated safety limitation of the design, reported in the README, and the time from restart to verified identity is measured in step A/E and reported, never assumed. It is expected only when the `/dev/shmem` descriptor is missing or invalid.

**Same-boot restart rule (CP-8 and CP-9 when the route is unchanged and no rollback is known).** Recovery does not change the route by itself. The supervisor re-pins itself (§5.2), restarts every signal as UNKNOWN with `t_sub` = the restart time (§4A.8), and applies the §4A.8 outcomes: any FAIL, or a candidate-relevant signal that is not PASS by its limit, gives ROLLBACK in the normal order. A rollback that had been decided but never recorded is **not** reconstructed: if its cause persists it is detected again from fresh evidence and recorded as a new DECISION. The time the candidate stays routed after a supervisor kill is bounded by those limits plus the HAM restart latency (measured in step A/E); the §4A.7 reaction budgets assume a live supervisor and are **not** claimed across a supervisor kill.

**Journal-tail states for a DECISION (CP-15, CP-16).** The I/O thread validates the `/data` tail by CRC chain and by (txid, record id). (1) **Absent, or torn/invalid tail:** discard the invalid part; append the DECISION reconstructed from a valid `/dev/shmem` slot, then `fsync()`. (2) **Complete and CRC-valid:** not appended again; the I/O thread `fsync()`s the journal, and the DECISION counts as durable **only after that call returns in the recovering process**. A record found after a supervisor kill is never treated as durable because it is readable or because later records exist (a later record can itself be unsynced). The result is idempotent by (txid, record id) (BI-7). If no valid slot and no valid tail exist, the reason is journaled as unavailable (`NOTE:recovery:rollback_reason_unsynced`), never reconstructed.

| CP | Kill point | Candidate | Route | Decision reason | Durable journal | Recovery outcome |
|---|---|---|---|---|---|---|
| CP-9 | before any `/dev/shmem` record was published (the ring is lost); the act steps may be unstarted, partial or complete | unknown: re-read | unknown: re-read | not recorded outside the lost ring | no DECISION | common order (b) to (d): if a rollback is observed (route = last-known-good, candidate running), finish contain and stop with the reason **unavailable** and journal `NOTE:recovery:rollback_reason_unsynced`; otherwise the same-boot restart rule applies (as CP-8). No reason is invented |
| CP-12 | record published; containment not started | running, uncontained | unchanged | in the slot only | no DECISION | common order (e): record in the ring, contain, restore the route, stop, without waiting; the candidate stays routed and uncontained for the HAM restart plus recovery time, measured and reported. If the slot is absent or invalid, CP-9 applies |
| CP-13 | record published; containment applied or partly applied; route not yet restored | contained or partly (re-verified, re-applied) | unchanged | in the slot | DECISION maybe not drained | common order (e): re-apply containment, restore the route, stop. If the slot is absent or invalid, CP-9 applies |
| CP-14 | record published; route restored (backend = last-known-good); stop not started | contained (re-verified), running | last-known-good (read from the proxy) | in the slot | DECISION maybe not drained | record the observed route result in memory and stop the candidate without waiting for the disk; the I/O thread persists. If the slot is absent or invalid, CP-9 applies |
| CP-10 | mid candidate stop (graceful sent) | contained (re-verified), stopping | last-known-good | in the slot or already durable | DECISION maybe not drained | continue escalation from the observed state (process existence from the process ID or `/proc`; `qcmctl` state is read on the container-control thread and never gates the escalation or the direct `kill()`); report completion truthfully |
| CP-15 | drain: DECISION written to `/data`, `fsync()` not yet returned | per the act step reached (re-verified) | per the act step reached | in the slot (same boot, if it was published) | DECISION possibly present but unsynced | the journal-tail states above: invalid or torn tail discarded and re-appended from the slot; a complete CRC-valid record is **not** appended again and is `fsync()`ed before it counts as durable; nothing had been shown as terminal (BI-6); the safety actions did not wait for any of this |
| CP-16 | DECISION durable; DONE records not yet written | per the act step reached (re-verified) | per the act step reached | durable | DECISION present | continue any unfinished act step from the observed state without waiting for the disk; the I/O thread journals DONE from the observation |
| CP-17 | **kernel reboot or power cut** after the act began, before the drain (`/dev/shmem` and the ring are gone) | not running, or absent | proxy starts closed, then last-known-good (§7.3 step 5; identity from the journal) | **lost**; stated as lost | no DECISION | cross-boot rule: journal `NOTE:recovery:rollback_reason_unsynced` with the observed state; the decision was never shown as terminal, so BI-6 holds |
| CP-18 | the `/dev/shmem` record cannot be published (region absent, inaccessible, invalid, full or unmapped); rollback acts regardless | per the act step reached | per the act step reached | in the in-memory ring only | no DECISION yet | **(a) supervisor survives:** the I/O thread journals the DECISION from the ring plus `NOTE:shm_record_unavailable`; nothing is lost. **(b) supervisor killed (same boot, no reboot, so `/dev/shmem` itself may exist):** the reason is **unavailable** and recovery never assumes a valid record exists; the outcome is the CP-9 outcome (observed rollback: finish contain and stop; otherwise the same-boot restart rule), using the descriptor and live state, **not** the `/data` journal. This is **not** the CP-17 case |

Every row is a **requirement** (class DESIGN) until step A/E kills the supervisor at that point on the target and records candidate, route, reason and journal as found; CP-9, CP-12 to CP-15 and CP-18 also depend on P-A7-4. There is no `INTENT(rollback route)`: a rollback acts first.

### 7.5 Journal durability: what "durable" means, per failure model

A successful `write()` does not prove a record survives a crash. Durability is defined per failure model and tested separately.

| Failure model | What is tested | Claim allowed |
|---|---|---|
| FM-1 supervisor process killed (`SIGKILL`) | records written before the kill are read back intact | "survives supervisor termination" |
| FM-2 torn/partial record | tail truncated or corrupted at every byte offset of the last record (host) and by injected short writes (QNX) | "invalid tail detected and discarded" |
| FM-3 QNX guest reboot (`shutdown`) | journal intact after clean restart | "survives controlled restart" |
| FM-4 guest power cut | QEMU process killed mid-rollout, guest rebooted, recovery run; ≥ 30 cycles | "survives emulated power cut of the guest" (E-Q only) |
| FM-5 physical power loss | not tested | none (E-HW untested) |

**Write strategy (from QNX 8.0 docs, confirmed on target in step A):**
1. Identify the `/data` filesystem (`mount`); expected the Power-Safe filesystem (`fs-qnx6.so`).
2. On the Power-Safe filesystem a committed state is a **snapshot**. Snapshots are made periodically (default 10 s), on `sync()`, and on `fsync()` of any file; synchronization is filesystem-wide, so `fsync()` can be expensive, and the QNX documents conflict about `O_SYNC`, so the journal does **not rely on `O_SYNC` behaviour either way**. It uses `write()` of one complete record, then **`fsync()`**, before any forward action that depends on that record. `O_DSYNC`/`fdatasync()` are not assumed equivalent.
3. The docs note that if the underlying drive does not support synchronizing, `fs-qnx6.so` cannot guarantee power safety. Record the virtual disk's sync support and the QEMU `-drive cache=` mode in `PLATFORM_FACTS.md`; no durability claim is made until FM-3/FM-4 pass with that configuration.
4. `fsync()` cost measured in the guest (A6, class E-Q): idle p50 6.7 ms, p99 8.5 ms, max 16 ms; with a background writer p50 7.1 ms, p99 22.9 ms, max 109 ms, with 501 of the pooled samples above 10 ms (source: `results/raw/a6/*.csv` via `scripts/fsync-stats.py`). A7 added that a plain write to another file can be delayed by a concurrent `fsync` (§7.2). Keep the supervisor's journal writes on the I/O thread and off the protected CPU.
   The virtual disk is attached as `if=ide` with the QEMU default writeback cache `[PLATFORM]`; whether QEMU flushes reach stable host storage is `[VERIFY]` and no durability claim is made until FM-3/FM-4 pass with that configuration.
5. FM-4 note: killing QEMU loses guest-side buffers, not the host page cache, so it models guest-side loss only. State this.

Supervisor-kill results (FM-1) are **never** presented as power-loss durability.

---

## 8. Correctness invariants (executable)

Each invariant is a function in `core/invariants.c` that takes a world snapshot and returns pass/fail with a reason. They run in unit tests, the simulator, the explorer, and as runtime assertions on target (a violation is journaled and forces fail-closed).

| ID | Invariant |
|---|---|
| BI-1 | At any observable instant **at most** one version is authoritative for new connections, and exactly one except in the proxy's **CLOSED** state. CLOSED is a fail-closed exception used only at startup or cross-boot recovery: no backend receives new connections, and the recovery target is the last-known-good version until its route is confirmed. Existing connections to a previous backend may drain for at most `drain_ms` after a switch (§6.5); no new connection is ever routed to a non-authoritative backend |
| BI-2 | A promotion decision requires fresh (age ≤ `max_age`), complete, all-PASS evidence and a satisfied hold-down |
| BI-3 | `UNKNOWN` never becomes `PASS` without a new fresh sample |
| BI-4 | The last-known-good version is not deleted before the rollback window expires and COMMITTED is journaled |
| BI-5 | Promotion is not journaled successful before the route is confirmed |
| BI-6 | Every terminal decision has a durable journal record before it is externally reported |
| BI-7 | Recovery reconciles journal intent with actual container and proxy state, and is idempotent |
| BI-8 | Any failed or uncertain transition fails closed (hold or rollback), never promotes |
| BI-9 | Journal is append-only, sequence monotonic, CRC chain valid (invalid tail discarded, not trusted) |
| BI-10 | The rollback path has no dependency on the candidate, the console, or any AI component |
| BI-11 | After ROLLED_BACK, the proxy backend is the previous version and the candidate is not running, or the state is ATTENTION with the exact shortfall reported |
| BI-12 | Every number the explainer or console states exists in the journal (no invented numbers) |
| BI-13 | No candidate is imported or activated unless CHECK passed for this update_id (target, running version, digest, precondition) |

---

## 9. Verification architecture

A layered system. The six demonstrations are the visible scenarios; they are **not** the test suite.

| Layer | What | Where | Evidence class |
|---|---|---|---|
| L0 Unit | state transitions, evidence aggregation, policy thresholds, parsers | host, gcov | E-H |
| L1 Property + fuzz | randomized event sequences with invariants; manifest and journal parsers fuzzed (no crash, no overrun, never accept bad CRC) | host | E-H |
| L2 **Exhaustive explorer** | all interleavings of events and faults, supervisor crash at every journal boundary **and at every act step (contain, route restore, stop request, direct kill) and every ring-mirror and drain step**, nested crash in recovery | host | E-H |
| L3 Seeded simulator campaign | long randomized runs, reproducible by seed | host | E-H |
| L3b **Reference model** | Python implementation of §6 written **from `SPEC.md` only** (separate session, no access to `core/`); random event traces fed to both; decision traces must be **byte-identical** | host | E-H |
| L4 **Mutant bench** | seeded bugs must be caught | host | E-H |
| L5 QNX integration | `qcmctl` lifecycle, proxy switching, journal durability on `/data` | QEMU | E-Q |
| L6 QNX fault injection | the fault matrix and crash-point matrix on the real target; scripted kills of the supervisor | QEMU | E-Q |
| L7 Timing benchmarks | multi-trial protocol (section 10) | QEMU | E-Q (emulated) |
| L8 Sim/real conformance | each scenario run in the simulator and on QNX; **decision sequences must match** | both | E-Q |

### 9.1 Exhaustive explorer: the finite model

A zero-violation result means something only relative to the model explored. The explorer report states the model in full.

**Model bounds (initial; recorded in every result file):**
| Dimension | Bound |
|---|---|
| Rollout transactions | 1 per run (one update_id); a second-transaction variant later |
| Versions | 2 (previous, candidate) + proxy backend ∈ {prev, cand, none} |
| Container states | `absent, imported, created, running, stopped, crashed` for each version |
| Time | discrete ticks; every timer is a bounded counter whose threshold is an **order-preserving rank** of the real value (table below) |
| Evidence | per signal ∈ {PASS, FAIL, UNKNOWN}, plus an age counter in ticks since last fresh (or `t_sub`), with **two thresholds per timing class**: stale (`max_age`) and reaction limit |
| Journal | sequence of records; tail may be torn at any record boundary |
| Rollback record path | the in-memory ring, `/dev/shmem` slots A and B (each present, absent, valid or torn), the last-known-good descriptor, and the I/O thread's mirror and drain; a supervisor kill is allowed at **every act step** (contain, route restore, stop) and at every mirror and drain step (CP-9 to CP-18), so "reason unavailable" and "rollback observed from the route" outcomes are explored |
| Faults | ≤ 2 environment faults per run (k=2); ≤ 2 supervisor crashes per run, one of which may occur **during recovery** |
| Environment events | candidate crash, readiness timeout, missing heartbeat, signal never published (from `t_sub`), off-CPU protected UNKNOWN, stale sample, warning crossing, deadline miss, route-switch failure, stop ignored, qcmctl hang, torn journal tail, supervisor kill+restart |

**Timer abstraction.** The explorer checks **decisions and their order**, not latencies (latencies are measured on QNX in R1–R4 and F-05/F-06/F-21). Each real threshold from §4A.8 and the manifest is replaced by a small tick count that preserves the strict order of all thresholds, ties included:

| Real threshold | Real value | Abstract ticks |
|---|---|---|
| LKA stale / reaction | 30 ms / 50 ms | 1 / 2 |
| Mirror stale / reaction | 150 ms / 500 ms | 3 / 4 |
| `watch_evidence_timeout_s` | 5 s | 5 |
| `hold_down_s` | 10 s | 6 |
| `evidence_timeout_s` (VALIDATE and off-CPU protected) = `readiness_timeout_s` | 30 s | 7 (equal values stay equal) |
| `rollback_window_s` | 60 s | 8 |
| `precondition_timeout_s` | 120 s | 9 |

Each timing class keeps its own stale and reaction thresholds and its own outcome (ROLLBACK, HOLD then ROLLBACK, or NOTE in WATCH), so races between classes, for example a mirror reaction against an LKA reaction, or a WATCH timeout against the end of the rollback window, are explored in the same relative order as on the target. The mapping lives in `explore/timers.c` and is generated from `config/functions.json` and the manifest by sorting thresholds, so it cannot drift from the implementation.

**Equivalence check:** the same campaign is rerun with every abstract threshold doubled (order preserved); the set of reachable abstract decision sequences must be identical. A difference means the abstraction is unsound for that scenario and is reported, not hidden.

**Search and state identity.** The core is a pure function of an explicit world state, so a canonical byte encoding of that state identifies it. Visited states are stored by full canonical encoding (or a 128-bit hash with collision check on match). **No symmetry reduction** unless a written argument is added to `docs/SPEC.md`.

**Properties.**
- *Every state:* BI-1 to BI-11, BI-13 (safety).
- *Terminal states:* in {COMMITTED, ROLLED_BACK, ATTENTION}; BI-11 holds.
- *Liveness:* from every reachable state, with no further faults, a terminal state is reachable (checked by reverse reachability); no cycle exists that avoids every progress transition except bounded UNKNOWN holds, each of which is exited by its timer in §4A.8 (`unknown_reaction_ms`, `readiness_timeout_s`, `evidence_timeout_s`, `watch_evidence_timeout_s`) or by `precondition_timeout_s`; the only UNKNOWN without a timer (off-CPU protected evidence in WATCH) is checked not to block the WATCH → COMMITTED transition. Never-published signals use `t_sub` as origin, so they are covered by the same timers.
- BI-12 (no invented numbers) is checked on console and explainer outputs, not in the explorer.

**Counterexamples.** On violation the explorer switches to BFS to report the **shortest** trace, writes it as `tests/regress/<id>.trace`, and that trace is replayable by the simulator, the Python reference model and the QNX fault scripts. It then becomes a permanent regression test.

**Report (`results/explore/*.json`).** Model bounds, scenario, states, transitions, max depth, **`exhausted: true|false`** (true only if the frontier emptied), violations, wall time, git SHA. Exit non-zero on any violation. Results come in two kinds, as in Ambre: per-scenario **full** exploration, and a **campaign** over all scenarios. Each is quoted with its scope.

### 9.2 Fault-injection matrix (L5/L6 and mirrored in the explorer)

| ID | Boundary | Fault | Expected behaviour | Evidence |
|---|---|---|---|---|
| F-01 | IMPORT | tar corrupt or import fails | ROLLBACK/abort; previous untouched | journal + `image list` |
| F-02 | STAGE | pod/container create fails | ROLLBACK; no orphan pod | `pod list` |
| F-03 | START | candidate crashes on start | ROLLBACK, reason `candidate_crash` | exit code + journal |
| F-04 | VALIDATE | readiness never succeeds | no promote; `readiness_timeout` rollback | probe log |
| F-05a | VALIDATE and WATCH | `lka_steer` heartbeat stops at t₀, candidate on CPU 1 | UNKNOWN observed in [t₀ + 30, t₀ + 35] ms; ROLLBACK DECISION in [t₀ + 50, t₀ + 55] ms; never PASS (§4A.8) | journal + latency |
| F-05b | VALIDATE and WATCH | `mirror_ctl` heartbeat stops at t₀, candidate on CPU 3 | UNKNOWN observed in [t₀ + 150, t₀ + 155] ms; ROLLBACK DECISION in [t₀ + 500, t₀ + 505] ms; never PASS | journal + latency |
| F-06 | VALIDATE and WATCH | samples keep arriving but with timestamps frozen at t₀ (stale publisher), run for both profiles | the same windows as F-05a / F-05b, measured from the last **fresh** timestamp | sample age in journal |
| F-06b | WATCH | `candidate_alive` probe stops answering | ROLLBACK after `watch_evidence_timeout_s` | journal |
| F-06c | VALIDATE | off-CPU protected function silent (e.g. `mirror_ctl` stops while the candidate is on CPU 1) | HOLD (no promotion), ROLLBACK `offcpu_protected_unknown` after `evidence_timeout_s`; in WATCH the same fault gives NOTE only and COMMITTED still occurs | journal |
| F-21 | START / VALIDATE | a signal **never** publishes (run for `candidate_alive`, `candidate_priority` and a protected heartbeat) | UNKNOWN observed in [`t_sub` + `max_age_ms`, + 5 ms]; outcome in [`t_sub` + reaction limit, + 5 ms], exactly as if it had stopped at `t_sub` | journal + latency |
| F-07 | VALIDATE | candidate causes warning crossing | abort before any miss | numbers in journal |
| F-08 | VALIDATE | candidate causes deadline misses | ROLLBACK after violation (detection) | miss counts |
| F-09 | PROMOTE | route switch fails | promotion not journaled; hold then rollback | proxy state |
| F-10 | PROMOTE | supervisor killed (CP-5...CP-7) | recovery per section 7.4 | journal + proxy |
| F-11 | WATCH | candidate fails after promotion | previous restored within window | proxy + status |
| F-12 | WATCH | supervisor killed (CP-8) | window recomputed, previous retained | journal |
| F-13 | ROLLBACK | candidate ignores stop | graceful → forced, bounded; completion reported | stop log |
| F-14 | ROLLBACK | route restore fails | ATTENTION with exact shortfall | journal |
| F-15 | any | supervisor killed during recovery (CP-11) | identical result | journal |
| F-16 | any | **`lka_steer` starved, supervisor still acts** (R1/R2) | rollback executes on time | latency number |
| F-17 | any | journal tail torn | invalid tail discarded; state reconstructed | recovery note |
| F-18 | any | `qcmctl` hangs | adapter timeout; fail closed | adapter log |
| F-19 | START / VALIDATE | vehicle mode changes to a mode not allowed for this update | HOLD at the next boundary; previous version keeps serving; ROLLBACK after `precondition_timeout_s` | journal + mode trace |
| F-19b | PROMOTE | mode changes between the pre-switch read and the switch (injected by `vmode` timed against the switch) | recheck detects it; route back to last-known-good; exposure window measured | journal + proxy trace |
| F-20 | WATCH | guest reboot (cross-boot) | proxy closed → last-known-good; candidate re-validated or rolled back | journal + proxy state |

### 9.3 Test traceability
Every test has a requirement ID (`SAF-`, `REC-`, `RT-`, `JNL-`, `PRX-`, `ADP-`). `docs/TRACE.md` maps requirement → test → evidence file. A requirement without a negative test is incomplete.

### 9.4 Coverage
gcov **line and branch** coverage of `core/`, plus **state-transition coverage** and **failure-path coverage** from the explorer and fault matrix. `docs/COVERAGE.md` lists per-file rates and every uncovered line with either the test to be written or why it is unreachable defensive code. Coverage supports correctness; it does not replace it.

### 9.5 Regression discipline
Every bug found gets a failing test first, then the fix, then a named regression entry.

### 9.6 Mutant bench (seed list; extend as the core grows)

| ID | Seeded bug |
|---|---|
| M-01 | treat `UNKNOWN` as `PASS` |
| M-02 | skip hold-down |
| M-03 | journal promotion before route confirm |
| M-04 | delete previous version on promote |
| M-05 | ignore sample age |
| M-06 | recovery assumes the last INTENT completed |
| M-07 | recovery not idempotent |
| M-08 | two backends active during switch |
| M-09 | rollback depends on candidate response |
| M-10 | accept journal record with bad CRC |
| M-11 | an UNKNOWN timeout never fires (protected `unknown_reaction_ms` or `evidence_timeout_s`) |
| M-12 | promote on warning crossing |
| M-13 | skip the digest or target check in CHECK |
Report the kill rate and document any survivor.

---

## 10. Benchmark protocol (timing evidence)

All timing runs are **emulated-system results on QEMU x86_64**.

### 10.1 Preconditions (scripted in `scripts/pin-qemu.sh`, recorded in metadata) `[GATE G4]`
`powerprofilesctl set performance`; QEMU threads restricted to host CPUs 0,2,4,6 (`taskset -a -cp 0,2,4,6 $(cat qemu.pid)`; a process-wide mask, §5.2); `lka_steer` on guest CPU 1; guest IP resolved by `--getip`; QEMU, kernel, SDP versions, CPU model and git SHA captured into every result file.

### 10.2 Protocol
- **Conditions:** C0 baseline (`lka_steer` and the vehicle twin, no candidate); C1 benign candidate (safe manifest); C2 declared interference (unsafe manifest); C3 after the candidate is stopped. **In step A, C3 follows a scripted `qcmctl` stop (no Ballast yet)**; C3 after an automatic Ballast rollback is measured from step E.
- **Trials:** 30 independent trials per condition `[ASSUMPTION]`; each trial = fresh process start, **200 warm-up cycles discarded**, then **6,000 measured cycles** (60 s). Pooled: 180,000 cycles per condition.
- **Ordering and controls:** conditions interleaved in a randomized block order with a recorded seed (no "all C0 then all C2"); pinning and power profile verified before each block; no other host workload; QEMU restarted between blocks; environment snapshot stored per trial.
- **Per trial (raw cycle series kept):** miss count and rate, warning count, mean, p50, p95, p99, max, period jitter. p99.9 is **not** reported per trial (6,000 samples give only ~6 tail points).
- **Pooled per condition:** p50, p95, p99, p99.9 and max, each **with its sample count**, plus the full histogram.
- **Uncertainty:** cycles within a trial are correlated, so intervals use the **trial as the unit**: a cluster (trial-level) bootstrap, 10,000 resamples, 95% interval, for the median of per-trial statistics and for pooled percentiles. Miss rate is reported as total misses / total cycles with the trial-level bootstrap interval, never as a per-cycle binomial interval.
- **Rollback timing (R1, R2):** ≥ 30 trials each; detection timestamp (monotonic) to (a) route restored and (b) candidate stopped, reported separately with p50/p95/max.
- **Recovery timing:** supervisor kill at CP-6/CP-7 to reconciled state, ≥ 30 trials.
- **Raw data** under `results/raw/`; every summary is generated by `scripts/summarize.py` from raw files; no hand-typed numbers.
- **The headline comparison** is always C0 → C1 → C2 → C3 side by side: baseline, benign update, harmful update, after rollback.

### 10.3 Threshold calibration
Set `warn_us` from the C0 distribution (document the rule, e.g. above the observed C0 p99.9 with margin and below the 5 ms deadline). Gate reference values: C0 pinned max ~1.45-2.0 ms; C2 max ~7.8 ms `[GATE]`.

### 10.4 Baseline comparison (the money shot, now a measured artifact)
The same engine runs a `readiness-only` policy and the full policy against the same declared interference: readiness-only promotes, Ballast rejects. Both outcomes are produced by one binary and one manifest difference, with journals shown side by side.

---

## 11. Evidence system and claims

### 11.1 Evidence classes
| Class | Meaning |
|---|---|
| **E-H** | host-executed: unit, property, explorer, simulator, mutants |
| **E-Q** | QNX 8.0.5 on QEMU: integration, fault injection, timing (emulated) |
| **E-HW** | physical hardware: **none, declared untested** |

Every number and claim in README/video/site carries its class.

### 11.2 `docs/CLAIMS.md` claims register
Columns: claim · evidence file · command to reproduce · class · stated limits. A claim not in the register cannot appear in public material.

### 11.3 One-command reproduction
- `make verify-host` runs L0-L4 and writes `results/host/*.json` and `COVERAGE.md`.
- `scripts/verify-qnx.sh` boots the target, pins it, runs L5-L8 and writes `results/qnx/*.json`.
- `scripts/run-trials.sh` runs the benchmark protocol and writes `results/raw/` and `results/summary.json`.
Machine-readable outputs, execution logs and traces are committed (or attached to a release). A fresh clone must reproduce the numbers within stated variance.

### 11.4 Safety concept document (`docs/SAFETY_CONCEPT.md`)
Short and honest: hazards (update disturbs critical loop; unknown mistaken for healthy; interrupted transition; lost rollback target), mitigations mapped to BI-n and tests, residual risks and exclusions (emulated timing, single target, no hardware).

---

## 12. Repository layout

```
ballast/
├── LICENSE                     # Apache-2.0 or MIT; first commit
├── README.md                   # section 14.3
├── Makefile                    # verify-host, build-qnx, images, site
├── core/                       # PURE C11: no clock/file/socket/alloc
│   ├── include/ src/  tests/   # state machine, policy, evidence, invariants
├── sim/                        # host simulator, seeded
├── explore/                    # exhaustive explorer
├── mutants/                    # seeded-bug harness
├── supervisor/                 # QNX process + adapters (qcmctl, health, proxy, journal)
├── proxy/                      # ballast-proxy (native)
├── vehicle/                    # lka_steer, mirror_ctl, actuator_gw, vehicle_plant, telemetry
├── config/                     # functions.json (protected-function profiles)
├── workloads/                  # candidate v1/v2, benign work, interferer
├── image/                      # mkqnximage snippets, scripts (gate G1, G3)
├── scripts/                    # pin-qemu.sh, run-trials.sh, verify-qnx.sh, build-image.sh
├── console/                    # React/TS thin client
├── web/                        # Cockpit (live + replay), static site; optional WASM Lab
├── results/                    # raw/, host/, qnx/, summary.json
└── docs/
    ├── SPEC.md  INVARIANTS.md  FAULT_MATRIX.md  TRACE.md  COVERAGE.md
    ├── BENCHMARKS.md  CLAIMS.md  SAFETY_CONCEPT.md
    ├── codelab/  (six chapters)
    └── gate/     (feasibility report and raw evidence)
```

**Languages:** C11 for core; C/C++ for target processes (cross-built with `qcc -V gcc_ntox86_64`, static for container images); Python for host glue; TypeScript/React for the console.

---

## 13. Order of work (each step has an exit gate)

Work proceeds in this order. **Every exit gate uses only components built in that step or earlier.** Host-side steps (B, C) may run in parallel with QNX-side steps (A, D).

### A. Foundation, QNX harness and platform facts
- `git init`, LICENSE, `docs/` skeleton, gate report and raw evidence into `docs/gate/`.
- Script the image build (G1, G3), QEMU start + CPU restriction (G4), IP discovery (G5), image import pipeline (G2); start `ham` at boot (§5.4).
- Boot identifier written at boot (§7.1).
- Vehicle harness (§4A): `lka_steer` (evolved from `crit`, metrics per §5.3), `actuator_gw`, `vehicle_plant`, `mirror_ctl`, `ballast-telemetry`; per-cycle records to `results/raw/`.
- Update services: `telematics-agent` 1.4.0, 1.5.0, 1.5.0-rc2, rc3, rc4, rc5 and a tampered 1.5.0 tar (one byte changed after the digest is recorded) (§4A.4), each with `/health` and `/version`; **tune rc3 from C0 data so it crosses the warning line without deadline misses**.
- `telematics-agent` 2.0.0: same source tree, built with `VERSION=2.0.0` and the migration step; test: start it on a target with 1.4.0's data, confirm the new directory is created and the old one is unchanged, and confirm 1.4.0 still starts on its own data after 2.0.0 is stopped.
- Vehicle-mode source: `vehicle_plant` publishes `mode` (PARKED / DRIVE) with a sequence counter in shared memory; a test tool `vmode set <MODE>` changes it. In PARKED, `v = 0` and LKA is inactive.
- **Platform facts, each recorded in `docs/PLATFORM_FACTS.md` with the command and output** (status after A7: pod-IP reachability, `/data` and `fsync` behaviour, FIFO 70 with and without the ability, container thread readability, `cpu_affinity`, non-root FIFO <= 63, HAM inheritance and write-during-`fsync` are recorded; the containment probe, `actuator_gw` WCET, P0 and R0 remain):
  - native process → container pod-IP TCP reachability; if it fails, take the fallback chain in §5.5;
  - `/data` filesystem type and `fsync()` behaviour and cost (§7.5);
  - `PROCMGR_AID_PRIORITY`: already recorded `[PLATFORM]` (A6: FIFO 70 with the ability and EPERM without it, and EPERM for a non-root process; A7: EPERM in a non-root container); re-checked from inside a candidate container when the real candidates exist (§5.2);
  - readability of container thread priorities from a native process (§5.2 cap check);
  - `qcmgr`/`qrunc` priorities: RR 10 recorded in A6; whether it can be raised stays open.
- **R0 (interference on `lka_steer`)** and **P0 (reaction probe):** a minimal native thread at the planned supervisor priority that wakes every 1 ms and records its own wake-up latency while rc2 runs on its CPU and on CPU 1. This tests the scheduling premise of R1/R2 **without** needing the supervisor.
- Build order inside step A: `lka_steer` + `actuator_gw` + `vehicle_plant` and rc2/rc3 first; then `mirror_ctl` and the comfort manifest; then the remaining rc builds.
- Also measured: `actuator_gw` worst-case execution time; candidate thread inspection works on a non-root container (`PROCMGR_AID_SCHEDULE`); a candidate cannot exceed priority 63 (no `PROCMGR_AID_PRIORITY`: recorded `[PLATFORM]` in A7 for a test container, re-checked with the real candidates); (already recorded `[PLATFORM]` in A6/A7, kept here for the record: a non-root container can set FIFO <= 63 and its own runmask and is refused FIFO 70; HAM restarts a killed test process).
- **Containment probe** (a small native program run with the supervisor's planned abilities against a non-root rc2 container worker at FIFO 60 on CPU 1): (1) enumerate the worker's threads and lower each to priority 1 with `SchedSet`; (2) separately, terminate the worker process directly. For each operation record in `PLATFORM_FACTS.md`: success or the exact error, the abilities that were required (tested by removing them one at a time), and latency over ≥ 30 trials (p50/p95/max), plus `lka_steer`'s late-cycle count before and after. Containment stays `[VERIFY]` in this plan until this probe succeeds; if it fails, §4A.7's containment bound is reported as measured-not-guaranteed.
- **Exit:** C0–C3 runs automated per §10.2 with raw data, where **C3 follows a scripted `qcmctl` stop**; rc3 shown to give warnings with 0 misses; R0 for both placements (CPU 1 and CPU 3) recorded; P0 recorded; containment probe recorded (success or failure with cause); `PLATFORM_FACTS.md` complete; priority table and proxy path fixed.

### B. Portable core and simulator (host side)
- `core/` per §6 (CHECK through COMMITTED), evidence aggregation, function profiles (§4A.1), invariants BI-1…BI-13.
- `docs/SPEC.md` written **before** the code; it is the source for the reference model.
- Simulator with seeded runs; unit and property tests; parsers fuzzed.
- **Exit:** all transitions in §6.3 covered by tests; invariants enforced; `make verify-host` green.

### C. Explorer, reference model and mutants (host side)
- Explorer per §9.1: first **k = 1 fault**, then k = 2.
- Python reference model (L3b) written **from `SPEC.md` only**, in a separate session without access to `core/` source; if that independence is not kept, the README says so and the result is reported as weaker evidence.
- Mutant bench (§9.6); coverage report with justified gaps.
- **Exit:** explorer reports `exhausted: true` per scenario model at k = 1 (k = 2 reported as exhausted or depth-bounded) with zero violations; reference model byte-identical; mutants killed or documented; `COVERAGE.md` complete.

### D. Engine on QNX
- Adapters (qcmctl, health, proxy, journal with `fsync`), `ballast-proxy` with drain policy, supervisor wiring, abilities set at startup, HAM registration.
- Scenarios 1–6, 10, 11, 12 and 13 (§15) on QNX, including the readiness-only baseline with matched runs.
- Sim/real conformance (L8) for each scenario.
- Cockpit (§4A.5): replay mode and causal timeline first, then A/B with `match_key`, then live mode.
- **Exit:** full rollout from a manifest; rejection at CHECK; block and rollback under declared interference; criticality contrast (scenario 12); conformance passes.

### D+. Submittable skeleton checkpoint
- Public licensed repo, draft README (line 1, architecture, measured C0–C3 headline, honest limits), rough video cut from Cockpit replays.
- Purpose: everything after this point improves a complete submission instead of finishing an incomplete one.

### E. Safety, recovery, resilience and failure matrix on QNX
- UNKNOWN states, post-promotion failure, stop escalation, route-failure handling.
- **R1, R2, R3, R4** (§5.2) with the real supervisor, proxy and HAM, ≥ 30 trials each; C3 after automatic rollback.
- Crash-point matrix CP-1…CP-18 by scripted supervisor kills (HAM restarts it); F-01…F-21 (including F-05a/b, F-06b, F-06c and F-19b); cross-boot recovery (§7.3).
- **Exit:** every CP row and every F row (F-01…F-21, F-05a/b, F-06b, F-06c, F-19b) passes on QNX with evidence files; R1–R4 meet the acceptance bounds in §4A.7 (or a failed bound is reported as failed, with cause, in `CLAIMS.md`; bounds are not loosened after the fact); every bug has a regression test.

### F. Verification campaign and evidence
- Explorer full scale; benchmarks per §10 (run unattended, overnight if needed); FM-1…FM-4 durability tests; claims register; `make verify-host` and `verify-qnx.sh` from a clean clone.
- **Exit:** `results/summary.json` generated by scripts; every public claim traced in `CLAIMS.md`.

### G. Presentation
- Cockpit polish, A/B split view, project site (static, serving Cockpit replays), codelab, diagrams (§14).
- **Exit:** all demonstrations legible; site and codelab reproducible by an outsider.

### H. Package and submit
- Final README, video under 3:00 (public YouTube, no copyrighted music), Devpost form, category Automotive & Mobility, codelab URL in its field, build instructions naming QNX 8.0.5, QEMU x86_64 and the toolchain.
- Re-run the competitor check for QNX Containers lifecycle projects.
- **Exit:** submission complete; every link checked from a logged-out browser.

### Extensions (after F, in this order; each is modular and must leave the verification suite green)
1. **`/dev/ballast` native resource manager:** read state, write commands; strengthens the *Best use of QNX-specific Technologies* entry.
2. **`acc_long`** third protected function (§4A.1).
3. **`libballast_probe.h`:** drop-in header so any critical app reports heartbeat and deadline data in a few lines.
4. **`ballast --wait` CLI with exit codes** (promoted / rolled-back / rejected / unknown-health) and manifest templates.
5. **Ballast Lab (WASM):** the real `core/` in the browser with fault toggles, plus `make web-conformance`. Not required by any core exit gate.
6. **Host-side post-mortem explainer (LLM):** journal record + logs in, brief + manifest diff out; BI-12 checker; never in the promote/rollback path.
7. **Package signature verification** (authenticity, beyond the digest).
8. **Shared-primitive priority-inversion demo:** only with a documented working cross-boundary mechanism (G7).
9. **QNX 8.0.6 compatibility check.**

---

## 14. Presentation plan

### 14.1 Principles
Every visual must reflect something that is implemented and measured. No decorative features.

### 14.2 Surfaces
| Surface | Content |
|---|---|
| **Project site** (static, GitHub Pages) | problem, real-world update context (section 3), architecture diagram of the actual QNX processes, state machine diagram, evidence summary with classes, reproduce-it guide, codelab, limits |
| **Ballast Cockpit** (§4A.5) | vehicle, ECU, update and driver-HMI panes; live from the target or replay from recorded QNX runs; A/B split for readiness-only vs Ballast. Every frame comes from measured data |
| **Ballast Lab** (extension) | the real `core/` compiled to WebAssembly with fault toggles; labelled "same core as on QNX; no QNX timing in the browser" |
| **Console** (React/TS) | rollout timeline, deadline-miss/latency graphs by phase, active/previous version, journal viewer with invariant status, fault-injection panel, evidence/claims page |
| **Codelab** (six chapters) | 1 QNX 8.0.5 + Containers on QEMU · 2 Build and import a QNX container image (no base image) · 3 Measure a critical loop's deadlines · 4 Declare and observe interference · 5 The rollout state machine as a portable core · 6 Prove it: invariants, explorer, fault injection, mutants. Chapters 1-4 come directly from the gate |
| **Video** (< 3:00) | below |

### 14.3 README skeleton
Line 1 (verbatim from section 4) · architecture diagram · "what QNX Containers already does vs what Ballast adds" table · the six demonstrations + results table with evidence classes · verification summary (explorer, mutants, coverage, trials) with reproduction commands · QNX-specific files and commands for reviewers · build/run (QNX 8.0.5, QEMU x86_64, toolchain, pinning, image pipeline) · limits and claims discipline · LICENSE.

### 14.4 Video beat sheet (≤ 3:00)
| Time | Beat |
|---|---|
| 0:00-0:25 | The vehicle story (§3.3): Lane Keeping runs on the same domain controller as the telematics service; a 1.5.0 update arrives; how real updates work (target check, rollback to previous version, traceability) |
| 0:25-1:20 | Money shot, Cockpit A/B replay of matched runs, same 1.5.0-rc2: readiness-only ships it, Lane Keeping goes unavailable and the car drifts in the bend; Ballast rolls back after the first deadline violation. The causal timeline shows each step; the LKA state reached is stated as measured |
| 1:20-1:45 | Criticality contrast: the same update beside the mirror is tolerated with its measured cost; beside steering it is rolled back |
| 1:45-2:25 | The hard case: supervisor killed mid-promotion; HAM restarts it; it reads actual container and proxy state and recovers |
| 2:25-3:00 | Proof card (rc3 warning-only abort, UNKNOWN blocking, CHECK rejection and the rest are listed with links to README evidence): invariants, explorer result, mutants killed, trials; "built on QNX Containers 1.0"; "emulated on QEMU x86_64"; repo + licence |

---

## 15. The demonstrations (visible scenarios, backed by the matrices)

| # | Scenario | Expected behaviour |
|---|---|---|
| 1 | Clean rollout | import → stage → start → validate (hold-down) → promote → watch → commit; critical app within budget |
| 2 | Candidate crashes during startup | detected, rollback, previous kept, journaled |
| 3 | Readiness fails | no promotion; rollback; reason recorded |
| 4 | Declared interference | candidate passes readiness; critical loop crosses warning/deadline; Ballast aborts or rolls back. **Mechanism declared:** same-priority contention (priority 60 FIFO, CPU 1) `[GATE]`; priorities and placement printed in the run header |
| 5 | Automatic rollback | any failure above rolls back with no human action; previous version keeps serving |
| 6 | Recovery | system returns to the known-good version; critical app healthy again |
| 7 | UNKNOWN blocks promotion | stale/missing evidence is never treated as healthy |
| 8 | Crash mid-transition | supervisor killed at CP-6/CP-7; restart reconciles actual state |
| 9 | Post-promotion failure | previous version restored inside the rollback window |
| 10 | Readiness-only vs Ballast | same candidate and interference, opposite outcomes |
| 11 | Wrong or tampered package | digest, target or running-version mismatch, or vehicle mode not allowed: update REJECTED at CHECK, nothing staged |
| 12 | Criticality-aware decision | same rc2 image and interference, two placement manifests: beside `mirror_ctl` (CPU 3) promoted with the measured cost journaled; beside `lka_steer` (CPU 1) rolled back |
| 13 | Vehicle mode changes mid-update | `telematics-agent` 1.4.0 → 2.0.0 (data-format migration, §4A.4), manifest allows **`["PARKED"]` only**. `vmode set DRIVE` during VALIDATE: HOLD at the boundary, 1.4.0 keeps serving, ROLLBACK after the timeout; 1.4.0's data directory verified unchanged |

The video shows scenario 10 (A/B with rc2), 12 and 8 (supervisor crash) through the Cockpit. All others, including rc3's warning-only abort, are in the README and site with their evidence.

---

## 16. Claims discipline and working agreement

### 16.1 Allowed and forbidden wording
| Allowed | Forbidden |
|---|---|
| "demonstrates safe rollout behaviour on emulated QNX 8.0.5" | "certified", "safe for production", "guaranteed hard real-time" |
| "detects a deadline violation and recovers" | "prevents all deadline misses" |
| "warning threshold can abort before a miss" | "proves a candidate can never cause a problem" |
| "explored N states with the model described; 0 violations" | quoting a state count without what it covers |
| "aligned with R156/ISO 24089 concepts" | "compliant with R156" |
| "no QNX Containers lifecycle competitor found in the sampled audit" | "category is empty" |
| "one target: local staged blue-green" | "fleet canary" |

### 16.2 Working agreement with Claude Code
1. Read this plan fully; work in the order of section 13.
2. Tests first for every behaviour; no feature is done without its positive **and** negative tests.
3. Any behaviour change updates `SPEC.md`, `TRACE.md` and, where relevant, `CLAIMS.md` in the same commit.
4. Never invent or hand-type a measured number; results come from scripts.
5. `core/` stays pure: no clock, I/O or allocation; effects live only in adapters.
6. Mark anything unconfirmed `[VERIFY]` and tell the user; ask rather than assume.
7. Container image and QEMU commands follow section 1.1 (G1-G10). Use `mkqnximage --getip`, never a stored IP; pin QEMU before any timing run.
8. Run `make verify-host` before every commit; commit messages reference requirement IDs.
9. Do not start an extension while a core exit gate is unmet.

### 16.3 Constraints that never change
- No LLM in the promote/rollback path; the rule engine decides.
- Judging may use the README and video alone: both must stand without the repo open.
- Top-level open-source LICENSE on the first commit (MIT or Apache-2.0).
- Name the QNX version, target and toolchain in the build instructions.

---

## 17. QNX Containers operating reference (from the gate)

```bash
# per terminal
source ~/qnx805/qnxsdp-env.sh
# build and boot
mkqnximage --type=qemu --arch=x86_64 --cpu=4 --ram=4G --data-size=4096 --clean --build
mkqnximage --run
# pin (every QEMU start) and performance profile
powerprofilesctl set performance
taskset -a -cp 0,2,4,6 $(cat ~/ballast/qnx-vm/output/qemu.pid)   # mask for all QEMU threads, not per-vCPU
# guest IP (changes each boot)
mkqnximage --getip
# image pipeline (static QNX binary, no base image)
qcc -V gcc_ntox86_64 -static -o app app.c
tar --numeric-owner -C rootfs -c . | docker import --platform linux/amd64 \
  --change 'ENTRYPOINT ["/app"]' - local/app:v1
docker save local/app:v1 -o app.tar && scp app.tar qnxuser@<ip>:/data/home/qnxuser/
# on target
qcmctl image import app.tar -n local/app:v1
POD=$(qcmctl pod create -I /tmp/pod-config.json)
qcmctl container create -I /tmp/c.json      # needs pod_sandbox_id, image, security_context
qcmctl container start|stop|status|logs <name>
```
`pod-config.json`: `{"config":{"metadata":{"name":"..."},"qnx":{"network_namespace":0},"hostname":"..."}}` (0 POD, 2 HOST, 4 NONE). Container config: `pod_sandbox_id`, `config.metadata.name`, `config.image.image`, `config.qnx.security_context.run_as_user/run_as_group` (**non-root only for candidates, including the declared interferer**; 0 is rejected by `CHECK`), `config.command`, `config.args`, `config.envs` (`[{key,value}]`), `config.qnx.resources.cpu_affinity` (hex mask string), `config.mounts` (`container_path`, `host_path`).

**Measured container rules `[PLATFORM]` (A5, A7):**
- `config.args` alone **drops the image entrypoint**: qcmgr builds the process arguments from `args` only, so the runtime tried to execute the first argument. Set `config.command` as well, or pass parameters through `config.envs`.
- **Networked images are dynamic** and need no base image. The documented layout: the loader `ldqnx-64.so.2` and the needed libraries (`libc.so.6`, `libgcc_s.so.1`, `libsocket.so.4`, and `libjail.so.1` only if needed) copied from `$QNX_TARGET` into `/proc/boot/` inside the image, a symlink `/usr/lib/ldqnx-64.so.2` -> `/proc/boot/ldqnx-64.so.2`, `PATH` and `LD_LIBRARY_PATH` = `/proc/boot:/system/lib`. Without the symlink the start fails with "Can't access shared library". Static, non-networked images keep the pipeline above. The image archive then contains SDP library bytes and is never published.
- A networked container needs `/dev/socket` mounted. Config mounts are applied as process-manager **symbolic links** to the host path, with no read-only option: treat the mount as exposing the host path, and rely on the network jail for isolation. A container process that forks can lose its network-jail configuration (QNX Containers 1.0 caveat), so networked candidates stay single-process.
- **QNX documentation requirement, not measured by Ballast (`[VERIFIED]` from the QNX docs, not `[PLATFORM]`):** image contents' ownership and permissions must match the configured `run_as_user`/`run_as_group`. Treat a start failure as a possible cause to check, not a proven one.
- Status JSON: container host pid in `annotations["com.qnx.containers.container.status.pid"]`, `exit_code`, `state` 0 Created / 1 Running / 2 Exited; the `user` field is wrong (0 for a uid-10 container). Pod IP: `qcmctl pod status -O json` `.status.network.ip`.
- Order and idempotence: `qcmctl` needs root; check status before stop (stopping an exited container fails); check presence before import (a duplicate import is refused); an image remove succeeds even while a container uses the image, so the previous version is removed only after proving no container references it; `pod remove` is refused while a container runs.
- The QNX image ID is the config digest, not Docker's displayed manifest digest; the lock records both. Rootfs layers are reproducible, `docker save` archives are not (timestamp).

Container runtime files are added to the image per gate G1 (`system_files.custom`, `post_start.custom`).

---

## 18. Open items

- ~~native process → container pod-IP TCP reachability~~ resolved `[PLATFORM]` (A7, §5.5).
- Resolved `[PLATFORM]` (A6): priorities above 63 need the `PROCMGR_AID_PRIORITY` ability (root holds it by default); a root process set FIFO 70 by default, a root process with the ability denied got EPERM, a non-root process got EPERM; the ability survives a UID drop only with an explicit non-root allow (the supervisor stays root, §5.2). Still `[VERIFY]` in the real supervisor: the startup self-check of its own effective priority.
- `[VERIFY]` whether a programmatic `qcmgr` API exists; the plan assumes the `qcmctl` CLI with timeouts.
- `[VERIFY]` WebAssembly toolchain for the Lab; fallback: explorer-trace viewer.
- Prize rule (resolved): a project can win one overall prize, one bonus prize and Community Choice. Ballast enters both bonus tracks (codelab URL in its field) but can win at most one bonus; the primary bonus target is *Best use of QNX-specific Technologies* (Containers, HAM, abilities, scheduling, optional resmgr).
- Resolved `[PLATFORM]`: `ham` present and restarting processes; container thread priorities readable as root. Fallback 1 (HOST mode) is documented but untested.
- `[VERIFY]` Container mount options for cross-boundary shared objects (G7); not on the critical path.
- `[CONFIRM]` Licence (Apache-2.0 vs MIT) before the first commit.
- Recorded `[PLATFORM]` (A6): `fsync()` cost, the virtual disk (`if=ide`) and the QEMU default writeback cache mode (§7.5). Still `[VERIFY]`: whether QEMU flushes reach stable host storage; no durability claim until FM-3/FM-4.
- Resolved `[PLATFORM]` (A6, A7): a method to read another process's per-thread runmask exists for root (§5.2). Still `[VERIFY]`: `SchedSet` on another UID's threads and direct-kill abilities for containment (§4A.7); `actuator_gw` absolute-timer jitter;
- Resolved `[PLATFORM]`: `cpu_affinity` field and format; non-root container FIFO ≤ 63 and runmask; thread inspection as root. Still `[VERIFY]`: R0 effect of rc2 beside `mirror_ctl`.
- `[VERIFY]` whether the `qcmgr`/`qrunc` priority (RR 10, A6) can be raised.
- `[VERIFY]` the cause of the `/data` write stalls without `fsync` (8 of 13 intervals were about 10 s, which is consistent with the filesystem's 10 s snapshot but not established; the other intervals do not fit it); whether reads, `open()` and `exec` on `/data` also stall; whether `secpol` can deny a container's runmask changes; whether a server thread (`io-sock`, `devb-eide`) runs at its client's priority (P-A6-1; R0 A/B).
- `[VERIFY]` whether a process-manager symlink mount of a native path (for example under `/dev/shmem`) would give native-to-container sharing (G7); not on the critical path.
- Ambre figures in §2.1 were read from its README, not re-run.
- **Architecture frozen at v13.1/v13.2/v13.3.** Changes from here come only from measured platform facts (step A) or defects found in testing, each recorded in the changelog with its cause. Research on similar projects stays in `docs/RELATED_WORK.md`.

---

## 19. Sources

- UN R156 / SUMS: EUR-Lex text gives entry into force 22 January 2021; UL Solutions, *Software update management systems according to UNECE R156* (ul.com/sis/insights/software-update-management-systems-according-unece-r156); EUR-Lex, *UN Regulation No 156* (eur-lex.europa.eu/eli/reg/2021/388/oj).
- ISO 24089: TUV SUD, *Automotive software updates* (tuvsud.com/en-us/industries/automotive/automotive-software-updates); itemis, *UNECE R156* (itemis.com/en/glossary/unece-r156/).
- OTA restore requirement: UL Solutions SUMS guide (restore previous state after failed or interrupted update); Stellantis/ITU R155-R156 presentation (fitu.int: restore systems to previous version; entry into force Jan 2021).
- QNX 8.0 docs: Priority range (`PROCMGR_AID_PRIORITY` above 63); Power-Safe filesystem performance and snapshots (`fsync()` snapshot, `O_SYNC` ignored); `fs-qnx6.so` (sync support); High Availability Manager (`ham`, Guardian, restart actions).
- AUTOSAR Classic Platform, Specification of Watchdog Manager (alive, deadline and logical supervision).
- Prize rules: QNX Global Hackathon 2026 listing (one overall, one bonus, Community Choice per project).
- Ambre: github.com/Tradoooo/ambre (README §4 processes, §7-§9 validation numbers and limits; site tradoooo.github.io/ambre/); related method: github.com/Tradoooo/relais (pull requests on portable core, explorer, coverage, checks).
- QNX Containers facts: QNX Containers 1.0 documentation (as verified in the original brief and the gate).
- Gate evidence: `docs/gate/Ballast_Feasibility_Gate_Report_2026-11-27.md`.
