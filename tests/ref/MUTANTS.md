# Step C fixed mutant list (PROMPT 23 C6)

Written **before** any mutant was run; the list is not extended after the results (PROMPT 23 C6). Twelve mutants
from the decision points of groups 1-4 (M13-M16, group 5 recovery, appended before any of them was run, PROMPT 25 R4; M17-M19, group 5 recovery in progress, appended before any of them was run, PROMPT 26 Q5) (`docs/REFMODEL_SCOPE.md`; none on the PENDING list). Each is one mechanical
string replacement in a **copy** of the committed tree (`git archive HEAD` into a `mktemp -d` directory); the
committed core is never edited. `tests/ref/mutants.sh` reads the block below (single source), checks that the `-`
text occurs exactly once in the named file, applies the `+` text (`\n` = newline) and runs:

- **(i)** the existing tests: `make test-core` (core unit tests), `build/host/sim/test_sim_scenarios`,
  `make sim-golden`, `make props` (property tests P-1 … P-6 over seeds 1..100);
- **(ii)** the model comparison and the exploration: `make ref-check`.

A mutant is KILLED-BY (i) and/or (ii) when that suite fails; SURVIVED otherwise. A survivor gets an equivalence
argument or a new killing test (written first, in the real suite). Core source lines read to write this list are
recorded in `docs/REFMODEL.md` (after the C4 draft and the C5 explorer; nothing in the model was changed from them).

Revision before any run (same mutation, compilable form): the first `+` text of M06 (`return 0;`) and M08
(`return 1 ||`) left a parameter unused, which fails the `-Werror` build (a compile failure is not a kill). Both now
keep the original expression behind a constant (`0 && …`, `1 || …`): same behaviour, compiles. Found by compiling each
mutated file alone with the core flags; no test had run.

```mutants
M01 core/src/evidence.c G2 boundary flip: §9.3 / Q-1 fresh PASS needs age < max_age (stale at age = max_age)
- } else if (g->has_fresh && now_us - g->last_fresh_us < ma) {
+ } else if (g->has_fresh && now_us - g->last_fresh_us <= ma) {
M02 core/src/core.c G3 F-21 window-end off-by-one: T-22 / T-42 co-located function el >= unknown_reaction_ms
-             if (el >= thr) {\n                set_cause(k, CORE_R_PROTECTED_EVIDENCE_UNKNOWN
+             if (el > thr) {\n                set_cause(k, CORE_R_PROTECTED_EVIDENCE_UNKNOWN
M03 core/src/evidence.c G2 boundary flip: §9.3 candidate_priority FAIL iff b > priority_cap
- v = e->b > s->man.priority_cap ? CORE_FAIL : CORE_PASS;
+ v = e->b >= s->man.priority_cap ? CORE_FAIL : CORE_PASS;
M04 core/src/evidence.c G1 removed guard: Q-42 epoch, a first sample counts only if ts >= t_sub (T-81)
- (!g->has_fresh && e->ts_us < g->t_sub_us)
+ (!g->has_fresh && 0)
M05 core/src/core.c G1 removed epoch restart at VALIDATE: T-17 re-subscribes candidate_alive and candidate_ready
-                 cx_subscribe(s, CORE_SIG_ALIVE, c->now);\n                cx_subscribe(s, CORE_SIG_READY, c->now);
+                 (void)0;\n                (void)0;
M06 core/src/evidence.c G2 removed guard: D8 stale mode (restricted, now - mode_ts >= mode_max_age_ms)
- return cx_restricted(s) && s->mode_known && now - s->mode_ts_us >= cx_ms(s->cfg.mode_max_age_ms);
+ return 0 && cx_restricted(s) && s->mode_known && now - s->mode_ts_us >= cx_ms(s->cfg.mode_max_age_ms);
M07 core/src/evidence.c G2 negated guard: an UNKNOWN observation (Q-4) holds the signal UNKNOWN
-         if (g->unk_obs) {
+         if (0) {
M08 core/src/evidence.c G2 readiness_only branch (D9): priority and protected functions not consulted
- return s->cfg.policy_mode != CORE_POLICY_READINESS_ONLY ||
+ return 1 || s->cfg.policy_mode != CORE_POLICY_READINESS_ONLY ||
M09 core/src/invariants.c G4 BI-11: a timeout shortfall item is UNCONFIRMED (Q-44)
- if (short_cause == CORE_CAUSE_TIMEOUT || short_cause == CORE_CAUSE_ERROR)
+ if (short_cause == CORE_CAUSE_ERROR)
M10 core/src/invariants.c G4 BI-11: an error (out=2) shortfall item is UNCONFIRMED (Q-44)
- if (short_cause == CORE_CAUSE_TIMEOUT || short_cause == CORE_CAUSE_ERROR)
+ if (short_cause == CORE_CAUSE_TIMEOUT)
M11 core/src/core.c G4 removed guard: §12.3 row 4, a completion in a terminal state is late and discarded (Q-46)
- if (cx_terminal(s->state) && !(a->kind == CORE_K_REMOVE_PREVIOUS && a->status == CORE_AS_OUTSTANDING)) {
+ if (0) {
M12 core/src/core.c G3 T-18 crash detection: start out=1 with running=0 is candidate_crash, not success
- uint32_t ok = e->out == 1u && (a->kind != CORE_K_START || e->running == 1u);
+ uint32_t ok = e->out == 1u;
M13 core/src/recover.c G5 negated: §12.8 RV-2 (b) a terminal record means no action (shared predicate, also used by the BI-7 evaluator)
- return !in->has_tx || in->has_terminal || in->has_recovery;
+ return !in->has_tx || !in->has_terminal || in->has_recovery;
M14 core/src/recover.c G5 removed guard: §12.8 RV-3 / RV-4 route_restore only iff a route_switch INTENT
- w.route_switch_attempted = (m >> CORE_K_ROUTE_SWITCH) & 1u;
+ w.route_switch_attempted = 1u;
M15 core/src/recover.c G5 removed guard: §12.8 RV-3 / RV-4 contain and stop_graceful only iff a start INTENT
- w.start_attempted = (m >> CORE_K_START) & 1u;
+ w.start_attempted = 1u;
M16 core/src/recover.c G5 commit_lost_by_design treated as terminal: §12.8 RV-5 / RV-9 (J-28 facts cannot tell WATCH from a lost commit, so the mutant takes a route_switch INTENT as terminal, in the entry only)
- if (!cx_recovery_no_action(in)) {
+ if (!cx_recovery_no_action(in) && !((in->intent_mask >> CORE_K_ROUTE_SWITCH) & 1u)) {
M17 core/src/recover.c G5 re-issue branch removed: §12.8 RV-10 back to Q-57 option (a), a recovery in progress yields nothing (shared predicate, also used by the BI-7 evaluator)
- return !in->has_tx || in->has_terminal;
+ return !in->has_tx || in->has_terminal || in->has_recovery;
M18 core/src/recover.c G5 DONE ignored: §12.8 RV-10 route_restore and stop_graceful re-issued even when their DONE exists
- const core_rb_done_t *rr = &in->route_restore, *sg = &in->stop_graceful, *sf = &in->stop_forced;
+ static const core_rb_done_t none = {0, 0, 0};\n    const core_rb_done_t *rr = &none, *sg = &none, *sf = &in->stop_forced;
M19 core/src/recover.c G5 contain skipped: §12.8 RV-10 contain treated as done when a later rollback DONE exists (J-28 carries no DONE contain by design, RV-1; with completions in issue order contain's DONE precedes them)
- s->rb_contain = s->start_attempted ? CORE_CT_PENDING : CORE_CT_NOT_NEEDED; /* always re-applied */
+ s->rb_contain = !s->start_attempted ? CORE_CT_NOT_NEEDED : (rr->present || sg->present || sf->present) ? CORE_CT_DONE : CORE_CT_PENDING; /* always re-applied */
```

