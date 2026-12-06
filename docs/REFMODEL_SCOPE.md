# Reference-model scope: rule inventory (step C, PROMPT 23 C3)

Source: `docs/SPEC.md` (B2 text, `spec=SPEC-B2-D10`), `docs/SPEC_QUESTIONS.md` and `docs/SIM_SPEC.md` only. Every SPEC
rule that produces a **verdict, an action or a state transition**, one line each, with its modelling group. Groups in
priority order for modelling: **1** rollout path (precondition/CHECK, START, VALIDATE with the Q-42 epoch, PROMOTE,
ROLLBACK), **2** evidence (alive/priority/placement/readiness, stale mode D8, policy_mode D9), **3** reaction windows
(F-21, T-18), **4** BI-11 shortfall bookkeeping (CONFIRMED/UNCONFIRMED, PASS_WITH_UNKNOWN), **5** recovery, **6**
everything else. The column "model" says what `tests/ref/refmodel.py` does with the rule (C4): **M** modelled and
compared, **G** a gap (listed in `docs/REFMODEL.md`), **P** PENDING-DECISION (excluded, list at the end).
Placement is not core evidence (SPEC §10, Q-36): its only core rule is the manifest `cpu_affinity` check (M-03).

## Group 1: rollout path

| rule | one line | model |
|---|---|---|
| T-01 | IDLE + START with a valid manifest: `DECISION update_request`, CHECK | M |
| T-02 | IDLE + START with an invalid manifest: `NOTE invalid_manifest`, stay IDLE | M |
| M-03 | §3.3 manifest validity (ranges, mode mask, recheck, cap, `cpu_affinity` in every profile mask, window, max-age relations) | M |
| T-03 | CHECK results all ok and `U(now)`: `DECISION check_passed`, `INTENT import`, IMPORT | M |
| T-04 | a check fails (target, version, digest order): `DECISION reject`, REJECTED | M |
| T-05 | checks ok, not `U(now)`: `HOLD precondition`, CHECK hold | M |
| T-06 | CHECK hold, TICK, `U(now)`: check_passed, INTENT import | M |
| T-07 | CHECK hold, TICK, precondition timeout: REJECTED `precondition_timeout` | M |
| T-08 | CHECK awaiting, TICK, `check_timeout_ms`: REJECTED `check_timeout` | M |
| T-09 | CHECK, JF accepted: REJECTED `journal_failed` | M |
| T-10 | INTENT durable, no precondition hold: EFF, history flag, route switch: `seq_pre`, re-subscribe route | M |
| T-11 | START/PROMOTE INTENT durable, stage in `recheck`, not `U(now)`: `HOLD precondition_changed`, PRE_HOLD | M |
| T-12 | PRE_HOLD, TICK, `U(now)`: `NOTE precondition_restored`, EFF | M |
| T-13 | PRE_HOLD, TICK, precondition timeout: ROLLBACK `precondition_timeout` | M |
| T-14 | forward completion ok: `DONE ok`, awaited := DONE | M |
| T-15 | IMPORT DONE durable: `INTENT stage`, STAGE | M |
| T-16 | STAGE DONE durable: `INTENT start`, subscribe alive, START | M |
| T-17 | START DONE durable: VALIDATE; candidate evidence epoch (ready, alive, priority, route re-subscribed, flags cleared) | M |
| T-20 | JF accepted or awaited-record deadline in IMPORT … WATCH: ROLLBACK `journal_failed` / `journal_timeout` | M |
| T-28 | VALIDATE TICK, P all PASS, `hold_since` none: `hold_since := now` | M |
| T-30 | VALIDATE TICK, P all PASS for `hold_down_s`, recheck ok: `DECISION promote`, `INTENT route_switch`, PROMOTE | M |
| T-31 | as T-30 with PROMOTE in `recheck`, not `U(now)`: `HOLD precondition_changed` | M |
| T-32 | VALIDATE precondition hold, `U(now)`, no promotion: `NOTE precondition_restored` | M |
| T-33 | VALIDATE precondition hold timed out: ROLLBACK `precondition_timeout` | M |
| T-34 | route switch ok, no mode change: `DONE route_switch ok`, DONE_WAIT | M |
| T-35 | DONE route_switch durable: `REPORT promotion_successful`, WATCH | M |
| T-36 | route switch ok, mode sequence changed to a disallowed mode: ROLLBACK `mode_changed_at_switch` | M |
| T-37 | route switch failed: `DONE failed`, `HOLD route_switch_failed`, ROLLBACK `route_switch_failed` | M |
| T-38 | route switch deadline: `DONE timeout`, HOLD, ROLLBACK `action_timeout` | M |
| T-39 | PROMOTE TICK: VALIDATE causes T-21 … T-25, T-69 apply | M |
| T-40 | PROMOTE DONE_WAIT TICK, mode not allowed: ROLLBACK `mode_left_allowed` | M |
| T-43 | WATCH TICK, mode not allowed: ROLLBACK `mode_left_allowed` | M |
| T-46 | WATCH TICK, C all PASS for `rollback_window_s` (and since `t_watch`): `DECISION commit`, `INTENT remove_previous` | M |
| T-47 | COMMITTED, remove INTENT durable: EFF remove_previous | M |
| T-48 | COMMITTED remove completion or deadline: `DONE`, `NOTE remove_previous_failed` if not ok | M |
| T-49 | rollback entry: abandon forward effect, `DECISION rollback`, EFF contain / route_restore / stop_graceful by history (§8.1) | M |
| T-50 | contain completion or deadline: `DONE contain` | M |
| T-51 | route restore completion or deadline: `DONE route_restore` | M |
| T-52 | graceful stop observed stopped: `graceful_done` | M |
| T-53 | graceful stop failed or deadline: `DONE`, exactly one EFF stop_forced | M |
| T-54 | forced stop completion or deadline: `DONE stop_forced` | M |
| T-55 | every item resolved, route ok, stop ok: (`NOTE containment_not_effective`), `DECISION terminal ROLLED_BACK` | M |
| T-56 | every item resolved, otherwise: `DECISION terminal ATTENTION` with the shortfall | M |
| T-81 | Q-42 guard: candidate-scoped sample with `ts < t_sub` of the epoch is `stale_sample`; `ts = t_sub` counts | M |
| §7.1 | step order: time check, pre-check T-29, dispatch, post-check, emit | M |
| §7.2 | TICK order: journal deadline, effect deadlines by aid, state rules, terminal check, T-58; first state change ends the rows | M |
| §7.3 | emission order: journal records, effects in class order, the ignored-event NOTE, REPORTs; record ids in output order | M |
| §7.4 | rollback-cause priority (Q-25, Q-34) | M |
| §8.1 | entry statuses from the history flags; `left` from import/stage history | M |
| §8.2 | progress table (contain, route, graceful then one forced stop) | M |
| §8.3 | terminal decision and shortfall order (route, then stop) | M |
| App. A | outcome table R5-01 … R5-80 (reachable rows through `step`) | M |
| §12.1 | `aid` from `next_aid` (forward at INTENT, rollback at emission), `rec` from `next_rec` | M |
| §12.2 | one forward effect at a time; abandoned at rollback; no DONE for an abandoned action | M |
| §12.3 | completion classes rows 1 … 9 (first match) | M |
| §12.5 | JD / JF acceptance and classification; rows waiting on durability | M |
| §5.3 | completion → result per kind; invalid `out` / `running` values | M |
| §11 | rollback measured values (`what fn m1 m2 m3`) per reason | M |

