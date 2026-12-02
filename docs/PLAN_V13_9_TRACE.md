# Plan v13.9 evidence and design-consistency trace (Prompt 09b, Task 1)

Audit of `PROJECT_PLAN.md` v13.9 (SHA-256 `798d17dc960436023e765e4b78540bbbbc8ddc8956ef0b75ce93f6b9b8a437e1`; diff against v13.2 at commit `bf148f6`). Method: rows whose statement text is unchanged since v13.8 are **reused from the v13.8 trace** (`docs/PLAN_V13_8_TRACE.md`, which stopped on X-14, X-17, X-18 and is superseded) with line numbers re-mapped to v13.9 (`grep -n`); every statement that v13.9 added or changed, and everything in §5.2, §7.2, §7.3, §7.4, §4A.7 and the Changes blocks that mentions a thread, a ring, the descriptor, the identity check, `SchedSet`, `kill()` or helper threads, is audited afresh. The plan is not edited. The older traces are not edited.

Classes and statuses as in Prompt 09: **MEASURED** (SUPPORTED, PARTIAL overstated/understated, UNSUPPORTED, CONTRADICTED; evidence pointer required) and **DESIGN** (DESIGN-OK, DESIGN-INCONSISTENT, DESIGN-AS-FACT; never SUPPORTED). Missing details, parameter values and protocols of unbuilt mechanisms are A8 design obligations (section D), not defects.

Spot-checks so that the reuse is not blind (host, read-only; data E-Q): `scripts/fsync-stats.py results/raw/a6` gives idle p50 6744, p99 8468, max 16125 µs and background-writer p50 7108, p99 22879, max 108678 µs with 501 > 10 ms, matching L744; `results/raw/a7/wlat/summary.md` gives W-fsync pooled overlapping n = 6052, max 53946.9 µs and W-shm max 177.9 µs among 6025, matching L633 ("53.9 ms among 6052 … 0.18 ms"); `results/raw/a7/outliers/c_periodicity.md` gives "intervals: 13; in 10.0–10.06 s: 8; others: 3.00, 3.47, 13.53, 13.59, 26.67", matching L633, L59, L71 and L1196.

## Summary

| status | count |
|---|---|
| SUPPORTED | 20 |
| PARTIAL, understated | 1 |
| PARTIAL, overstated | 0 |
| UNSUPPORTED | 0 |
| CONTRADICTED | 0 |
| DESIGN-OK | 30 |
| DESIGN-INCONSISTENT | 0 |
| DESIGN-AS-FACT | 0 |

51 rows in section E, counted by script (a row graded "SUPPORTED / DESIGN-OK" counts as SUPPORTED).

**No STOP condition found.** No MEASURED statement is UNSUPPORTED, CONTRADICTED or overstated; no DESIGN-AS-FACT; no DESIGN-INCONSISTENT item; no statement contradicts a measured fact; every blocking-capable operation on the rollback path and on recovery's deciding path names a mechanism, a failure outcome and a verification obligation; no flaw in a safety claim was found. Open details are listed in section D.

## A. FIXED / NEW PROBLEM

| item | v13.9 text (line) | result |
|---|---|---|
| **X-14** forward-request ring producer | L518 "Supervisor forward-action thread … the **only producer of the forward-request ring** … never calls `qcmctl` itself … never touches `/data`"; L641 "the forward-action thread requests the action, while the monitor/rollback thread … requests nothing on the forward path"; L648 "forward-request ring (producer: the supervisor's forward-action thread only; consumer: container-control thread)"; L21 | **FIXED** |
| **X-17** `SchedSet` / identity-read classification | L652 "non-blocking by construction (… `SchedSet`, `kill()`) … `/proc` reads other than the single bounded identity call … runs on a helper thread"; L663 "`kill()` / `SchedSet` \| non-blocking system calls (`[VERIFY]`: containment probe)"; L664 "Live-path identity read \| one `TimerTimeout()`-bounded call on a handle opened after START if verified, else a helper thread with a deadline `D_ident`"; L668 "the process information is read by **one** bounded call … or … a helper thread with the deadline `D_ident` … `SchedSet` and `kill()` remain non-blocking system calls (`[VERIFY]`)"; the only "message to the process manager" wording left is the v13.9 changelog describing the old error (L22) | **FIXED** |
| **X-18** descriptor write points and fields | L646 "descriptor (txid; the candidate's identity: process ID, uid, process start time, executable path and container id, once START has returned; last-known-good id and backend; current route backend) is written by the forward path … **after START has returned**, after each `DONE(route)` and after COMMITTED"; L668 "The descriptor stores (pid, uid, process start time, executable path, container id), written after START has returned"; L23 | **FIXED** (a VALIDATE-phase rollback now has an identity) |
| V-15, V-38, V-39, V-62, V-66, V-68, V-69, V-71, V-72, V-73, W-30, W-31, W-46, the seven v13.3 corrections and the two understated items, the v13.7 review points (`qcmctl` child kill, degraded identity, helper lifetime) | L507 (`"3"`), L996/L1001, L644, L677/L682, L706 (d), L724, L712, L670, L804, L419/L515/L517/L645, L706 (a′)(b), L782; L529, L1173, L633/L1196, L542, L629; L526/L998/L1195; L650, L708, L652 | all stay **FIXED** (text unchanged since v13.8 except the identity and descriptor sentences audited above) |
| NEW PROBLEM | — | none |

