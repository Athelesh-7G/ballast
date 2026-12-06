# Ballast seeded deterministic simulator (B2)

Status: specification of `sim/` (B2 Task 7). The simulator is the **driver** around the pure core: it owns the clock,
models the world, builds events in the canonical order, calls `core_step`, applies the core's actions to its models
and feeds the results back as events. It uses the real journal codec and reader (`docs/JOURNAL_FORMAT.md`) and the
real manifest parser (`docs/MANIFEST_FORMAT.md`). Rules have IDs `S-n` for `docs/TRACE.md`. Evidence class of
everything the simulator produces: **E-H**. Every time it reports is **simulated clock, not a QNX measurement**.

The simulator does not change the core's semantics and is not a reference model (that is step C, L3b): it is a world
and a scheduler around the same `core_step` that the step D supervisor will call.

## 1. Determinism

- **S-1** Same binary, same arguments, same seed ⇒ byte-identical trace. The simulator uses no wall clock, no `rand()`,
  no addresses, no hash-table iteration order and no floating point in any decision or trace value; its only
  randomness is the PRNG of S-2. Tested by running twice and comparing the SHA-256 of the traces, also under
  ASan + UBSan.
- **S-2** PRNG: **xoshiro256\*\*** (Blackman and Vigna) with 64-bit outputs, seeded by **splitmix64**. A run seed `s`
  (u64, from `--seed`) seeds a splitmix64 state `x = s`; component `k` (S-3 order) gets its own xoshiro256\*\* state
  `(x₁, x₂, x₃, x₄)` from the next four splitmix64 outputs, so adding draws in one component never shifts another
  component's draws. `uniform(lo, hi)` = `lo + next() mod (hi − lo + 1)` (the small modulo bias is accepted: the
  simulator needs reproducibility, not an exact distribution). Known-answer vectors for both generators are produced by
  an independent Python implementation (`tests/scripts/`) and checked by the C tests.
- **S-3** PRNG components, in seeding order: 0 runtime latencies, 1 proxy latencies, 2 evidence phases, 3 journal
  latencies, 4 fault choices, 5 campaign generator, 6 boot ids.

## 2. Clock and scheduling

- **S-4** Clock: `now` is an i64 count of µs, starting at 0; it only moves forward, to the time of the next pending
  event. One pending event is delivered per core step.
- **S-5** Pending events live in a fixed-capacity queue (`SIM_Q_MAX = 512` `[ASSUMPTION]`; overflow stops the run with
  an error, never silently). The next event is the minimum by: time; then the canonical class order of SPEC §7.5
  (`JD`/`JF` by `rec` with `JD` first, `CMP` by `aid`, `CHECK`, `CUNAV`, `SMP` by signal then function, `MODE` by
  `mode_seq`, `TICK`, `START`), implemented by `core_event_canon_cmp`; then insertion order. This is the order of
  Task 3c (journal events, completions by action id, samples, mode, tick, commands) with SPEC §7.5's `CHECK` and
  `CUNAV` placed as the SPEC binds them.
- **S-6** `TICK` every 5000 µs at `t = 5000 k` (plan §4A.8: the supervisor ticks every 5 ms); another period only in the S-38 window analysis.

## 3. World models

### 3.1 Container runtime