## Results (appended after the run; the list above is unchanged: sha256 as recorded in `results/logs/stepc-progress.txt`)

Kill table and the deciding failing checks: `results/logs/stepc-c6-mutants.txt` (baseline M00 passed both suites).
12 of 12 KILLED-BY (i) the existing tests (each by `make test-core`, the first command of the suite); 9 of 12 also
KILLED-BY (ii) the model comparison + exploration. No survivor, so no equivalence argument or new test was needed.
(ii) alone does not kill M01 (freshness boundary), M02 (F-21 window end) and M04 (Q-42 `ts ≥ t_sub` guard): the
explorer's time grid never puts a sample age exactly at `max_age` / `unknown_reaction_ms`, and its samples are never
older than the epoch's `t_sub`. That is a coverage limit of (ii), reported, not fixed in step C.

Re-check after the explorer's boundary symbols (PROMPT 23-B D4, C-10; suite (ii) only on M01, M02, M04, the list
above unchanged; appended to `results/logs/stepc-c6-mutants.txt`): M01, M02 and M04 are now **KILLED-BY (ii)** (explorer
DIVERGENCEs). The other 9 were not re-run; the new alphabet contains the old one (same roots, prefixes and depth), so
their C6 kills by (ii) stand (SUPPORTED INFERENCE, not re-measured).


Group 5 recovery (PROMPT 25 R4, C-14; M13-M16 appended to the list before any of them ran, sha256 in
`results/logs/stepc-recovery-progress.txt`; run on copies of HEAD 2187ab1, kill table appended to
`results/logs/stepc-c6-mutants.txt`): baseline M00 passed both suites; **4 of 4 KILLED-BY (i)+(ii)**. Suite (i) failed
at `make test-core` for each (failing `test_core_recover` tests: M13 20, M14 8, M15 6, M16 11); suite (ii) found
DIVERGENCEs on the recovery sources (M13 5766, M14 5022, M15 2654, M16 517). M13 changes the predicate that the BI-7
evaluator shares with the entry, so the evaluator alone could not catch it; the unit tests and the model did. No
survivor, so no equivalence argument or new test was needed.

Group 5 recovery in progress (PROMPT 26 Q5, C-18; M17-M19 appended to the list before any of them ran, sha256 in
`results/logs/stepc-q57-progress.txt`; run on copies of HEAD a2727ef, kill table appended to
`results/logs/stepc-c6-mutants.txt`): baseline M00 passed both suites; **3 of 3 KILLED-BY (i)+(ii)**. Suite (i) failed
at `make test-core` for each (failing `test_core_recover` tests: M17 16, M18 8, M19 10). Suite (ii): M18 6232 and M19
5696 DIVERGENCEs on the rec2 and ir* sources; M17 stopped `make ref-check` at the interrupted-recovery convergence
check (`recprefix.py --conv`: a resumed recovery without a terminal record) before the comparison, and the comparison
run afterwards in the same copy on its rec2 files gave 2706 DIVERGENCEs. M17 changes the predicate the BI-7 evaluator
shares with the entry (as M13). M19 is a proxy: the rule "contain skipped when its DONE exists" cannot be written
against the input, which by design carries no DONE contain (RV-1, RV-10), so the mutant treats contain as done when a
later rollback DONE exists. M13 (C-14) is not re-run: C-17 replaced its `-` text, so its result stands for 2187ab1
only. No survivor, so no equivalence argument or new test was needed.
