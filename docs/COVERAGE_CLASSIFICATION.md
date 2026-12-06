# Coverage classification (PROMPT 19 Task 9)

Line coverage of `core/src`, `parse/src` (manifest and journal) and `sim/src` by every host test, measured with
`scripts/coverage.sh` (`make coverage`). Evidence class E-H (host build, gcc/gcov 13.3.0, `-O0 --coverage`). Raw
output, before and after the tests added here: `results/logs/b2-coverage.txt`.

Every line that is never executed is classified as one of:

- **UNREACHABLE-BY-CONSTRUCTION**: no input reaches it. The reason column gives the argument in one sentence.
- **DEFENSIVE**: reachable only through an internal bug (a capacity the SPEC proves is never reached, a lookup of an id
  the core itself issued, a detector for a defect in another module). It stays in the code.
- **MISSING-TEST**: reachable through a public function with a specified result. The test was added in this task, and
  the line is now executed.

No source line is annotated or excluded (no `LCOV_EXCL` markers), and no defensive code was removed. Line numbers
refer to the sources at the commit that adds this file.

## Result (pasted from `scripts/coverage.sh`)

Before the tests of this task (107 lines never executed):

```
module core: lines executed 1637 of 1661 (98.56%)
module parse: lines executed 1075 of 1106 (97.20%)
module sim: lines executed 1125 of 1177 (95.58%)
```

After (53 lines never executed):

```
File 'core/src/actions.c' Lines executed:93.81% of 97
File 'core/src/core.c' Lines executed:99.13% of 686
File 'core/src/evidence.c' Lines executed:98.97% of 194
File 'core/src/invariants.c' Lines executed:100.00% of 164
File 'core/src/profile.c' Lines executed:100.00% of 59
File 'core/src/rollback.c' Lines executed:100.00% of 142
File 'core/src/trace.c' Lines executed:98.75% of 319
File 'parse/src/journal.c' Lines executed:99.72% of 721
File 'parse/src/manifest.c' Lines executed:98.70% of 385
File 'sim/src/prng.c' Lines executed:100.00% of 29
File 'sim/src/sim.c' Lines executed:97.56% of 1148
module core: lines executed 1643 of 1661 (98.92%)
module parse: lines executed 1099 of 1106 (99.37%)
module sim: lines executed 1149 of 1177 (97.62%)
# lines never executed: 53
```

The runs that fed the counters were every core, parser and simulator unit test binary; `test_props 1..100`; the
fuzz-quick inputs (corpus replay, seeds 1..4 × 5000 iterations); and the manifest differential (Task 4 inputs plus
`tests/corpus/manifest`). `test_props` exits 1 because of the open serious issue Q-44 (P-1). Its counters are still
included, because the lines it executes did execute.

## 1. Lines still never executed (53)