## Group 2: evidence

| rule | one line | model |
|---|---|---|
| §9.1 | status of a signal at `now`: rules 1 … 5 (UNKNOWN reasons, freshness `age < max_age`) | M |
| §9.3 | sample processing order: ROLLBACK/terminal silent, future, invalid, not subscribed, stale, value; age check | M |
| §9.3-mode | mode samples: future, invalid, `mode_stale`, newer applied; CHECK and route-switch re-read update | M |
| §3.6 | `U(now)`; restricted manifest; mode stale `≥ mode_max_age_ms`; HOLD reason `mode_not_allowed` / `mode_unavailable` | M |
| §10 | aggregation; P, C; `vehicle_mode` member (restricted); `P_R`, `C_R` (D9) | M |
| T-21 | VALIDATE TICK, a member of P FAIL: ROLLBACK `evidence_fail` with the stored values | M |
| T-26 | VALIDATE TICK, P has an UNKNOWN, new hold key: `HOLD unknown what fn reason` | M |
| T-27 | VALIDATE TICK, no UNKNOWN, hold set: `NOTE hold_cleared` | M |
| T-29 | VALIDATE / WATCH pre- and post-check: a member not PASS resets `hold_since` / `cpass_since` | M |
| T-41 | WATCH TICK, a member of C FAIL: ROLLBACK `evidence_fail` | M |
| T-45 | WATCH TICK, off-CPU function not PASS, not noted: `NOTE offcpu_not_pass`, masks | M |
| T-71 | VALIDATE, restricted, mode stale: `HOLD unknown what=vehicle_mode` | M |
| T-72 | WATCH, restricted, mode stale: `cpass_since := none` | M |
| T-73 | stale (allowed) mode at a precondition: reason `mode_unavailable` | M |
| T-74 | unrestricted manifest: mode age never consulted | M |
| T-76 | restricted manifest with `mode_max_age_ms` not below the timeouts: `NOTE invalid_manifest` | M |
| T-77 | readiness_only in VALIDATE / PROMOTE: `P_R` | M |
| T-78 | readiness_only in WATCH: `C_R` | M |
| T-79 | readiness_only: the listed rules apply unchanged | M |

