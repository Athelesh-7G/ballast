# Ballast correctness invariants

Purpose: invariants BI-1…BI-13, where "each invariant is a function in `core/invariants.c` that takes a world snapshot and returns pass/fail with a reason" (plan §8). B1 places the functions in `core/src/invariants.c`; their exact predicates are `docs/SPEC.md` §13, which is the authority. This file records the classification and where each invariant is checked.

Status: B1 (Prompt 18 rev 2 S5 + rev 3 R6). Evidence class of every check in B1: **E-H (host)**.

## API (SPEC §13)

- Each invariant returns `PASS`, `FAIL` or `NOT_EVALUABLE`, with a reason code; BI-11 can also return `PASS_WITH_UNKNOWN` (B2, Q-44): a distinct result, never counted as PASS.
- The summary over BI-1…BI-13 returns separate counts `pass`, `fail`, `not_evaluable`, `pass_with_unknown` and `complete = (not_evaluable == 0)`.
- "All invariants verified" may be claimed **only if** `fail == 0`, `pass_with_unknown == 0` and `complete`. A NOT_EVALUABLE or PASS_WITH_UNKNOWN result is never counted as a pass; zero FAIL never means that everything was confirmed.
- A CORE-EXECUTABLE invariant whose inputs are missing (for example, no observed world for BI-1 and BI-11) returns NOT_EVALUABLE.

## Classification

The classes must match `docs/SPEC.md` §13 and `docs/TRACE.md` ("B1 BI-n → classification"); `scripts/check-spec-trace.py` checks the SPEC and TRACE tables against each other.

- **CORE-EXECUTABLE:** checked by the core on a step (pre-state, event, post-state, output), or on an observed world snapshot.
- **SPECIFIED-LATER:** the interface exists in B1, and the predicate needs recovery (step C/D/E).
- **EXTERNAL:** needs bytes, process structure or text outside the core.

| BI | plan §8 statement (abbreviated) | classification | where it is checked |
|---|---|---|---|
| BI-1 | at most one version authoritative; exactly one except proxy CLOSED | CORE-EXECUTABLE | `core/src/invariants.c`, observed world |
| BI-2 | promotion needs fresh, complete, all-PASS evidence and a satisfied hold-down | CORE-EXECUTABLE | `core/src/invariants.c`, step predicate |
| BI-3 | UNKNOWN never becomes PASS without a new fresh sample | CORE-EXECUTABLE | `core/src/invariants.c`, step predicate |
| BI-4 | last-known-good not deleted before the window expires and COMMITTED is journaled | CORE-EXECUTABLE | `core/src/invariants.c`, step predicate |
| BI-5 | promotion not journaled successful before the route is confirmed | CORE-EXECUTABLE | `core/src/invariants.c`, step predicate |
| BI-6 | every terminal decision durable before it is externally reported | CORE-EXECUTABLE | `core/src/invariants.c`, step predicate |
| BI-7 | recovery reconciles intent with actual state; a completed recovery yields nothing and an interrupted one converges with an identical result | CORE-EXECUTABLE | `core/src/invariants.c`, recovery-step predicate on `core_recover` (SPEC §12.8 RV, §13; DR-C1 (a), C-11; restated for Q-57 (b) in C-16, sections below); (2) convergence: P-7 crash-point sweep and the step C comparison; the actual-state part (plan §7.3 steps 2–3, CP-1…CP-18): steps D/E |
| BI-8 | any failed or uncertain transition fails closed, never promotes | CORE-EXECUTABLE | `core/src/invariants.c`, step predicate |
| BI-9 | journal append-only, sequence monotonic, CRC chain valid | EXTERNAL | B2 journal-record parser and fuzzing; step D journal adapter |
| BI-10 | rollback path independent of candidate, console, AI | EXTERNAL | step D supervisor structure, F-16, mutant M-09 |
| BI-11 | after ROLLED_BACK previous routed and candidate stopped, or ATTENTION with the exact shortfall | CORE-EXECUTABLE | `core/src/invariants.c`, observed world, observation-based (rev 3 R6; B2 Q-44, Q-46; section below) |
| BI-12 | every number the explainer or console states exists in the journal | EXTERNAL | explainer and console tests (steps D/G) |
| BI-13 | no candidate imported or activated unless CHECK passed for this update | CORE-EXECUTABLE | `core/src/invariants.c`, step predicate |

