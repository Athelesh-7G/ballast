# Reference model of the Ballast core (step C, L3b)

**Independent re-derivation from SPEC text by the same model family as the core's author; common-mode errors inside
the SPEC itself are NOT caught.** The model shows that the core does what the SPEC text says, as one careful reader
understands it. It cannot show that the SPEC says the right thing, and a misreading shared by the core's author and the
model's author (same model family) can pass unseen. Ambiguities found are not settled here: they are PENDING decision
requests (`docs/SPEC_QUESTIONS.md` DR-C3).

## Files (`tests/ref/`)

| file | role |
|---|---|
| `refmodel.py` | the model: Python 3 standard library, written from `docs/SPEC.md` and `docs/SPEC_QUESTIONS.md` only; rules cited by id |
| `EVENTS.md` | the `ref-events 1` input format (SPEC §14.1 `EV` lines plus CFG/PROF/SEQ/WORLD/PUSH/POP/END) |
| `refdrv.c` | C trace driver: runs the real `core_step` on a ref-events file, prints the §14.1 trace, runs `core_invariants_all` (BI-1 … BI-13) on every reached state |
| `simexport.c` | exports simulator scenario and campaign runs as ref-events, with the simulator's own core lines as an expected file (checks the driver); parses fuzz-corpus manifests with the real parser |
| `drive.py` | deterministic happy-path responder driven by the model's state (corpus sequences; explorer prefixes) |
| `spec_examples.py` | the model against the SPEC's own worked examples §14.3 … §14.6 |
| `compare.py` | harness: both traces, `cmp`, then per differing sequence the first differing line, the event index and the name; PENDING-tagged branches reported apart |
| `test_compare.py` | harness self-test with a fake driver (identical, altered line, invariant failure, PENDING with a test-only tag, the same difference untagged) |
| `pd_probes.py` | black-box probes of the former PENDING readings PD-3 … PD-6 (evidence for DR-C3; decided 2026-12-06) |
| `run.sh` | `make ref-check`: builds every input, checks the driver against the simulator, self-tests the harness, compares |

## Reading rule record (PROMPT 23 C4)

Docs only until the first full draft. Code lines read, and why:

| when | file and lines | why |
|---|---|---|
| before the draft (C2 task, not for the model) | `sim/src/sim.c` 80-97 | name tables, for the C2 housekeeping test |
| before the draft | `sim/include/sim.h` (enums), `sim/cli/sim_main.c` (usage) | how simulator runs are invoked, to plan the stream export; no core behaviour there |
| after the first full draft | `core/include/ballast_core.h` 1-343 | the public API, to write `refdrv.c` |
| after the draft | `sim/include/sim.h` 44-270, `sim/cli/sim_main.c` 30-200, `sim/tests/test_props.c` 330-360 | `sim_run`, manifest loading and the property-test campaign set-up, for `simexport.c` |
| after the draft | `parse/include/ballast_manifest.h` lines 22, 61, 72-73 (grep hits) | `MF_OK`, `mf_err_name` for the corpus export |
| C4 and C5 | `core/src/*` | not read |
| PROMPT 23-B D3 (C-9) | none | the decided readings Q-51 … Q-54 were already the model's readings; C-9 removed their PENDING tags and cites the SPEC sentences of C-8 (no core source read) |
| C6, after C4 and C5 were committed (C-3, C-4) | `core/src/evidence.c` 55-100, 140-200; `core/src/core.c` 191-205, 215-250, 550-565, 694-740; `core/src/invariants.c` 165-200; grep hit lines for `t_sub`, `unknown_reaction`, `mode_max_age`, `policy_mode`, `candidate_crash`, `LATE`/`DUPLICATE_COMPLETION`, `UNCONFIRMED` in `core/src/*.c` | to write the mechanical edits of the fixed mutant list (`tests/ref/MUTANTS.md`); the model was not changed after this reading |

## Interpretations (READING) the model makes where the SPEC text settles it

| reading | SPEC text |
|---|---|
| `CHECK` outside CHECK-awaiting: `unexpected_event` | T-63 |
| `JF` in IDLE: `unknown_record`, not accepted | §12.5 "(in IDLE: `unknown_record`)" |
| a `CHECK` event that repeats the current mode sample exactly (same mode, seq, ts) changes nothing | §3.6 newer-iff rule; no reading differs |
| a repeated `CUNAV` before the terminal state: `duplicate_event`; `CUNAV` in a terminal state: `unexpected_event` | T-63, T-64 (the both-conditions case is PD-6) |

Decided 2026-12-06 (project lead, DR-C3 option (a); SPEC sentences in C-8): the former PENDING readings PD-3 … PD-6 are
SPEC rules now and the model applies them untagged: §3.6 the `CHECK` event's mode is a mode sample without a NOTE
(Q-51); T-32 uses the would-be `hold_since` (Q-52); §9.3 `route_confirmed` UNAVAILABLE stays `unavailable` in PROMOTE
EFFECT_WAIT (Q-53); T-63 name map, the terminal case first (Q-54). Q-50 (§8.1, DR-C2 (c)): the model's ROLLBACK emits
no `import`/`stage`/`start`/`remove_previous`, so any such core effect would be a divergence. `Model.pend` remains for
future SPEC ambiguities (PD-1 was removed in C-11); no model reading is tagged.

