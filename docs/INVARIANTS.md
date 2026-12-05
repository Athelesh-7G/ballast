# Ballast correctness invariants

Purpose: invariants BI-1…BI-13, where "each invariant is a function in `core/invariants.c` that takes a world snapshot and returns pass/fail with a reason" (plan §8). B1 places the functions in `core/src/invariants.c`; their exact predicates are `docs/SPEC.md` §13, which is the authority. This file records the classification and where each invariant is checked.

Status: B1 (Prompt 18 rev 2 S5 + rev 3 R6). Evidence class of every check in B1: **E-H (host)**.

## API (SPEC §13)

- Each invariant returns `PASS`, `FAIL` or `NOT_EVALUABLE`, with a reason code.
- The summary over BI-1…BI-13 returns separate counts `pass`, `fail`, `not_evaluable` and `complete = (not_evaluable == 0)`.
- "All invariants verified" may be claimed **only if** `fail == 0` and `complete`. A NOT_EVALUABLE result is never counted as a pass.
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
| BI-7 | recovery reconciles intent with actual state, idempotently | SPECIFIED-LATER | step C explorer (CP-1…CP-18), steps D/E; NOT_EVALUABLE in B1 |
| BI-8 | any failed or uncertain transition fails closed, never promotes | CORE-EXECUTABLE | `core/src/invariants.c`, step predicate |
| BI-9 | journal append-only, sequence monotonic, CRC chain valid | EXTERNAL | B2 journal-record parser and fuzzing; step D journal adapter |
| BI-10 | rollback path independent of candidate, console, AI | EXTERNAL | step D supervisor structure, F-16, mutant M-09 |
| BI-11 | after ROLLED_BACK previous routed and candidate stopped, or ATTENTION with the exact shortfall | CORE-EXECUTABLE | `core/src/invariants.c`, observed world (rev 3 R6) |
| BI-12 | every number the explainer or console states exists in the journal | EXTERNAL | explainer and console tests (steps D/G) |
| BI-13 | no candidate imported or activated unless CHECK passed for this update | CORE-EXECUTABLE | `core/src/invariants.c`, step predicate |

## What B1 does not establish

- **Core scope.** A PASS from a CORE-EXECUTABLE invariant in B1 is evidence about the core on the host only (E-H). It is not evidence about the QNX adapters, the journal bytes or the proxy.
- **Outside the core.** BI-7, BI-9, BI-10 and BI-12 are NOT_EVALUABLE in the core. They must be shown by the steps named above before any claim about them.

## B1 implementation (E-H)

`core/src/invariants.c` implements the predicates of SPEC §13; tests in `core/tests/test_core_invariants.c` (registered in `docs/TRACE.md`, "B1 core tests"). For each CORE-EXECUTABLE invariant a PASS case comes from a real step and a FAIL case from a forged snapshot; the summary over every step of the three SPEC §14 examples (129 steps) has `fail = 0`.

NOT_EVALUABLE reasons returned by the core:

| reason | when |
|---|---|
| `SPECIFIED_LATER` | BI-7, always (recovery: step C/D/E) |
| `EXTERNAL` | BI-9, BI-10, BI-12, always |
| `NO_WORLD` | BI-1, BI-11 without an observed world snapshot |
| `NO_STEP` | a step invariant (BI-2, 3, 4, 5, 6, 8, 13) without the before/after states, event and output; BI-11 without the after state |
| `BAD_ID` | an id outside 1…13 |
| `POLICY_READINESS_ONLY` | BI-2 and BI-8 in a state with `policy_mode = readiness_only` (B2, decision D9; SPEC §13, Q-37): their predicates name the protected functions, which that policy does not consult. Never PASS, never skipped |

Hence one snapshot gives at most 9 PASS (with an observed world) or 7 PASS (without), and `complete = 0`, `verified = 0` in B1.

## B2 additions (E-H)

- **D9 (`policy_mode`):** under `readiness_only` BI-2 and BI-8 return NOT_EVALUABLE with reason `POLICY_READINESS_ONLY` (table above). The other invariants are evaluated as under `full`.
- **D8 (`vehicle_mode` member):** for a restricted manifest BI-2 and BI-8 include the `vehicle_mode` member of P (SPEC §10, §13).
- **Q-42 (candidate evidence epoch, SPEC T-17, T-81):** re-subscribing `candidate_ready`, `candidate_alive` and `candidate_priority` at VALIDATE entry can only turn a candidate signal from PASS into UNKNOWN (`awaiting_first_sample`), never UNKNOWN into PASS, so BI-3 is unaffected; BI-2 and BI-8 judge P and C with the epoch's evidence only (a sample taken before VALIDATE entry is stale). No invariant predicate changes.
- **D7:** no recovery function is declared, so BI-7 stays SPECIFIED-LATER.
- **BI-9 (EXTERNAL):** the B2 journal codec and reader (`docs/JOURNAL_FORMAT.md`, rules J-n) check append-only order, monotonic sequence and the CRC chain on journal bytes, on the host. This is evidence for the codec, not for the `/data` journal on QNX (step D).
- **BI-1, BI-11:** the B2 simulator provides an observed world (`docs/SIM_SPEC.md`), so these are evaluable in simulator runs. In the core's own tests without a world they stay NOT_EVALUABLE (`NO_WORLD`).
- **BI-11 and Q-44 (open):** the B2 property campaign (SIM_SPEC §12) finds BI-11 FAIL whenever a restore or stop is resolved as `failed` or `timeout` (SPEC §8.2) while the observed world is already safe (late or missing completion, or a switch that never took effect): the core reports an ATTENTION shortfall the world does not have. The predicate and the core are unchanged until Q-44 is decided.