| File | Line | Code (function: snippet) | Class | Reason | Test |
|---|---|---|---|---|---|
| core/src/actions.c | 18, 19 | `slot`: `if (*n >= CORE_ACT_CAP_MAX) { c->overflow = 1; a = &c->scratch;` | UNREACHABLE-BY-CONSTRUCTION | SPEC §12.7: one step emits at most 7 actions, below `ACT_CAP_MAX = 16`, "so the limits are not reached by construction". | — |
| core/src/actions.c | 85 | `cx_trans`: `if (c->ntrans >= CORE_TRANS_MAX) c->overflow = 1;` | UNREACHABLE-BY-CONSTRUCTION | SPEC §12.7: one step makes at most 2 state changes (X → ROLLBACK → ROLLED_BACK), below `TRANS_MAX = 4`. | — |
| core/src/actions.c | 100, 101 | `cx_act_new`: `if (s->n_actions >= CORE_ACTION_MAX) { c->overflow = 1; …` | UNREACHABLE-BY-CONSTRUCTION | SPEC §12.7: `ACTION_MAX = 16` is not reached by construction ("the limits are not reached by construction"). | — |
| core/src/actions.c | 130 | `cx_act_find_c`: `return NULL;` (aid not in the action table) | DEFENSIVE | Callers look up aids that the core itself issued and recorded in `s->actions`. A miss would mean the table was corrupted. | — |
| core/src/core.c | 87 | `fwd_effect`: `if (!a) return;` | DEFENSIVE | `s->fwd_aid` is set by `cx_act_new` in the same step, so the lookup cannot miss unless the action table is inconsistent. | — |
| core/src/core.c | 576, 577 | `on_durable`, `PH_DONE_WAIT`: `switch (s->state) … default: break;` | UNREACHABLE-BY-CONSTRUCTION | `PH_DONE_WAIT` is set only in the forward states IMPORT, STAGE, START and PROMOTE, and each of them has a case. | — |
| core/src/core.c | 846–848 | `sort_effects`: the insertion-sort swap | DEFENSIVE | Every emission site already appends effects in the §7.3 kind order, so the sort never swaps. It keeps that order if an emission site changes. | — |
| core/src/evidence.c | 22 | `cx_sig`: `return NULL;` | UNREACHABLE-BY-CONSTRUCTION | The only caller (`cx_on_sample`, evidence.c:152) runs after `sample_valid` accepted `sig < 4` or `sig = FN` with `fn < nfn ≤ FN_MAX`. | — |
| core/src/evidence.c | 87 | `core_signal_elapsed`: `if (!g) return 0;` (NULL `st` or an id outside the subscribed signals) | DEFENSIVE | No caller passes such an argument. The result is not specified by SPEC §12.8, so it is left untested rather than fixed by a test (SPEC_QUESTIONS Q-45 (a)). | — |
| core/src/trace.c | 57, 58 | `put_s`: `if (l->n + 1 >= sizeof l->b) { l->bad = 1; return; }` (1024-byte line) | DEFENSIVE | Every §14.1 line is a fixed set of bounded tokens. The longest line in the five golden traces is 175 characters (measured with awk over `sim/golden/*`). | — |
| core/src/trace.c | 83, 84 | `put_i`: the negative branch | DEFENSIVE | §14.1 integers carry no sign. `core_init` refuses `now < 0` (core.c:11), and no core or simulator value is negative (S-25 test). Only a caller passing a negative value to `core_trace_*` reaches it, which is unspecified (Q-45 (b)). | — |
| parse/src/journal.c | 57 | `j_crc32c`: `if (!p) return 0u;` | DEFENSIVE | Every caller (encoder, reader, simulator) passes a buffer it owns. | — |
| parse/src/journal.c | 71 | `j_fnv1a64`: `if (!p) return h;` | DEFENSIVE | Every caller (configuration digest, simulator trace digest) passes a buffer it owns. | — |
| parse/src/manifest.c | 184 | `expect`: `r = peek(s, &c); if (r < 0) return 0;` | UNREACHABLE-BY-CONSTRUCTION | `skip_ws` has just returned success at the same position, so `peek` there cannot report an encoding error. | — |
| parse/src/manifest.c | 263 | `parray`: `if ((r = peek(s, &c)) < 0) return 0;` after `skip_ws` | UNREACHABLE-BY-CONSTRUCTION | `skip_ws` accepted the byte at the same position. | — |
| parse/src/manifest.c | 270 | `parray` loop head: `if (!skip_ws(s) \|\| (r = peek(s, &c)) < 0) return 0;` | UNREACHABLE-BY-CONSTRUCTION | The loop is entered only at a position that the code before it (the opening `[` path, or the `,` path at the end of the loop) has just accepted with `skip_ws` and `peek`. | — |
| parse/src/manifest.c | 346 | `pvalue`: `if (r < 0) return 0;` | UNREACHABLE-BY-CONSTRUCTION | `pvalue` is called only right after a successful `skip_ws` (`pobject`, manifest.c:419). | — |
| parse/src/manifest.c | 422 | `pobject`: `if ((r = peek(s, &c)) < 0) return 0;` | UNREACHABLE-BY-CONSTRUCTION | The condition just before it ended with a successful `skip_ws` at the same position. | — |
| sim/src/sim.c | 10 | `str_eq`: `if (!a \|\| !b) return 0;` | DEFENSIVE | Every caller checks for NULL first (`sim_crash_parse`, `sim_scenario`) or passes literals. | — |
| sim/src/sim.c | 55, 56 | `li`: the negative branch | UNREACHABLE-BY-CONSTRUCTION | `li` is called only with `s->now`. That is always a queue item time, and every item time is a non-negative offset from a non-negative `now` (S-5, S-25). | — |
| sim/src/sim.c | 500 | `push`: `fail(s, SIM_E_QUEUE)` | DEFENSIVE | S-5 queue of 512. At most one TICK, one generator per function plus the candidate and mode generators, ≤ 32 effects, and a bounded number of adversarial deliveries are pending at a time. `sim_q_push` overflow itself is tested (S5_neg_overflow_is_an_error). | — |
| sim/src/sim.c | 557 | `fault_text`: `default: ls(l, "?");` | DEFENSIVE | Fault kinds come from the scenario table or the S-32 campaign, which use only `SIM_F_*` values. `"?"` keeps the line well formed for a hand-built setup. | — |
| sim/src/sim.c | 666 | `same_bytes`: `return 0;` (bytes differ) | DEFENSIVE | S-39 NULL probe: reached only if a public core function changed the state on a NULL argument, which would violate T-68. | — |
| sim/src/sim.c | 684–689 | `adv_null`: `s->res.null_bad += bad; … "NULL-ARG FAIL"` | DEFENSIVE | The report of the same S-39 detector (a T-68 violation in the core). | — |
| sim/src/sim.c | 892, 893 | `rt_done`: `default: break;` | UNREACHABLE-BY-CONSTRUCTION | Route kinds are scheduled as `IK_PROXY`, never as `IK_RT` (`effect`, sim.c:945). Every other `CORE_K_*` kind has a case. | — |
| sim/src/sim.c | 938, 939 | `effect`: `fail(s, SIM_E_QUEUE)` (effect table full) | DEFENSIVE | `SIM_EFF_MAX = 32` exceeds the actions one transaction can have pending (§12.7: ≤ 16). | — |
| sim/src/sim.c | 1030, 1031 | `journal_append`: `fail(s, SIM_E_JOURNAL)` | DEFENSIVE | S-17: the 65536-byte buffer holds `SIM_JREC_MAX` entries, far more than one transaction writes. A writer refusal would be a core/writer mismatch (J-25). | — |
| sim/src/sim.c | 1313, 1314 | `step`: `fail(s, SIM_E_CORE)` | DEFENSIVE | `core_step` returns an error only for NULL arguments (never passed here) or `E_CAPACITY` (unreachable, §12.7). | — |
| sim/src/sim.c | 1407, 1408 | `internal`: `default: break;` | UNREACHABLE-BY-CONSTRUCTION | Items are pushed only with the `IK_*` constants, and each has a case. | — |
| sim/src/sim.c | 1536, 1537 | `sim_run`: `core_init` refused → `SIM_E_CONFIG` | DEFENSIVE | The simulator's configuration and profiles are the fixed SPEC §14.2 examples, which `core_init` accepts (core tests). | — |
| sim/src/sim.c | 1554, 1555 | `sim_run`: `j_writer_header` refused → `SIM_E_JOURNAL` | DEFENSIVE | The header is built from valid fields (policy ≤ 1, nfn ≤ 2, ts 0) into a 65536-byte buffer. | — |
| sim/src/sim.c | 1590 | main loop: `if (!sim_q_pop(&s->q, &it)) break;` | UNREACHABLE-BY-CONSTRUCTION | Every delivered TICK re-arms the next TICK (`step`, sim.c:1340–1345), so the queue is never empty while the core is alive. | — |
| sim/src/sim.c | 1636 | footer: `fail(s, SIM_E_JCHECK)` | DEFENSIVE | S-19 detector for a journal writer/reader mismatch. The check itself is tested with a changed byte and record (S19_neg_a_changed_byte_or_record_is_detected). | — |