## B. Targeted consistency checks for v13.9

**B1. Rings (one producer, one consumer, named identically): OK.** Decision ring: producer rollback thread, consumer I/O thread (L644, L648, L519 "ring poll"). Rollback-request ring: producer rollback thread only, consumer container-control thread (L645, L648, L517). Forward-request ring: producer forward-action thread only, consumer container-control thread (L518, L648, L517, L21). No sentence has the monitor/rollback thread requesting a forward action or producing into the forward-request ring (L641 says the opposite). Changelog history (L26 v13.8, L33 v13.7: "control-request ring (producer: rollback/monitor thread)") describes superseded versions and is corrected by the later blocks above it.

**B2. Forward-action thread priority and roles: OK.** L518 "FIFO below 64 and above 20 (value fixed in A8)": below `actuator_gw` FIFO 64 (L520) and above `vehicle_plant` FIFO 20 (L521, "never preempts the control plane"); the protected functions `lka_steer` (CPU 1, L523) and `mirror_ctl` (CPU 3, L524) are on other CPUs. `qcmctl` only on the container-control thread (L517, L515, L518, L645, L650, L678, L706, L708, L720); `/data` only on the I/O thread (L519, L633, L517, L518). (Note for A8, pre-existing and not a v13.9 change: the I/O and control threads at FIFO 65 sit above `actuator_gw`; see D-21.)

**B3. Forward-path journal-request and completion channels: OK.** L648: "use separate channels; the rollback thread is neither producer nor consumer of any of them, and any wait on them happens only on the forward-action thread (their protocol is an A8 design obligation)". Nothing on the rollback path (L644–L645, L664, L668) or recovery's deciding path (L706) names them. "Exactly three rings" (L648) is not contradicted: the sentence calls the forward journal paths "channels", distinct from the rings.

**B4. Operation classification: OK.** `SchedSet`, `kill()`: non-blocking system calls, `[VERIFY]` containment probe (L652, L663, L668). Live identity read: one `TimerTimeout()`-bounded call on a handle opened by the forward-action thread after START (`[VERIFY]`), else a `D_ident` helper (L664, L668, L22). Other `/proc` reads: helper threads (L652); recovery reads on helpers (L668 "During recovery the same reads run on a helper thread", L706 (a′), (b)). The degraded-identity state (L708) takes no pid action. `D_ident` is in the contract table (L664); its value falls under the contract header "values are measured in step A/R3 and recorded" (L654) and is listed in D-18.

**B5. Descriptor and in-memory copy: OK.** Identity fields (pid, uid, process start time, executable path, container id) are identical in L23, L35, L646, L668. Written after START has returned, after each `DONE(route)` and after COMMITTED (L646, L668); writer: the forward-action thread (L518, L646, "never by the rollback thread"). In-memory copy: same fields, "single writer, a release store; a copy that cannot be validated counts as identity unavailable" (L646); identity unavailable → "containment and the direct kill are skipped and reported; route restore and the stop request proceed" (L664, L668). The live path compares against the in-memory copy and "never reads `/dev/shmem`" (L646, L668); recovery uses the descriptor (L646, L706 (b), (d)). A rollback during VALIDATE therefore has an identity.

