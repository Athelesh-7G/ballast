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
| `test_compare.py` | harness self-test with a fake driver (identical, altered line, invariant failure, PENDING) |
| `pd_probes.py` | black-box probes of the PENDING readings (evidence for DR-C3) |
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
| never | `core/src/*` | not read in step C |

## Interpretations (READING) the model makes where the SPEC text settles it

| reading | SPEC text |
|---|---|
| `CHECK` outside CHECK-awaiting: `unexpected_event` | T-63 |
| `JF` in IDLE: `unknown_record`, not accepted | §12.5 "(in IDLE: `unknown_record`)" |
| a `CHECK` event that repeats the current mode sample exactly (same mode, seq, ts) changes nothing | §3.6 newer-iff rule; no reading differs |
| a repeated `CUNAV` before the terminal state: `duplicate_event`; `CUNAV` in a terminal state: `unexpected_event` | T-63, T-64 (the both-conditions case is PD-6) |

Readings the SPEC does **not** settle are PENDING-DECISION PD-3 … PD-6 (`docs/REFMODEL_SCOPE.md`, Q-51 … Q-54). The model
marks the branch when one is exercised (`Model.pend`); any difference after that point is EXCLUDED-PENDING. The core
follows the model's reading on all four (black-box probes, `results/logs/stepc-c4-pd-probes.txt`).

## GAPS (rules not modelled)

From the inventory (`docs/REFMODEL_SCOPE.md`, status G): §13 summary counts (the C evaluator only); T-66 capacity
(unreachable with `act_cap = 16`); T-68 and §12.8 NULL arguments (API level, not event sequences); T-75 and §3.2/§3.4
`core_init` refusals (the driver uses valid configurations); BI-1 … BI-6, BI-8, BI-13 (the C evaluator runs on every
reached state instead, not re-derived); BI-9, BI-10, BI-12 (EXTERNAL); §7.5 canonical same-`now` order (a property of
the event source). Group 5 (recovery, Q-39/BI-7) is PENDING PD-1: crash-point simulator runs are compared only up to
the crash.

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
recovery (PD-1), not `core_step`. The simulator never sends `CUNAV`; timeouts, stale mode and late completions are
thin in these streams; the bounded explorer (C5, below) targets them.

## Divergence policy

Every difference is classified once in `results/logs/stepc-divergences.txt`: MODEL BUG, CORE BUG (unambiguous SPEC;
failing test first, then the fix as `C-fix-N`, at most 3), SPEC AMBIGUITY (decision request), or EXCLUDED-PENDING.