## 2. Lines executed by the tests added in this task (54)

Each test is positive or negative as its name says. Its counterpart is listed in `docs/TRACE.md`.

| File | Line(s) | Code (function: snippet) | Class | Reason | Test |
|---|---|---|---|---|---|
| core/src/evidence.c | 13 | `cx_sig_c`: `return NULL;` | MISSING-TEST | `core_signal_status` with an id outside the subscribed signals: UNKNOWN, `never_published` (header: "an unsubscribed signal is UNKNOWN"; §12.8 row 4). | T68_pos_more_public_null_and_invalid_paths |
| core/src/invariants.c | 175 | `bi11`: world present, `after` NULL → NOT_EVALUABLE `NO_STEP` | MISSING-TEST | §12.8 last row, §13. | T68_pos_more_public_null_and_invalid_paths |
| core/src/invariants.c | 236 | `core_invariants_all`: `if (!sum) return;` | MISSING-TEST | D7 "nothing written". | T68_pos_more_public_null_and_invalid_paths |
| core/src/trace.c | 131 | `emit`: no buffer → nothing written | MISSING-TEST | `core_trace_begin(&t, NULL, 0)`. | T68_pos_more_public_null_and_invalid_paths |
| core/src/trace.c | 152 | `core_trace_begin(NULL, …)` | MISSING-TEST | Nothing written. | T68_pos_more_public_null_and_invalid_paths |
| core/src/trace.c | 300 | `core_shortfall_text`: no buffer → 0 | MISSING-TEST | Header: "returns the length written". | T68_pos_more_public_null_and_invalid_paths |
| parse/src/journal.c | 416 | `j_encode_header`: NULL → `J_E_ARG` | MISSING-TEST | J-25. | J25_neg_null_arguments_and_encoder_refusals |
| parse/src/journal.c | 442 | `j_encode_entry`: `nfn > CORE_FN_MAX` → `J_E_HEADER` | MISSING-TEST | J-8 / J-25. | J25_neg_null_arguments_and_encoder_refusals |
| parse/src/journal.c | 490 | `j_writer_header(NULL, …)` → `J_E_ARG` | MISSING-TEST | J-25. | J25_neg_null_arguments_and_encoder_refusals |
| parse/src/journal.c | 492 | `j_writer_header`: second header → `J_E_DUP_HEADER` | MISSING-TEST | J-7 on the writer side. | J7_neg_writer_refuses_second_header |
| parse/src/journal.c | 495 | `j_writer_header`: encoder refusal passed through (`ts = -1` → `J_E_TS`), writer unchanged | MISSING-TEST | J-5, J-25. | J25_neg_null_arguments_and_encoder_refusals |
| parse/src/journal.c | 516 | `j_writer_entry`: NULL → `J_E_ARG` | MISSING-TEST | J-25. | J25_neg_null_arguments_and_encoder_refusals |
| parse/src/journal.c | 518 | `j_writer_entry` before the header → `J_E_NO_HEADER` | MISSING-TEST | J-6 on the writer side. | J6_neg_writer_refuses_entry_before_header |
| parse/src/journal.c | 526 | `j_writer_entry`: `next_seq == 0` → `J_E_SEQ` | MISSING-TEST | J-15: after 2^32 − 1 entries the sequence number would repeat. | J15_neg_writer_refuses_seq_wrap |
| parse/src/journal.c | 529 | `j_writer_entry`: encoder refusal passed through (`cap = 8` → `J_E_CAP`), writer unchanged | MISSING-TEST | J-25. | J25_neg_null_arguments_and_encoder_refusals |
| parse/src/journal.c | 545 | `j_reader_init(NULL, …)` | MISSING-TEST | Nothing written. | J25_neg_null_arguments_and_encoder_refusals |
| parse/src/journal.c | 853 | `j_recovery_input`: more than `J_OPEN_MAX` open INTENTs → `open_overflow = 1` | MISSING-TEST | J-28 (header comment of `j_recovery_t.open`). | J28_pos_open_list_closes_any_entry_and_reports_overflow |
| parse/src/journal.c | 861 | `j_recovery_input`: a DONE closes an INTENT that is not last in the open list | MISSING-TEST | J-28. | J28_pos_open_list_closes_any_entry_and_reports_overflow |
| parse/src/journal.c | 898 | `j_q39_default`: `max_aid == 0xFFFFFFFF` → `J_E_ENUM` | MISSING-TEST | J-29: no aid left for a new action. | J29_neg_q39_no_aid_left |
| parse/src/manifest.c | 301 | `parray`: `puint` refused inside `cpu_affinity` | MISSING-TEST | M-5 (leading zero, fraction) and M-9 (above uint32) inside the CPU list. | M9_neg_cpu_list_number_errors |
| parse/src/manifest.c | 499, 503, 505, 507, 509 | `str_err`: empty, non-ASCII, control, backslash, quote | MISSING-TEST | M-23 re-checks the string rules (M-15, M-4, M-5). | M23_neg_string_and_relation_rules_rechecked |
| parse/src/manifest.c | 528, 538, 542, 544 | `mf_recheck`: path, recheck stages, package, migration | MISSING-TEST | M-23 re-checks M-20, M-16, M-19 and M-21. | M23_neg_string_and_relation_rules_rechecked |
| parse/src/manifest.c | 564 | `mf_to_core(…, NULL)` → `MF_E_ARG` | MISSING-TEST | Header: NULL argument. | M22_neg_null_output |
| sim/src/sim.c | 119 | `sim_load_manifest(…, NULL)` → `MF_E_ARG` | MISSING-TEST | sim.h. | API_neg_null_or_invalid_run_arguments_refused |
| sim/src/sim.c | 318 | `sim_crash_parse` with a NULL argument → 0 | MISSING-TEST | S-31. | API_neg_null_or_invalid_run_arguments_refused |
| sim/src/sim.c | 333 | `sim_crash_parse("CP-8", …)` | MISSING-TEST | S-31 names CP-8. | S31_pos_cp8_and_large_step |
| sim/src/sim.c | 339 | `sim_crash_parse("step:…")` with a non-digit or too large a number → 0 | MISSING-TEST | S-31. | S31_neg_malformed_step_refused |
| sim/src/sim.c | 359 | `sim_campaign_setup(…, NULL)` | MISSING-TEST | Nothing written. | API_neg_null_or_invalid_run_arguments_refused |
| sim/src/sim.c | 483, 484 | `emit`: trace buffer full → `overflow` | MISSING-TEST | sim.h `SIM_E_TRACE`. | API_neg_trace_buffer_too_small_is_an_error |
| sim/src/sim.c | 491, 493, 494, 495 | `fail`: the first error is kept | MISSING-TEST | sim.h `err`. | API_neg_trace_buffer_too_small_is_an_error, S30_neg_limit_is_an_error_unless_expected |
| sim/src/sim.c | 1069 | `sim_journal_check` with a NULL argument → 0 | MISSING-TEST | S-19 (sim.h). | API_neg_null_or_invalid_run_arguments_refused |
| sim/src/sim.c | 1119 | `crash`, power: the header itself was not synced | MISSING-TEST | S-20: a power loss before the header sync still reads back as a prefix of the run's records. | S20_pos_early_power_crash_reads_back_as_a_prefix |
| sim/src/sim.c | 1497–1501 | `sim_run` argument check → `SIM_E_ARG`, empty trace | MISSING-TEST | sim.h `SIM_E_ARG`. | API_neg_null_or_invalid_run_arguments_refused |
| sim/src/sim.c | 1586, 1587 | main loop: trace overflow → `SIM_E_TRACE` | MISSING-TEST | sim.h `SIM_E_TRACE` (256-byte buffer). | API_neg_trace_buffer_too_small_is_an_error |
| sim/src/sim.c | 1594–1596 | main loop: time or step limit → `SIM_E_LIMIT` unless expected | MISSING-TEST | S-30. | S30_neg_limit_is_an_error_unless_expected, S30_pos_expected_limit_ends_the_run_ok |
| sim/src/sim.c | 1646 | footer: trace overflow → `SIM_E_TRACE` | MISSING-TEST | sim.h `SIM_E_TRACE` (buffer one byte short of the full trace). | API_neg_trace_buffer_too_small_is_an_error |