**B6. Safety-path table: OK.**

| step | operation | mechanism | failure outcome | verification |
|---|---|---|---|---|
| live 1 | decision-ring write | non-blocking stores + one release store (L644, L658) | full: drop, flag, `NOTE:ring_overflow` (L646) | P-A7-4 latency under load |
| live 2a | identity read (in-memory copy + one process-information read) | one `TimerTimeout()` call on a handle opened after START, else `D_ident` helper (L664, L668) | skip containment and kill, report; route and stop proceed (L664) | `[VERIFY]` call bound and returned fields (step A); `D_ident` |
| live 2b | `SchedSet` per candidate thread | non-blocking system call (L652, L663) | failure recorded, next action proceeds (L663) | containment probe `[VERIFY]` |
| live 3 | route restore message to `ballast-proxy` | `TimerTimeout()` if verified, else `D_route` helper (L666) | route unknown; proxy held closed if last-known-good unknown (L666) | `[VERIFY]`; `D_route` |
| live 4 | stop request into the rollback-request ring | non-blocking (L659) | full: straight to `kill()` (L648, L659) | P-A7-4 |
| live 5 | own deadline `D_stop` at the 5 ms tick, then `kill()` after the identity check | tick check; non-blocking system call (L662, L663) | stop bound measured not guaranteed without the ability (L419, L662) | containment probe |
| recovery a | re-pin | system call (L706 (a)) | — | D-14 |
| recovery a′ | open/map/validate ring, slots, descriptor | helper with `D_recover`; abandoned → absent (L706) | treated as absent (L706) | `D_recover` |
| recovery b | proxy backend; identity re-check; priorities | bounded message; helpers (L706, L668) | route unknown; no pid action on mismatch | as above |
| recovery c–e | slot validation; decision; ring write; contain, route, stop | memory; as live path (L706) | CP-9 / same-boot rule when not known (L706 (d)) | CP tests |
| degraded | close proxy; no pid action; identity from journal or control-thread `qcmctl status` | bounded message; waits only for the deferred containment (L708) | **"candidate containment is not guaranteed"**, stated as a safety limitation (L708) | time to verified identity measured (L708) |

Nothing involving `/dev/shmem`, the I/O thread, `qcmctl`/`qcmgr`, a condition variable, a semaphore or `/data` gates contain, route restore or stop on the live path or in recovery (L645, L646, L648, L706 first sentence); helper waits are deadline-bounded (L652; primitive: D-05). BI-6: L672, L674, L706 (f), L712, L721, L723: consistent.

## C. Crash points CP-9..CP-18 and the same-boot rule

- All rollback rows (L716–L724) state candidate, route, decision reason and durable journal; L726: all rows are requirements. DESIGN-OK.
- Sequence coverage (L704, L644–L646): ring record (CP-9, CP-18), identity read and containment (CP-12, CP-13), route restore (CP-13, CP-14), stop request, deadline and direct kill (CP-14, CP-10), mirror (CP-9/CP-12 boundary, CP-18), DECISION drain (CP-15), DONE (CP-16). Every step has a kill point.
- Descriptor written after START: no CP row assumes a later write. The rows that use the descriptor (CP-9, CP-12, CP-13, CP-14, CP-18(b) via L706 (b), (d)) work for any phase after START. "No descriptor yet" appears at the right point: the degraded-identity state covers "no valid descriptor, **or no process ID recorded yet**" (L708) and L668 covers "was not yet updated after START"; a crash between START returning and the descriptor write is reconciled by §7.3 step 2 (INTENT(start) without DONE, L678) and, if a rollback is then needed, the degraded-identity state. There is no explicit forward kill point "after the START effect, before DONE(start)/descriptor write" in CP-1…CP-8 (pre-existing; CP-3 covers before START): listed as D-22, not a defect, because §7.3 step 2 and L708 define the behaviour.
- CP-8 vs CP-9 (L699, L710, L716): consistent. CP-17 vs CP-18(b) (L723, L724): kept apart. Numbering CP-1…CP-18 (L1031; forward CP-1…CP-8, rollback CP-9, CP-10, CP-12…CP-18, recovery CP-11, L641): consistent. No `INTENT(rollback route)` (L726); INTENT elsewhere only in the forward rows, §7.3 step 2, M-06 (L884) and changelog history. §4A.7 never claims its budgets across a supervisor kill; L710 states they are not.