## GAPS (rules not modelled)

From the inventory (`docs/REFMODEL_SCOPE.md`, status G): §13 summary counts (the C evaluator only); T-66 capacity
(unreachable with `act_cap = 16`); T-68 and §12.8 NULL arguments (API level, not event sequences); T-75 and §3.2/§3.4
`core_init` refusals (the driver uses valid configurations); BI-1 … BI-6, BI-8, BI-13 (the C evaluator runs on every
reached state instead, not re-derived); BI-9, BI-10, BI-12 (EXTERNAL); §7.5 canonical same-`now` order (a property of
the event source). Group 5 (recovery, Q-39/BI-7) is no longer a gap: DR-C1 option (a) was decided on 2026-12-06
(C-11), PD-1 is removed, and recovery (SPEC §12.8 RV-1 … RV-9) is a modelled group from C-13 on (model part written
from the SPEC text only; compared on journal prefixes; section "Recovery" added in C-13). Not modelled: the actual-state
reconciliation and CP-1 … CP-18 (step D). PD-2 covers only the step D adapter part of Q-50 (Q-55).

## Inputs and results (C4, `make ref-check`, `results/logs/stepc-c4-refcheck.txt`)

| source | sequences | core steps | result |
|---|---|---|---|
| SPEC examples §14.3 … §14.6 | 4 | 130 | identical |
| simulator scenarios (every named scenario × seeds 1-2 × both policies, plus scenario 8 at CP-5 … CP-8, kill and power) | 204 | 630547 | identical |
| campaign seeds 1-40 × both policies, adversarial classes off | 80 | 75615 | identical |
| campaign seeds 1-40 × both policies, every S-39 adversarial class | 80 | 90177 | identical |
| fuzz corpus: the 1 manifest the real parser accepts (26 refused, never reach the core) × both policies, happy path | 2 | 8598 | identical |

Total: 0 divergences, 0 excluded-pending, invariant evaluator `inv_fail=0` on every step, driver output identical to the
simulator's own core lines for every exported run. Wall time 16.55 s. The journal corpus feeds the journal parser and
recovery (`core_recover`, compared from C-13), not `core_step`. The simulator never sends `CUNAV`; timeouts, stale mode and late completions are
thin in these streams; the bounded explorer (C5, below) targets them.

## Divergence policy

Every difference is classified once in `results/logs/stepc-divergences.txt`: MODEL BUG, CORE BUG (unambiguous SPEC;
failing test first, then the fix as `C-fix-N`, at most 3), SPEC AMBIGUITY (decision request), or EXCLUDED-PENDING.

## Bounded explorer (C5, `tests/ref/explore.py`, part of `make ref-check`)

Exhaustive depth-bounded enumeration, deterministic (no PRNG). The alphabet (25 abstract symbols, one concrete event
each, mapped from the model's state; a symbol that does not apply to the state is skipped) and the world rule for BI-11
are listed in the file's docstring. Summary: TICK on the time grid +5 ms, +200 ms, +1100 ms (the long tick is the
timeout symbol); candidate alive / not alive, fresh and stale; readiness true / false; priority below / above the cap;
route at the expected backend; protected heartbeat present (complete window) / missing (empty window); mode fresh /
not allowed / aged `mode_max_age_ms` (D8 stale); CHECK ok / failed; JD; completion of the oldest outstanding action
ok / error / mismatch (shortfall confirmation ok / error, timeout by the long tick); late (a second completion of a
resolved action); CUNAV. Placement (manifest `cpu_affinity`, the only core placement rule) is a root variant.

- **Roots** (5): policy `full` and `readiness_only` × unrestricted (`modes=6`, no recheck) and restricted
  (`modes=2`, recheck START and PROMOTE) manifests, plus a placement-violating manifest (`cpu=0`). Profiles E-MIRROR
  (CPU 3, co-located with the candidate) and E-LKA (CPU 1, safety-relevant); configuration §14.2; START at 10 s.
- **Prefixes** (12, reached by the happy responder, rounds 20 ms): CHECK awaiting, CHECK hold (restricted), IMPORT
  effect wait, START pre-hold (restricted), START effect wait, VALIDATE entry, VALIDATE with `hold_since` set,
  PROMOTE effect wait, WATCH, ROLLBACK from WATCH, ROLLBACK from WATCH after CUNAV, COMMITTED with `remove_previous`
  outstanding: 45 root × prefix sequences, every prefix reached.
- **Bound: depth 3** below every prefix. Result (`results/logs/stepc-c5-refcheck.txt`):
  `alphabet 25 symbols, depth 3, grid +5/+200/+1100 ms; sequences 237887, explored events 251044, excluded-pending 64 (PD-6=64), not-applicable 78942; BI-11 entries A=3524 B=0 C=0 D=0 RB=0 PASS=1408; time 10.6s`