The counterparts added with them are T68_neg_in_range_signal_and_buffers_written,
J28_neg_exactly_j_open_max_open_no_overflow, API_pos_valid_run_arguments_accepted, API_pos_exact_trace_buffer_is_enough,
S30_pos_expected_limit_ends_the_run_ok and S31_pos_cp8_and_large_step. The other new negative tests have their positive
counterpart in the existing rule tests (J6_pos, J7_pos, J15_pos, J25_pos, J29_pos, M9_pos, M22_pos, M23_pos).

None of these tests needed a code change: all of them passed against the unchanged code on their first run. The one
first-run failure was in the test itself (`CK(th_init_mirror())`, where the helper returns `CORE_OK = 0`). There is
no RED stage for code here: the "before" state is the never-executed list in `results/logs/b2-coverage.txt`.

## 3. The B1 list (`results/logs/b1-gcov.txt`, B1 line numbers at e7eec96)

| B1 file:line | Now | State now |
|---|---|---|
| actions.c:18, 19, 85, 100, 101, 130 | same lines | never executed: §1 |
| core.c:87 | core.c:87 | never executed: §1 |
| core.c:553, 554 | core.c:576, 577 | never executed: §1 |
| core.c:823–825 | core.c:846–848 | never executed: §1 |
| core.c:912 (`canon_rank` `default: return 9`) | core.c:935 | executed by `test_sim` (the S-5 queue orders same-time events with `core_event_canon_cmp`; S-39 unknown event types) |
| core.c:923 (`core_event_canon_cmp` NULL) | core.c:946 | executed by T68_pos_null_arguments_e_arg (B2 Task 2) |
| core.c:937 (`core_event_canon_cmp` `default: return 0`) | core.c:960 | executed by `test_sim` (same-time TICK/START events) |
| evidence.c:13 | evidence.c:13 | executed by T68_pos_more_public_null_and_invalid_paths (§2) |
| evidence.c:22, 87 | same lines | never executed: §1 |
| evidence.c:97 (`core_set_status(NULL)`) | evidence.c:97 | executed by T68_pos_null_arguments_e_arg |
| invariants.c:175 | invariants.c:175 | executed by T68_pos_more_public_null_and_invalid_paths |
| invariants.c:234 | invariants.c:236 | executed by T68_pos_more_public_null_and_invalid_paths |
| profile.c:17 (`core_config_valid(NULL)`) | profile.c:17 | executed by T68_pos_null_arguments_e_arg |
| profile.c:49 (`core_manifest_valid` NULL) | profile.c:50 | executed by T68_pos_null_arguments_e_arg |
| trace.c:57, 58, 83, 84 | same lines | never executed: §1 |
| trace.c:131, 152 | same lines | executed by T68_pos_more_public_null_and_invalid_paths |
| trace.c:285 (`core_shortfall_text` no buffer) | trace.c:300 | executed by T68_pos_more_public_null_and_invalid_paths |
| trace.c:391 (`core_trace_step(NULL, …)`) | trace.c:406 | executed by T68_pos_null_arguments_e_arg |
| trace.c:396 (`core_trace_step`, `out` NULL) | trace.c:411 | executed by T68_pos_null_arguments_e_arg |