## D. A8 design obligations (not defects)

- D-01 Values of `T_poll`, `T_qc`, `D_stop`, `D_route`, `D_recover`, ring sizes, record size and CRC width (§7.2 contract, §7.4 (a′)).
- D-02 `TimerTimeout()` verification for each call on the rollback or deciding thread (proxy message, identity read) in each state (§7.2).
- D-03 Signalling ability (`kill()`) against a non-root container process and `SchedSet` on another UID's threads: containment probe (§4A.7, §13 A).
- D-04 Helper threads: priority, CPU placement, list of operation classes (§7.2).
- D-05 The deciding thread's wait primitive on a helper: a timed wait bounded on the monotonic clock (§7.2).
- D-06 Generation-number scheme for helper results (§7.2).
- D-07 Source and staleness of the candidate's thread list for containment on the live path (last 100 ms scan vs re-enumeration; threads created since) (§4A.7, §5.2).
- D-08 Which thread runs the 100 ms inspection scan; its `/proc` reads follow the bounded-operation rule (§5.2, §7.2).
- D-09 How the container-control thread notices a rollback request while waiting on a forward `qcmctl` child (§5.2, §7.2).
- D-10 State that recovery's deciding thread is the rollback thread (or a handover rule), so the decision and rollback-request rings keep a single producer during recovery (§7.2 Rings, §7.4 (e)).
- D-11 `/dev/shmem` slot layout, CRC, publish and retire protocol; descriptor layout and torn-read detection (§7.2, P-A7-4).
- D-12 How process start time and executable path are obtained (§7.2 candidate identity).
- D-13 Proxy `SET_BACKEND`/`GET_BACKEND` idempotence and closed state (§5.1, §7.4).
- D-14 Bound of the re-pin call at restart (§5.2, §7.4 (a)).
- D-15 Measurements: ring-step latency under load, stop path, `kill()` escalation, HAM restart plus recovery time (CP-12), time to verified identity in the degraded state (P-A7-4, §7.4).
- D-16 README statements required by the plan: containment not guaranteed in the degraded state; stop bound measured not guaranteed without kill ability; placement never described as enforced (§4A.7, §5.2, §7.4).
- D-17 Whether QEMU flushes reach stable host storage (FM-3/FM-4) (§7.5, §18).
- D-18 Value of `D_ident` and whether the single identity call is verified bounded (`TimerTimeout()`) or the helper is used (§7.2 contract row L664).
- D-19 Protocol of the forward path's journal-request and completion channels (forward-action ↔ I/O thread, and the control thread's completions) (§7.2 Rings L648).
- D-20 Publication protocol of the in-memory identity copy (single writer, release store, validation, and the lifetime of the process-information handle opened after START, which the rollback thread uses while the forward-action thread may replace it at a later START) (§7.2 L646, L668).
- D-21 Which fields the single identity call can return; a field it cannot return is checked at START only and recorded as such (§7.2 L668); and the CPU-time budget of the FIFO 65 I/O and control threads relative to `actuator_gw` (FIFO 64) on CPU 2 (pre-existing, §5.2).
- D-22 The forward-action thread's exact priority between 20 and 64 (§5.2 L518); an explicit forward kill point "after the START effect, before the descriptor write / DONE(start)" could be added to CP-1…CP-8 (behaviour already defined by §7.3 step 2 and L708).
- D-23 The channel by which an identity obtained from the journal (I/O thread) or a control-thread `qcmctl status` reaches the thread that performs the deferred containment, non-blocking for the receiver; and whether a live-path rollback whose identity was unavailable ("skipped and reported", L664) later performs containment when the identity arrives ("wait for the identity", L668) (§7.2, §7.4).

## E. Trace table