## What B1 does not establish

- **Core scope.** A PASS from a CORE-EXECUTABLE invariant in B1 is evidence about the core on the host only (E-H). It is not evidence about the QNX adapters, the journal bytes or the proxy.
- **Outside the core.** BI-9, BI-10 and BI-12 are NOT_EVALUABLE in the core. They must be shown by the steps named above before any claim about them. BI-7 is evaluated by the core only on a recovery step (since C-11) and only against the journal input; its actual-state part must be shown in steps D/E before any claim about it.

## B1 implementation (E-H)

`core/src/invariants.c` implements the predicates of SPEC §13; tests in `core/tests/test_core_invariants.c` (registered in `docs/TRACE.md`, "B1 core tests"). For each CORE-EXECUTABLE invariant a PASS case comes from a real step and a FAIL case from a forged snapshot; the summary over every step of the three SPEC §14 examples (129 steps) has `fail = 0`.

NOT_EVALUABLE reasons returned by the core:

| reason | when |
|---|---|
| `SPECIFIED_LATER` | no invariant since C-11 (it was BI-7 until the recovery decision DR-C1 (a); the value is kept, never returned) |
| `NO_RECOVERY` | BI-7 on a snapshot without a recovery input (every `core_step` snapshot; C-11) |
| `EXTERNAL` | BI-9, BI-10, BI-12, always |
| `NO_WORLD` | BI-1, BI-11 without an observed world snapshot |
| `NO_STEP` | a step invariant (BI-2, 3, 4, 5, 6, 8, 13) without the before/after states, event and output (so also on a recovery snapshot, which has no event); BI-11 without the after state; BI-7 with a recovery input but without the output or the after state |
| `BAD_ID` | an id outside 1…13 |
| `POLICY_READINESS_ONLY` | BI-2 and BI-8 in a state with `policy_mode = readiness_only` (B2, decision D9; SPEC §13, Q-37): their predicates name the protected functions, which that policy does not consult. Never PASS, never skipped |

Hence one snapshot gives at most 9 PASS (with an observed world) or 7 PASS (without), and `complete = 0`, `verified = 0` in B1.

PASS_WITH_UNKNOWN reasons (B2, Q-44):

| reason | when |
|---|---|
| `UNCONFIRMED_ITEM` | BI-11 in ATTENTION, sound and complete, with at least one UNCONFIRMED item (a `timeout` or `error` shortfall), whether or not the world has that leftover |

## B2 additions (E-H)