The B1 rows marked "executed by" were attributed by running one test binary alone against the coverage objects
(counters cleared first): `test_core_b2` executes core.c:946, evidence.c:13 and 97, invariants.c:175 and 236,
profile.c:17 and 50, and trace.c:131, 152, 300, 406 and 411. `test_sim` executes core.c:935 (39 times) and
core.c:960 (130816 times).

## 4. What this does not show

Line coverage shows that a line ran, not that its result was checked. The oracle for each line is the assertion in the
named test. The counts are for the host build at `-O0`. They say nothing about the QNX build, about other optimisation
levels, or about branch coverage, which is not reported here. Two public inputs have no specified result and are
deliberately untested (SPEC_QUESTIONS Q-45).

## 5. After Q-44 (B2-11, PROMPT 19-D)

Step 12 of the clean `make verify-host` run after B2-11 (`results/logs/b2-verify-host-q44.txt`), pasted:

```
File 'core/src/actions.c' Lines executed:93.81% of 97
File 'core/src/core.c' Lines executed:99.13% of 686
File 'core/src/evidence.c' Lines executed:98.97% of 194
File 'core/src/invariants.c' Lines executed:100.00% of 173
File 'core/src/profile.c' Lines executed:100.00% of 59
File 'core/src/rollback.c' Lines executed:100.00% of 142
File 'core/src/trace.c' Lines executed:98.75% of 319
File 'parse/src/journal.c' Lines executed:99.72% of 721
File 'parse/src/manifest.c' Lines executed:98.70% of 385
File 'sim/src/prng.c' Lines executed:100.00% of 29
File 'sim/src/sim.c' Lines executed:96.70% of 1153
module core: lines executed 1652 of 1670 (98.92%)
module parse: lines executed 1099 of 1106 (99.37%)
module sim: lines executed 1144 of 1182 (96.79%)
# lines never executed: 63
```

