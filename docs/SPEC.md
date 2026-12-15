# Ballast core specification (`docs/SPEC.md`)

Status: B1 (Prompt 18 rev 2 + rev 3 corrections), written **before** any `core/` source (plan §13 B: "`docs/SPEC.md` written before the code; it is the source for the reference model"). Plan: `PROJECT_PLAN.md` v13.9 (sha256 `798d17dc…`); accepted proposals in `docs/PLAN_CHANGE_PROPOSALS.md` override plan text until A16. Every number below is either cited to the plan (§x) or labelled `[ASSUMPTION]`. Open interpretation points are listed in `docs/SPEC_QUESTIONS.md` (Q-nn); the resolution applied there is normative here until the user decides otherwise. Keywords MUST / MUST NOT are normative.

B2 (Prompt 19 rev 2) adds the user decisions D7 (behaviours B1 implemented without a SPEC row), D8 (vehicle-mode maximum age, replacing the Q-10 resolution) and D9 (`policy_mode`): §3.1, §3.3, §3.4, §3.6, §6 (T-36 text, T-39, the precondition rows, new rows T-67 … T-80), §7.2, §7.4, §9.2, §10, §11, §12.8, §13, §14. Under `policy_mode = full` every B1 row, golden trace (§14.3–§14.5) and Appendix A outcome is unchanged.

This document is complete on its own: an independent implementation (the L3b Python reference model, plan §9 L3b) written from it alone must produce byte-identical decision traces (§14).

## 1. Purpose and purity contract

The core is the rollout decision function of plan §6: `step(state, event, now) → (state', output)`. It decides; adapters act.