- **D9 (`policy_mode`):** under `readiness_only` BI-2 and BI-8 return NOT_EVALUABLE with reason `POLICY_READINESS_ONLY` (table above). The other invariants are evaluated as under `full`.
- **D8 (`vehicle_mode` member):** for a restricted manifest BI-2 and BI-8 include the `vehicle_mode` member of P (SPEC §10, §13).
- **Q-42 (candidate evidence epoch, SPEC T-17, T-81):** re-subscribing `candidate_ready`, `candidate_alive` and `candidate_priority` at VALIDATE entry can only turn a candidate signal from PASS into UNKNOWN (`awaiting_first_sample`), never UNKNOWN into PASS, so BI-3 is unaffected; BI-2 and BI-8 judge P and C with the epoch's evidence only (a sample taken before VALIDATE entry is stale). No invariant predicate changes.
- **D7:** no recovery function is declared, so BI-7 stays SPECIFIED-LATER. *Superseded by C-11 (below).*
- **BI-9 (EXTERNAL):** the B2 journal codec and reader (`docs/JOURNAL_FORMAT.md`, rules J-n) check append-only order, monotonic sequence and the CRC chain on journal bytes, on the host. This is evidence for the codec, not for the `/data` journal on QNX (step D).
- **BI-1, BI-11:** the B2 simulator provides an observed world (`docs/SIM_SPEC.md`), so these are evaluable in simulator runs. In the core's own tests without a world they stay NOT_EVALUABLE (`NO_WORLD`).
- **BI-11, observation-based (Q-44, Q-41, Q-46 decided by the user, PROMPT 19-D).** A shortfall is a claim about what the core knows, not an equality with the world. Items: route and stop (SPEC §8.1). Each item of the terminal record is
  - **CONFIRMED** when an `out=1` completion observed its state: route `restored`; stop `graceful_done` or `done`; or a `mismatch` shortfall (the completion observed the leftover);
  - **UNCONFIRMED** when it was resolved as `timeout` (no completion by the deadline) or `failed` with cause `error` (an `out=2` completion carries no observation, SPEC §5.3; its `backend` / `running` fields are never read), including an item whose confirming completion arrived late (after the item's timeout DONE or after the terminal record) and was discarded by SPEC §12.3 rows 4 and 6 (fail-closed, Q-46);
  - **not applicable** when `not_needed` (never attempted).

  Only action completions count as confirmations; samples such as `route_confirmed` or `candidate_alive` do not. World leftovers: route `authoritative[PREV] ≠ 1`; candidate `candidate_running = 1`.

  | state | FAIL (reason) | PASS_WITH_UNKNOWN (reason) | PASS |
  |---|---|---|---|
  | ROLLED_BACK | world not (`authoritative[PREV] = 1`, `authoritative[CAND] = 0`, `candidate_running = 0`) (`ROLLED_BACK_WORLD_MISMATCH`, unchanged) | never (every item is CONFIRMED or `not_needed`, SPEC §8.3) | otherwise |
  | ATTENTION | (1) soundness: a CONFIRMED item the world contradicts; (2) completeness: a world leftover whose item is `not_needed` (`ATTENTION_SHORTFALL_MISMATCH`) | (3) visibility: sound, complete, and an item is UNCONFIRMED (`UNCONFIRMED_ITEM`), with or without that leftover in the world | sound, complete, every item CONFIRMED or `not_needed` |
  | any other state | — | — | always |

  NOT_EVALUABLE: `NO_WORLD`, `NO_STEP` as before. Scope: the leftovers judged are the two of the SPEC shortfall; the image and container left behind are reported in the terminal record's `left` from history (SPEC §8.1, Q-13) and are not in the §3.11 world snapshot, so BI-11 does not judge them.
  S1 classification of the 111 earlier P-1 failures (seeds 1..2000, both policies): all class A (UNCONFIRMED only), none B, C or D (`docs/SPEC_QUESTIONS.md` Q-44, `results/logs/b2-q44-classify-19d.txt`).

  Counts with the observation-based evaluator (B2-11, E-H, simulated clock, `results/logs/b2-bi11-green.txt`): property P-1 `P-1=0 P-1_pass_with_unknown=31` (seeds 1..100) and `P-1=0 P-1_pass_with_unknown=170` (seeds 1..2000), runs counted over both policies; scenario F-14 (the route restore fails), seed 1, full: `# inv BI-11 pass=530 fail=0 ne=0 pwu=206 UNCONFIRMED_ITEM=206` (before B2-11 the same 736 steps counted `pass=736`). Every scenario trace body (49 ids, both policies, seeds 1..5) is byte-identical to the B2-10 build; only the F-14 footer counts differ.

## C-11: BI-7 executable for recovery (Q-39 / DR-C1 option (a), project lead 2026-12-06)

BI-7 is CORE-EXECUTABLE on a **recovery snapshot**: the snapshot of the `core_recover` step (SPEC §12.8 RV-1 … RV-9),
which carries the recovery input `recovery` (SPEC §3.11), the state after and the output (no event). The check, a
pure function of those members:

1. **Reconciliation with the journal.** If RV-2 holds for the input (no transaction, a terminal record, or an earlier
   recovery's `DECISION rollback` reason `recovery`), the output is empty and the state after is IDLE. Otherwise the
   output is exactly the RV-4 sequence: `J NOTE recovery ref=<last_rec>`, `J DECISION rollback` with reason
   `recovery`, contain and stop `pending` iff a `start` INTENT and route `pending` iff a `route_switch` INTENT, then
   exactly those effects in the order contain, route_restore, stop_graceful, then `J DECISION terminal` ROLLED_BACK iff
   nothing is pending; no `EFF import`, `stage`, `start` or `remove_previous` (RV-6, Q-50). Else FAIL
   `RECOVERY_MISMATCH`.
2. **Idempotence.** The input extended by the step's own journal records (`last_rec` plus the number of `J` actions;
   `has_recovery = 1` if the output holds the `DECISION rollback` reason `recovery`; `has_terminal = 1` if it holds a
   `DECISION terminal`) satisfies RV-2. Else FAIL `RECOVERY_NOT_IDEMPOTENT`. Check 2 is evaluated before check 1 (C-12):
   an output without the recovery DECISION fails as `RECOVERY_NOT_IDEMPOTENT`.

Without a recovery input (every `core_step` snapshot) BI-7 is NOT_EVALUABLE `NO_RECOVERY`; with one but without the
output or the state after, `NO_STEP`. On a recovery snapshot the step invariants that need an event (BI-2 … BI-6,
BI-8, BI-13) are NOT_EVALUABLE `NO_STEP` as before; RV-6 is the recovery's counterpart of BI-4 and BI-13 (no forward
effect at all). What BI-7 does **not** establish: that the effects reach the world (plan §7.3 steps 2–3,
reconciliation with the actual container and proxy state), boot-id and descriptor handling, and a kill during the
recovery rollback (CP-11; decision request Q-57, decided (b) in C-16: section "C-16" below): steps D/E.