`test_props 1..100` now exits 0 (P-1 FAIL = 0), so the §3 note that it exits 1 no longer applies. The core and parse
lists of §1 are unchanged (the same 18 and 7 lines; `invariants.c` grew to 173 lines, all executed by the BI-11 tests
of B2-11). `sim/src/sim.c` has 10 more lines never executed: 38 instead of 28. The 28 lines of §1 are still the only
other ones. B2-11 shifted their numbers, and the full list at 64bd18f is in `results/logs/b2-verify-host-q44.txt`.
The 10 lines were executed before B2-11 only by the output of the P-1 failures that Q-44 removed. Line numbers are
those at 64bd18f.

| File | Line | Code (function: snippet) | Class | Reason | Test |
|---|---|---|---|---|---|
| sim/src/sim.c | 1292–1299 | `invariants`: the `I <step> BI-<k> FAIL <reason>` trace line | DEFENSIVE | The report of the S-33 detector. It is reached only when an invariant FAILs, which is a core or SPEC defect. Before B2-11 the Q-44 BI-11 over-reports reached it. The detection itself is checked by `P1_neg_invariant_fail_or_null_violation_detected` and by `inv_bi11_world_terminal`, `BI11_neg_*` (core). | — |
| sim/src/sim.c | 96, 97 | `sim_err_name`, `sim_model_name` | MISSING-TEST (open) | These are public name lookups (sim.h) with a specified result. Their only callers are the CLI and the failure printouts of `test_props` and `test_sim_scenarios`, and no run reaches those now. No test was added in PROMPT 19-D, a proportionality decision; the test is a proposal. | — (proposal: `API_pos_name_lookups`) |