- **Pure C11** (plan §12, §5.3, CLAUDE.md): no clock, file, socket, allocation, system call, global mutable state or floating point. All quantities are integers; every name carries its unit suffix (`_us`, `_ms`, `_s`).
- **Deterministic:** the output and the new state depend only on (state, event, now). Same inputs ⇒ byte-identical trace (§14).
- **Atomic step:** a step either commits the complete new state and output, or returns an error and leaves the state exactly as it was (§12.6).
- **One transaction per core instance:** `core_init` creates an IDLE state for one transaction id `txid` (allocated by the supervisor's journal, plan §7.1). Terminal states are absorbing; the next update uses a new core instance.
- The same core is linked into the simulator (B2), the explorer (C), the reference-model comparison (C) and the supervisor (D).

## 2. Numeric types, units and ranges

| Quantity | Type | Unit | Valid range | Source |
|---|---|---|---|---|
| `now_us`, every timestamp `ts_us` | signed 64-bit | µs, monotonic within one boot (plan §7.1) | `0 … NOW_MAX_US`, `NOW_MAX_US = 2^62 = 4611686018427387904` | `[ASSUMPTION]` (no plan number) |
| manifest durations `*_s` | unsigned 32-bit | s | `precondition_timeout_s`, `evidence_timeout_s`, `watch_evidence_timeout_s`, `readiness_timeout_s`: `1 … 1000000`; `hold_down_s`, `rollback_window_s`: `0 … 1000000` | plan §3.4 names; bounds `[ASSUMPTION]` |
| manifest / profile / config durations `*_ms` | unsigned 32-bit | ms | `1 … 1000000000` | bounds `[ASSUMPTION]` |
| profile `period_us`, `deadline_us`, `warn_us` | unsigned 32-bit | µs | `1 … 1000000000` | `config/functions.json` |
| counts (samples, late, warnings, ids) | unsigned 32-bit | — | `0 … 2^32 − 1` | — |

Every duration is converted to µs with 64-bit arithmetic (`s × 1000000`, `ms × 1000`) before use; the largest duration is `1000000 s = 10^12 µs`. With `now ≤ 2^62`, every computed deadline `now + d` and every difference `now − t` (with `t ≤ now`) fits in a signed 64-bit integer, so **no arithmetic in the core can overflow** inside the valid ranges. Out-of-range inputs are refused (§4, §5.3, §12.1).

## 3. Data model

### 3.1 Enumerations (numeric values are part of the trace format)

| Name | Values |
|---|---|
| state | `IDLE, CHECK, IMPORT, STAGE, START, VALIDATE, PROMOTE, WATCH, COMMITTED, REJECTED, ROLLBACK, ROLLED_BACK, ATTENTION` (terminal: `COMMITTED, REJECTED, ROLLED_BACK, ATTENTION`) (plan §6.2) |
| vehicle mode | `PARKED = 1`, `DRIVE = 2`; a mode set is a bit mask with bit `1 << mode` (PARKED = 2, DRIVE = 4, both = 6) (plan §3.4, §992) |
| recheck stage mask | `START = 1`, `PROMOTE = 2` (plan §3.4 `precondition_recheck`) |
| policy mode (D9) | `full = 0` (every rule of this SPEC), `readiness_only = 1` (the baseline of plan §10.4 and scenario 10, §10) |
| backend | `NONE = 0` (proxy closed), `PREV = 1` (last-known-good), `CAND = 2` (candidate) |
| evidence value | `PASS, FAIL, UNKNOWN` (plan §6.1) |
| signal (canonical order, ids) | `candidate_ready = 0`, `candidate_alive = 1`, `candidate_priority = 2`, `route_confirmed = 3`, `fn = 4` (one per protected function, function ids `0 … nfn−1`) |
| evidence member `vehicle_mode = 5` (D8) | the mode-freshness member of P and C (§10); it appears only as `what=vehicle_mode` in a HOLD or DECISION record. It is **not** a sample signal: an `SMP` with `sig = 5` is invalid (§9.3) and its `EV` line prints `sig=5` (§14.1) |
| forward action kinds | `import, stage, start, route_switch, remove_previous` (plan §7.2 "Forward actions") |
| rollback action kinds | `contain, route_restore, stop_graceful, stop_forced` (plan §4A.7, §6.4) |

### 3.2 Function profile (one per protected function, plan §4A.1, `config/functions.json`)

| Field | Meaning |
|---|---|
| `cpu` | the function's CPU |
| `period_us`, `deadline_us`, `warn_us` | timing contract (carried for the record; the window counts arrive already judged, §4) |
| `safety_relevant` | 1 = safety-relevant, 0 = comfort (plan §4A.1 class) |
| `window_ms` | evaluation window (plan: 1000 for every function) |
| `budget_samples` | expected samples per window (LKA 100, mirror 20) |
| `max_misses` | late cycles allowed per window (LKA 0, mirror 2) |
| `has_warn_budget`, `max_warnings` | LKA: 1, 0; mirror: 0 (no warning budget, "response increase recorded") |
| `max_age_ms`, `unknown_reaction_ms` | §4A.8 (LKA 30 / 50, mirror 150 / 500) |
| `allowed_cpu_mask` | CPUs a candidate may be placed on (system level {1, 3}, mask 10; A10 review decision, item 16 of `docs/PLAN_REVISION_LIST.md`) |

`core_init` refuses a profile set (error `E_CONFIG`) unless, for every profile: `max_age_ms < unknown_reaction_ms` (plan §4A.8 constraint); `window_ms × 1000 = budget_samples × period_us`; all fields in range. At most `FN_MAX = 4` profiles `[ASSUMPTION]` (plan names three functions, §4A.1); 1 to 4 profiles.

### 3.3 Manifest policy (already parsed, plan §3.4; parsers are B2)

`update_id, version_from, version_to, running_version` (numeric ids; strings are the parser's concern), `allowed_modes` (mode mask), `cpu_affinity` (one CPU number; multi-CPU lists are refused by the A10 review decision, revision-list item 15), `priority_cap`, `recheck` (stage mask), `window_ms`, `precondition_timeout_s`, `hold_down_s`, `rollback_window_s`, `evidence_timeout_s`, `watch_evidence_timeout_s`, `probe_timeout_ms`, `readiness_timeout_s`.

A manifest is **valid** iff: every field is in the §2 range; `allowed_modes` is a non-empty subset of mask 6; `recheck ⊆ 3`; `1 ≤ priority_cap ≤ 255`; `cpu_affinity` is in every profile's `allowed_cpu_mask`; `window_ms` equals every profile's `window_ms`; for every profile `max_age_ms < evidence_timeout_s × 1000`; `OTHER_MAX_AGE_MS < watch_evidence_timeout_s × 1000` and `< evidence_timeout_s × 1000`; `cfg.ready_max_age_ms < readiness_timeout_s × 1000`; for a **restricted** manifest (`allowed_modes ≠ 6`, §3.6) also `cfg.mode_max_age_ms < evidence_timeout_s × 1000` and `< watch_evidence_timeout_s × 1000` (D8, T-76). (These relations make every UNKNOWN reach its timer, plan §4A.8 last paragraph.)

`OTHER_MAX_AGE_MS = 1000` (plan §4A.8, "Other non-protected signals": `max_age_ms` 1000).

A protected function is **co-located** iff its `cpu = cpu_affinity` (plan §4A.8); otherwise **off-CPU**.

### 3.4 Core configuration `core_config` (parameters the plan does not give as numbers, S6)

| Field | Meaning | Status |
|---|---|---|
| `journal_timeout_ms` | max wait for `journal_durable` of an awaited record (§7.4) | `[ASSUMPTION]`; real value measured later (plan §7.5, §7.2 timeout contract) |
| `check_timeout_ms` | max wait in CHECK for the check results (Q-11) | `[ASSUMPTION]` |
| `import_timeout_ms`, `stage_timeout_ms`, `start_timeout_ms`, `route_switch_timeout_ms`, `remove_timeout_ms` | forward effect deadlines | measured later (plan §7.2 `T_qc`, `D_route`) |
| `contain_timeout_ms`, `route_restore_timeout_ms` | rollback effect deadlines | measured later (plan §7.2 `D_ident`, `D_route`) |
| `stop_grace_ms` | graceful-stop deadline `D_stop` (plan §7.2 "the manifest grace period"; the manifest has no such field, Q-14) | `[ASSUMPTION]` |
| `stop_forced_timeout_ms` | forced-stop deadline | measured later (plan §7.2) |
| `ready_max_age_ms` | `candidate_ready` staleness ("probe interval", plan §4A.8, Q-2) | `[ASSUMPTION]` |
| `ignored_note_cap` | ignored-event NOTEs per transaction (§12.4) | `[ASSUMPTION]`, `1 … 1000000` |
| `act_cap` | usable output capacity per step, `1 … ACT_CAP_MAX` (`ACT_CAP_MAX = 16` `[ASSUMPTION]`) | test parameter (§12.6) |
| `mode_max_age_ms` | a vehicle-mode sample is stale at `now − mode_ts ≥ mode_max_age_ms` (D8; §3.6) | `[ASSUMPTION]` value; no default in the core logic, every configuration sets it |
| `policy_mode` | `full` or `readiness_only` (D9; §10) | decision D9 |

`core_init` refuses a configuration with any duration outside `1 … 1000000000` ms, or a `policy_mode` other than 0 or 1 (`E_CONFIG`, T-75).

### 3.5 Evidence signal record (one per candidate signal and per protected function)

| Field | Meaning |
|---|---|
| `subscribed`, `t_sub_us` | whether the signal is required now, and since when (§9.2) |
| `has_fresh`, `last_fresh_us` | timestamp of the last **fresh** sample (§9.1) |
| `value`, `m1, m2, m3` | value of the last fresh sample (`PASS`/`FAIL`) and its measured values |
| `unk_obs`, `unk_reason` | a newer UNKNOWN-valued observation was received after the last fresh sample, and its reason |
| `stale_seen` | a stale sample was received after the last fresh sample |

### 3.6 Mode record

`mode, mode_seq, mode_ts_us` of the latest mode sample (plan §992: mode with a sequence counter); `known = 0` until the first sample. A mode sample is newer iff `mode_seq > current mode_seq` (or none known). The `CHECK` event and the `MODE` event set `mode_ts_us` from their `ts`; the post-switch re-read in a `route_switch` completion (§5.3) sets `mode_ts_us := now` (it was read at the completion). The `CHECK` event's mode is a mode sample under §9.3's rules, without an ignored-event NOTE: a carried mode that a `MODE` event would not apply (invalid, not newer, future `ts`) is not applied, and the check is decided on the current mode (Q-51, decided 2026-12-06).

**Mode age (D8).** A manifest is **restricted** iff `allowed_modes ≠ 6` (it does not allow both PARKED and DRIVE). For a restricted manifest the mode is **stale** at `now` iff it is known and `now − mode_ts_us ≥ mode_max_age_ms × 1000` (inclusive, the same rule as every other sample, §9.1). For an unrestricted manifest the mode is never stale and its age is never consulted (D8(3), T-74). The mode is **usable** at `now`, written `U(now)`, iff it is known, its value is in `allowed_modes` and it is not stale. Where a row below holds or rolls back because `U(now)` is false, the HOLD reason is `mode_not_allowed` if the mode is unknown or its value is not in `allowed_modes`, else `mode_unavailable` (the value is allowed but stale).

### 3.7 Outstanding-action table

One entry per issued action id, capacity `ACTION_MAX = 16` `[ASSUMPTION]` (a transaction issues at most 9: 5 forward + 4 rollback). Entry: `aid, kind, issued` (EFFECT emitted), `deadline_us`, `status ∈ {outstanding, resolved, abandoned}`, `resolution ∈ {completion, timeout}`, the resolving outcome fields.

### 3.8 Rollback-progress record

`contain ∈ {not_needed, pending, done, unavailable, failed, timeout}`, `route ∈ {not_needed, pending, restored, failed, timeout}`, `stop ∈ {not_needed, pending, graceful_done, forced_pending, done, failed, timeout}`, each with its action id and, for `failed`, its cause `∈ {error, mismatch}`.

### 3.9 Transaction history flags (rev 3 R1)

`import_attempted, stage_attempted, start_attempted, route_switch_attempted`: each is set **when the corresponding EFFECT is emitted** (not when confirmed), never cleared within the transaction; a failed, timed-out or missing completion does not clear it. An INTENT whose EFFECT was not emitted does not set it.

### 3.10 Other state

`step_count`, `last_now_us`, `txid`, `next_aid` (starts at 1), `next_rec` (starts at 1), `durable_upto` (highest record id known durable, 0 = none), `journal_broken` and `failed_rec`, `check_passed` and its record id, `phase` of a forward state (`INTENT_WAIT, PRE_HOLD, EFFECT_WAIT, DONE_WAIT`), `awaited_rec` and its deadline, `hold_since_us` (VALIDATE), `promote_hold_since_us` (copied at the promotion decision), `pre_hold_since_us` (precondition hold), `last_hold` key, `t_watch_us`, `cpass_since_us` (WATCH), `offcpu_noted_mask`, `offcpu_mask`, `seq_pre` (mode sequence at the switch), `containment_unavailable`, terminal record id and emission time, `report_done`, `report_blocked_noted`, `ignored_events`, `ignored_notes`, `ignored_suppressed`, the commit and rollback reason fields.

### 3.11 World snapshot (for invariants, §13)

`core_state before, after`, the step's `event` and `now`, the step `output`, and an optional **observed world**: `proxy_closed`, `authoritative[PREV], authoritative[CAND]`, `old_backend_open_connections`, `drain_elapsed_us`, `drain_limit_us` (plan §6.5), `candidate_running`; for a recovery step (§12.8 RV) the recovery input `recovery`. Observed values come from adapters or the simulator, never from the core.

## 4. Events

Every event is delivered with `now_us`. Additions to the event list of the prompt are marked **(added)** with the reason.

| Event | Fields | Notes |
|---|---|---|
| `INIT` (pseudo-event, `core_init`) | `txid`, `nfn`, profiles, config | creates IDLE; protected functions are subscribed with `t_sub = now` (plan §4A.8 "the supervisor's start", Q-3) |
| `RECOVER` (pseudo-event, `core_recover`) **(added**: Q-39 DR-C1 (a), 2026-12-06**)** | the recovery input `core_recovery_in_t` (§12.8 RV-1) | the first step after `core_init` at supervisor recovery; rules RV-1 … RV-10 (§12.8) |
| `START` | the manifest (§3.3) | command |
| `CHECK` | `target_ok, version_ok, digest_ok` (0/1), `mode, mode_seq, ts_us` | the adapter compares target, running version and SHA-256 against the manifest and reads the mode (plan §6.3 CHECK); the core decides |
| `CMP` (completion) | `txid, aid, kind, out, backend, running, mode, mode_seq` | one completion per issued effect; `imported`, `staged`, `started` of the prompt are `CMP` of kind import / stage / start; field use per kind in §5.3 |
| `JD` journal_durable | `rec` | the record `rec` **and every lower record id** are durable (append-only journal, prefix semantics, Q-31) |
| `JF` journal_failed | `rec` | record `rec` could not be made durable |
| `SMP` (sample) | `sig, fn, ts_us, a, b, c` | `candidate_ready`: `a` ∈ {1 READY, 2 NOT_READY, 3 PROBE_TIMEOUT}; `candidate_alive`: `a` ∈ {1 RUNNING, 2 NOT_RUNNING, 3 UNAVAILABLE}; `candidate_priority`: `a` ∈ {1 OBSERVED, 3 UNAVAILABLE}, `b` = highest observed candidate thread priority; `route_confirmed`: `a` ∈ {1 OBSERVED, 3 UNAVAILABLE}, `b` = observed authoritative backend; `fn` (function window, plan §4A.1): `fn` = function id, `a` = samples, `b` = late, `c` = warnings. Unused fields are 0. |
| `MODE` | `mode, mode_seq, ts_us` | vehicle-mode sample (plan §992) |
| `TICK` | — | evaluation instant (the supervisor ticks every 5 ms, plan §4A.8) |
| `CUNAV` | — | containment reported unavailable (plan §4A.7: step (1) is skipped) |

## 5. Actions (the output of one step)

### 5.1 Output structure

`output = { trans[0..TRANS_MAX), act[0..act_cap) }`, `TRANS_MAX = 4`: the ordered state changes `(from, to)` of the step and the ordered actions. Three action classes:

- `J`: a journal record: `rec` (assigned by the core from `next_rec`, strictly increasing in output order), `txid`, `type ∈ {INTENT, DONE, DECISION, HOLD, NOTE}` (plan §7.1) and the payload of §5.2.
- `EFF`: an effect request: `kind`, `txid`, `aid`, `deadline_us`, `arg` (`route_switch`: the mode sequence the core read before the switch; otherwise 0).
- `REPORT`: an external report of a decision: `txid`, `what ∈ {rejected, rolled_back, attention, committed, promotion_successful}`, `rec` = the journal record it reports.

### 5.2 Journal record payloads (field order is the trace order, §14)

| type / name | fields |
|---|---|
| `INTENT` | `name=<forward kind> aid` |
| `DONE` | `name=<kind> aid result=<ok|failed|timeout|unavailable> cause=<-|error|mismatch|candidate_crash|timeout>` |
| `DECISION update_request` | `update from to` |
| `DECISION check_passed` | `mode seq` (the mode the decision used) |
| `DECISION reject` | `reason ignored suppressed` (the REJECTED terminal record) |
| `DECISION promote` | `hold_us`, then for each function id `i` ascending `f<i>=<late>/<warn>/<samples>` of its last fresh window |
| `DECISION rollback` | `reason what fn m1 m2 m3 contain route stop` (initial rollback statuses, §8) |
| `DECISION commit` | `pass_us offcpu ignored suppressed` (the COMMITTED terminal record; `offcpu` = mask of off-CPU functions noted during WATCH) |
| `DECISION terminal` | `outcome=<ROLLED_BACK|ATTENTION> contain route stop shortfall left ignored suppressed` |
| `HOLD` | `name=<precondition|precondition_changed|unknown|route_switch_failed> what fn reason` |
| `NOTE` | `name ref` |

### 5.3 Effect actions and how their completions are judged (rev 3 R3: observed state, not acknowledgement)

| kind | emitted | deadline (`now +`) | completion → result |
|---|---|---|---|
| `import` | IMPORT | `import_timeout_ms` | `out=1` ok; `out=2` failed/error |
| `stage` | STAGE | `stage_timeout_ms` | `out=1` ok; `out=2` failed/error |
| `start` | START | `start_timeout_ms` | `out=1, running=1` ok; `out=1, running=0` failed/candidate_crash (plan F-03); `out=2` failed/error |
| `route_switch` | PROMOTE | `route_switch_timeout_ms` | `out=1, backend=CAND` ok (then the mode recheck, §6 T-34/T-36, uses the completion's `mode, mode_seq` as the post-switch re-read); `out=1, backend≠CAND` failed/mismatch; `out=2` failed/error |
| `remove_previous` | COMMITTED | `remove_timeout_ms` | `out=1` ok; `out=2` failed/error |
| `contain` | ROLLBACK | `contain_timeout_ms` | `out=1` done (every candidate thread observed at priority 1); `out=3` unavailable (ability or identity check unavailable, plan §7.2); `out=4` failed/mismatch (a thread observed above 1); `out=2` failed/error |
| `route_restore` | ROLLBACK | `route_restore_timeout_ms` | `out=1, backend=PREV` restored; `out=1, backend≠PREV` failed/mismatch; `out=2` failed/error |
| `stop_graceful` | ROLLBACK | `stop_grace_ms` | `out=1, running=0` graceful_done; `out=1, running=1` failed/mismatch; `out=2` failed/error |
| `stop_forced` | ROLLBACK | `stop_forced_timeout_ms` | `out=1, running=0` done; `out=1, running=1` failed/mismatch; `out=2` failed/error |

Any other `out` value is **invalid**: the completion is ignored with `NOTE invalid_completion` (§12.4) and the action stays outstanding. Likewise, for `start`, `stop_graceful` and `stop_forced` with `out=1`, a `running` value other than 0 or 1 is invalid (the action stays outstanding and its deadline resolves it). In a `CHECK` event a check result is ok only if it equals 1; any other value is a failed check (fail closed).

**Route-operation ordering contract (rev 3 R4; obligation on the step D proxy adapter, Q-18).** Every route operation (switch and restore) carries its `aid`. The proxy applies route operations in `aid` order and rejects an operation whose `aid` is lower than one it already applied, so a delayed switch can never override a later restore. The core guarantees that a restore is always issued after, and therefore with a higher `aid` than, any switch of the same transaction, and that a switch completion arriving after the rollback began is ignored (abandoned action, §12.3).

## 6. Transition table

Notation: `F` = a forward state with an in-progress forward action (IMPORT, STAGE, START, PROMOTE); `P` = the promote set and `C` = the candidate-relevant set (§10); `st(s)` = the status of signal `s` at `now` (§9.1); `el(s) = now − origin(s)` (§9.2). "→ ROLLBACK(r)" means: perform the rollback entry T-49 with reason `r` in the same step. Actions are listed in emission order (§7.3). Every row is evaluated only in the state named in its From column; tick rows run in the order of §7.

| T-id | From | Guard (event / condition) | Actions in emission order | To | plan_ref |
|---|---|---|---|---|---|
| T-01 | IDLE | `START`, manifest valid (§3.3) | `J DECISION update_request` | CHECK | §6.3 P63-01 "IDLE, `start(manifest)` parses → CHECK; journal update request (update_id, version from → to)" |
| T-02 | IDLE | `START`, manifest invalid | `J NOTE invalid_manifest ref=0` | IDLE | §6.3 P63-01 (the converse "does not parse" has no row; Q-20) |
| T-03 | CHECK (awaiting results) | `CHECK`, all three ok, `U(now)` (§3.6; for an unrestricted manifest: latest mode ∈ `allowed_modes`) | `J DECISION check_passed`, `J INTENT import` | IMPORT (INTENT_WAIT) | §6.3 P63-02 "target matches, running version = requires.running_version, SHA-256 matches, vehicle mode allowed → IMPORT; journal check results" |
| T-04 | CHECK (awaiting results) | `CHECK`, a check fails (first in order target, version, digest) | `J DECISION reject reason=<target_mismatch|running_version_mismatch|digest_mismatch>` | REJECTED | §6.3 P63-03 "any check fails → REJECTED (terminal); nothing staged; reason journaled" |
| T-05 | CHECK (awaiting results) | `CHECK`, all three ok, not `U(now)` | `J HOLD precondition what=- fn=- reason=<mode_not_allowed|mode_unavailable>` (§3.6); `pre_hold_since := now` | CHECK (hold) | §6.3 P63-04 "vehicle mode not allowed → CHECK (wait); HOLD:precondition" |
| T-06 | CHECK (hold) | `TICK`, not T-07, `U(now)` | `J DECISION check_passed`, `J INTENT import` | IMPORT (INTENT_WAIT) | §6.3 P63-04 with P63-02 (wait ends when the mode is allowed) |
| T-07 | CHECK (hold) | `TICK`, `now − pre_hold_since ≥ precondition_timeout_s` | `J DECISION reject reason=precondition_timeout` | REJECTED | §6.3 P63-04 "after `precondition_timeout_s`, REJECTED" |
| T-08 | CHECK (awaiting results) | `TICK`, `now − t_check ≥ check_timeout_ms` (`t_check` = CHECK entry) | `J DECISION reject reason=check_timeout` | REJECTED | §6.3 P63-03 "any check fails" (results never arrive; Q-11) |
| T-09 | CHECK | `JF` accepted (§12.5) | `J DECISION reject reason=journal_failed` | REJECTED | §6.3 P63-03; §7.2 write-ahead (nothing staged) |
| T-10 | F (INTENT_WAIT) | `JD` with `rec ≥ intent rec`, and no precondition hold applies (T-11) | `EFF <kind>`; set the history flag; `route_switch`: `seq_pre := mode_seq`, re-subscribe `route_confirmed` (§9.2) | same (EFFECT_WAIT) | §7.2 forward steps 1–2 "INTENT before the side effect; perform the action" |
| T-11 | START or PROMOTE (INTENT_WAIT) | `JD` covers the INTENT, the stage is in `recheck`, not `U(now)` | `J HOLD precondition_changed what=- fn=- reason=<mode_not_allowed|mode_unavailable>` (§3.6); `pre_hold_since := now` | same (PRE_HOLD) | §6.3 P63-08 "START, VALIDATE→PROMOTE boundary: mode outside → HOLD (previous version keeps serving); HOLD:precondition_changed" |
| T-12 | START or PROMOTE (PRE_HOLD) | `TICK`, not T-13, `U(now)` | `J NOTE precondition_restored ref=0`, `EFF <kind>` (as T-10) | same (EFFECT_WAIT) | §6.3 P63-08 (restored within the timeout) |
| T-13 | START or PROMOTE (PRE_HOLD) | `TICK`, `now − pre_hold_since ≥ precondition_timeout_s` | → ROLLBACK(`precondition_timeout`) | ROLLBACK | §6.3 P63-08 "if not restored within `precondition_timeout_s`, ROLLBACK (candidate stopped, nothing promoted)" |
| T-14 | IMPORT, STAGE, START, PROMOTE (EFFECT_WAIT) | `CMP` processed (§12.3) with result ok (§5.3) (PROMOTE: see T-34/T-36) | `J DONE <kind> result=ok`; awaited := this record | same (DONE_WAIT) | §7.2 forward steps 3–4 "observe the actual effect; DONE(action, result)" |
| T-15 | IMPORT (DONE_WAIT) | `JD` covers the DONE | `J INTENT stage` | STAGE (INTENT_WAIT) | §6.3 P63-05 "IMPORT, imported → STAGE" |
| T-16 | STAGE (DONE_WAIT) | `JD` covers the DONE | `J INTENT start`; subscribe `candidate_alive` (`t_sub = now`). No decision row reads `candidate_alive` in START: this subscription only makes samples delivered in START accepted and recorded (no `not_subscribed` NOTE). A crash or exit during START is detected by the start completion (T-18, §5.3 `running=0` → `candidate_crash`), and START itself is bounded by `start_timeout_ms` (T-19), so a signal that never publishes during START cannot hold START open (Q-42) | START (INTENT_WAIT) | §6.2 state sequence STAGE → START (no §6.3 row; Q-7) |
| T-17 | START (DONE_WAIT) | `JD` covers the DONE | start the **candidate evidence epoch** (Q-42): subscribe the candidate-scoped signals `candidate_ready`, `candidate_alive`, `candidate_priority` (`t_sub = now`, all flags cleared, so a sample taken during START no longer counts, T-81); subscribe `route_confirmed` (`t_sub = now`, unchanged, Q-17); protected functions and the mode are **not** re-subscribed (their evidence is continuous); `hold_since := none` | VALIDATE | §6.3 P63-07 "START, candidate running → VALIDATE; begin evidence collection" |
| T-18 | IMPORT, STAGE, START (EFFECT_WAIT) | `CMP` processed with result failed | `J DONE <kind> result=failed cause=<c>`, → ROLLBACK(`import_failed|stage_failed|start_failed|candidate_crash`) | ROLLBACK | §6.3 P63-06 "IMPORT/STAGE/START failure → ROLLBACK; reason recorded" |
| T-19 | IMPORT, STAGE, START (EFFECT_WAIT) | `TICK`, `now ≥` effect deadline | resolve the action as timeout; `J DONE <kind> result=timeout cause=timeout`, → ROLLBACK(`action_timeout`, `what=<kind>`) | ROLLBACK | §6.3 P63-06 "failure or timeout → ROLLBACK" |
| T-20 | IMPORT, STAGE, START, VALIDATE, PROMOTE, WATCH | `JF` accepted, or `TICK` with `now ≥` awaited-record deadline | → ROLLBACK(`journal_failed` or `journal_timeout`); an outstanding forward effect is abandoned | ROLLBACK | §7.2 write-ahead (INTENT durable before the effect); §8 BI-8 (fail closed); prompt S1 |
| T-21 | VALIDATE | `TICK`, some `s ∈ P` with `st(s) = FAIL` (first in canonical order) | → ROLLBACK(`evidence_fail`) | ROLLBACK | §6.3 P63-11 "VALIDATE, any FAIL → ROLLBACK; reason = failing signal + measured values" |
| T-22 | VALIDATE | `TICK`, a co-located function with `el ≥ unknown_reaction_ms` | → ROLLBACK(`protected_evidence_unknown`) | ROLLBACK | §6.3 P63-13 "co-located protected function: time since its last fresh sample ≥ `unknown_reaction_ms` → ROLLBACK" |
| T-23 | VALIDATE | `TICK`, an off-CPU function with `el ≥ evidence_timeout_s` | → ROLLBACK(`offcpu_protected_unknown`) | ROLLBACK | §6.3 P63-17 "off-CPU protected function's evidence UNKNOWN ≥ `evidence_timeout_s` from its last fresh sample (or `t_sub`) → ROLLBACK" |
| T-24 | VALIDATE | `TICK`, `el(candidate_ready) ≥ readiness_timeout_s` | → ROLLBACK(`readiness_timeout`) | ROLLBACK | §6.3 P63-14 "candidate not ready within `readiness_timeout_s` → ROLLBACK, `readiness_timeout`" |
| T-25 | VALIDATE | `TICK`, `s ∈ {alive, priority, route}` with `el(s) ≥ evidence_timeout_s` | → ROLLBACK(`evidence_unavailable`) | ROLLBACK | §6.3 P63-15 "other non-protected evidence: time since last fresh ≥ `evidence_timeout_s` → ROLLBACK" |
| T-26 | VALIDATE | `TICK`, no rollback, some `s ∈ P` UNKNOWN, and the hold key (first UNKNOWN in canonical order: signal, fn, reason) differs from `last_hold` | `J HOLD unknown what fn reason`; `last_hold := key` | VALIDATE | §6.3 P63-12 "VALIDATE, any UNKNOWN → VALIDATE (hold); promotion blocked; journal HOLD:unknown:<reason>" |
| T-27 | VALIDATE | `TICK`, no rollback, no `s ∈ P` UNKNOWN, `last_hold` set | `J NOTE hold_cleared ref=0`; `last_hold := none` | VALIDATE | §6.3 P63-12 (end of the hold) |
| T-28 | VALIDATE | `TICK`, no rollback, all `s ∈ P` PASS, `hold_since = none` | `hold_since := now` | VALIDATE | §6.3 P63-16 "PASS continuously for `hold_down`"; §8 hold-down |
| T-29 | VALIDATE | any event: before or after processing, some `s ∈ P` not PASS at `now` | `hold_since := none` | VALIDATE | §6.3 P63-16 "continuously"; §8 |
| T-30 | VALIDATE | `TICK`, no rollback, all `s ∈ P` PASS, `now − hold_since ≥ hold_down_s`, (PROMOTE ∉ `recheck` or `U(now)`) | if a precondition hold was active: `J NOTE precondition_restored`; `J DECISION promote`, `J INTENT route_switch` | PROMOTE (INTENT_WAIT) | §6.3 P63-16 "candidate-relevant set and all protected functions PASS continuously for `hold_down` → PROMOTE; journal DECISION promote with numbers" |
| T-31 | VALIDATE | as T-30 but PROMOTE ∈ `recheck`, not `U(now)`, no precondition hold active | `J HOLD precondition_changed what=- fn=- reason=<mode_not_allowed|mode_unavailable>` (§3.6); `pre_hold_since := now` | VALIDATE | §6.3 P63-08 (VALIDATE→PROMOTE boundary) |
| T-32 | VALIDATE | `TICK`, precondition hold active, `U(now)`, promote condition (T-30) not met (with `hold_since` as T-28 would set it on this tick, Q-52) | `J NOTE precondition_restored ref=0`; hold cleared | VALIDATE | §6.3 P63-08 (restored) |
| T-33 | VALIDATE | `TICK`, precondition hold active, `now − pre_hold_since ≥ precondition_timeout_s` | → ROLLBACK(`precondition_timeout`) | ROLLBACK | §6.3 P63-08 "if not restored within `precondition_timeout_s`, ROLLBACK" |
| T-34 | PROMOTE (EFFECT_WAIT) | `CMP route_switch` ok, and not T-36 | `J DONE route_switch result=ok`; awaited := this record | PROMOTE (DONE_WAIT) | §6.3 P63-09 "the switch is performed; the mode is re-read right after"; P63-18 "route confirmed" |
| T-35 | PROMOTE (DONE_WAIT) | `JD` covers the DONE | `REPORT promotion_successful rec=<DONE>`; `t_watch := now`, `cpass_since := none` | WATCH | §6.3 P63-18 "PROMOTE, route confirmed → WATCH; journal DONE route; only now is promotion successful" |
| T-36 | PROMOTE (EFFECT_WAIT) | `CMP route_switch` ok, completion `mode_seq ≠ seq_pre` and completion `mode ∉ allowed_modes` (a mode value other than 1 or 2 is not in `allowed_modes`: fail closed, D7; such a value does not update the mode record, §9.3) | `J DONE route_switch result=ok`, → ROLLBACK(`mode_changed_at_switch`) (route restore emitted: the switch was attempted) | ROLLBACK | §6.3 P63-09 "if the sequence counter changed and the new mode is not allowed, the route is switched straight back to last-known-good and the transaction rolls back" |
| T-37 | PROMOTE (EFFECT_WAIT) | `CMP route_switch` failed (error or mismatch) | `J DONE route_switch result=failed cause=<c>`, `J HOLD route_switch_failed what=- fn=- reason=<c>`, → ROLLBACK(`route_switch_failed`) | ROLLBACK | §6.3 P63-19 "route switch fails → HOLD then ROLLBACK; do not journal promotion as successful" |
| T-38 | PROMOTE (EFFECT_WAIT) | `TICK`, `now ≥` switch deadline | resolve as timeout; `J DONE route_switch result=timeout cause=timeout`, `J HOLD route_switch_failed what=- fn=- reason=timeout`, → ROLLBACK(`action_timeout`, `what=route_switch`) | ROLLBACK | §6.3 P63-19; P63-06 (timeout) |
| T-39 | PROMOTE (any phase) | `TICK`, a VALIDATE rollback cause T-21…T-25 or T-69 holds (each as that row applies under the `policy_mode`, T-77) | → ROLLBACK(same reason) | ROLLBACK | §6.3 P63-11, P63-13, P63-14, P63-15, P63-17 applied in PROMOTE (no PROMOTE evidence row; Q-8) |
| T-40 | PROMOTE (DONE_WAIT) | `TICK`, latest mode ∉ `allowed_modes` | → ROLLBACK(`mode_left_allowed`) | ROLLBACK | §6.3 P63-10 (the candidate is already serving; Q-8) |
| T-41 | WATCH | `TICK`, some `s ∈ C` with `st(s) = FAIL` | → ROLLBACK(`evidence_fail`) | ROLLBACK | §6.3 P63-20 "WATCH, FAIL → ROLLBACK; restore retained previous version" |
| T-42 | WATCH | `TICK`, a co-located function with `el ≥ unknown_reaction_ms` | → ROLLBACK(`protected_evidence_unknown`) | ROLLBACK | §6.3 P63-20 "or co-located protected evidence past `unknown_reaction_ms`"; P63-13 |
| T-43 | WATCH | `TICK`, latest mode ∉ `allowed_modes` | → ROLLBACK(`mode_left_allowed`) | ROLLBACK | §6.3 P63-10 "WATCH, vehicle mode leaves the allowed set (sampled every evidence cycle) → ROLLBACK" |
| T-44 | WATCH | `TICK`, `s ∈ {ready, alive, priority, route}` with `el(s) ≥ watch_evidence_timeout_s` | → ROLLBACK(`watch_evidence_unavailable`) | ROLLBACK | §6.3 P63-21 "other non-protected evidence: time since last fresh ≥ `watch_evidence_timeout_s` → ROLLBACK" |
| T-45 | WATCH | `TICK`, no rollback, an off-CPU function `f` not PASS and bit `f` not in `offcpu_noted_mask` | `J NOTE offcpu_not_pass ref=f`; set bit `f` in `offcpu_noted_mask` and `offcpu_mask`; the bit of a function that is PASS again is cleared from `offcpu_noted_mask` | WATCH | §4A.8 "WATCH: not part of the candidate-relevant set; journal NOTE and Cockpit warning only, commit is not blocked"; P63-22 "off-CPU NOTEs listed in the commit record" |
| T-46 | WATCH | `TICK`, no rollback, all `s ∈ C` PASS, `cpass_since ≠ none`, `now − cpass_since ≥ rollback_window_s`, `now − t_watch ≥ rollback_window_s` | `J DECISION commit`, `J INTENT remove_previous` | COMMITTED | §6.3 P63-22 "window elapsed with the candidate-relevant set PASS → COMMITTED; previous version may now be removed; off-CPU NOTEs listed in the commit record" |
| T-47 | COMMITTED | `JD` covers the remove INTENT (the commit record is covered too, prefix) | `EFF remove_previous` | COMMITTED | §7.2 forward "removing the previous version at COMMITTED"; §8 BI-4 |
| T-48 | COMMITTED | `CMP remove_previous` processed, or `TICK ≥` its deadline | `J DONE remove_previous result=<…>`; if not ok: `J NOTE remove_previous_failed ref=<aid>` | COMMITTED | §7.2 forward step 4 (post-commit cleanup; Q-19) |
| T-49 | IMPORT…WATCH (via → ROLLBACK) | rollback entry with reason `r` | abandon an outstanding forward effect; `J DECISION rollback`, then in this order and only if applicable (§8.1): `EFF contain`, `EFF route_restore`, `EFF stop_graceful`; if nothing is applicable: T-55 in the same step | ROLLBACK | §6.4 "two observable operations"; §4A.7 rollback order (1) contain (2) restore (3) stop; §7.2 act-first; rev 3 R2 |
| T-50 | ROLLBACK | `CMP contain` processed, or `TICK ≥` its deadline | `J DONE contain result=<ok|unavailable|failed|timeout>` | ROLLBACK | §4A.7 "each step is journaled separately"; rev 3 R3 |
| T-51 | ROLLBACK | `CMP route_restore` processed, or `TICK ≥` its deadline | `J DONE route_restore result=<ok|failed|timeout> cause` | ROLLBACK | §6.4 "separate journaled actions with separate confirmation"; rev 3 R3 |
| T-52 | ROLLBACK | `CMP stop_graceful` with `running=0` | `J DONE stop_graceful result=ok`; stop := graceful_done | ROLLBACK | §6.4 "graceful, then forced" |
| T-53 | ROLLBACK | `CMP stop_graceful` failed (error or mismatch), or `TICK ≥` its deadline | `J DONE stop_graceful result=<failed|timeout> cause`, `EFF stop_forced`; stop := forced_pending | ROLLBACK | §6.4 "bounded escalation (graceful, then forced)"; §7.2 `D_stop` |
| T-54 | ROLLBACK | `CMP stop_forced` processed, or `TICK ≥` its deadline | `J DONE stop_forced result=<ok|failed|timeout> cause`; stop := done / failed / timeout | ROLLBACK | §6.4; §7.2 escalation; F-13 |
| T-55 | ROLLBACK | every applicable item resolved, route ∈ {restored, not_needed}, stop ∈ {graceful_done, done, not_needed} | if contain ∈ {unavailable, failed, timeout}: `J NOTE containment_not_effective ref=0`; `J DECISION terminal outcome=ROLLED_BACK` | ROLLED_BACK | §6.3 P63-23 "ROLLBACK, previous routed + candidate stopped (graceful → forced, bounded) → ROLLED_BACK" |
| T-56 | ROLLBACK | every applicable item resolved, otherwise | as T-55 with `outcome=ATTENTION` and the shortfall | ATTENTION | §6.3 P63-24 "ROLLBACK, cannot restore → ATTENTION; fail closed" |
| T-57 | REJECTED, ROLLED_BACK, ATTENTION, COMMITTED | `durable_upto ≥` terminal record, not yet reported, journal not broken | `REPORT <rejected|rolled_back|attention|committed>` | same | §7.2 "every terminal decision has a durable record before it is shown"; §8 BI-6; prompt S4 |
| T-58 | REJECTED, ROLLED_BACK, ATTENTION, COMMITTED | `TICK`, not reported, `now − terminal emission ≥ journal_timeout_ms`, not yet noted | `J NOTE report_blocked ref=<terminal rec>` | same | prompt S4; §8 BI-6 (never report an undurable decision) |
| T-59 | any | `now < last_now` or `now > NOW_MAX_US` | ignored-event `J NOTE out_of_order_time|now_out_of_range` | same | prompt S3; §7.1 (monotonic clock within one boot) |
| T-60 | any | `SMP`/`MODE` stale, future, invalid or not subscribed (§9.3) | ignored-event `J NOTE stale_sample|future_timestamp|invalid_sample|not_subscribed|mode_stale` | same | prompt S3; §4A.8 (last fresh never moves backwards) |
| T-61 | any | `CMP` not processed (§12.3 classification) | ignored-event `J NOTE <class>` | same | prompt S1 completion table; §7.2 helper generations ("an older generation is discarded") |
| T-62 | any | `JD`/`JF` duplicate, unknown or conflicting (§12.5) | ignored-event `J NOTE duplicate_durable|unknown_record|conflicting_journal` | same | prompt S1; §7.1 append-only |
| T-63 | any | `START` outside IDLE, `CHECK` outside CHECK-awaiting, a repeated `CUNAV`, `CUNAV` in a terminal state, an event in a state that does not use it (`TICK` is used in every state and is never ignored) | ignored-event `J NOTE`: `START` outside IDLE `busy`; a repeated `CUNAV` `duplicate_event`; otherwise `unexpected_event`, the terminal case first (Q-54) | same | prompt S1 (every ignored event gives a bounded NOTE) |
| T-64 | any non-terminal | first `CUNAV` | `J NOTE containment_unavailable ref=0`; `containment_unavailable := 1` | same | §4A.7 "if containment is not available, step (1) is skipped"; rev 3 R2 |
| T-65 | ROLLBACK or terminal | `JF` accepted | `J NOTE journal_failed ref=<rec>`; `journal_broken := 1` (no state change; act-first rollback continues) | same | §7.2 act-first; prompt S4 |
| T-66 | any | the step would exceed `act_cap`, `TRANS_MAX` or `ACTION_MAX` | none: the step returns `E_CAPACITY` and the state is unchanged | same | prompt S3/S6 ("exceeding it fails closed") |
| T-67 | any | an event whose `type` is outside `1 … 9` (§4: `START` … `CUNAV`) | ignored-event `J NOTE unexpected_event ref=0` (§12.4); the `EV` line prints `EV n now <type>` (§14.1) | same | decision D7 (Prompt 19 §2): B1 behaviour without a SPEC row, now specified |
| T-68 | any | a NULL pointer argument to a public function (§12.8) | `core_init`, `core_step`: return `E_ARG`, write nothing, change nothing (the step is not counted); the other functions as listed in §12.8 | same | decision D7 |
| T-69 | VALIDATE (PROMOTE through T-39) | `TICK`, restricted manifest (§3.6), `now − mode_ts ≥ evidence_timeout_s` | → ROLLBACK(`mode_unavailable`), `what=vehicle_mode` | ROLLBACK | decision D8(2): in VALIDATE a stale mode is UNKNOWN evidence, so the `evidence_timeout_s` rollback applies |
| T-70 | WATCH | `TICK`, restricted manifest, `now − mode_ts ≥ watch_evidence_timeout_s` | → ROLLBACK(`mode_unavailable`), `what=vehicle_mode` | ROLLBACK | decision D8(2): in WATCH `watch_evidence_timeout_s` applies, reason `mode_unavailable` |
| T-71 | VALIDATE | `TICK`, no rollback, restricted manifest, the mode stale (the `vehicle_mode` member of P is UNKNOWN, §10), the hold key differs from `last_hold` | `J HOLD unknown what=vehicle_mode fn=- reason=mode_unavailable` (this is T-26 for the `vehicle_mode` member; it is last in canonical order); `hold_since := none` (T-29) | VALIDATE | decision D8(2) (UNKNOWN evidence blocks promotion, plan §6.3 P63-12) |
| T-72 | WATCH | any event, restricted manifest, the mode stale | `cpass_since := none` (T-29 for C; the `vehicle_mode` member of C is UNKNOWN) | WATCH | decision D8(2) |
| T-73 | CHECK, START or PROMOTE at a precondition (T-05, T-11, T-31) | restricted manifest, the mode value allowed but stale | as T-05 / T-11 / T-31 with `reason=mode_unavailable` (the hold is then subject to the precondition timeout, T-07 / T-13 / T-33) | as those rows | decision D8(1): a stale mode counts as not allowed |
| T-74 | CHECK … WATCH | unrestricted manifest (`allowed_modes = 6`) | the mode age is never consulted: no T-69 … T-73; `U(now)` = mode known and value allowed | as without D8 | decision D8(3) |
| T-75 | INIT | `policy_mode ∉ {0, 1}` or `mode_max_age_ms` outside `1 … 1000000000` | `core_init` returns `E_CONFIG` (state not created) | — | decisions D8, D9 (§3.4) |
| T-76 | IDLE | `START`, restricted manifest with `mode_max_age_ms ≥ evidence_timeout_s × 1000` or `≥ watch_evidence_timeout_s × 1000` | as T-02 (`NOTE invalid_manifest`) | IDLE | decision D8 with plan §4A.8 (every UNKNOWN reaches its timer; §3.3) |
| T-77 | VALIDATE, PROMOTE | `policy_mode = readiness_only` | the promote set is `P_R` (§10): the protected functions and `candidate_priority` are not consulted, so T-22, T-23 and the function and priority cases of T-21, T-25, T-26, T-28 … T-30, T-39 do not apply; T-30 promotes when `P_R` is all PASS for `hold_down_s` | as T-30 | decision D9 ("readiness-only promotes"; plan §10.4, §15 scenario 10) |
| T-78 | WATCH | `policy_mode = readiness_only` | the candidate-relevant set is `C_R` (§10): T-42 and T-45 do not apply, nor the function and priority cases of T-41, T-44, T-46 | as T-46 | decision D9 |
| T-79 | IMPORT … WATCH | `policy_mode = readiness_only`, a rule that applies in both policies: T-18 (incl. `candidate_crash`), T-19, T-20, T-24, the `candidate_ready`, `candidate_alive` and `route_confirmed` cases of T-21, T-25, T-41, T-44, the mode rules T-11 … T-13, T-31 … T-33, T-36, T-40, T-43, T-69 … T-73, and the rollback rows T-49 … T-56 | exactly as under `full` | as those rows | decision D9 ("still apply in both policies") |
| T-80 | INIT (trace) | `policy_mode = readiness_only` | the trace `INIT` line ends with ` policy=readiness_only`; under `full` it is unchanged (no `policy` token), so every B1 golden trace stays byte-identical (§14.1, Q-33) | — | decision D9 (self-describing trace) |
| T-81 | VALIDATE, PROMOTE, WATCH | `SMP` of a candidate-scoped signal (`candidate_ready`, `candidate_alive`, `candidate_priority`) with no fresh sample in the current epoch and `ts < t_sub` (taken before the epoch began, even if delivered after VALIDATE entry) | ignored `stale_sample` by the §9.3 rule (`stale_seen := 1`; an ignored-event NOTE, §12.4): it is neither PASS nor FAIL and restarts no timer; a sample with `ts = t_sub` counts | unchanged | §6.3 P63-07 "begin evidence collection" at VALIDATE entry; Q-42 (decided: epoch with timestamp guard) |

## 7. Evaluation order and tie-breaks (binding)

### 7.1 One step

1. **Time check (T-59):** if `now > NOW_MAX_US` → `now_out_of_range`; else if `now < last_now` → `out_of_order_time`. Either way the step ends (only the NOTE, counters and `step_count` change). Otherwise `last_now := now`. Equal `now` is allowed.
2. **VALIDATE / WATCH pre-check (T-29):** in VALIDATE, if some `s ∈ P` is not PASS at `now`, `hold_since := none`; in WATCH, the same for `C` and `cpass_since`.
3. **Dispatch** the event to its handler (§7.2 for TICK, §6 rows for the others).
4. **Post-check (T-29):** repeat step 2 if the state is still VALIDATE / WATCH.
5. **Emit:** assemble the output in the order of §7.3, assign record ids, check capacity (T-66), commit.

### 7.2 TICK handler order (rollback before promote or commit, BI-8)

In every state, in this order; the first row that changes the state to ROLLBACK, REJECTED or a terminal state ends the evaluation of later rows except the terminal check:

1. awaited journal record deadline (T-20 `journal_timeout`);
2. effect deadlines: forward (T-19, T-38), COMMITTED remove (T-48), rollback items (T-50, T-51, T-53, T-54), in ascending `aid`;
3. state rules:
   - CHECK: T-08, then T-07, then T-06 (the timeout wins over a restored mode at the same instant);
   - START in PRE_HOLD: T-13, then T-12;
   - VALIDATE: the rollback causes in the priority order of §7.4 (T-21 … T-25, T-69, T-33), then T-32, T-26/T-27 (with T-71), T-28, T-30/T-31;
   - PROMOTE: every rollback cause that applies in its phase (T-39's VALIDATE causes; T-13 in PRE_HOLD; T-40 in DONE_WAIT) in the one priority order of §7.4; then, in PRE_HOLD only, T-12 (a rollback cause always wins over emitting the switch, BI-8);
   - WATCH: T-41, T-42, T-43, T-44, T-70 (priority order), then T-45, then: if all `s ∈ C` are PASS and `cpass_since = none`, `cpass_since := now` (the WATCH counterpart of T-28, §10), then T-46;
4. ROLLBACK: the terminal check T-55/T-56 (also run after every processed rollback completion);
5. terminal states: T-58.

### 7.3 Action emission order within one step (prompt S3)

1. journal records produced by transitions (INTENT, DONE, DECISION, HOLD, informational NOTE), in the order the transitions produced them;
2. effect actions in the fixed class order `import, stage, start, route_switch, remove_previous, contain, route_restore, stop_graceful, stop_forced`;
3. the ignored-event NOTE (at most one per step, §12.4);
4. REPORT actions.

Record ids are assigned in output order. State changes are listed in the order they happened.

### 7.4 Rollback-cause priority `[ASSUMPTION]` (Q-25)

When several causes hold at the same instant, the DECISION records the first of: `journal_failed`, `journal_timeout`, `action_timeout`, `evidence_fail`, `protected_evidence_unknown`, `mode_left_allowed`, `offcpu_protected_unknown`, `readiness_timeout`, `evidence_unavailable`, `watch_evidence_unavailable`, `mode_unavailable` (D8, Q-34), `precondition_timeout`. Within one cause, the first signal in canonical order (§3.1) and, for functions, the lowest function id. Under `policy_mode = readiness_only` a cause that T-77 / T-78 exclude never holds.

### 7.5 Canonical delivery order for events with the same `now` (prompt S3; Q-15)

Binding for the simulator, the explorer and the reference model (production adapters deliver in arrival order, and the trace records that order, so replay is exact):

1. `JD` and `JF` by `rec` ascending (`JD` before `JF` for the same `rec`);
2. `CMP` by `aid` ascending;
3. `CHECK` **(added: a result like a completion, absorbed before the tick)**;
4. `CUNAV` **(added: a capability report, absorbed before any rollback decision of the tick)**;
5. `SMP` by signal id ascending, then function id ascending;
6. `MODE` by `mode_seq` ascending;
7. `TICK`;
8. `START`.

Rationale: the samples and completions of an instant are absorbed before the tick evaluates the timers, so a timer never fires against evidence that already arrived at that instant; the command comes last so that a new transaction never observes a half-processed instant.

## 8. Rollback (S2 as corrected by rev 3 R1–R5)

### 8.1 Entry (T-49)

Entered from IMPORT, STAGE, START, VALIDATE, PROMOTE (before or after the switch) or WATCH, and from IDLE by the recovery entry with reason `recovery` (§12.8 RV-4, history flags from the journal's INTENTs; a recovery in progress resumes its rollback without a new DECISION, §12.8 RV-10); CHECK never rolls back (it rejects, T-04, T-07, T-08, T-09). In the entering step, without waiting for any journal durability (plan §7.2 act-first):

1. any outstanding forward effect is **abandoned** (its late completion is obsolete, §12.3); an awaited forward record is no longer awaited;
2. statuses are set from the history flags (§3.9), evaluated once:
   - **contain** = `pending` (emit `EFF contain`) iff `start_attempted` and not `containment_unavailable`; `unavailable` if `start_attempted` and `containment_unavailable` (not emitted; recorded); otherwise `not_needed`;
   - **route** = `pending` (emit `EFF route_restore`) iff `route_switch_attempted`, **even if** the switch completion never arrived, arrived late or reported failure; otherwise `not_needed`;
   - **stop** = `pending` (emit `EFF stop_graceful`) iff `start_attempted`, whether or not START was confirmed; otherwise `not_needed`;
3. output: `J DECISION rollback` (the reason, its measured values and the three initial statuses) first, then the applicable effects in the order contain, route_restore, stop_graceful. Not-applicable operations are not emitted and appear in the DECISION as `not_needed`;
4. if no item is `pending`, the terminal check (T-55/T-56) runs in the same step.

ROLLBACK restarts the existing previous container object; it never removes or re-creates it (Q-50, decided 2026-12-06): the core emits no `import`, `stage`, `start` or `remove_previous` in ROLLBACK, and starting the existing previous object when it is found not running is the adapter's part of `route_restore` (step D requirement, `docs/SPEC_QUESTIONS.md` Q-55).

What each rollback restores, by entry state:

| Entered from | history | contain | route | stop | left behind (terminal record `left`) |
|---|---|---|---|---|---|
| IMPORT before the effect | none | not_needed | not_needed | not_needed | - |
| IMPORT after the effect | import | not_needed | not_needed | not_needed | `image` |
| STAGE after the effect | import, stage | not_needed | not_needed | not_needed | `image,container` |
| START before the effect (incl. PRE_HOLD) | import, stage | not_needed | not_needed | not_needed | `image,container` |
| START after the effect (confirmed or not) | + start | pending / unavailable | not_needed | pending | `image,container` |
| VALIDATE | + start | pending / unavailable | not_needed | pending | `image,container` |
| PROMOTE before the switch effect | + start | pending / unavailable | not_needed | pending | `image,container` |
| PROMOTE after the switch effect (any completion state) | + route switch | pending / unavailable | pending | pending | `image,container` |
| WATCH | + route switch | pending / unavailable | pending | pending | `image,container` |

Whether the rollback must remove the imported image or the created container is not specified by the plan (Q-13); the core issues no cleanup action and reports what is left behind.

### 8.2 Progress (T-50 … T-54)

| Item | event | new status |
|---|---|---|
| contain | `CMP out=1` / `out=3` / `out=2` or `out=4` / `TICK ≥ deadline` | `done` / `unavailable` / `failed` (cause error / mismatch) / `timeout` |
| route | `CMP out=1, backend=PREV` / `out=1, backend≠PREV` / `out=2` / `TICK ≥ deadline` | `restored` / `failed` (mismatch) / `failed` (error) / `timeout` |
| stop (graceful) | `CMP running=0` | `graceful_done` |
| stop (graceful) | `CMP out=1, running=1` / `out=2` / `TICK ≥ deadline` | graceful resolved failed / failed / timeout; then exactly **one** `EFF stop_forced`; stop := `forced_pending` |
| stop (forced) | `CMP running=0` / `out=1, running=1` / `out=2` / `TICK ≥ deadline` | `done` / `failed` (mismatch) / `failed` (error) / `timeout` |

The core never retries a route restore (the plan does not require it, Q-12) and never issues a second forced stop. Duplicate or conflicting confirmations follow §12.3 (the first resolution stands).

### 8.3 Terminal decision (rev 3 R5)

The core does **not** leave ROLLBACK until every applicable item (contain, route, stop including its single forced escalation) is resolved: success, failure, unavailable or timeout. Every item has a deadline, so this is bounded. Waiting for the last item delays only the terminal state and its report; safety actions are never delayed or gated by it. Then:

- **ROLLED_BACK** iff route ∈ {`restored`, `not_needed`} and stop ∈ {`graceful_done`, `done`, `not_needed`};
- otherwise **ATTENTION** with the per-item statuses and the exact shortfall: `route_not_restored:<error|mismatch|timeout>` if route is `failed` or `timeout`, then `candidate_not_stopped:<error|mismatch|timeout>` if stop is `failed` or `timeout` (comma-separated, this order).
- **Observation basis (Q-44, Q-46 decided).** The shortfall states what the core established from completions, not an equality with the world. A route or stop item is **CONFIRMED** when an `out=1` completion observed its state (§5.3: `restored`, `graceful_done` / `done`, or a `mismatch` cause, which observed the leftover). An item resolved as `timeout` (no completion by the deadline) or `failed` with cause `error` (an `out=2` completion, which carries no observation; its `backend` / `running` fields are not read) is **UNCONFIRMED**: the core does not know whether the operation took effect. A completion arriving after the item's timeout DONE or after the terminal record is late and discarded (§12.3 rows 4, 6, unchanged): it changes neither the record nor the outcome. BI-11 (§13) judges the shortfall on this basis. No row of this section or of Appendix A changes.
- Containment `unavailable`, `failed` or `timeout` does **not** prevent ROLLED_BACK; it is recorded in the terminal record and as `NOTE containment_not_effective` (plan §4A.7: the containment bound is then measured, not guaranteed).

Explicit cases: containment unavailable → contain `unavailable`, outcome by route and stop; containment done but route failed → ATTENTION `route_not_restored:<cause>`; route restored but stop failed → ATTENTION `candidate_not_stopped:<cause>`; route failed but stop done → ATTENTION `route_not_restored:<cause>`; a confirmation timeout → that item `timeout`; a duplicate confirmation → ignored NOTE, first resolution stands.

The complete outcome table (one test per row, rev 3 R5) is Appendix A. "done" in the stop column stands for `graceful_done` or `done`. Reachability follows from §8.1: contain `not_needed` ⇔ no start attempted ⇔ stop `not_needed`; a switched route implies a started candidate.

## 9. Evidence: freshness, status and the UNKNOWN timers (plan §4A.8, §6.1)

### 9.1 Status of a signal at `now`

A **fresh** sample is one with value PASS or FAIL whose timestamp is newer than the last fresh sample (or, if none, not older than `t_sub`), and whose age `now − ts < max_age` (Q-1: at `age = max_age` a sample is stale, so PASS always means `age < max_age`, which also satisfies BI-2's `age ≤ max_age`). UNKNOWN-valued samples (`PROBE_TIMEOUT`, `NOT_READY`, `UNAVAILABLE`, an incomplete window) are **never fresh** (Q-4): they cannot restart a timer, so every UNKNOWN reaches its outcome.

Status, first rule that applies:

1. `unk_obs` (a newer UNKNOWN-valued observation after the last fresh sample) → UNKNOWN, `unk_reason`;
2. `has_fresh` and `now − last_fresh < max_age` → `value` (PASS or FAIL);
3. `has_fresh` → UNKNOWN, `stale_sample` if `stale_seen`, else `missing_heartbeat`;
4. never fresh, `now − t_sub < max_age` → UNKNOWN, `awaiting_first_sample`;
5. never fresh → UNKNOWN, `stale_sample` if `stale_seen`, else `never_published`.

`max_age`: functions `max_age_ms`; `candidate_ready` `cfg.ready_max_age_ms`; alive, priority, route `OTHER_MAX_AGE_MS`.

### 9.2 Timer origin and subscription

`origin = last_fresh` if `has_fresh`, else `t_sub`; `el = now − origin` (plan §4A.8 "clock origin"). Subscriptions (`t_sub := now` of the step, all flags cleared): protected functions at `core_init` (plan: "the supervisor's start"); `candidate_alive` at START entry (T-16, plan example); the **candidate evidence epoch** at VALIDATE entry (T-17, Q-42): the candidate-scoped signals `candidate_ready`, `candidate_alive`, `candidate_priority` are (re-)subscribed there, with `route_confirmed`; protected functions and the mode are never re-subscribed; `route_confirmed` again when the switch effect is emitted (T-10, PROMOTE), because its expected backend changes (Q-17). At ROLLBACK entry and in terminal states no signal is evaluated and samples are ignored without a NOTE.

**Candidate evidence epoch (Q-42).** From VALIDATE entry on, a candidate-scoped sample counts only if its `ts ≥ t_sub` of the epoch (the §9.3 stale rule with flags cleared at T-17; T-81). Until the first counted sample the timer origin is the epoch's `t_sub` (the VALIDATE entry time), so the plan §9.2 F-21 window for a candidate-scoped signal in VALIDATE is measured from the VALIDATE entry: UNKNOWN reason `awaiting_first_sample` while `el < max_age`, `never_published` (or `stale_sample`) from `el ≥ max_age`, and the outcome of the table below at its threshold. A protected function's F-21 origin stays its `core_init` subscription. A candidate-scoped signal that never publishes during START is not evidence in START (no decision row reads it there; START is bounded by `start_timeout_ms`, T-19).

Thresholds (inclusive `≥`), observed at the first TICK at or after the threshold, i.e. within `[t₀ + X, t₀ + X + 5 ms]` with the 5 ms tick:

| Signal class | stale at `el ≥` | outcome at `el ≥` (state) |
|---|---|---|
| co-located function | `max_age_ms` (LKA 30, mirror 150) | `unknown_reaction_ms` (LKA 50, mirror 500): ROLLBACK `protected_evidence_unknown` (VALIDATE, PROMOTE, WATCH) |
| off-CPU function | `max_age_ms` | VALIDATE / PROMOTE: HOLD, then `evidence_timeout_s` ROLLBACK `offcpu_protected_unknown`; WATCH: NOTE only (T-45) |
| `candidate_ready` | `ready_max_age_ms` | VALIDATE / PROMOTE: `readiness_timeout_s` ROLLBACK `readiness_timeout`; WATCH: `watch_evidence_timeout_s` ROLLBACK `watch_evidence_unavailable` (Q-2) |
| `candidate_alive`, `candidate_priority`, `route_confirmed` | 1000 ms | VALIDATE / PROMOTE: `evidence_timeout_s` ROLLBACK `evidence_unavailable`; WATCH: `watch_evidence_timeout_s` ROLLBACK `watch_evidence_unavailable` |
| `vehicle_mode` (restricted manifest only, D8) | `mode_max_age_ms` (from `mode_ts`, §3.6) | VALIDATE / PROMOTE: `evidence_timeout_s` ROLLBACK `mode_unavailable` (T-69); WATCH: `watch_evidence_timeout_s` ROLLBACK `mode_unavailable` (T-70). The origin is `mode_ts` of the latest applied mode sample, even if it is older than the state's entry (the earlier origin fails closed sooner, Q-35) |

### 9.3 Sample processing (prompt S3)

In order: state ROLLBACK or terminal → ignored silently (counted in `ignored_events`, no NOTE; this applies to `SMP` and `MODE`); `ts > now` → ignored `future_timestamp`; malformed (unknown `sig`, `fn ≥ nfn`, result code outside §4, a window with `a > budget_samples`, `b > a` or `c > a`) → ignored `invalid_sample` (Q-6); signal not subscribed → ignored `not_subscribed`; `has_fresh and ts ≤ last_fresh`, or `not has_fresh and ts < t_sub` → **stale**: ignored `stale_sample`, `stale_seen := 1` (`last_fresh` never moves backwards). Otherwise the value is computed:

| Signal | value |
|---|---|
| `candidate_ready` | READY → PASS; NOT_READY → UNKNOWN `not_ready`; PROBE_TIMEOUT → UNKNOWN `probe_timeout` |
| `candidate_alive` | RUNNING → PASS; NOT_RUNNING → FAIL (`m1 = 2`); UNAVAILABLE → UNKNOWN `unavailable` |
| `candidate_priority` | OBSERVED: `b > priority_cap` → FAIL (`m1 = b`, `m2 = priority_cap`) (plan §5.2 "a candidate thread above the cap makes `candidate_priority` FAIL"), else PASS; UNAVAILABLE → UNKNOWN `unavailable` |
| `route_confirmed` | expected backend: PREV in VALIDATE and PROMOTE before the switch effect, CAND after the switch completion was processed (PROMOTE DONE_WAIT, WATCH); during PROMOTE EFFECT_WAIT → UNKNOWN `route_in_transition`. OBSERVED: `b = expected` → PASS, else FAIL (`m1 = b`, `m2 = expected`); UNAVAILABLE → UNKNOWN `unavailable` (Q-17), also during PROMOTE EFFECT_WAIT (value before phase, Q-53) |
| `fn` window | `b > max_misses`, or `has_warn_budget and c > max_warnings` → FAIL (even if the window is incomplete: the budget is already exceeded, Q-5); else `a < budget_samples` → UNKNOWN `incomplete` (plan §4A.1 "fewer samples than expected is UNKNOWN"); else PASS. `m1 = b` (late), `m2 = c` (warnings), `m3 = a` (samples): every count is stored with its denominator |

A PASS or FAIL value with `now − ts ≥ max_age` is stale (ignored `stale_sample`, `stale_seen := 1`). A PASS/FAIL that is fresh sets `has_fresh, last_fresh := ts, value, m1..m3` and clears `unk_obs, stale_seen`. An UNKNOWN value sets `unk_obs := 1, unk_reason`. `fn_heartbeat` and `fn_deadline` of plan §6.1 are both carried by the one window sample: its arrival is the heartbeat, its counts the deadline verdict (Q-28).

**Mode samples** (after the ROLLBACK/terminal rule above): `ts > now` → `future_timestamp`; mode ∉ {1, 2} → `invalid_sample`; `mode_seq ≤` current → ignored `mode_stale`; otherwise the latest mode. The `CHECK` event's mode is applied the same way (without a NOTE if not newer). The completion of `route_switch` carries the post-switch re-read; it updates the mode record if newer (with `mode_ts := now`, §3.6). The mode's age is judged by §3.6 (D8; the Q-10 resolution "no age limit" is rejected by D8).

## 10. Aggregation and evidence sets (plan §6.1, §4A.8)

Aggregate of a set: any FAIL ⇒ FAIL; else any UNKNOWN ⇒ UNKNOWN; else PASS. **Promote set P** = `candidate_ready, candidate_alive, candidate_priority, route_confirmed` and **every** protected function. **Candidate-relevant set C** = the same four candidate signals and the **co-located** protected functions. For a **restricted** manifest (§3.6) P and C also contain the **`vehicle_mode` member** (D8): PASS iff the mode is known and not stale, else UNKNOWN with reason `mode_unavailable`; its value is judged only by the precondition and mode rules (T-05, T-11, T-31, T-36, T-40, T-43), so a fresh disallowed mode is PASS here (Q-35). It is last in canonical order.

**Policy `readiness_only` (D9).** `P_R` = `candidate_ready, candidate_alive, route_confirmed` (and the `vehicle_mode` member for a restricted manifest); `C_R` = the same. The protected functions and `candidate_priority` are **not consulted** for any VALIDATE, PROMOTE or WATCH decision (their samples are still processed and recorded exactly as under `full`, and `DECISION promote` still lists the function windows, Q-38). `route_confirmed` stays in `P_R` and `C_R` (Q-36). Placement is not evidence in the core: the manifest check of `cpu_affinity` (§3.3) applies under both policies (Q-36). Wherever a row names P or C, under `readiness_only` it means `P_R` or `C_R`. PROMOTE requires P all PASS continuously for `hold_down_s` (T-28 … T-30); COMMITTED requires C all PASS continuously for `rollback_window_s` (T-46; "continuously", Q-21). Stated assumption (plan §4A.8): interference paths other than a shared CPU are not modelled.

**Hold-down (§8 of the prompt):** `hold_since` is the time since which P has been all-PASS at every evaluation; any event at which some member of P is not PASS resets it (T-29), the first TICK with P all-PASS sets it (T-28). WATCH uses `cpass_since` with C the same way.

## 11. Reason codes

| Reason | Trigger |
|---|---|
| `target_mismatch`, `running_version_mismatch`, `digest_mismatch` | T-04 (REJECTED) |
| `precondition_timeout` | T-07 (REJECTED); T-13, T-33 (ROLLBACK) |
| `check_timeout` | T-08 |
| `journal_failed` | T-09 (REJECTED), T-20 (ROLLBACK) |
| `journal_timeout` | T-20 |
| `import_failed`, `stage_failed`, `start_failed` | T-18 with cause `error` |
| `candidate_crash` | T-18, START completion with `running=0` (plan F-03) |
| `action_timeout` (`what` = the action) | T-19, T-38 |
| `route_switch_failed` | T-37 |
| `mode_changed_at_switch` | T-36 |
| `mode_left_allowed` | T-40, T-43 |
| `evidence_fail` (`what`, `fn`, measured values) | T-21, T-39, T-41 |
| `protected_evidence_unknown` | T-22, T-39, T-42 |
| `offcpu_protected_unknown` | T-23, T-39 |
| `readiness_timeout` | T-24, T-39 |
| `evidence_unavailable` | T-25, T-39 |
| `watch_evidence_unavailable` | T-44 |
| `recovery` | §12.8 RV-4 (`core_recover`): a non-terminal transaction found in the journal at supervisor recovery (Q-39, DR-C1 (a)) |
| `mode_unavailable` (`what=vehicle_mode`) | T-69, T-70, T-39 (rollback); HOLD reason of T-05, T-11, T-31 with a stale mode (T-73) and of T-71 |
| UNKNOWN reasons (in HOLD) | `awaiting_first_sample`, `never_published`, `missing_heartbeat`, `stale_sample`, `probe_timeout`, `not_ready`, `unavailable`, `incomplete`, `route_in_transition` |
| HOLD reasons | `mode_not_allowed`, `mode_unavailable`, `error`, `mismatch`, `timeout` |

`precondition_changed` (prompt) is the HOLD name of T-11/T-31; its ROLLBACK reason is `precondition_timeout`, and the WATCH / post-switch case is `mode_left_allowed`.

**DECISION rollback measured values** (`what fn m1 m2 m3`): `evidence_fail`: the signal (`fn` for a function), `m1..m3` as stored (§9.3); timer reasons: `what` = the signal (`vehicle_mode` for `mode_unavailable`, with `el = now − mode_ts`), `m1 = el`, `m2` = the threshold in µs, `m3 = 0`; `action_timeout`, `*_failed`, `candidate_crash`: `what` = the action kind, `m1 = aid`; `journal_*`: `what=-`, `m1` = the record id; mode reasons: `what=-`, `m1 = mode`, `m2 = mode_seq`; `precondition_timeout`: `what=-`, `m1 = now − pre_hold_since`, `m2` = the timeout in µs; `recovery`: `what=-`, `m1` = the `intent_mask` found, `m2` = the `max_aid` found (§12.8 RV-4). Unused values are 0.

## 12. Asynchronous action semantics (S1), reporting (S4), capacity (S6)

### 12.1 Identifiers

`aid` comes from `next_aid` (starts at 1), strictly increasing, never reused; a forward action's `aid` is allocated with its INTENT; a rollback action's at its emission; the forced stop has its own `aid`. Every effect and completion carries `(txid, aid)`.

### 12.2 Forward lifecycle

At most **one** forward effect is outstanding at a time. Lifecycle: `INTENT(aid)` → `JD` covering it → `EFF` (deadline = now + its timeout) → `CMP` (ok / failed) → `DONE(aid, result)` → `JD` covering it → next step. A journal failure (`JF` accepted) or a missing `JD` by `now ≥ awaited deadline` (`journal_timeout_ms` after the record was emitted) is a fail-closed trigger:

- **before the EFFECT was emitted:** no effect happens; CHECK → REJECTED (`journal_failed`); IMPORT … PROMOTE → ROLLBACK, driven by the history flags (from IMPORT this is an immediate ROLLED_BACK with nothing to undo);
- **after the EFFECT was emitted** (completion pending, or DONE awaiting durability): ROLLBACK (`journal_failed` / `journal_timeout`); a pending forward effect is abandoned; the history flag already set drives the rollback (the effect may have happened). No DONE is written for an abandoned action.
- In VALIDATE and WATCH a `JF` of any record of the transaction is the same trigger (Q-26). In ROLLBACK and terminal states it is T-65.

### 12.3 Completion handling (every case is deterministic; first matching row wins)

| # | Condition | Class | Effect |
|---|---|---|---|
| 1 | `txid ≠` the transaction's | `unknown_completion` | ignored, NOTE `ref=aid` |
| 2 | `aid` never issued (no EFFECT emitted with it) or `kind` differs from the issued kind | `unknown_completion` | ignored, NOTE |
| 3 | `out` value not defined for the kind (§5.3) | `invalid_completion` | ignored, NOTE; the action stays outstanding |
| 4 | the state is terminal and the action is not the outstanding `remove_previous` | `late_completion` | ignored, NOTE (not an error) |
| 5 | the action was abandoned (forward action outstanding at rollback entry) | `obsolete_completion` | ignored, NOTE; never acted on |
| 6 | the action was resolved by timeout | `obsolete_completion` | ignored, NOTE |
| 7 | resolved by an earlier completion with the same `out, backend, running, mode, mode_seq` | `duplicate_completion` | ignored, NOTE |
| 8 | resolved by an earlier completion with different values | `conflicting_completion` | ignored, NOTE; the first resolution stands |
| 9 | outstanding | processed | §5.3, §6 |

### 12.4 Ignored events and the NOTE bound

An ignored event (T-59 … T-63, the classes above, a stale or invalid sample) produces **at most one** ignored-event NOTE per step (one event per step: the per-step cap is 1 by construction) and increments `ignored_events`. Only the first `ignored_note_cap` ignored-event NOTEs of a transaction are emitted; beyond the cap the NOTE is replaced by incrementing `ignored_suppressed`. Both counters appear in every terminal record (`ignored`, `suppressed`). Informational NOTEs (§5.2, T-02, T-12, T-27, T-30, T-32, T-45, T-48, T-55, T-58, T-64, T-65, §12.8 RV-4 `recovery`) are bounded by construction (edge-triggered, once each) and are not capped. Samples in ROLLBACK and terminal states are counted in `ignored_events` without a NOTE.

NOTE `ref` values: completions `aid`; journal events `rec`; samples the signal id (functions `4 + fn`; an unknown signal its `sig` value); `MODE` the `mode_seq`; time NOTEs 0; `START`, `CHECK` and `CUNAV` 0; `recovery` the `last_rec` of the journal prefix (§12.8 RV-4).

### 12.5 Journal events

`JD rec`: `rec` greater than the last emitted record id → `unknown_record`; `rec ≤ durable_upto` → `duplicate_durable`; after an accepted `JF`, `rec ≥ failed_rec` → `conflicting_journal`; otherwise `durable_upto := rec` and the rows waiting on durability (T-10, T-11, T-15, T-16, T-17, T-35, T-47, T-57) are evaluated. `JF rec`: unknown → `unknown_record`; `rec ≤ durable_upto` → `conflicting_journal`; a second `JF` → `duplicate_event`; otherwise accepted: `journal_broken := 1, failed_rec := rec`, then T-09 / T-20 / T-65 by state (in IDLE: `unknown_record`).

### 12.6 Reporting gate (S4, BI-6)

`REPORT` for `rejected`, `rolled_back`, `attention`, `committed` is emitted only when `durable_upto ≥` the terminal record (`DECISION reject`, `DECISION terminal`, `DECISION commit`) and the journal is not broken; `promotion_successful` only when the `DONE route_switch` is durable (T-35). Rollback safety actions are **never** gated (T-49 … T-54). A journal that never becomes durable leaves the terminal state reached but unreported; after `journal_timeout_ms` the core emits `NOTE report_blocked` once (T-58) and never reports an undurable decision. A late `JD` covering the record still allows the report (it is then durable).

### 12.7 Capacity (S6)

`act_cap ≤ ACT_CAP_MAX = 16`, `TRANS_MAX = 4`, `ACTION_MAX = 16`, `FN_MAX = 4` (all `[ASSUMPTION]`). The worst case of one step is 7 actions (PROMOTE switch failure: DONE, HOLD, DECISION, 3 effects; or terminal: DONE, NOTE, DECISION) and 2 state changes (X → ROLLBACK → ROLLED_BACK), so the limits are not reached by construction. A step that would exceed any of them returns `E_CAPACITY`, emits nothing and leaves the state unchanged (T-66); the supervisor must treat that as a fault (fail closed: recovery, step C/D). `core_init` returns `E_CONFIG` for an invalid configuration or profile set; `START` with an invalid manifest is T-02.

### 12.8 Public functions with a NULL argument (D7, T-68) and the recovery entry (Q-39, DR-C1 (a); Q-57 (b))

| Function | NULL argument | Result |
|---|---|---|
| `core_init` | `st`, `prof` or `cfg` | `E_ARG`; nothing written |
| `core_step` | `st`, `ev` or `out` | `E_ARG`; nothing written, `step_count` unchanged |
| `core_recover` | `st`, `in` or `out` | `E_ARG`; nothing written, `step_count` unchanged |
| `core_config_valid`, `core_profiles_valid`, `core_manifest_valid` | any pointer | 0 (invalid) |
| `core_signal_status`, `core_set_status` | `st` | UNKNOWN (`core_signal_status`: `reason`, if not NULL, is `never_published`, as for an unsubscribed signal) |
| `core_event_canon_cmp` | `a` or `b` | 0 |
| `core_trace_step` | `t` or `ev` | nothing written; `out` NULL: only the `EV` line |
| `core_invariant`, `core_invariants_all` | snapshot members | NOT_EVALUABLE with `NO_STEP` / `NO_WORLD` (§13) |

**Recovery entry `core_recover`** (Q-39 / DR-C1 option (a), decided by the project lead 2026-12-06; plan change proposal P-C11-1, ACCEPTED). `int core_recover(core_state_t *st, const core_recovery_in_t *in, int64_t now_us, core_output_t *out)` is one atomic step with the conventions of `core_step` (§7.1): pure, no I/O, no allocation; the core reads no journal. It replaces the earlier D7 sentence "the public header declares no recovery function".

| id | rule |
|---|---|
| RV-1 | **Input.** `core_recovery_in_t` holds the facts of the last transaction of the journal's trusted prefix as `docs/JOURNAL_FORMAT.md` J-28 reports them; the caller (step D adapter, simulator, test) fills it: `has_tx` (0 = empty journal, no transaction entry), `txid`, `last_rec` (the transaction's highest record id), `max_aid` (the highest `aid` in an INTENT or DONE, 0 = none), `intent_mask` (bit k set iff a forward INTENT of kind k exists, with or without DONE; kinds in §3.1 order `import` = 0 … `remove_previous` = 4), `has_terminal` (a `DECISION reject`, `commit` or `terminal` record exists), `has_recovery` (the transaction's last `DECISION rollback` has reason `recovery`); **(C-16, Q-57 (b))** for each of the rollback kinds `route_restore`, `stop_graceful` and `stop_forced`: whether a `DONE` of that kind follows the transaction's last `DECISION rollback`, and the `result` and `cause` of the last such `DONE` (existing record vocabulary, §5.2; a `DONE contain` is not an input, RV-10). Boot ids, descriptor values and the actual container and proxy state are not inputs (step D). `st` is the state written by `core_init` for `in.txid` (IDLE, no step taken); `now_us` as for `core_step`. |
| RV-2 | **No action.** If (a) `has_tx = 0` or (b) `has_terminal = 1` (a completed recovery included): the output is empty and the state stays IDLE; the step is counted (`step_count = 1`, `last_now_us = now`). |
| RV-3 | **Non-terminal transaction.** Otherwise, unless a recovery is in progress (RV-10), the transaction is rolled back toward last-known-good, whatever state it was in (CHECK … WATCH, ROLLBACK, or COMMITTED without its commit record in the prefix). Before the output: `next_rec := last_rec + 1`, `next_aid := max_aid + 1`, `durable_upto := 0` (no record is assumed durable; the adapter reports durability with `JD` as usual, §12.5), `import_attempted`, `stage_attempted`, `start_attempted`, `route_switch_attempted :=` the INTENT bits of those kinds (§3.9), `containment_unavailable := 0`. A `remove_previous` INTENT sets nothing. |
| RV-4 | **Fixed record sequence.** Output in this order: `J NOTE recovery ref=<last_rec>`; then the §8.1 rollback entry from IDLE with reason `recovery`, `what=-`, `fn=-`, `m1 = intent_mask`, `m2 = max_aid`, `m3 = 0`: `J DECISION rollback`, then `EFF contain` (iff a `start` INTENT), `EFF route_restore` (iff a `route_switch` INTENT), `EFF stop_graceful` (iff a `start` INTENT), in that order, aids from `max_aid + 1`; state IDLE → ROLLBACK. If no item is pending (no `start` INTENT), the terminal check runs in the same step (§8.1 item 4): `J DECISION terminal outcome=ROLLED_BACK` with `left` from the import and stage flags (§8.1 table), state ROLLBACK → ROLLED_BACK. The rollback then continues by `core_step` exactly as §8.2 and §8.3 (deadlines from the recovery `now`). At most 5 actions and 2 state changes (within §12.7). |
| RV-5 | **Cases.** The table below, one row per journal-prefix class. |
| RV-6 | **Q-50.** The route is restored to the existing previous container; recovery emits no `import`, `stage`, `start` or `remove_previous` effect and never stops, removes or re-creates PREV (§8.1). |
| RV-7 | **Determinism and convergence (C-16, Q-57 (b); replaces the C-11 idempotence rule).** The output and the state after depend only on the `core_init` state, `in` and `now`. A completed recovery (its terminal record in the prefix) yields nothing (RV-2 b). A recovery in progress re-issues only its unfinished effects and writes no `NOTE recovery` and no `DECISION rollback` (RV-10), so a recovery's records are written once and every crash inside a recovery is resumed (plan §7.4 CP-11, F-15). **Result identical:** for every crash point inside a recovery (every prefix of the records that the recovery and the completions of its effects produce), repeated recovery under the same completions reaches the terminal record with the same `outcome`, `contain`, `route`, `stop`, `shortfall` and `left` as the uninterrupted recovery; record ids, aids, a repeated `DONE contain` (containment is re-applied) and the per-process counters `ignored` and `suppressed` may differ. BI-7 (§13). |
| RV-8 | **Errors.** NULL `st`, `in` or `out`: `E_ARG` (T-68). `st` not IDLE or with a step taken, `has_tx = 1` with `txid ≠` the state's `txid` or with `last_rec = 0`, a flag (`has_tx`, `has_terminal`, `has_recovery`, a rollback-kind `DONE` present flag) not 0 or 1, a `DONE` result not `ok`, `failed` or `timeout` or a cause not `-`, `error`, `mismatch` or `timeout`, `intent_mask ≥ 32`, `last_rec` or `max_aid` above `2^32 − 16`, or `now` outside `0 … CORE_NOW_MAX_US` or below the state's `last_now_us`: `E_ARG`; nothing written, state unchanged, `step_count` unchanged. |
| RV-9 | **Not implemented; the supervisor fails closed (P-C11-1):** plan §7.3 step 5 (WATCH re-validation after a reboot) and the §7.4 same-boot restart rule (CP-8/CP-9). An in-flight WATCH is rolled back, and so is a transaction that reached COMMITTED in the crashed process but whose commit record was not durable (`commit_lost_by_design`: the prefix ends in WATCH). User-visible: "after a supervisor crash or restart, Ballast rolls back an in-flight rollout; it does not resume it". Boot-id and descriptor handling, the actual-state reconciliation (plan §7.3 steps 2–3) and the crash-point explorer CP-1 … CP-18 are step D. |
| RV-10 | **Recovery in progress (Q-57 option (b), decided by the project lead 2026-12-06; P-C16-1).** If `has_recovery = 1` and `has_terminal = 0` (the last `DECISION rollback` has reason `recovery` and there is no terminal record), the unfinished rollback effects of that recovery are re-issued; the step writes **no** `NOTE recovery` and **no** `DECISION rollback`. Before the output: as RV-3 (`next_rec := last_rec + 1`, `next_aid := max_aid + 1`, `durable_upto := 0`, the history flags from the INTENT bits, `containment_unavailable := 0`). The items, applicable by the INTENTs exactly as in RV-4: **contain** (iff a `start` INTENT) is `pending` and `EFF contain` is **always** re-issued, whether or not a `DONE contain` exists (plan §7.3 (b): containment applied by the dead supervisor is never assumed to hold); **route** (iff a `route_switch` INTENT): resolved from the last `DONE route_restore` after the DECISION if there is one (§8.2: result `ok` → `restored`, `failed` → `failed` with its cause, `timeout` → `timeout`), otherwise `pending` with `EFF route_restore`; **stop** (iff a `start` INTENT): resolved from a `DONE stop_forced` if there is one (`ok` → `done`, `failed` → `failed` with its cause, `timeout` → `timeout`); otherwise `graceful_done` if the `DONE stop_graceful` has result `ok`; otherwise, if the `DONE stop_graceful` has result `failed` or `timeout`, `forced_pending` with `EFF stop_forced` (the single forced escalation of §8.2 is resumed, never restarted, and no new `stop_graceful` is issued); otherwise `pending` with `EFF stop_graceful`. Effects in the order contain, route_restore, stop_graceful or stop_forced, aids from `max_aid + 1`, deadlines from `now`; state IDLE → ROLLBACK. If no item is pending (no `start` INTENT), the §8.3 terminal check runs in the same step and `J DECISION terminal` is the step's only record (it ends the existing rollback; it is not a new rollback DECISION); ROLLBACK → ROLLED_BACK. The rollback then continues by `core_step` exactly as §8.2 and §8.3; the terminal record carries every item's status, a resolved item with the resolution read from the journal. Never an `import`, `stage`, `start` or `remove_previous` effect; PREV is never stopped, removed or re-created (RV-6, Q-50). At most 3 actions and 2 state changes. |

| journal prefix (last transaction) | `core_recover` output (RV-5) |
|---|---|
| empty (no transaction) | none (RV-2 a) |
| a `DECISION reject`, `commit` or `terminal` record, whatever else | none (RV-2 b) |
| the last `DECISION rollback` has reason `recovery`, no terminal record (a recovery in progress, crash during recovery) | no NOTE, no DECISION rollback: `EFF contain` always; `EFF route_restore` iff a `route_switch` INTENT and no `DONE route_restore` after that DECISION; `EFF stop_graceful` iff a `start` INTENT and no `DONE stop_graceful` / `stop_forced` after it, `EFF stop_forced` iff the `DONE stop_graceful` failed or timed out and no `DONE stop_forced` (RV-10); no `start` INTENT: `DECISION terminal` only |
| no forward INTENT, or `import` / `stage` INTENTs only | NOTE `recovery`; DECISION rollback (`contain`, `route`, `stop` `not_needed`); DECISION terminal ROLLED_BACK, `left` = `-`, `image` or `image,container` |
| a `start` INTENT (with or without DONE, any result), no `route_switch` INTENT | NOTE `recovery`; DECISION rollback (contain, stop `pending`); EFF contain; EFF stop_graceful |
| a `route_switch` INTENT (with or without DONE, any result) | NOTE `recovery`; DECISION rollback (contain, route, stop `pending`); EFF contain; EFF route_restore; EFF stop_graceful |
| in-flight WATCH (`DONE route_switch` ok, no terminal record) | as the row above |
| `commit_lost_by_design` (COMMITTED in the crashed process, commit record not in the prefix) | as the row above |
| a ROLLBACK in progress (a `DECISION rollback` with another reason, no terminal record) | as the rows above, by the INTENTs; reason `recovery` |

## 13. Invariants (plan §8; S5)

The invariant API returns `PASS`, `FAIL`, `NOT_EVALUABLE` or `PASS_WITH_UNKNOWN` (B2, Q-44: only BI-11 returns it; a pass whose evidence contains an UNCONFIRMED item, never counted as PASS), with a reason. An invariant whose predicate names the protected functions (BI-2, BI-8) is NOT_EVALUABLE with reason `POLICY_READINESS_ONLY` in a `readiness_only` state (D9): never PASS, never skipped. A summary over BI-1 … BI-13 returns separate counts `pass, fail, not_evaluable, pass_with_unknown` and `complete = (not_evaluable == 0)`; "all invariants verified" is reported **only if** `fail == 0`, `pass_with_unknown == 0` and `complete`. A NOT_EVALUABLE result is never counted as a pass. Inputs are the world snapshot of §3.11; a CORE-EXECUTABLE invariant whose required inputs are absent returns NOT_EVALUABLE.

| BI | classification | predicate / where |
|---|---|---|
| BI-1 | CORE-EXECUTABLE | on the observed world: `authoritative[PREV] + authoritative[CAND] ≤ 1`; `= 1` unless `proxy_closed`; if `old_backend_open_connections > 0` then `drain_elapsed_us ≤ drain_limit_us`. NOT_EVALUABLE without an observed world |
| BI-2 | CORE-EXECUTABLE | if the step output contains `DECISION promote`: every `s ∈ P` (with the `vehicle_mode` member for a restricted manifest, §10) has status PASS at `now` in the state after the step (hence `age < max_age`, complete windows) and `now − promote_hold_since ≥ hold_down_s`. Under `policy_mode = readiness_only`: NOT_EVALUABLE, reason `POLICY_READINESS_ONLY` (D9, Q-37) |
| BI-3 | CORE-EXECUTABLE | for every signal subscribed before and after the step: status UNKNOWN before and PASS after (both at `now`) ⇒ the event is an `SMP` of that signal (and function) |
| BI-4 | CORE-EXECUTABLE | if the output contains `EFF remove_previous`: the state is COMMITTED, the commit record exists and `durable_upto ≥` it |
| BI-5 | CORE-EXECUTABLE | if the output contains `DONE route_switch result=ok`: the event is a processed `CMP route_switch` with `out=1, backend=CAND`; if it contains `REPORT promotion_successful`: `durable_upto ≥` that DONE |
| BI-6 | CORE-EXECUTABLE | every `REPORT` in the output has `durable_upto ≥ rec` after the step and the journal is not broken |
| BI-7 | CORE-EXECUTABLE | recovery (§12.8 RV; DR-C1 (a), Q-57 (b), restated in C-16; part (1) is executable per step, part (2) is a property over executions), on a recovery step (the snapshot carries the recovery input, §3.11): (1) **a completed recovery yields nothing:** if RV-2 holds (no transaction, or a terminal record, a completed recovery's included), the output is empty and the state after is IDLE; on every other recovery step the output is exactly the RV-4 sequence (no recovery in progress) or the RV-10 re-issue set (recovery in progress) for the input and holds no `EFF import`, `stage`, `start` or `remove_previous` (RV-6), else FAIL `RECOVERY_MISMATCH`; a recovery-in-progress step whose output holds a `NOTE recovery` or a `DECISION rollback` is FAIL `RECOVERY_NOT_IDEMPOTENT` (checked first). (2) **convergence, result identical:** for every crash point inside a recovery (every prefix of the records and `DONE`s that the recovery and its effects produce), repeated recovery converges to the terminal record (ROLLED_BACK when the effects succeed) and its `outcome`, `contain`, `route`, `stop`, `shortfall` and `left` equal those of the uninterrupted recovery (RV-7): a property over executions, checked by P-7 (SIM_SPEC §12) and the step C comparison, not by the per-step evaluator. A snapshot without a recovery input (every `core_step`): NOT_EVALUABLE `NO_RECOVERY`; a recovery input without the output or the state after: NOT_EVALUABLE `NO_STEP`. Reconciliation with the actual container and proxy state (plan §7.3 steps 2–3) and the crash points CP-1…CP-18 are step D/E, outside the core |
| BI-8 | CORE-EXECUTABLE | if the event is a failed or timed-out forward completion, an accepted `JF`, or a TICK that resolved a timeout, or if some `s ∈ P` is not PASS at `now` (VALIDATE before the step): the output contains no `DECISION promote` and no `DECISION commit`, and the state after is not a newly entered PROMOTE, WATCH or COMMITTED. Under `policy_mode = readiness_only`: NOT_EVALUABLE, reason `POLICY_READINESS_ONLY` (its P names the protected functions; D9, Q-37) |
| BI-9 | EXTERNAL | journal bytes, sequence and CRC chain: B2 journal-record parser and fuzzing, step D journal adapter (the core's record ids are covered by core tests); NOT_EVALUABLE in the core |
| BI-10 | EXTERNAL | architectural independence of the rollback path from the candidate, console and AI: step D supervisor structure, fault F-16, mutant M-09 (the core's act-first emission is covered by core tests); NOT_EVALUABLE in the core |
| BI-11 | CORE-EXECUTABLE | on the observed world, observation-based (rev 3 R6; Q-44, Q-46 decided in B2): if the state is ROLLED_BACK: `authoritative[PREV] = 1`, `authoritative[CAND] = 0` and `candidate_running = 0`, else FAIL `ROLLED_BACK_WORLD_MISMATCH` (unchanged; every item of a ROLLED_BACK record is CONFIRMED or `not_needed`, §8.3). If ATTENTION, per item (route; stop) with the world leftover `authoritative[PREV] ≠ 1`; `candidate_running = 1`: (1) soundness: a CONFIRMED item (§8.3: `restored` / `graceful_done` / `done`, or a `mismatch` shortfall) that the world contradicts is FAIL `ATTENTION_SHORTFALL_MISMATCH`; (2) completeness: a world leftover whose item is `not_needed` (not reported) is FAIL `ATTENTION_SHORTFALL_MISMATCH`; (3) visibility: otherwise, if an item is UNCONFIRMED (`timeout` or `error` shortfall), the result is `PASS_WITH_UNKNOWN` with reason `UNCONFIRMED_ITEM`, whether or not the world has that leftover; otherwise PASS. A late completion discarded by §12.3 rows 4, 6 does not change the result (Q-46). Any other state: PASS. NOT_EVALUABLE without an observed world (`NO_WORLD`) or without the state after (`NO_STEP`) |
| BI-12 | EXTERNAL | explainer and console tests (step D/G); NOT_EVALUABLE in the core |
| BI-13 | CORE-EXECUTABLE | if the output contains `EFF import`, `EFF stage` or `EFF start`: `check_passed` is set for this `txid` and its record was emitted |

## 14. Canonical decision trace

### 14.1 Format

ASCII, one line per item, each line ends with `\n`; tokens separated by one space; integers in decimal without leading zeros or sign; no wall-clock values, no addresses. For each step, in this order: one `EV` line, the `ST` lines (state changes in order), the `AC` lines (output order). `core_init` writes `EV 0 <now> INIT tx=<txid> nfn=<nfn>`, followed by ` policy=readiness_only` when `policy_mode = readiness_only` (T-80; under `full` no `policy` token is written, so an `INIT` line without it means `full`, Q-33). An event type outside `1 … 9` prints `EV n now <type>` (T-67). Step numbers start at 1 and count every delivered event, including ignored ones.

| Line | Format |
|---|---|
| START | `EV n now START update= from= to= running= modes= cpu= cap= recheck= window_ms= pre_s= hold_s= rbw_s= ev_s= wev_s= probe_ms= ready_s=` |
| CHECK | `EV n now CHECK target= version= digest= mode= seq= ts=` |
| CMP | `EV n now CMP tx= aid= kind= out= backend= running= mode= seq=` |
| JD / JF | `EV n now JD rec=` / `EV n now JF rec=` |
| SMP | `EV n now SMP sig=<name> fn=<id or -> ts= a= b= c=` |
| MODE | `EV n now MODE mode= seq= ts=` |
| TICK / CUNAV | `EV n now TICK` / `EV n now CUNAV` |
| RECOVER (`core_recover`, §12.8) | `EV n now RECOVER tx=<txid or -> last= aid= intents=<forward kind names in §3.1 order, or -> terminal=<0 or 1> recovery=<0 or 1> route_restore=<- or result:cause> stop_graceful=<- or result:cause> stop_forced=<- or result:cause>` (`tx=-`, zeros and `-` when `has_tx = 0`; the last three (C-16) are the last `DONE` of that kind after the last `DECISION rollback`, `-` if none, e.g. `stop_graceful=timeout:timeout`) |
| state change | `ST n <FROM> <TO>` |
| journal record | `AC n i J rec= tx= type=<TYPE> name=<name> <fields of §5.2 as key=value; fn as f<i>=l/w/s>` |
| effect | `AC n i EFF kind= tx= aid= deadline= arg=` |
| report | `AC n i REPORT tx= what= rec=` |

Value tokens: `-` for an absent signal, function or list; lists are comma-separated without spaces; `fn` fields print the function id. In an `EV` line a `sig` or `kind` value outside its enumeration (§3.1) is printed as its decimal number.

### 14.2 Example configuration (test values, `[ASSUMPTION]`, not the plan's numbers where they differ)

`core_config`: `journal_timeout_ms=100, check_timeout_ms=1000, import_timeout_ms=5000, stage_timeout_ms=5000, start_timeout_ms=5000, route_switch_timeout_ms=100, remove_timeout_ms=5000, contain_timeout_ms=50, route_restore_timeout_ms=100, stop_grace_ms=200, stop_forced_timeout_ms=50, ready_max_age_ms=1000, ignored_note_cap=16, act_cap=16, mode_max_age_ms=3000, policy_mode=full`; `txid = 7`, `core_init` at `now = 0`. (`mode_max_age_ms = 3000` is `[ASSUMPTION]`: three evidence windows of 1000 ms, by analogy with the plan §4A.8 stale limits of three periods. M1 and M2 allow both modes, so it does not change Examples 1–3.)

Manifest M1: `update=42 from=140 to=150 running=140 modes=6 cpu=3 cap=60 recheck=3 window_ms=1000 pre_s=120 hold_s=1 rbw_s=1 ev_s=30 wev_s=5 probe_ms=2000 ready_s=30` (hold-down and rollback window shortened from the plan's 10 s and 60 s to keep the examples short). Manifest M2 = M1 with `cpu=1`.

Profile set E-MIRROR (Examples 1 and 3): one function, id 0 = `mirror_ctl`: cpu 3, period 50000 µs, deadline 40000 µs, warn 30000 µs, comfort, window 1000 ms, 20 samples, 2 misses, no warning budget, max_age 150 ms, reaction 500 ms, allowed CPUs {1, 3} (plan §4A.1, `config/functions.json`). Profile set E-LKA (Example 2): id 0 = `lka_steer`: cpu 1, 10000 / 5000 / 3000 µs, safety-relevant, 1000 ms, 100 samples, 0 misses, warning budget 0, max_age 30 ms, reaction 50 ms, allowed {1, 3}.

### 14.3 Example 1: clean rollout (M1, E-MIRROR)

```
EV 0 0 INIT tx=7 nfn=1
EV 1 1000 START update=42 from=140 to=150 running=140 modes=6 cpu=3 cap=60 recheck=3 window_ms=1000 pre_s=120 hold_s=1 rbw_s=1 ev_s=30 wev_s=5 probe_ms=2000 ready_s=30
ST 1 IDLE CHECK
AC 1 0 J rec=1 tx=7 type=DECISION name=update_request update=42 from=140 to=150
EV 2 2000 CHECK target=1 version=1 digest=1 mode=2 seq=5 ts=1500
ST 2 CHECK IMPORT
AC 2 0 J rec=2 tx=7 type=DECISION name=check_passed mode=2 seq=5
AC 2 1 J rec=3 tx=7 type=INTENT name=import aid=1
EV 3 3000 JD rec=3
AC 3 0 EFF kind=import tx=7 aid=1 deadline=5003000 arg=0
EV 4 4000 CMP tx=7 aid=1 kind=import out=1 backend=0 running=0 mode=0 seq=0
AC 4 0 J rec=4 tx=7 type=DONE name=import aid=1 result=ok cause=-
EV 5 5000 JD rec=4
ST 5 IMPORT STAGE
AC 5 0 J rec=5 tx=7 type=INTENT name=stage aid=2
EV 6 6000 JD rec=5
AC 6 0 EFF kind=stage tx=7 aid=2 deadline=5006000 arg=0
EV 7 7000 CMP tx=7 aid=2 kind=stage out=1 backend=0 running=0 mode=0 seq=0
AC 7 0 J rec=6 tx=7 type=DONE name=stage aid=2 result=ok cause=-
EV 8 8000 JD rec=6
ST 8 STAGE START
AC 8 0 J rec=7 tx=7 type=INTENT name=start aid=3
EV 9 9000 JD rec=7
AC 9 0 EFF kind=start tx=7 aid=3 deadline=5009000 arg=0
EV 10 10000 CMP tx=7 aid=3 kind=start out=1 backend=0 running=1 mode=0 seq=0
AC 10 0 J rec=8 tx=7 type=DONE name=start aid=3 result=ok cause=-
EV 11 11000 JD rec=8
ST 11 START VALIDATE
EV 12 20000 SMP sig=candidate_ready fn=- ts=20000 a=1 b=0 c=0
EV 13 20000 SMP sig=candidate_alive fn=- ts=20000 a=1 b=0 c=0
EV 14 20000 SMP sig=candidate_priority fn=- ts=20000 a=1 b=10 c=0
EV 15 20000 SMP sig=route_confirmed fn=- ts=20000 a=1 b=1 c=0
EV 16 20000 SMP sig=fn fn=0 ts=20000 a=20 b=0 c=0
EV 17 20000 TICK
EV 18 120000 SMP sig=fn fn=0 ts=120000 a=20 b=0 c=0
EV 19 220000 SMP sig=fn fn=0 ts=220000 a=20 b=0 c=0
EV 20 320000 SMP sig=fn fn=0 ts=320000 a=20 b=0 c=0
EV 21 420000 SMP sig=fn fn=0 ts=420000 a=20 b=0 c=0
EV 22 520000 SMP sig=candidate_ready fn=- ts=520000 a=1 b=0 c=0
EV 23 520000 SMP sig=candidate_alive fn=- ts=520000 a=1 b=0 c=0
EV 24 520000 SMP sig=candidate_priority fn=- ts=520000 a=1 b=10 c=0
EV 25 520000 SMP sig=route_confirmed fn=- ts=520000 a=1 b=1 c=0
EV 26 520000 SMP sig=fn fn=0 ts=520000 a=20 b=0 c=0
EV 27 620000 SMP sig=fn fn=0 ts=620000 a=20 b=0 c=0
EV 28 720000 SMP sig=fn fn=0 ts=720000 a=20 b=0 c=0
EV 29 820000 SMP sig=fn fn=0 ts=820000 a=20 b=0 c=0
EV 30 920000 SMP sig=fn fn=0 ts=920000 a=20 b=0 c=0
EV 31 1020000 SMP sig=fn fn=0 ts=1020000 a=20 b=0 c=0
EV 32 1020000 TICK
ST 32 VALIDATE PROMOTE
AC 32 0 J rec=9 tx=7 type=DECISION name=promote hold_us=1000000 f0=0/0/20
AC 32 1 J rec=10 tx=7 type=INTENT name=route_switch aid=4
EV 33 1021000 JD rec=10
AC 33 0 EFF kind=route_switch tx=7 aid=4 deadline=1121000 arg=5
EV 34 1022000 CMP tx=7 aid=4 kind=route_switch out=1 backend=2 running=0 mode=2 seq=5
AC 34 0 J rec=11 tx=7 type=DONE name=route_switch aid=4 result=ok cause=-
EV 35 1023000 JD rec=11
ST 35 PROMOTE WATCH
AC 35 0 REPORT tx=7 what=promotion_successful rec=11
EV 36 1120000 SMP sig=route_confirmed fn=- ts=1120000 a=1 b=2 c=0
EV 37 1120000 SMP sig=fn fn=0 ts=1120000 a=20 b=0 c=0
EV 38 1120000 TICK
EV 39 1220000 SMP sig=fn fn=0 ts=1220000 a=20 b=0 c=0
EV 40 1320000 SMP sig=fn fn=0 ts=1320000 a=20 b=0 c=0
EV 41 1420000 SMP sig=candidate_ready fn=- ts=1420000 a=1 b=0 c=0
EV 42 1420000 SMP sig=candidate_alive fn=- ts=1420000 a=1 b=0 c=0
EV 43 1420000 SMP sig=candidate_priority fn=- ts=1420000 a=1 b=10 c=0
EV 44 1420000 SMP sig=route_confirmed fn=- ts=1420000 a=1 b=2 c=0
EV 45 1420000 SMP sig=fn fn=0 ts=1420000 a=20 b=0 c=0
EV 46 1520000 SMP sig=fn fn=0 ts=1520000 a=20 b=0 c=0
EV 47 1620000 SMP sig=fn fn=0 ts=1620000 a=20 b=0 c=0
EV 48 1720000 SMP sig=fn fn=0 ts=1720000 a=20 b=0 c=0
EV 49 1820000 SMP sig=fn fn=0 ts=1820000 a=20 b=0 c=0
EV 50 1920000 SMP sig=fn fn=0 ts=1920000 a=20 b=0 c=0
EV 51 2020000 SMP sig=fn fn=0 ts=2020000 a=20 b=0 c=0
EV 52 2120000 SMP sig=fn fn=0 ts=2120000 a=20 b=0 c=0
EV 53 2120000 TICK
ST 53 WATCH COMMITTED
AC 53 0 J rec=12 tx=7 type=DECISION name=commit pass_us=1000000 offcpu=0 ignored=0 suppressed=0
AC 53 1 J rec=13 tx=7 type=INTENT name=remove_previous aid=5
EV 54 2121000 JD rec=13
AC 54 0 EFF kind=remove_previous tx=7 aid=5 deadline=7121000 arg=0
AC 54 1 REPORT tx=7 what=committed rec=12
EV 55 2122000 CMP tx=7 aid=5 kind=remove_previous out=1 backend=0 running=0 mode=0 seq=0
AC 55 0 J rec=14 tx=7 type=DONE name=remove_previous aid=5 result=ok cause=-
EV 56 2123000 JD rec=14
```

Why: step 17 sets `hold_since = 20000` (P all PASS); step 32 promotes at `hold_us = 1000000 ≥ 1 s` with the mode (DRIVE, seq 5) allowed; step 33 re-subscribes `route_confirmed` (t_sub 1021000); step 38 sets `cpass_since = 1120000`; step 53 commits (`now − cpass_since = 1000000`, `now − t_watch = 1097000`); the commit report waits for durability (step 54).

### 14.4 Example 2: rc2-style rollback in VALIDATE (M2, E-LKA)

Steps 0 and 2–11 are identical to Example 1; step 1 differs only in `cpu=1`:

```
EV 0 0 INIT tx=7 nfn=1
EV 1 1000 START update=42 from=140 to=150 running=140 modes=6 cpu=1 cap=60 recheck=3 window_ms=1000 pre_s=120 hold_s=1 rbw_s=1 ev_s=30 wev_s=5 probe_ms=2000 ready_s=30
(steps 1 to 11 continue exactly as in Example 1)
EV 12 20000 SMP sig=fn fn=0 ts=20000 a=100 b=3 c=0
EV 13 20000 TICK
ST 13 VALIDATE ROLLBACK
AC 13 0 J rec=9 tx=7 type=DECISION name=rollback reason=evidence_fail what=fn fn=0 m1=3 m2=0 m3=100 contain=pending route=not_needed stop=pending
AC 13 1 EFF kind=contain tx=7 aid=4 deadline=70000 arg=0
AC 13 2 EFF kind=stop_graceful tx=7 aid=5 deadline=220000 arg=0
EV 14 21000 CMP tx=7 aid=4 kind=contain out=1 backend=0 running=0 mode=0 seq=0
AC 14 0 J rec=10 tx=7 type=DONE name=contain aid=4 result=ok cause=-
EV 15 22000 CMP tx=7 aid=5 kind=stop_graceful out=1 backend=0 running=0 mode=0 seq=0
ST 15 ROLLBACK ROLLED_BACK
AC 15 0 J rec=11 tx=7 type=DONE name=stop_graceful aid=5 result=ok cause=-
AC 15 1 J rec=12 tx=7 type=DECISION name=terminal outcome=ROLLED_BACK contain=done route=not_needed stop=graceful_done shortfall=- left=image,container ignored=0 suppressed=0
EV 16 23000 JD rec=12
AC 16 0 REPORT tx=7 what=rolled_back rec=12
```

Why: the window `3 / 100 late` exceeds the 0-miss budget (FAIL); the route was never switched (not_needed); the candidate was started (contain and stop). The FAIL wins over the other signals' `awaiting_first_sample` (§7.4).

### 14.5 Example 3: rollback in WATCH, route restore fails → ATTENTION (M1, E-MIRROR)

Steps 0–38 are identical to Example 1, then:

```
EV 39 1150000 SMP sig=candidate_alive fn=- ts=1150000 a=2 b=0 c=0
EV 40 1150000 TICK
ST 40 WATCH ROLLBACK
AC 40 0 J rec=12 tx=7 type=DECISION name=rollback reason=evidence_fail what=candidate_alive fn=- m1=2 m2=0 m3=0 contain=pending route=pending stop=pending
AC 40 1 EFF kind=contain tx=7 aid=5 deadline=1200000 arg=0
AC 40 2 EFF kind=route_restore tx=7 aid=6 deadline=1250000 arg=0
AC 40 3 EFF kind=stop_graceful tx=7 aid=7 deadline=1350000 arg=0
EV 41 1151000 CMP tx=7 aid=6 kind=route_restore out=1 backend=2 running=0 mode=0 seq=0
AC 41 0 J rec=13 tx=7 type=DONE name=route_restore aid=6 result=failed cause=mismatch
EV 42 1152000 CMP tx=7 aid=5 kind=contain out=1 backend=0 running=0 mode=0 seq=0
AC 42 0 J rec=14 tx=7 type=DONE name=contain aid=5 result=ok cause=-
EV 43 1153000 CMP tx=7 aid=7 kind=stop_graceful out=1 backend=0 running=1 mode=0 seq=0
AC 43 0 J rec=15 tx=7 type=DONE name=stop_graceful aid=7 result=failed cause=mismatch
AC 43 1 EFF kind=stop_forced tx=7 aid=8 deadline=1203000 arg=0
EV 44 1160000 CMP tx=7 aid=8 kind=stop_forced out=1 backend=0 running=0 mode=0 seq=0
ST 44 ROLLBACK ATTENTION
AC 44 0 J rec=16 tx=7 type=DONE name=stop_forced aid=8 result=ok cause=-
AC 44 1 J rec=17 tx=7 type=DECISION name=terminal outcome=ATTENTION contain=done route=failed stop=done shortfall=route_not_restored:mismatch left=image,container ignored=0 suppressed=0
EV 45 1161000 JD rec=17
AC 45 0 REPORT tx=7 what=attention rec=17
```

Why: the restore completion observed the candidate still authoritative (mismatch ⇒ failed, rev 3 R3); the graceful stop observed the candidate still running, so exactly one forced stop followed; the terminal decision waited for every item.

### 14.6 Example 4: Example 2 under `policy_mode = readiness_only` (first diverging step; D9)

Same inputs as Example 2. The `INIT` line gains the policy token; steps 1–12 produce the same lines; step 13 holds instead of rolling back, because `P_R` does not consult the LKA window and `candidate_ready` (first in canonical order) has no sample yet:

```
EV 0 0 INIT tx=7 nfn=1 policy=readiness_only
(steps 1 to 12 exactly as in Example 2)
EV 13 20000 TICK
AC 13 0 J rec=9 tx=7 type=HOLD name=unknown what=candidate_ready fn=- reason=awaiting_first_sample
```

Under `full` (Example 2) step 13 is `ST 13 VALIDATE ROLLBACK` with `reason=evidence_fail what=fn fn=0`. This is the plan §10.4 contrast at core level; the full scenario 10 traces are simulator golden traces (`docs/SIM_SPEC.md`).

## 15. Not in the core

JSON parsing of manifests (B2, `docs/MANIFEST_FORMAT.md`) and of `config/functions.json`; journal bytes, sequence numbers, CRC chain and torn-tail handling (B2, `docs/JOURNAL_FORMAT.md`; step D adapter); reading the journal at recovery, boot ids and descriptors, reconciliation with the actual container and proxy state after a supervisor restart, CP-1…CP-18 (step D/E; the core's recovery decision is `core_recover`, §12.8 RV-1 … RV-9); the world model, event generation and fault injection of the simulator (B2, `docs/SIM_SPEC.md`); all I/O: `qcmctl`, proxy messages, `SchedSet`, `kill()`, the candidate identity check, the rings and `/dev/shmem` (step D); the 5 ms tick source; timing measurement. These are "specified in B2, C or D".

## Appendix A. Rollback outcome table (rev 3 R5)

"done" in the stop column covers `graceful_done` and forced `done`. `<cause>` is `error` or `mismatch` (§8.2). Rows marked "no" cannot be reached through `step` (§8.1); the pure outcome function is still tested on them.

| row | contain | route | stop | outcome | shortfall | reachable |
|---|---|---|---|---|---|---|
| R5-01 | done | restored | done | ROLLED_BACK | - | yes |
| R5-02 | done | restored | failed | ATTENTION | candidate_not_stopped:<cause> | yes |
| R5-03 | done | restored | timeout | ATTENTION | candidate_not_stopped:timeout | yes |
| R5-04 | done | restored | not_needed | ROLLED_BACK | - | no: contain ≠ not_needed ⇒ start attempted ⇒ stop ≠ not_needed |
| R5-05 | done | failed | done | ATTENTION | route_not_restored:<cause> | yes |
| R5-06 | done | failed | failed | ATTENTION | route_not_restored:<cause>,candidate_not_stopped:<cause> | yes |
| R5-07 | done | failed | timeout | ATTENTION | route_not_restored:<cause>,candidate_not_stopped:timeout | yes |
| R5-08 | done | failed | not_needed | ATTENTION | route_not_restored:<cause> | no: contain ≠ not_needed ⇒ start attempted ⇒ stop ≠ not_needed |
| R5-09 | done | timeout | done | ATTENTION | route_not_restored:timeout | yes |
| R5-10 | done | timeout | failed | ATTENTION | route_not_restored:timeout,candidate_not_stopped:<cause> | yes |
| R5-11 | done | timeout | timeout | ATTENTION | route_not_restored:timeout,candidate_not_stopped:timeout | yes |
| R5-12 | done | timeout | not_needed | ATTENTION | route_not_restored:timeout | no: contain ≠ not_needed ⇒ start attempted ⇒ stop ≠ not_needed |
| R5-13 | done | not_needed | done | ROLLED_BACK | - | yes |
| R5-14 | done | not_needed | failed | ATTENTION | candidate_not_stopped:<cause> | yes |
| R5-15 | done | not_needed | timeout | ATTENTION | candidate_not_stopped:timeout | yes |
| R5-16 | done | not_needed | not_needed | ROLLED_BACK | - | no: contain ≠ not_needed ⇒ start attempted ⇒ stop ≠ not_needed |
| R5-17 | unavailable | restored | done | ROLLED_BACK | - | yes |
| R5-18 | unavailable | restored | failed | ATTENTION | candidate_not_stopped:<cause> | yes |
| R5-19 | unavailable | restored | timeout | ATTENTION | candidate_not_stopped:timeout | yes |
| R5-20 | unavailable | restored | not_needed | ROLLED_BACK | - | no: contain ≠ not_needed ⇒ start attempted ⇒ stop ≠ not_needed |
| R5-21 | unavailable | failed | done | ATTENTION | route_not_restored:<cause> | yes |
| R5-22 | unavailable | failed | failed | ATTENTION | route_not_restored:<cause>,candidate_not_stopped:<cause> | yes |
| R5-23 | unavailable | failed | timeout | ATTENTION | route_not_restored:<cause>,candidate_not_stopped:timeout | yes |
| R5-24 | unavailable | failed | not_needed | ATTENTION | route_not_restored:<cause> | no: contain ≠ not_needed ⇒ start attempted ⇒ stop ≠ not_needed |
| R5-25 | unavailable | timeout | done | ATTENTION | route_not_restored:timeout | yes |
| R5-26 | unavailable | timeout | failed | ATTENTION | route_not_restored:timeout,candidate_not_stopped:<cause> | yes |
| R5-27 | unavailable | timeout | timeout | ATTENTION | route_not_restored:timeout,candidate_not_stopped:timeout | yes |
| R5-28 | unavailable | timeout | not_needed | ATTENTION | route_not_restored:timeout | no: contain ≠ not_needed ⇒ start attempted ⇒ stop ≠ not_needed |
| R5-29 | unavailable | not_needed | done | ROLLED_BACK | - | yes |
| R5-30 | unavailable | not_needed | failed | ATTENTION | candidate_not_stopped:<cause> | yes |
| R5-31 | unavailable | not_needed | timeout | ATTENTION | candidate_not_stopped:timeout | yes |
| R5-32 | unavailable | not_needed | not_needed | ROLLED_BACK | - | no: contain ≠ not_needed ⇒ start attempted ⇒ stop ≠ not_needed |
| R5-33 | failed | restored | done | ROLLED_BACK | - | yes |
| R5-34 | failed | restored | failed | ATTENTION | candidate_not_stopped:<cause> | yes |
| R5-35 | failed | restored | timeout | ATTENTION | candidate_not_stopped:timeout | yes |
| R5-36 | failed | restored | not_needed | ROLLED_BACK | - | no: contain ≠ not_needed ⇒ start attempted ⇒ stop ≠ not_needed |
| R5-37 | failed | failed | done | ATTENTION | route_not_restored:<cause> | yes |
| R5-38 | failed | failed | failed | ATTENTION | route_not_restored:<cause>,candidate_not_stopped:<cause> | yes |
| R5-39 | failed | failed | timeout | ATTENTION | route_not_restored:<cause>,candidate_not_stopped:timeout | yes |
| R5-40 | failed | failed | not_needed | ATTENTION | route_not_restored:<cause> | no: contain ≠ not_needed ⇒ start attempted ⇒ stop ≠ not_needed |
| R5-41 | failed | timeout | done | ATTENTION | route_not_restored:timeout | yes |
| R5-42 | failed | timeout | failed | ATTENTION | route_not_restored:timeout,candidate_not_stopped:<cause> | yes |
| R5-43 | failed | timeout | timeout | ATTENTION | route_not_restored:timeout,candidate_not_stopped:timeout | yes |
| R5-44 | failed | timeout | not_needed | ATTENTION | route_not_restored:timeout | no: contain ≠ not_needed ⇒ start attempted ⇒ stop ≠ not_needed |
| R5-45 | failed | not_needed | done | ROLLED_BACK | - | yes |
| R5-46 | failed | not_needed | failed | ATTENTION | candidate_not_stopped:<cause> | yes |
| R5-47 | failed | not_needed | timeout | ATTENTION | candidate_not_stopped:timeout | yes |
| R5-48 | failed | not_needed | not_needed | ROLLED_BACK | - | no: contain ≠ not_needed ⇒ start attempted ⇒ stop ≠ not_needed |
| R5-49 | timeout | restored | done | ROLLED_BACK | - | yes |
| R5-50 | timeout | restored | failed | ATTENTION | candidate_not_stopped:<cause> | yes |
| R5-51 | timeout | restored | timeout | ATTENTION | candidate_not_stopped:timeout | yes |
| R5-52 | timeout | restored | not_needed | ROLLED_BACK | - | no: contain ≠ not_needed ⇒ start attempted ⇒ stop ≠ not_needed |
| R5-53 | timeout | failed | done | ATTENTION | route_not_restored:<cause> | yes |
| R5-54 | timeout | failed | failed | ATTENTION | route_not_restored:<cause>,candidate_not_stopped:<cause> | yes |
| R5-55 | timeout | failed | timeout | ATTENTION | route_not_restored:<cause>,candidate_not_stopped:timeout | yes |
| R5-56 | timeout | failed | not_needed | ATTENTION | route_not_restored:<cause> | no: contain ≠ not_needed ⇒ start attempted ⇒ stop ≠ not_needed |
| R5-57 | timeout | timeout | done | ATTENTION | route_not_restored:timeout | yes |
| R5-58 | timeout | timeout | failed | ATTENTION | route_not_restored:timeout,candidate_not_stopped:<cause> | yes |
| R5-59 | timeout | timeout | timeout | ATTENTION | route_not_restored:timeout,candidate_not_stopped:timeout | yes |
| R5-60 | timeout | timeout | not_needed | ATTENTION | route_not_restored:timeout | no: contain ≠ not_needed ⇒ start attempted ⇒ stop ≠ not_needed |
| R5-61 | timeout | not_needed | done | ROLLED_BACK | - | yes |
| R5-62 | timeout | not_needed | failed | ATTENTION | candidate_not_stopped:<cause> | yes |
| R5-63 | timeout | not_needed | timeout | ATTENTION | candidate_not_stopped:timeout | yes |
| R5-64 | timeout | not_needed | not_needed | ROLLED_BACK | - | no: contain ≠ not_needed ⇒ start attempted ⇒ stop ≠ not_needed |
| R5-65 | not_needed | restored | done | ROLLED_BACK | - | no: contain not_needed ⇔ start not attempted ⇔ stop not_needed; route switched ⇒ start attempted |
| R5-66 | not_needed | restored | failed | ATTENTION | candidate_not_stopped:<cause> | no: contain not_needed ⇔ start not attempted ⇔ stop not_needed; route switched ⇒ start attempted |
| R5-67 | not_needed | restored | timeout | ATTENTION | candidate_not_stopped:timeout | no: contain not_needed ⇔ start not attempted ⇔ stop not_needed; route switched ⇒ start attempted |
| R5-68 | not_needed | restored | not_needed | ROLLED_BACK | - | no: contain not_needed ⇔ start not attempted ⇔ stop not_needed; route switched ⇒ start attempted |
| R5-69 | not_needed | failed | done | ATTENTION | route_not_restored:<cause> | no: contain not_needed ⇔ start not attempted ⇔ stop not_needed; route switched ⇒ start attempted |
| R5-70 | not_needed | failed | failed | ATTENTION | route_not_restored:<cause>,candidate_not_stopped:<cause> | no: contain not_needed ⇔ start not attempted ⇔ stop not_needed; route switched ⇒ start attempted |
| R5-71 | not_needed | failed | timeout | ATTENTION | route_not_restored:<cause>,candidate_not_stopped:timeout | no: contain not_needed ⇔ start not attempted ⇔ stop not_needed; route switched ⇒ start attempted |
| R5-72 | not_needed | failed | not_needed | ATTENTION | route_not_restored:<cause> | no: contain not_needed ⇔ start not attempted ⇔ stop not_needed; route switched ⇒ start attempted |
| R5-73 | not_needed | timeout | done | ATTENTION | route_not_restored:timeout | no: contain not_needed ⇔ start not attempted ⇔ stop not_needed; route switched ⇒ start attempted |
| R5-74 | not_needed | timeout | failed | ATTENTION | route_not_restored:timeout,candidate_not_stopped:<cause> | no: contain not_needed ⇔ start not attempted ⇔ stop not_needed; route switched ⇒ start attempted |
| R5-75 | not_needed | timeout | timeout | ATTENTION | route_not_restored:timeout,candidate_not_stopped:timeout | no: contain not_needed ⇔ start not attempted ⇔ stop not_needed; route switched ⇒ start attempted |
| R5-76 | not_needed | timeout | not_needed | ATTENTION | route_not_restored:timeout | no: contain not_needed ⇔ start not attempted ⇔ stop not_needed; route switched ⇒ start attempted |
| R5-77 | not_needed | not_needed | done | ROLLED_BACK | - | no: contain not_needed ⇔ start not attempted ⇔ stop not_needed; route switched ⇒ start attempted |
| R5-78 | not_needed | not_needed | failed | ATTENTION | candidate_not_stopped:<cause> | no: contain not_needed ⇔ start not attempted ⇔ stop not_needed; route switched ⇒ start attempted |
| R5-79 | not_needed | not_needed | timeout | ATTENTION | candidate_not_stopped:timeout | no: contain not_needed ⇔ start not attempted ⇔ stop not_needed; route switched ⇒ start attempted |
| R5-80 | not_needed | not_needed | not_needed | ROLLED_BACK | - | yes |