## C-16: BI-7 restated (Q-57 option (b), project lead 2026-12-06)

The C-11 check 2 ("the input extended by the step's own records takes no action") no longer holds: a recovery in
progress (SPEC §12.8 RV-10) now re-issues its unfinished effects. BI-7 is restated as two parts:

1. **A completed recovery yields nothing** (CORE-EXECUTABLE, per recovery step): if RV-2 holds for the input (no
   transaction, or a terminal record, a completed recovery's included), the output is empty and the state after is
   IDLE. On every other recovery step the output is exactly, for the input, the RV-4 sequence (no recovery in progress)
   or the RV-10 re-issue set (recovery in progress: no `J` record except, with nothing pending, the `DECISION
   terminal`; `EFF contain` always when a `start` INTENT exists; `EFF route_restore` and `EFF stop_graceful` /
   `EFF stop_forced` by the rollback items' `DONE` records; aids from `max_aid + 1`; state after ROLLBACK, or
   ROLLED_BACK with nothing pending), with no `EFF import`, `stage`, `start` or `remove_previous`; else FAIL
   `RECOVERY_MISMATCH`. Evaluated first: a recovery-in-progress step whose output holds a `NOTE recovery` or a
   `DECISION rollback` is FAIL `RECOVERY_NOT_IDEMPOTENT` (the journal would get a second recovery record sequence).
2. **Convergence, result identical** (PROPERTY over executions): for every crash point inside a recovery (every prefix
   of the records and `DONE`s that the recovery and its effects produce), repeated recovery converges to the terminal
   record, ROLLED_BACK when the effects succeed, and the terminal record's `outcome`, `contain`, `route`, `stop`,
   `shortfall` and `left` equal those of the uninterrupted recovery under the same completions (SPEC RV-7). A single
   snapshot cannot show this; it is checked by P-7's crash-point sweep (every crash point, and chains of two further
   crashes, `docs/SIM_SPEC.md` §12) and by the step C comparison of the "interrupted recovery" source.

NOT_EVALUABLE reasons are unchanged (`NO_RECOVERY`, `NO_STEP`). Not established: that the effects reach the world, the
actual container and proxy state, boot ids and descriptors, and crash timing outside the core: steps D/E.