## Group 3: reaction windows (F-21, T-18)

| rule | one line | model |
|---|---|---|
| §9.2 | timer origin (`last_fresh` else `t_sub`), subscriptions (INIT, T-16, T-17, T-10), outcome thresholds `≥` at the first TICK | M |
| T-18 | forward completion failed (start `running=0` = `candidate_crash`): `DONE failed`, ROLLBACK | M |
| T-19 | forward effect deadline: `DONE timeout`, ROLLBACK `action_timeout` | M |
| T-22 | VALIDATE: co-located function `el ≥ unknown_reaction_ms`: ROLLBACK `protected_evidence_unknown` | M |
| T-23 | VALIDATE: off-CPU function `el ≥ evidence_timeout_s`: ROLLBACK `offcpu_protected_unknown` | M |
| T-24 | VALIDATE: `el(candidate_ready) ≥ readiness_timeout_s`: ROLLBACK `readiness_timeout` | M |
| T-25 | VALIDATE: alive / priority / route `el ≥ evidence_timeout_s`: ROLLBACK `evidence_unavailable` | M |
| T-42 | WATCH: co-located function `el ≥ unknown_reaction_ms`: ROLLBACK `protected_evidence_unknown` | M |
| T-44 | WATCH: ready / alive / priority / route `el ≥ watch_evidence_timeout_s`: ROLLBACK `watch_evidence_unavailable` | M |
| T-69 | VALIDATE (PROMOTE via T-39): restricted, `now − mode_ts ≥ evidence_timeout_s`: ROLLBACK `mode_unavailable` | M |
| T-70 | WATCH: restricted, `now − mode_ts ≥ watch_evidence_timeout_s`: ROLLBACK `mode_unavailable` | M |
| Q-43(a) | F-21 window of a protected heartbeat: [max(`t_sub` + reaction, VALIDATE entry), +5 ms] (a reading of the plan window; no extra core rule) | M (via T-22) |

## Group 4: BI-11 shortfall bookkeeping

| rule | one line | model |
|---|---|---|
| §8.3-obs | CONFIRMED (an `out=1` observation: restored, graceful_done/done, mismatch) vs UNCONFIRMED (`timeout`, `error`) | M |
| §12.3 r4/r6 | a completion after the item's timeout DONE or after the terminal record is discarded (Q-46) | M |
| BI-11 | ROLLED_BACK world check; ATTENTION soundness, completeness, visibility (PASS_WITH_UNKNOWN `UNCONFIRMED_ITEM`) | M (compared with the C evaluator on explorer worlds) |
| §13-sum | summary counts; PASS_WITH_UNKNOWN never a pass | G (C evaluator only) |

## Group 5: recovery

| rule | one line | model |
|---|---|---|
| Q-39 | recovery mapping from the journal to a recovery action: SPEC §12.8 RV-1 … RV-9 (`core_recover`; DR-C1 (a), C-11; was P = PD-1) | M |
| BI-7 | recovery reconciliation with the journal and idempotence (CORE-EXECUTABLE for recovery since C-11; was P = PD-1) | M |
| Q-57 | crash during recovery: a recovery in progress re-issues its unfinished rollback effects without a new NOTE or DECISION (SPEC §12.8 RV-10, RV-7; BI-7 restated; decided (b) 2026-12-06, C-16; modelled in C-17) | M |
| Q-50 | ROLLBACK never removes or re-creates the previous container object (SPEC §8.1, decided 2026-12-06, DR-C2 (c)): no `import`/`stage`/`start`/`remove_previous` in ROLLBACK; the restart of a stopped PREV is the step D adapter's (Q-55) | M (core part; the adapter part is outside the core) |