- **S-7** State: `image_present`, `container_created`, `candidate_running`, `candidate_contained`,
  `candidate_priority` (highest candidate thread priority), `candidate_cpu` (from the manifest's `cpu_affinity`), and
  the previous version (always running, serving through the proxy until the route changes).
- **S-8** Every `EFF` of kind import, stage, start, remove_previous, contain, stop_graceful, stop_forced completes
  after a latency `uniform(lo, hi)` (table below, `[ASSUMPTION]` values chosen inside the SPEC §14.2 timeouts). At the
  completion instant the runtime applies the effect to its state and queues the `CMP` with the **observed** state
  (SPEC §5.3: observed state, not acknowledgement): `out`, `running` and `backend` as the state now is.

| kind | latency µs | effect on success |
|---|---|---|
| import | 50000 … 200000 | `image_present` |
| stage | 20000 … 100000 | `container_created` |
| start | 20000 … 100000 | `candidate_running` (unless the candidate crashes at start) |
| contain | 1000 … 3000 | `candidate_contained` (candidate threads at priority 1) |
| stop_graceful | 10000 … 150000 | `candidate_running := 0` (unless the candidate ignores the stop) |
| stop_forced | 1000 … 10000 | `candidate_running := 0` |
| remove_previous | 20000 … 100000 | the previous version is removed |

### 3.2 Proxy (R4)

- **S-9** State: `backend ∈ {PREV, CAND, CLOSED}` and `last_aid`. A route operation (`route_switch` to CAND,
  `route_restore` to PREV, or a recovery restore, §6) reaches the proxy after `uniform(1000, 5000)` µs and is applied
  **only if its `aid` is greater than `last_aid`** (then `last_aid := aid`); an operation with a lower or equal `aid`
  is rejected and changes nothing (SPEC §5.3 route-operation ordering contract, rev 3 R4, Q-18: "the proxy applies the
  highest action_id"). The completion reports the backend observed after the attempt. A refused operation (fault
  `switch_fail` / `restore_fail`, S-27) completes with `out = 2` and the unchanged backend `[ASSUMPTION]`: the adapter
  reports a proxy that answered with an error (SPEC §5.3: `out = 2` failed/error).
- **S-10** World snapshot for the invariants (SPEC §3.11, `core_world_t`): `present = 1`;
  `authoritative_prev = (backend = PREV)`, `authoritative_cand = (backend = CAND)`, `proxy_closed = (backend =
  CLOSED)`; `candidate_running` from S-7. Connections are not modelled: `old_backend_open_connections = 0`, so the
  drain clause of BI-1 is **not exercised** by the simulator (stated, not claimed).

### 3.3 Evidence generators

A generator publishes a signal only while the core has it subscribed and the core is not in ROLLBACK or a terminal
state (an adapter probes what the core asks for). Each sample's `ts` is its publication instant and it is delivered at
that instant. Exception: the S-37 sweep mode.

- **S-11** Protected function `i` (profile `period_us`): one `SMP fn=i` every period, starting at a phase
  `uniform(0, period − 1)` (component 2). It carries a complete window: `a = budget_samples`, `b` = late, `c` =
  warnings of the window. Without interference `b = c = 0`.
- **S-12** Declared interference `[ASSUMPTION]` (an abstract model of plan scenario 4's same-priority contention; the
  real mechanism is measured on QNX in step D): while the candidate is running, **not** contained, and
  `candidate_cpu = cpu_i`, function `i`'s window reports the candidate model's `late` and `warn` per window
  (§5). The cost therefore depends on placement and on the function's budget: the same candidate is within
  `mirror_ctl`'s budget (2 misses) and over `lka_steer`'s (0 misses, 0 warnings).
- **S-13** `candidate_ready`: every 200 ms `[ASSUMPTION]` (phase from component 2): READY once the candidate has been
  running for the model's `ready_after_us`, NOT_READY before; a model that never becomes ready reports NOT_READY.
- **S-14** `candidate_alive`: every 200 ms: RUNNING if `candidate_running`, else NOT_RUNNING.
  `candidate_priority`: every 200 ms: OBSERVED with `b = candidate_priority`. `route_confirmed`: every 200 ms:
  OBSERVED with `b` = the proxy backend (CLOSED reports as UNAVAILABLE).
- **S-15** Placement is not a core signal (SPEC §10, Q-36: placement is checked at the manifest); in the simulator it
  is the manifest's `cpu_affinity`, which sets `candidate_cpu` and therefore which function the interference hits.

### 3.4 Vehicle mode generator

- **S-16** A `MODE` sample every 500 ms `[ASSUMPTION]` with the current mode and `mode_seq` increased by one at **every**
  publication, so the mode stays fresh under D8 (`mode_max_age_ms`). SPEC §9.3 ignores a sample whose `mode_seq` is
  not newer, so a publisher that increased `mode_seq` only on a change would let a restricted manifest's mode go
  stale; whether the real `vmode` increases it on every publication is `[VERIFY]` at step D (SPEC_QUESTIONS Q-40).
  The first sample is published at `t = 0`, then every 500 ms, and immediately when the scenario changes the mode
  (a mode fault, S-27). The scenario sets the mode at chosen instants (scenario 13, F-19-start, F-19-validate,
  F-19-check, F-19b). The `CHECK` result carries the current mode, its `mode_seq` and `ts`.

### 3.5 Journal

- **S-17** The journal is an in-memory byte buffer (`SIM_J_MAX = 65536` bytes `[ASSUMPTION]`; overflow stops the run
  with an error). At `core_init` the simulator writes the file header (J-6: `policy_mode`, `nfn`, the configuration
  digest of J-14 and a `boot_id` from component 6). Every `J` action of a step is encoded with the real codec
  (J-25) using the core state after the step and `ts = now`, and appended.
- **S-18** Sync: records are synced in append order; each sync takes `uniform(1000, 9000)` µs `[ASSUMPTION]` after the
  previous one finished; when the sync covering record `rec` finishes, `JD rec` is queued (J-26). One I/O thread
  (J-26's sequential model): appended records are handed to the sync only while no sync is running; a sync covers
  every record handed to it, and its `JD` names the highest of them (a record appended during a sync waits for the
  next one). Faults: a sync that fails queues `JF rec` and no later `JD`; a sync that stalls never finishes (the core's
  `journal_timeout_ms` resolves it). Scenario ids `jfail` and `jstall` inject them at record 3.
- **S-19** At the end of every run the simulator reads its own journal with the real reader and checks that the
  trusted prefix decodes to exactly the `J` actions of the run, in order (rendered with the SPEC §14 printer and
  compared byte for byte), and that the reader's status is `CLEAN` (or the injected tail status).

### 3.6 Crash and restart

- **S-20** `--crash <point>` kills the driver at a named point (§6 table): the core state and the pending events are
  discarded, the world keeps its state. The discarded queue includes the world operations in flight (pending
  runtime and proxy completions), so none completes after the crash `[ASSUMPTION]`: B2 checks the journal, the
  recovery input and the Q-39 default only, and the reconciliation of an operation that completes after a supervisor
  kill is step C/D. `kill` keeps every appended record (a supervisor kill keeps the page cache, plan §7.5 FM-1);
  `power` keeps only the records whose sync had finished and may leave a torn record of `uniform(1, rec_len − 1)`
  bytes (component 4; FM-4 style, guest-side loss only); a power loss also stops every guest process (candidate
  running := 0 `[ASSUMPTION]`) and resets the proxy (CLOSED, `last_aid = 0`, a new process).
- **S-21** Restart: the simulator reads the journal with the reader (J-20), builds the recovery input (J-28) and
  applies the **Q-39 default** (JOURNAL_FORMAT J-29), labelled as such in the trace, directly to the world models: no
  core step runs during recovery, because the SPEC defines no recovery (D7). The Q-39 default: if the last transaction
  has a terminal record, do nothing; otherwise, if a `route_switch` INTENT exists, send a route restore to PREV with
  `aid` = the highest `aid` in the journal + 1 (R4 ordering); if a `start` INTENT exists, stop the candidate (graceful,
  then forced). A new boot (`power`) gets a new `boot_id`; the proxy starts CLOSED and is then set to PREV (plan §7.3
  step 5).

## 4. Trace

- **S-22** Header, one `#` line each, in this order:
  `# ballast-sim trace 1`, `# spec=SPEC-B2-D10`, `# scenario=<id> seed=<n> policy=<full|readiness_only>` (followed by
  ` crash=<point>:<kill|power>` when a crash point is set),
  `# config_digest=<16 lowercase hex>` (J-14), `# manifest=<file> profiles=<names>`.
  The policy is always named (Q-33: the simulator header is explicit for both policies).
- **S-23** Body: the core's canonical decision trace (SPEC §14.1) unchanged: the `INIT` line, then for every step its
  `EV` line, its `ST` lines and its `AC` lines. The simulator adds its own lines, each starting with a distinct
  letter: `W <now> <field>=<value> …` when the world changes (at the instant it changes), `F <now> <fault>` when a
  fault is injected, `I <step> BI-<k> FAIL <reason>` for an invariant FAIL, `M <label> …` for a checked reaction
  window (F-05a/F-05b/F-06/F-21), `RC <field>=<value> …` for crash and recovery. Task 3c asks for one line per step;
  the core's trace already defines several lines per step (one `EV` plus its `ST`/`AC` lines), and the simulator keeps
  that format unchanged so the simulator, the B1 golden traces and the step C reference model compare on one format.
- **S-24** Footer: `# end steps=<n> now=<us> state=<STATE> reported=<0|1>`, then one line per invariant
  `# inv BI-<k> pass=<n> fail=<n> ne=<n> [pwu=<n>] [<reason>=<n> …]`, then `# inv total pass=<n> fail=<n> ne=<n> [pwu=<n>]`.
  `pwu` counts PASS_WITH_UNKNOWN (B2, Q-44: BI-11 with an UNCONFIRMED item); it is printed when it is not 0, so a
  trace without an UNCONFIRMED item is byte-identical to one written before Q-44. The run result keeps the count in
  every case, and campaign, property and verify-host summaries always print it.
- **S-25** All numbers are decimal integers; no wall-clock value, address or path outside the repository appears.

## 5. Candidate models and faults

- **S-26** Candidate models `[ASSUMPTION]`: `good` (ready after 100 ms, no interference, priority 60); `crash` (exits
  at start: the start completion reports `running = 0`); `noready` (never ready); `rc2` (interference `late = 1`,
  `warn = 1` per window on its CPU); `rc3` (`late = 0`, `warn = 1`: a warning crossing before any miss); `postfail`
  (good, then stops running 300 ms after the route switch); `hot` (a thread at priority 70, above the cap 60).
- **S-27** Faults are named and parameterised; each injection writes an `F` line. Runtime: `import_fail`,
  `stage_fail`, `hang:<kind>` (no completion ever arrives), `ignore_stop` (the graceful stop leaves it running).
  Proxy: `switch_fail`, `restore_fail` (the proxy refuses: backend unchanged). Evidence: `hb_stop:<fn>@<t>`,
  `hb_freeze:<fn>@<t>` (samples keep arriving with `ts` frozen at `t`), `never:<signal>`, `alive_stop@<t>`. Mode:
  `mode:<PARKED|DRIVE>@<t>`, `mode_at_switch` (the mode changes between the pre-switch read and the switch).
  Journal: `jfail@<rec>`, `jstall@<rec>`. Crash: `--crash <point>` with `kill` or `power`.
- **S-28** A runtime timeout fault means the operation **never takes effect** (a hang). A completion that arrives
  after its action was resolved (late, duplicate or conflicting, SPEC §12.3) is a second **notification** of an effect
  that already happened when it was first observed; the world does not change again. An effect that takes place after
  the core resolved the action by timeout is a different case: it is not injected in B2, because how BI-11 judges a
  world that changes after the terminal decision is not specified (SPEC_QUESTIONS Q-41).

## 6. Scenarios, crash points and configuration

- **S-29** Configuration: the SPEC §14.2 example configuration (with `policy_mode` from `--policy`) and the profile
  sets E-LKA, E-MIRROR and E-BOTH (`lka_steer` id 0 on CPU 1 and `mirror_ctl` id 1 on CPU 3, the
  `config/functions.json` values). Manifests: `sim/manifests/*.json`, parsed by the real parser; they are the
  `config/manifests/` templates with `hold_down_s = 1` and `rollback_window_s = 1` (shortened like SPEC §14.2's M1 to
  keep traces small, `[ASSUMPTION]` test values) and the package placeholders. Version and update strings map to
  numeric ids through a fixed table in `sim/` (M-22).
- **S-30** The run starts with `core_init` at `now = 0` (`txid = 7`), `START` at 1000 µs, and the `CHECK` result after
  `uniform(5000, 50000)` µs (component 0) (`target_ok`, `version_ok` and `digest_ok` from the scenario; scenario 11 sets one to 0).
  A run ends when the core is terminal and its `REPORT` (or `NOTE report_blocked`) has been emitted, plus a 1 s tail
  in which the world and the evidence keep running (scenario 6 checks the protected function in that tail); or at the
  scenario's time limit, which is a test failure unless the scenario expects it.
- **S-31** Crash points (`--crash`): `CP-5` after `DECISION promote` was appended, before `INTENT route_switch` (plan
  §8; the record is not synced yet, so a `power` crash shows a torn tail, F-17); `CP-6` after `JD` of `INTENT route_switch` was delivered and the core emitted the
  switch `EFF`, before the proxy received it (the request is lost with the process); `CP-7` after the proxy applied
  the switch, before its completion was delivered; `CP-8` in WATCH, 200 ms after `DONE route_switch` was durable;
  `step:<n>` before delivering step `n` (property tests, §8).
- **S-32** CLI: `sim --scenario <id> --seed <n> --policy {full,readiness_only} --out <trace> [--crash <point>
  {kill|power}]` and `sim --campaign --seeds <a>..<b> --steps <n> --policy {full,readiness_only} [--out <summary>]`.
  The campaign generator draws, per seed, a profile set, a manifest, a candidate model and 0 … 3 faults (component 5),
  runs at most `n` steps and prints one summary line per seed (`seed= end= steps= fail= ne= pwu= digest=`, the digest
  being FNV-1a 64 of that seed's trace) and a total line (`runs_with_fail=`, `runs_with_pass_with_unknown=`, Q-44). The
  single-run line prints `inv pass= fail= ne= pwu=`. Exit code 0 only if no invariant FAIL occurred and no run hit an
  internal error; a PASS_WITH_UNKNOWN does not change the exit code and is always printed.

## 7. Invariants every step

- **S-33** After every `core_step` the simulator builds the snapshot (state before and after, event, `now`, output and
  the S-10 world) and calls `core_invariants_all`. Each of BI-1 … BI-13 is counted as PASS, FAIL or NOT_EVALUABLE with
  its reason (`docs/INVARIANTS.md`), or PASS_WITH_UNKNOWN (BI-11, Q-44); NOT_EVALUABLE and PASS_WITH_UNKNOWN are never counted as PASS. The world makes BI-1 and BI-11 evaluable
  (they are NOT_EVALUABLE `NO_WORLD` in B1). BI-7, BI-9, BI-10 and BI-12 stay NOT_EVALUABLE in the core by design
  (SPECIFIED_LATER / EXTERNAL); BI-9 is checked separately by S-19 and the reader tests; under `readiness_only`,
  BI-2 and BI-8 are NOT_EVALUABLE `POLICY_READINESS_ONLY` (D9).
- **S-34** Reaction windows (F-05a, F-05b, F-06, F-21; scenarios with the `window` flag): the simulator records `t₀`
  (the last fresh sample, or `t_sub` for a `never` fault: for a candidate signal the Q-42 epoch, i.e. the VALIDATE
  entry), the first TICK, while the core is live and the signal subscribed, at which `core_signal_status` of that
  signal is UNKNOWN with reason `missing_heartbeat`, `stale_sample` or `never_published` (the "missing" UNKNOWN of the
  plan; `awaiting_first_sample` does not count), and the time of the `DECISION rollback`, and checks them against plan
  §9.2 (`[t₀ + max_age, t₀ + max_age + 5 ms]` and `[t₀ + reaction, t₀ + reaction + 5 ms]`, where the reaction limit is
  the one of the state in which the decision is taken). The `M` line says `simulated clock, not a QNX measurement`.
- **S-37** Sweep mode (`--sweep`, setup flag `sweep`; PROMPT 19-B R3, Q-42): the start effect completes after
  `uniform(0, start_timeout_ms − 1 µs)` (component 0) instead of the S-8 table; the candidate signals `candidate_ready`,
  `candidate_alive`, `candidate_priority` are also published in START (unsubscribed there; the readings stay truthful,
  S-13/S-14); every candidate sample is delivered `uniform(0, SIM_SWEEP_DELAY_US = 20000)` µs `[ASSUMPTION]` after it
  was taken (component 2), so samples taken before the VALIDATE entry can arrive after it.
  `tests/scripts/sim_sweep.py` runs the healthy scenarios (1, 8, 12-cpu3 under both policies; 10 and 12-cpu1 under
  `readiness_only`) in this mode and requires COMMITTED with no `DECISION rollback`.

## 8. Coverage of plan §15 scenarios

| # | Scenario | Simulator | Reason / what stays for QNX step D |
|---|---|---|---|
| 1 | Clean rollout | covered-in-sim | the decisions and the journal; "critical app within budget" is the generator's window with no interference. Real budgets on QNX: step D |
| 2 | Candidate crashes during startup | covered-in-sim | model `crash`: start completion `running = 0` → `candidate_crash` |
| 3 | Readiness fails | covered-in-sim | model `noready` → `readiness_timeout` |
| 4 | Declared interference | covered-in-sim (decision logic) | S-12 declared interference; the real same-priority contention (FIFO 60 on CPU 1) is QNX step D |
| 5 | Automatic rollback | covered-in-sim | every rollback scenario runs with no human input; previous version serving checked by the world (BI-11) |
| 6 | Recovery | covered-in-sim | after ROLLED_BACK the world has PREV routed and the candidate stopped (BI-11), and the protected function's windows are back within budget in the 1 s tail |
| 7 | UNKNOWN blocks promotion | covered-in-sim | `never:<signal>` and `hb_stop`: HOLD, no promote, then the timer outcome |
| 8 | Crash mid-transition | covered-in-sim, partial | `--crash CP-6 / CP-7`: journal, reader, recovery input and the Q-39 default only; the core's recovery and reconciliation are step C/D (D7). Real kill of the supervisor: QNX step D/E |
| 9 | Post-promotion failure | covered-in-sim | model `postfail` in WATCH → rollback inside the window, route restored |
| 10 | Readiness-only vs Ballast | covered-in-sim | same seed, model `rc2`, `--policy readiness_only` promotes and commits, `--policy full` rolls back |
| 11 | Wrong or tampered package | covered-in-sim (decision) | `CHECK` with `digest_ok`, `target_ok` or `version_ok` = 0, or a disallowed mode → REJECTED, nothing staged. The SHA-256 itself is the adapter's (A11 host check; step D) |
| 12 | Criticality-aware decision | covered-in-sim | E-BOTH, model `rc2`, CPU 3 manifest promoted with the cost in `DECISION promote`, CPU 1 manifest rolled back |
| 13 | Vehicle mode changes mid-update | covered-in-sim (decision) | PARKED-only 2.0.0 manifest, `mode:DRIVE@` in VALIDATE: HOLD, previous serving, rollback after the timeout. "1.4.0's data directory verified unchanged" is QNX-only (step D) |

## 9. Coverage of the plan §9.2 fault matrix

| ID | Fault | Simulator | Reason |
|---|---|---|---|
| F-01 | import fails | sim-injectable | `import_fail` |
| F-02 | stage fails | sim-injectable (decision) | `stage_fail`; "no orphan pod" is QNX-only (`qcmctl pod list`) |
| F-03 | candidate crashes on start | sim-injectable | model `crash` |
| F-04 | readiness never succeeds | sim-injectable | model `noready` |
| F-05a | `lka_steer` heartbeat stops | sim-injectable | `hb_stop:0@t`; windows checked on the simulated clock (S-34) |
| F-05b | `mirror_ctl` heartbeat stops | sim-injectable | `hb_stop:<mirror>@t`; S-34 |
| F-06 | frozen timestamps | sim-injectable | `hb_freeze`; S-34, both profiles |
| F-06b | `candidate_alive` stops in WATCH | sim-injectable | `alive_stop@t` |
| F-06c | off-CPU function silent | sim-injectable | E-BOTH, candidate on CPU 1, `hb_stop:<mirror>`: HOLD then `offcpu_protected_unknown`; in WATCH NOTE only |
| F-07 | warning crossing | sim-injectable | model `rc3` |
| F-08 | deadline misses | sim-injectable | model `rc2` on CPU 1 |
| F-09 | route switch fails | sim-injectable | `switch_fail` |
| F-10 | supervisor killed CP-5 … CP-7 | sim-injectable, partial | crash points and the Q-39 default only (§8 row 8); recovery semantics step C/D |
| F-11 | candidate fails after promotion | sim-injectable | model `postfail` |
| F-12 | supervisor killed CP-8 | sim-injectable, partial | as F-10 |
| F-13 | candidate ignores stop | sim-injectable | `ignore_stop`: graceful then forced |
| F-14 | route restore fails | sim-injectable | `restore_fail` → ATTENTION `route_not_restored` |
| F-15 | supervisor killed during recovery | QNX-only / step C | there is no recovery function to interrupt (D7); B2 shows only that the reader and the recovery input are pure, so running them twice gives the same result |
| F-16 | `lka_steer` starved, supervisor still acts | QNX-only | a timing property of the real scheduler under load (R1/R2); a simulated clock cannot show it |
| F-17 | journal tail torn | sim-injectable | `--crash … power` leaves a torn record; the reader discards it (BI-9) |
| F-18 | `qcmctl` hangs | sim-injectable (decision) | `hang:<kind>` → `action_timeout`; the adapter's own kill of `qcmctl` is QNX step D |
| F-19 | mode not allowed | sim-injectable | plan definition (START or VALIDATE, HOLD at the next boundary, previous serving, ROLLBACK after `precondition_timeout_s`), PARKED-only 2.0.0 manifest: `F-19-start` (`mode:DRIVE` at START entry: SPEC T-11 HOLD, the start effect is never issued, T-13 rollback) and `F-19-validate` (`mode:DRIVE` 300 ms into VALIDATE: T-31 HOLD at the VALIDATE→PROMOTE boundary, T-33 rollback). Separate CHECK-hold case `F-19-check` (`mode:PARKED` at 2 s with DRIVE at CHECK: SPEC T-05 HOLD, T-06 `DECISION check_passed`, no `precondition_restored`) |
| F-19b | mode change at the switch | sim-injectable | `mode_at_switch` → `mode_changed_at_switch`, route restored |
| F-20 | guest reboot (cross-boot) | sim-injectable, partial | `--crash CP-8 power`: new `boot_id`, the recovery input flags cross-boot, proxy CLOSED then PREV; re-validation of the candidate is step C/D |
| F-21 | a signal never publishes | sim-injectable | `never:<signal>` for `candidate_alive`, `candidate_priority` and `lka_steer`; S-34. For the candidate signals `t_sub` is the VALIDATE entry (SPEC Q-42 epoch). For `lka_steer` (a protected heartbeat silent from the supervisor's start) the plan window as written is outside by design (S-38); the clarified window (SPEC_QUESTIONS Q-43, P-B2-1 (a) accepted, `docs/PLAN_REVISION_LIST.md` row 24) is [max(`t_sub` + reaction, VALIDATE entry), +5 ms] for the `DECISION rollback`, checked by `F21_lka_clarified_window_q43` |

- **S-38** Reaction-window analysis `[R5 of PROMPT 19-B]`: the TICK period is a setup parameter (`--tick-us`, default
  `SIM_TICK_US`; any other value is for this analysis only) and the plan window width is fixed at 5 ms
  (`SIM_WINDOW_US`), never derived from the tick. `tests/scripts/sim_windows.py` runs the S-34 window scenarios over
  TICK periods and seeds (`results/logs/b2-sim-f21-analysis.txt`). The core decides evidence outcomes only on TICK
  (SPEC §9.2), so the windows are met for every phase iff `P − 1 µs ≤ 5000 µs`. **Requirement for step D** (not a
  measurement): `(P − 1 µs) + J + C ≤ 5000 µs` with `P` the supervisor's evaluation period, `J` the worst tick release
  lateness on QNX and `C` the worst tick-to-DECISION processing time; measured on QNX at step D. F-21 for a protected
  heartbeat is outside by design (its `t_sub` is `core_init`, and no protected-evidence decision exists before
  VALIDATE): SPEC_QUESTIONS Q-43, proposal P-B2-1.

## 10. Golden traces

- **S-35** Checked-in golden traces (text) for the video scenarios of plan §15: scenario 8 (`--crash CP-7 kill`),
  scenario 10 (both policies) and scenario 12 (both placements), each with seed 1. A test regenerates each and fails on
  any byte difference. A golden changes only together with a reviewed SPEC or simulator change.
- **S-36** `scripts/sim-side-by-side.py A B` prints two traces in two columns, aligned by step number, and marks the first
  step whose `EV`, `ST` or `AC` lines differ (scenario 10: the policy difference). `--from N` searches only steps ≥ N
  (scenario 10: step 0 differs only by the policy named in `INIT`; `--from 1` finds the first behavioural divergence).

## 11. Adversarial mode and the step observer (property tests only)

- **S-39** `sim_setup_t.adv` is a bit set of adversarial classes, used only by the property tests (PROMPT 19 Task 8). Every
  adversarial draw comes from one extra stream, the one after the S-3 components (`sim_rng_streams(seed, g, 8)[7]`; the
  S-3 streams are unchanged), so a run with `adv = 0` is byte-identical to the run before S-39 (the S-35 goldens). The
  classes (`[ASSUMPTION]` probabilities): DUP (1 in 4 completions delivered again 0 … 50 ms later), LATE (1 in 8
  completions delivered 1 µs … 2 s after the operation took effect in the world), STALE (1 in 8 samples followed, 1 µs after
  the newer one, by the previous real reading of the same signal), DELAY (every sample delivered uniform(0, 10 ms) late,
  so samples arrive out of timestamp order; not combined with S-37), MODE (1 in 8 mode periods flips the vehicle mode),
  UNKNOWN (1 in 8 candidate periods delivers an event of an unknown type and a sample of an unknown signal), NULL (1 in 16
  steps first calls `core_step` with each argument NULL in turn; each must return `E_ARG` and leave the state byte-for-byte
  unchanged, SPEC §12.8; counted in `null_calls` / `null_bad`, a violation is an `I … NULL-ARG FAIL` line), JD (1 in 8
  journal-durable events delivered again 0 … 10 ms later). Every injection is counted per class (`adv_n`). Journal
  failures and crash points come from the S-32 campaign faults (JFAIL, JSTALL, `step:<n>`, CP-5 … CP-8).
- **S-40** `sim_setup_t.observe` (with `observe_ctx`) is called after every successful core step, after its trace line and
  the S-33 invariants and before its effects reach the world, with the step's event; `before`, `st`, `out` and `now` of
  the simulator describe that step. It must not change the simulator. NULL: not called.

## 12. Property tests (PROMPT 19 Task 8; `sim/tests/test_props.c`)

Runs (both policies each): (A0) the plain S-32 campaign of every seed of the range; (A) the same campaign with every S-39
class; (B) every named scenario (§8, §9) for the first 10 seeds of the range, adversarial on odd seeds. Time limit 400 s of
simulated time (past every hold and timeout of the manifests); no step limit. The oracles are in the test, written from
the SPEC, called through S-40; they read the core only through `core_signal_status`, `core_rollback_outcome` and raw state
fields. `make props` runs seeds 1 … 100 (strict), `make props-long` seeds 1 … 2000 and the P-8 script.

| ID | Property (exact check) |
|---|---|
| P-0 | every S-39 class was injected at least once (the campaign is not vacuous) |
| P-1 | invariant FAIL = 0 (S-33, BI-1 … BI-13), no simulator internal error, and every S-39 NULL call returned `E_ARG` with the state unchanged; the result line also prints the number of runs with a BI-11 PASS_WITH_UNKNOWN (zero FAIL never means everything was confirmed) |
| P-2 | the same seed and setup run twice give byte-identical traces (and digests) |
| P-3 | every forward effect (import, stage, start, route_switch, remove_previous) and its `DONE` record only after its `INTENT` record is durable; `REPORT promotion_successful` only after `DONE route_switch` is durable; a terminal `REPORT` only after its terminal record is durable and no `JF` was accepted. Durability is derived by the oracle from the `JD` / `JF` events with SPEC §12.5 |
| P-4 | `DECISION promote` only in VALIDATE with every member of P (P_R under readiness_only) PASS at that evaluation and all-PASS at every event since at least `hold_down_s`; `DECISION commit` only in WATCH with C (C_R) all-PASS for at least `rollback_window_s`. The oracle's "since" is set at the first all-PASS event and reset at any event with a member not PASS, so it is never later than the core's TICK-set `hold_since` (a lower bound) |
| P-5 | fail-closed: at a TICK in VALIDATE, PROMOTE or WATCH, a member of the evaluated set whose time since its timer origin (last fresh sample, else `t_sub`) has reached its SPEC §9.2 outcome threshold (co-located function `unknown_reaction_ms`; off-CPU function `evidence_timeout_s`, not in WATCH; `candidate_ready` `readiness_timeout_s` / WATCH `watch_evidence_timeout_s`; alive, priority, route `evidence_timeout_s` / `watch_evidence_timeout_s`; the mode of a restricted manifest from `mode_ts`) must have moved the core to ROLLBACK at that TICK; never a promotion while it holds (P-4) |
| P-6 | a run that did not crash ends in a terminal state with `REPORT` or `NOTE report_blocked`, without reaching the time limit (no silent stall); its `DECISION terminal` has outcome and per-item shortfall equal to SPEC Appendix A (`core_rollback_outcome` of the final item statuses), ATTENTION naming at least one shortfall and ROLLED_BACK none |
| P-7 | crash before step k (k drawn per seed over the uninterrupted run's steps; kill and power), compared with the uninterrupted run: (a) the trace from `INIT` up to the crash is byte-identical and the uninterrupted trace continues with step k; (b) kill: the reader returns CLEAN with exactly the `J` records of steps < k; power: CLEAN or TORN with at most that many; (c) the recovery input built twice is identical; (d) no terminal record in the journal → previous version serving and candidate not running (Q-39 default); a terminal record → the core state at the crash is that terminal state and equals the uninterrupted end state. The same terminal decision is **not** required when the crash precedes the terminal record: the SPEC defines no recovery (D7) and the Q-39 default is fail-closed, so an uninterrupted COMMITTED can recover onto PREV (counted as `commit_lost_by_design`). **(C-12, C-17)** On every journal prefix: `core_recover` (SPEC §12.8, the J-28 input with the rollback-kind DONEs) against the Q-39 default, BI-7 PASS, and the re-run on its own output (nothing after a terminal record, otherwise the same effects and no record, RV-10). **Interrupted recovery (C-17, Q-57 (b), RV-7, BI-7 (2)):** from every non-terminal prefix with a distinct recovery input, the recovery runs with successful completions through the real writer and reader; a crash after every record it appends, resumed; a second crash after every record each resumed recovery appends, resumed (two further crashes); every run must end with the uninterrupted recovery's terminal fields (outcome ROLLED_BACK, contain, route, stop, shortfall, left), exactly one `DECISION rollback` with reason `recovery`, BI-7 PASS; at most 50000 recovery runs, the counts and the cap printed |
| P-8 | the policy-full traces of the B1 example inputs (SPEC §14.3–§14.5) are identical under the B1 core (55538aa), the B2 core before Q-42 (8582807) and HEAD, and equal the SPEC golden text (`tests/scripts/props_p8_hashes.sh`; the Q-42 exception is listed if any) |
| P-9 | healthy-candidate liveness: S-37 sweep mode, scenarios 1, 8, 12-cpu3 under both policies and 10, 12-cpu1 under readiness_only → COMMITTED and reported, with P-3, P-4, P-5 holding |

Any failure is minimised (faults, crash point, adversarial classes removed one at a time while the same property still
fails; removing a class changes the adversarial draw sequence, so a class may not be removable) and written to
`results/logs/props-fail-P<n>-seed<s>-<policy>.txt` (setup and trace tail); P-1 failures are also listed one line per run.