| # | statement (v13.9 line) | class | evidence pointer or design check | status |
|---|---|---|---|---|
| Y-01 | Version and tag lines (L9, L16) | MEASURED | reused from the v13.8 trace (X-01), re-mapped | SUPPORTED |
| Y-02 | v13.9 changelog: forward-action thread exists, below `actuator_gw`; monitor/rollback requests nothing on the forward path; separate forward channels (L21) | DESIGN | B1, B2, B3 | DESIGN-OK |
| Y-03 | v13.9 changelog: live identity read follows the bounded-operation rule; `SchedSet`/`kill()` non-blocking `[VERIFY]`; `D_ident`; identity time counts in containment latency (L22) | DESIGN | B4 | DESIGN-OK |
| Y-04 | v13.9 changelog: identity recorded after START; same fields everywhere; live path uses an in-memory copy, `/dev/shmem` for recovery only (L23) | DESIGN | B5 | DESIGN-OK |
| Y-05 | v13.8 / v13.7 / v13.6 / v13.5 / v13.4 / v13.3 changelogs (L25–L75) | DESIGN + MEASURED | reused from the v13.8 trace (X-02 to X-04); historical items superseded by later blocks | SUPPORTED (as history) |
| Y-06 | §1.1 pod-IP reachability `[PLATFORM]` (L182) | MEASURED | reused (X-05); PLATFORM_FACTS "N1" | SUPPORTED |
| Y-07 | §4A.7 rollback order; stop via the control thread, `kill()` escalation; missing-ability cases (L419) | DESIGN | reused (X-06); consistent with L645, L662 | DESIGN-OK |
| Y-08 | §4A.7 route bound note: A7 `/data` stalls of tens of ms (L431) | MEASURED | reused (X-07); A7 Part 2 and A7c rows | SUPPORTED |
| Y-09 | §5.2 topology; daemons floating; RR 10; ham 0x1, 10r and two 253r (L498, L502, L526, L527) | MEASURED | reused (X-08) | SUPPORTED |
| Y-10 | §5.2 `cpu_affinity` hex mask; `"3"` refused; manifest masks (L507) | MEASURED | reused (X-09) | SUPPORTED |
| Y-11 | §5.2 CHECK mask rules; `0xa` `[ASSUMPTION]` (L511) | DESIGN | reused (X-10) | DESIGN-OK |
| Y-12 | §5.2 monitor+rollback thread row (L515) | DESIGN + MEASURED | reused (X-11); text unchanged | SUPPORTED (facts) / DESIGN-OK |
| Y-13 | §5.2 container-control thread row (L517) | DESIGN | re-audited: consumes both request rings; consistent with L648, L650 | DESIGN-OK |
| Y-14 | §5.2 forward-action thread row: FIFO below 64 and above 20; only producer of the forward-request ring; no `qcmctl`, no `/data`; may wait; preempted by a rollback; writes the descriptor and the in-memory copy (L518) | DESIGN | new; B1, B2, B5 | DESIGN-OK |
| Y-15 | §5.2 I/O thread row (L519) | DESIGN | reused (X-13) | DESIGN-OK |
| Y-16 | §5.2 candidates non-root; FIFO 70 EPERM; root container FIFO 70 (L525) | MEASURED | reused (X-15) | SUPPORTED |
| Y-17 | §5.2 priority privilege (L529) | MEASURED | reused (X-16) | SUPPORTED |
| Y-18 | §5.2 placement default; case O; detection `[VERIFY]` (L536) | MEASURED + DESIGN | reused (X-19) | SUPPORTED / DESIGN-OK |
| Y-19 | §5.2 inspection abilities; `user` field (L541) | MEASURED | reused (X-20) | SUPPORTED |
| Y-20 | §5.2 readback scope (L542) | MEASURED | reused (X-21) | PARTIAL, understated (A6 also used the readback) |
| Y-21 | §5.2 R3a/R3b/R4/concurrent journal/self-relocation (L554–L558) | DESIGN | reused (X-22) | DESIGN-OK |
| Y-22 | §5.4 ham at boot; 10 of 10 restarts; 0x1 inheritance (L568) | MEASURED | reused (X-23) | SUPPORTED |
| Y-23 | §5.5 primary and fallback (L571, L572) | MEASURED + DESIGN | reused (X-24, X-25) | SUPPORTED / DESIGN-OK |
| Y-24 | §7.1 boot ID; HAM-restarted test process; supervisor a requirement (L629) | MEASURED | reused (X-26) | SUPPORTED |
| Y-25 | §7.2 `/data` waits and stalls; 53.9 ms among 6052; 0.18 ms; 8 of 13 (L633) | MEASURED | reused (X-27) and spot-checked (header) | SUPPORTED |
| Y-26 | §7.2 forward actions: `qcmctl` on the control thread, journal on the I/O thread; forward-action thread requests, monitor/rollback requests nothing on the forward path (L641) | DESIGN | re-audited; B1 | DESIGN-OK |
| Y-27 | §7.2 step 1 decision-ring write (L644) | DESIGN | reused (X-29) | DESIGN-OK |
| Y-28 | §7.2 step 2 contain, route restore, stop request, `kill()` escalation (L645) | DESIGN | re-audited; B6 | DESIGN-OK |
| Y-29 | §7.2 step 3 I/O thread; slots; descriptor fields and write points (after START, `DONE(route)`, COMMITTED); in-memory copy; ring overflow; both-slots rule (L646) | DESIGN | re-audited; B5 | DESIGN-OK |
| Y-30 | §7.2 Rings: three SPSC rings; forward journal channels outside the rollback thread (L648) | DESIGN | re-audited; B1, B3 | DESIGN-OK |
| Y-31 | §7.2 `qcmctl` child kill is not cancellation (L650) | DESIGN | reused (X-32) | DESIGN-OK |
| Y-32 | §7.2 bounded-operation rule incl. the single identity-call exception; helper lifetime (L652) | DESIGN | re-audited; B4 | DESIGN-OK |
| Y-33 | §7.2 timeout contract incl. the live identity-read row (L654–L666) | DESIGN | re-audited; B4, B6; values D-01, D-18 | DESIGN-OK |
| Y-34 | §7.2 candidate identity paragraph (L668) | DESIGN | re-audited; B4, B5; D-20, D-21, D-23 | DESIGN-OK |
| Y-35 | §7.2 "Why this is safe"; BI-6 paragraphs (L670–L674) | DESIGN | reused (X-35) | DESIGN-OK |
| Y-36 | §7.3 steps 1–6 (L677–L686) | DESIGN | reused (X-36); re-checked for thread mentions (control thread, I/O thread) | DESIGN-OK |
| Y-37 | §7.4 CP-1…CP-8, CP-11 (L692–L700) | DESIGN | reused (X-37) | DESIGN-OK |
| Y-38 | §7.4 common recovery order (L706) | DESIGN | re-audited; B6; D-10 | DESIGN-OK |
| Y-39 | §7.4 degraded-identity recovery (L708) | DESIGN | re-audited; "containment is not guaranteed" stated | DESIGN-OK |
| Y-40 | §7.4 same-boot restart rule (L710) | DESIGN | reused (X-40) | DESIGN-OK |
| Y-41 | §7.4 journal-tail states (L712) | DESIGN | reused (X-41) | DESIGN-OK |
| Y-42 | §7.4 rollback CP rows (L716–L724) | DESIGN | re-audited; C | DESIGN-OK |
| Y-43 | §7.4 all rows requirements; no rollback INTENT (L726) | DESIGN | reused (X-43) | DESIGN-OK |
| Y-44 | §7.5 O_SYNC; fsync figures; `if=ide` writeback (L742, L744, L745) | MEASURED | reused (X-44); fsync figures spot-checked | SUPPORTED |
| Y-45 | §9 L2 explorer row; model rows (L782, L803, L804) | DESIGN | reused (X-45) | DESIGN-OK |
| Y-46 | §9.2 F-10, F-12, F-15, F-20 (L853, L855, L858, L864) | DESIGN | reused (X-46) | DESIGN-OK |
| Y-47 | §13 A platform-facts status and items (L993–L1001) | MEASURED | reused (X-47) | SUPPORTED |
| Y-48 | §13 E crash-point matrix CP-1…CP-18 (L1031) | DESIGN | reused (X-48) | DESIGN-OK |
| Y-49 | §17 fields and measured rules; ownership rule `[VERIFIED]` doc (L1167–L1176) | MEASURED | reused (X-49) | SUPPORTED |
| Y-50 | §18 resolved and open items (L1184–L1197) | MEASURED | reused (X-50) | SUPPORTED |
| Y-51 | Architecture frozen statement (L1199) | MEASURED | reused (X-51) | SUPPORTED |

## Non-blocking notes

- Y-20: readback scope understated (unchanged since v13.8).
- The I/O and control threads at FIFO 65 above `actuator_gw` (FIFO 64) are pre-existing design; their CPU-time budget is D-21.
- D-01 to D-23 are A8 obligations, not defects.