## Group 6: everything else

| rule | one line | model |
|---|---|---|
| T-57 | terminal record durable, not reported, journal not broken: `REPORT` | M |
| T-58 | terminal, unreported after `journal_timeout_ms`: `NOTE report_blocked` once | M |
| T-59 | `now < last_now` / `now > NOW_MAX_US`: ignored NOTE | M |
| T-60 | sample/mode stale, future, invalid, not subscribed: ignored NOTE | M |
| T-61 | completion not processed (§12.3 class): ignored NOTE | M |
| T-62 | JD/JF duplicate, unknown, conflicting: ignored NOTE | M |
| T-63 | START outside IDLE, CHECK outside awaiting, repeated CUNAV, CUNAV terminal, unused event: ignored NOTE | M |
| T-64 | first CUNAV in a non-terminal state: `NOTE containment_unavailable` | M |
| T-65 | JF accepted in ROLLBACK or terminal: `NOTE journal_failed`, journal broken | M |
| T-66 | capacity exceeded: `E_CAPACITY`, state unchanged | G (unreachable with `act_cap = 16`, §12.7) |
| T-67 | event type outside 1 … 9: `NOTE unexpected_event`, `EV n now <type>` | M |
| T-68 | NULL argument to a public function | G (API level, not an event sequence) |
| T-75 | `core_init` refuses `policy_mode` or `mode_max_age_ms` out of range | G (driver uses valid configurations) |
| T-80 | INIT trace line names `policy=readiness_only` | M |
| §3.2 / §3.4 | profile set and configuration validity at `core_init` (`E_CONFIG`) | G (as T-75) |
| §12.4 | at most one ignored NOTE per step; `ignored_note_cap`; `ignored_events`, `ignored_suppressed` | M |
| §12.6 | reporting gate (BI-6) | M |
| §12.8 | NULL-argument results of the query functions | G (as T-68) |
| §14.1 | canonical decision trace format | M |
| BI-1 … BI-6, BI-8, BI-13 | CORE-EXECUTABLE step and world predicates | G (C evaluator run on every explored step; not re-derived) |
| BI-9, BI-10, BI-12 | EXTERNAL | G (NOT_EVALUABLE in the core) |
| §7.5 | canonical delivery order of same-`now` events | G (a property of the event source; the model takes the delivered order) |

Counts (rules listed above, by group; generated by `grep` over this file in `results/logs/stepc-c3-counts.txt`, as of C3; since C-9 the Q-50 row is M, was P; since C-11 the Q-39 and BI-7 rows are M, were P).

## PENDING-DECISION

Behaviour on this list stays **out** of the model comparison, the explorer's pass/fail claims and the mutant kill
claims until the user approves the decision. An unresolved question is never turned into implemented behaviour.

| id | behaviour | decision request | effect on step C |
|---|---|---|---|
| PD-2 | ROLLBACK and the previous container object (P-A9-1): the **adapter** part only | Q-50 DECIDED 2026-12-06 (DR-C2 (c)); adapter rule = step D item Q-55 | the core part (SPEC §8.1) is modelled (Group 5 row Q-50); the adapter part is step D; nothing excluded from the comparison |

Removed 2026-12-06 (C-11; decided by the project lead, DR-C1 option (a)): PD-1 (recovery after a supervisor crash, Q-39
mapping, BI-7). Recovery is SPEC §12.8 RV-1 … RV-9 now; Group 5 rows Q-39 and BI-7 are M (modelled in C-13).

Removed 2026-12-06 (C-9; decided by the project lead, DR-C3 option (a)): PD-3 (Q-51, SPEC §3.6), PD-4 (Q-52, T-32),
PD-5 (Q-53, §9.3 `route_confirmed`), PD-6 (Q-54, T-63). They are SPEC rules now, modelled and compared like every
other M rule; the model no longer tags them and the explorer no longer excludes them.

SPEC ambiguities found while writing the model or classifying divergences are added here with their decision
request, and the sequences that exercise them are tagged and reported apart.