## 6. After C-12 (core recovery entry, PROMPT 25)

`scripts/coverage.sh` after C-12 (`results/logs/stepc-recovery-r2-coverage.txt`): core 1798 of 1817 lines, 19 never
executed: the 18 core lines of §1 (renumbered by C-12 in `trace.c`) and one new line. Before the coverage-driven checks
named in `docs/COVERAGE.md` (C-12), 11 new lines were never executed: the E_CAPACITY branch of `core_recover` (3 lines,
MISSING-TEST, now `RV8_neg_capacity_e_capacity_state_unchanged`), six RECOVERY_MISMATCH returns of `bi7` (MISSING-TEST,
now `BI7_neg_each_field_forged_mismatch`), the NULL guard of `core_trace_recover` (MISSING-TEST, now in
`RV8_pos_null_arguments_e_arg`) and the line below. `sim/src/sim.c` has 36 lines never executed: the §5 list without
its two MISSING-TEST lines (`sim_err_name`, `sim_model_name`), which name-lookup checks in `sim/tests/test_sim.c`
execute (not added by C-12).

| File | Line | Code (function: snippet) | Class | Reason | Test |
|---|---|---|---|---|---|
| core/src/recover.c | 74 (137 from C-17) | `core_recover`: `out->act[n++] = c.rep[i];` | UNREACHABLE-BY-CONSTRUCTION | `cx_report` is called only from `on_durable` in `core.c` (the T-35 promotion report and the T-57 terminal report, both after a `JD`), which `core_step` reaches and `core_recover` never calls; `cx_rb_enter` and `cx_note` do not report. The loop is kept for the same emission order as `core_step` (§7.3). | — |