- **Comparison:** `explore: seqs=45 lines=997568 IDENTICAL divergences=0 excluded_pending=0 pending_seqs=0 core: steps=285575 errors=0 inv_fail=0 b11 pass=2108 fail=0 ne=0 pwu=3984 b11=PASS:2108,PASS_WITH_UNKNOWN:3984 t_c=0.7s t_py=8.1s`
- **Runtime (explorer only):** generation 10.6 s + comparison of its file 8.8 s (driver 0.7 s, model 8.1 s). Depth 4 was
  not run: the explored events grew 19× from depth 2 (13157, the last line of the log: a separate depth-2 run) to depth 3
  (251044) on the same roots and prefixes, so
  depth 4 would need about 19 × 19.4 s ≈ 6 min, over the 5 min bound (SUPPORTED INFERENCE from the measured growth).
- **Excluded-pending:** 64 branches, all PD-6 (a second CUNAV after the terminal state), counted and not emitted.
- **BI-11** at each entry into ROLLED_BACK / ATTENTION, by class: A (PASS_WITH_UNKNOWN, an UNCONFIRMED item) 3524,
  B (soundness FAIL) 0, C (completeness FAIL) 0, D (in-time confirmation unused) 0 by construction, ROLLED_BACK world
  mismatch 0, PASS 1408. The driver's own BI-11 lines (on every step after the entry) match the model's byte for byte.

## After the decisions (PROMPT 23-B D3, C-9; `make ref-check`, `results/logs/stepc-d3-refcheck.txt`)

PD-3 … PD-6 removed from the PENDING list (`docs/REFMODEL_SCOPE.md`) and from the model; the explorer's exclusion is
generic (on model tags) and now excludes nothing. Every source identical, `inv_fail=0`:
`ref: total files=6 divergences=0 excluded_pending=0 pending_seqs=0 -> PASS`.

- Explorer: `alphabet 25 symbols, depth 3, grid +5/+200/+1100 ms; sequences 237951, explored events 251108, excluded-pending 0 (-), not-applicable 78942; BI-11 entries A=3524 B=0 C=0 D=0 RB=0 PASS=1408; time 10.7s`
  (64 more sequences than C5: the former PD-6 branches, all identical).
- Comparison: `ref: explore: seqs=45 lines=997882 IDENTICAL divergences=0 excluded_pending=0 pending_seqs=0 core: steps=285639 errors=0 inv_fail=0 b11 pass=2122 fail=0 ne=0 pwu=4028 b11=PASS:2122,PASS_WITH_UNKNOWN:4028 t_c=0.7s t_py=8.6s`
- Divergence classes: MODEL BUG 0, CORE BUG 0 (no C-fix), SPEC AMBIGUITY 0 new, EXCLUDED-PENDING 0.
- Harness self-test: `test_compare: 5 of 5 checks pass` (the PENDING check now uses a test-only tag, plus the same
  difference untagged as a DIVERGENCE).

## Boundary symbols (PROMPT 23-B D4, C-10; `results/logs/stepc-d4-refcheck.txt`)

Ten deterministic symbols added to the alphabet (listed in `tests/ref/explore.py`'s docstring): `tick1` (+1 us),
candidate_alive aged max_age ∓ 1 us at arrival (`alive_lim_in`, `alive_lim_out`; exactly max_age is the existing
`alive_ok_stale`), protected windows aged exactly / 1 us inside / 1 us outside max_age_ms (`hb_lim_at`, `hb_lim_in`,
`hb_lim_out`), candidate_alive with `ts = t_sub − 1` / `ts = t_sub` (`alive_pre_tsub`, `alive_at_tsub`), and a TICK at
the F-21 window end of the first co-located function and 1 us after (`f21_end`, `f21_after`). Roots, prefixes, depth
and the world rule are unchanged; no model rule changed.

- Bound and size: `alphabet 35 symbols, depth 3, grid +1 us/+5/+200/+1100 ms; sequences 713891, explored events 740918, excluded-pending 0 (-), not-applicable 206602; BI-11 entries A=5024 B=0 C=0 D=0 RB=0 PASS=2602; time 32.8s`
- Comparison: `ref: explore: seqs=45 lines=2992091 IDENTICAL divergences=0 excluded_pending=0 pending_seqs=0 core: steps=882173 errors=0 inv_fail=0 b11 pass=3702 fail=0 ne=0 pwu=5612 b11=PASS:3702,PASS_WITH_UNKNOWN:5612 t_c=2.4s t_py=25.2s`;
  all six sources `divergences=0 excluded_pending=0 -> PASS`.
- Runtime: explorer generation 32.8 s + comparison of its file 27.6 s (driver 2.4 s, model 25.2 s); the whole
  `make ref-check` `wall 78.43 s` (`/usr/bin/time`), under the 5 min bound, so depth and grid were not reduced.
- Mutant re-check (suite (ii) only, M01, M02, M04; list not extended; `results/logs/stepc-c6-mutants.txt`, appended):
  baseline M00 PASS; **M01, M02, M04 KILLED-BY (ii)**, each by explorer DIVERGENCEs (4, 8 and 10 rows). The C6 coverage
  limit of (ii) (no sample age exactly at the limit, no F-21 window end, no sample older than `t_sub`) is closed.

