# Ballast test traceability

Purpose: "`docs/TRACE.md` maps requirement → test → evidence file. A requirement without a negative test is incomplete." (plan §9.3)

Status: stub — populated in step B

## A8 vehicle harness (step A, before step B populates this file)

Requirement sources: plan §4A.1–§4A.3, §5.2, §13 A; Prompt 10 rev 2 + Amendment 1 (A2–A4). Tests in `tests/vehicle/`, run by `make verify-host` (log `results/logs/a8-verify-host.txt`, E-H). QNX evidence in `results/qnx/a8/summary.md` (E-Q).

| requirement | positive test | negative / boundary test | QNX evidence |
|---|---|---|---|
| Parameters from one source, no defaults (Task 2) | `test_params.c` valid file | missing, duplicate, unknown key, bad value, out of range | run meta `config_sha256` |
| SPSC ring, never overwrites, never waits (A2) | `ring_spsc_concurrent_in_order_intact` | `ring_backlog_and_overflow_never_overwrites`, `sequence_wraps_at_2_pow_32` | R-A cmd_lost 0, ring depth max 1 |
| `visible_us` is the last stamp before the head store (A3) | `ring_visible_is_last_step_before_head_store` | — (ordering property) | Task 1 (i) gap; R-A visible → post max 5 µs |
| FRESH iff visible ≤ D_c, decided in cycle order (§4A.2) | `test_gw.c` event-path decisions, `timer_handling_with_multiple_queued_commands` | `empty_ring_gives_late_at_deadline_only`, `warning_boundary` | R-A 18000 FRESH; R-B 2053 LATE |
| Apply iff FRESH, even when handled late; LATE holds; late command discarded (A4) | `a4_fresh_applied_even_when_handled_after_deadline` | `a4_late_holds_and_late_command_discarded` | R-D cycle 900 LATE, discarded at 901 |
| Duplicate, decreasing and malformed commands (§4A.2) | `test_gw.c` ingest classes | same, every class | R-D dup_ignored 1, dec_rejected 1 |
| State machine and ramps (§4A.2) | `sm_transition_table_rows` | window boundaries (2/10 vs 3/10, 300 vs 310 ms, 199 vs 200), `sm_characterisation_degraded_to_active_unreachable_with_plan_thresholds` (P-A8-6) | R-B DEGRADED +20 ms, UNAVAILABLE +90 ms, δ 0 at +280 ms |
| Region validation and bounded startup barrier (Task 2) | `test_shm.c` init/attach | `region_rejections`, `attach_wait_bounded` | every run: no stale region, no leftovers |
| Stale plant → hold and flag; PARKED → 0 and inactive (§4A.3, §13 A) | `test_lka_rec_mode.c` decide cases | age 20 ms fresh vs 20 ms + 1 µs stale; unreadable section | R-A stale 0; R-C 700 inactive |
| Plant sub-steps ≤ 20, remainder flagged (§4A.3) | `substeps_and_lag` | `remainder_step_error_is_small_and_reported` | all runs lag events 0 |
| Records preallocated, overflow marks INCOMPLETE (Task 2) | `test_lka_rec_mode.c` capacity | `records_overflow_and_capacity` | all completed runs `complete=1` |

## A10 `mirror_ctl`, telemetry rings, `ballast-telemetry`, manifests (step A, before step B populates this file)

Requirement sources: plan §3.4, §4A.1, §4A.6, §511; P-A10-1 (ACCEPTED) and Prompt 16 amendment 1. C tests in `tests/vehicle/` run by `make verify-host` (E-H); Python tests in `tests/scripts/`. QNX evidence in `results/qnx/a10/summary.md` (E-Q, functional only).

| requirement | positive test | negative / boundary test | QNX evidence |
|---|---|---|---|
| Ring: single writer, overwrite-oldest, never blocks; seq encodes the index (P-A10-1 2) | `test_tring.c` `init_and_check`, `read_in_order_and_empty` | `init_and_check` rejections (capacity not a power of two, buffer too small, mapped size mismatch, bad magic; version and slot-size rejections have no test) | 6.3 ring head = producer rows per source |
| Reader keeps a private cursor; lapped reader counts drops and resyncs (amendment 1) | `lapped_once`, `lapped_several_times` | `in_progress_and_overwritten_slot_skipped_and_counted` (torn/in-progress never emitted), `concurrent_writer_reader_never_emits_inconsistent` | 6.3 dropped/lapped/torn per source |
| Reader never writes shared state (amendment 1) | `reader_through_readonly_mapping` (PROT_READ map of a file) | a write through that map would fault the test | `bvq_tring_open_ro` O_RDONLY + PROT_READ |
| `--no-tele-ring` switch, recorded in run metadata (P-A10-1 4) | `tele_flag` | `tele_flag` (flag absent → ON) | meta `tele_ring=1` in both 6.3 arms |
| Publish after completion stamp and record store (P-A10-1 3) | code placement (report of Prompt 16), no host test | — (ordering property) | producers' non-timing counters, attached vs not |
| `mirror_ctl` arguments, period arithmetic, LATE > deadline / WARN > warn (strict), 20-sample windows, budget 2 (§4A.1) | `test_mirror.c` `args_defaults_and_options`, `period_arithmetic`, `window_counters`, `mirror_model`, `calibration_arithmetic` | `args_refused`, `classification_boundaries` (equal to the limit is not late/warn) | 6.2 rows = cycles planned, readback FIFO 50 0x8 |
| Telemetry refuses CPUs 0, 1, 3; framing per §4A.6 with txid/candidate_version/placement_cpu; bounded queue drops whole lines; capped backoff | `test_telemetry.c` `args`, `framing`, `drops_record`, `backoff` | `args` (CPU 0/1/3 refused, missing host/port/cpu), `queue` (full queue drops and counts) | 6.3 readback FIFO 10 0x4; queue drops 0 |
| Host receiver checks the record contract (§4A.6) | `test_telerecv.py` `clean_stream_no_violations`, `counts_per_src_kind`, `gw_two_kinds_same_index_not_a_gap` | `ts_decrease_is_violation`, `boot_change_is_violation`, `missing_required_field`, `missing_kind_field`, `bad_json_and_non_object`, `unknown_kind`, `index_gaps_and_order`, `ts_type_checked` | 6.3 violations 0 |
| Manifest templates follow §3.4; cpu_affinity is a list; [1] → 0x2, [3] → 0x8; never CPU 0 or 2; §511 multi-CPU refused | `test_manifests.py` `mask_conversion`, per-template checks, `fill_replaces_placeholders` | `mask_refuses_bad`, `forbidden_cpus`, `check_refuses_cpu2`, `check_refuses_multi_cpu_0xa`, `check_refuses_mask_string`, `check_refuses_unknown_and_missing_fields`, `check_refuses_prio_cap`, `fill_refuses_bad_sha` | none (templates; filled copies in ignored `build/a10/manifests/`) |
| Candidate data mount config (P-A9-1 test) | `test_candidate_configs.py` `data_mount_added`, `data_combos` | `no_data_mount_by_default`, `data_mount_only_140_150`, `data_mount_name_distinct` | Task 7 FAILED (errno 2), P-A9-1 OPEN |

## A11 Task 2: review fixes and the `mirror_ctl` status section (step A)

Requirement sources: A10 review decision (`docs/PLAN_CHANGE_PROPOSALS.md`, 2026-12-04), plan §3.4, §5.1, §5.3, §483, §511. C tests run by `make verify-host`; Python tests in `tests/scripts/`.

| requirement | positive test | negative / boundary test | QNX evidence |
|---|---|---|---|
| Allowed candidate CPUs are one system-level set read from `config/functions.json` | `test_manifests.py` `allowed_set_from_functions_json`, `check_accepts_cpu1`, `check_accepts_cpu3` | `check_refuses_cpu0`, `check_refuses_cpu2`, `check_refuses_unknown_cpu5`, `allowed_set_refuses_unequal_profiles`, `allowed_set_refuses_missing_key`, `check_uses_given_allowed_set` | none (host check) |
| Ring reader rejects a bad header and never reads past the mapping | `test_tring.c` `header_rejections` (valid header accepted) | `header_rejections` (version, slot size, capacity 0/1/6, capacity beyond the mapping, mapping smaller than the header), `reader_never_reads_past_mapping` (guard page; capacity or magic changed after attach → refused, counted) | A11 Task 7 run: `header_errors` 0 per source |
| A header rejection is counted per source; an uninitialised ring is "not ready", not an error | `test_telemetry.c` `attach_counts_header_rejections` (attach after the fix) | same test: version, slot size, short mapping counted; zero header not counted | same |
| `vehicle_plant` publishes after its skip decision | code placement (diff in the A11 report), no seam | — | A11 Task 7 run |
| `mirror_ctl` timing + heartbeat status (§5.1, §483) with the existing seqlock; appended section, v1 offsets unchanged | `test_status.c` `layout_appended_and_versioned`, `update_and_heartbeat`, `seqlock_roundtrip_invalid_and_torn`, `concurrent_reads_consistent_heartbeat_monotonic` | `seqlock_roundtrip_invalid_and_torn` (never written → INVALID; write in progress → UNAVAILABLE after bounded retries), `stale_boundary_inclusive` (age = max_age stale, max_age − 1 fresh, never published stale) | A11 Task 7: heartbeat advances while running, stops and ages after stop |
| A status reader never writes | `test_status.c` `reader_through_readonly_mapping` | a write through the PROT_READ map would fault | `vstatus` maps O_RDONLY/PROT_READ |
| `mirror_ctl` status needs the region parameters unless switched off | `test_mirror.c` `args_defaults_and_options` | `args_refused` (status on without `--params`, bad `--status` value, empty `--params`) | — |

## A11 Tasks 3–7: candidates rc4, rc5, 2.0.0, tampered package, manifests, vehicle mode (step A)

Requirement sources: Prompt 17 variable definitions (user), plan §3.4, §4A.4, §4A.6, §277, §384, §992, scenario 13. C tests by `scripts/test-candidates.sh`; Python and shell tests in `tests/scripts/`. Target results: `results/qnx/a11/summary.md` (`scripts/a11-summary.py`).

| requirement | positive test | negative / boundary test | QNX evidence |
|---|---|---|---|
| 1.4.0/1.5.x write a deterministic, non-trivial v1 cache (same bytes from every version) | `test_ta_a11.c` `v1_deterministic`, `v1_few_kib`, `v1_header`, `v1_records_count`, `cache_init_writes_v1_content`, `cache_init_existing_unchanged` | `v1_small_cap_refused`; CRC cross-check with Python `zlib` | none (P-A9-1: no persistent data dir) |
| v1 → v2 conversion: documented format, per-record CRC-32, deterministic | `v2_deterministic`, `v2_header`, `v2_source_crc`, `v2_per_record_crc`, `crc32_known_vector` | `v2_refuses_malformed_v1`, `v2_refuses_truncated_v1`, `v2_refuses_small_out` | not run (P-A9-1) |
| 2.0.0 migration never writes under v1; v2.tmp + fsync + rename; idempotent | `migrate_creates_v2`, `migrate_v1_unchanged` (v1 made read-only), `migrate_no_tmp_left`, `migrate_idempotent_already_present` | `interrupt_after_step_{1,2,3}_leaves_no_v2`, `..._v1_unchanged`, `restart_after_step_{1,2,3}_redoes_cleanly`, `no_v1_state_none`, `malformed_v1_failed_no_v2` | not run (P-A9-1); host only |
| 2.0.0 reports data version and migration state | `json_migrated`, `state_names` | `json_failed_errno`, `json_small_buffer` | — |
| rc5 never ready: /health 503 with the fixed body, /version 200 | `rc5_body_exact`, `rc5_version_200`, `ready_health_200`, `route_wrapper_ready` | `rc5_health_503` | `a11-validate.sh rc5`: 5 checks |
| rc4 aborts at start after one fatal line | `rc4_must_abort`, `rc4_fatal_line` | `others_serve` | `a11-validate.sh rc4`: 5 checks |
| A11 test configs (0x8; rc4/rc5 without data or worker; P-A9-1 variants X/Y, A13 Z) | `test_candidate_configs.py` `a11_variants_known`, `variant_x_same_path_both_sides`, `variant_y_same_path_and_env`, `a13_variant_z…`, `a11_names`, `a11_cli_data_variant` | `a11_refuses_data_variant_for_rc4`, `a11_refuses_bad_data_variant`, `a11_refuses_both_mount_kinds`, `a11_mask_only_0x8` | `a11-validate.sh datadir X` and `datadir Y` (both failed at step a, P-A9-1); `prepare Z` failed (ENOSYS); fallback F: `scripts/a13-f-migration.sh` (PASS) |
| The lock's source_commit covers everything the image is built from (include closure) | `test_include_closure.py` `closure_follows_relative_includes`, `repo_v200_closure` | `missing_include_is_error`, `missing_source_is_error`, `include_outside_root_is_error`, `system_includes_ignored` | — (host build tooling) |
| Tampered package: exactly one payload byte flipped at a deterministic offset; never imported | `test_tamper.py` `targets_largest_inner_file`, `offset_inside_payload`, `deterministic_offset`, `exactly_one_byte_differs`, `gzip_layer_uses_member_payload_middle`; `test-make-tampered.sh` `positive_run_verify_ok` | `never_overwrites_output`, `refuses_in_place`, `refuses_archive_without_payload`, `wrong_pinned_digest_refused`, `second_run_not_rewritten` | — (host only) |
| Manifests: rc4, rc5, tampered, 2.0.0 PARKED-only; 2.0.0 declares from/running 1.4.0; tampered fails closed | `test_manifests.py` `parked_only_accepted`, `v200_declares_140_parked`, `verify_pristine_ok`, `cli_verify_pristine_exit_0`, the per-template rows | `v200_refuses_running_version_150`, `v200_refuses_from_150`, `v200_refuses_drive`, `verify_tampered_fails_closed`, `verify_missing_archive_fails`, `verify_name_mismatch_fails`, `verify_placeholder_fails`, `cli_verify_tampered_exit_1` | — (host; CHECK is step D) |
| Vehicle-mode source (plan §992): mode + sequence in shared memory; v = 0 and LKA inactive in PARKED | A8 tests (unchanged) | — | `a11-vmode.sh run`: 12 checks (`results/qnx/a11/summary.md` Task 7) |
| `mirror_ctl` heartbeat readable by a read-only reader on the target; stops and ages when it stops | A11 Task 2 tests | — | `a11-vmode.sh run` S3/S4 |
| Mode and sequence in the telemetry stream (Prompt 17) | — | — | not implemented: conflicts with plan §4A.6 (P-A11-1 OPEN); 0 plant records carry them |
| Public-cleanup list (Task 9.2): read-only scan of tracked files for personal home paths; names and line counts only, never the matched text | `test-find-personal-paths.sh` `two_txt_counts_lines_not_occurrences`, `users_path_matched`, `binary_reported_separately`, `markdown_rows`, `cached_searches_index_not_worktree`, `default_searches_worktree` | `placeholders_not_matched`, `untracked_ignored`, `matched_text_never_printed`, `markdown_never_prints_match`, `repo_unchanged_read_only`, `non_repo_refused_exit_2`, `bad_option_exit_2`, `doc_exit_0_and_no_stderr` (no inventory), `doc_text_verbatim_backticks_not_executed` | — (host; output `docs/PUBLIC_CLEANUP.md`) |

## B1 Task 1.2: builder prints repo-relative paths

| requirement | positive test | negative / boundary test | QNX evidence |
|---|---|---|---|
| `scripts/build-container-image.sh` never prints an absolute personal path; its lock diff uses repo-relative labels (`scripts/lib/lock-diff.sh`) | `test-lock-diff.sh` `labels_repo_relative`, `body_shows_change`, `builder_uses_lock_diff` | `no_line_contains_fake_home_prefix`, `no_line_contains_temp_root`, `unchanged_lock_prints_nothing_exit_0`, `file_outside_repo_refused`; control `control_prefix_form_leaks` | — (host; the next image build log is the field check) |

## B1 plan §6.3 row → T-id (SPEC self-review; checked by `scripts/check-spec-trace.py`)

Every row of plan §6.3, numbered in plan order; From is the plan's cell verbatim; T-ids are the rows of `docs/SPEC.md` §6 that implement it.

| plan row | From | Event / condition (plan text, abbreviated) | T-ids |
|---|---|---|---|
| P63-01 | IDLE | `start(manifest)` parses | T-01, T-02 |
| P63-02 | CHECK | target matches, running version = `requires.running_version`, SHA-256 matches, vehicle mode allowed | T-03, T-06 |
| P63-03 | CHECK | any check fails | T-04, T-08, T-09 |
| P63-04 | CHECK | vehicle mode not allowed | T-05, T-06, T-07 |
| P63-05 | IMPORT | imported | T-10, T-14, T-15 |
| P63-06 | IMPORT/STAGE/START | failure or timeout | T-18, T-19, T-49 |
| P63-07 | START | candidate running | T-17, T-81 |
| P63-08 | START, VALIDATE→PROMOTE boundary | vehicle mode now outside `requires.vehicle_mode` (rechecked at each stage in `precondition_recheck`) | T-11, T-12, T-13, T-31, T-32, T-33 |
| P63-09 | PROMOTE | mode read (value + sequence counter) immediately before the route switch; the switch is performed; the mode… | T-34, T-36 |
| P63-10 | WATCH | vehicle mode leaves the allowed set (mode is sampled every evidence cycle) | T-40, T-43 |
| P63-11 | VALIDATE | any FAIL | T-21, T-39 |
| P63-12 | VALIDATE | any UNKNOWN | T-26, T-27 |
| P63-13 | VALIDATE / WATCH | **co-located protected function**: time since its last fresh sample ≥ `unknown_reaction_ms` (LKA 50 ms, mir… | T-22, T-39, T-42 |
| P63-14 | VALIDATE | candidate not ready within `readiness_timeout_s` (30 s) | T-24, T-39 |
| P63-15 | VALIDATE | other non-protected evidence: time since last fresh ≥ `evidence_timeout_s` (30 s) | T-25, T-39 |
| P63-16 | VALIDATE | candidate-relevant set **and all protected functions** PASS continuously for `hold_down` | T-28, T-29, T-30 |
| P63-17 | VALIDATE | an off-CPU protected function's evidence UNKNOWN ≥ `evidence_timeout_s` from its last fresh sample (or `t_s… | T-23, T-39 |
| P63-18 | PROMOTE | route confirmed | T-34, T-35 |
| P63-19 | PROMOTE | route switch fails | T-37, T-38 |
| P63-20 | WATCH | FAIL, or co-located protected evidence past `unknown_reaction_ms` | T-41, T-42 |
| P63-21 | WATCH | other non-protected evidence: time since last fresh ≥ `watch_evidence_timeout_s` (5 s) | T-44 |
| P63-22 | WATCH | window elapsed with the **candidate-relevant set** PASS (§4A.8) | T-45, T-46, T-47 |
| P63-23 | ROLLBACK | previous routed + candidate stopped (graceful → forced, bounded) | T-49, T-50, T-51, T-52, T-53, T-54, T-55 |
| P63-24 | ROLLBACK | cannot restore | T-56 |

## B1 BI-n → classification

| BI | classification | where it is checked |
|---|---|---|
| BI-1 | CORE-EXECUTABLE | `core/src/invariants.c` on the observed world |
| BI-2 | CORE-EXECUTABLE | `core/src/invariants.c` step predicate |
| BI-3 | CORE-EXECUTABLE | `core/src/invariants.c` step predicate |
| BI-4 | CORE-EXECUTABLE | `core/src/invariants.c` step predicate |
| BI-5 | CORE-EXECUTABLE | `core/src/invariants.c` step predicate |
| BI-6 | CORE-EXECUTABLE | `core/src/invariants.c` step predicate |
| BI-7 | CORE-EXECUTABLE | `core/src/invariants.c` recovery-step predicate on `core_recover` (C-11, SPEC §12.8 RV, §13); the actual-state part: step D/E |
| BI-8 | CORE-EXECUTABLE | `core/src/invariants.c` step predicate |
| BI-9 | EXTERNAL | B2 journal-record parser + fuzzing; step D journal adapter |
| BI-10 | EXTERNAL | step D supervisor structure, F-16, mutant M-09 |
| BI-11 | CORE-EXECUTABLE | `core/src/invariants.c` on the observed world, observation-based (B2, Q-44) |
| BI-12 | EXTERNAL | explainer and console tests (steps D/G) |
| BI-13 | CORE-EXECUTABLE | `core/src/invariants.c` step predicate |

## B1 core tests (Task 3.2; tests written from `docs/SPEC.md` before the code)

Tests in `core/tests/`, built with `-std=c11 -Wall -Wextra -Wpedantic -Werror -Wshadow -Wconversion` and again under ASan + UBSan, run by `make verify-host` (`test-core`, `test-core-san`). RED run (temporary stub core, not committed): `results/logs/b1-tests-red.txt`. Every T-row of SPEC §6 has a positive and a negative test. Five tests were added after the implementation, from the uncovered lines of a gcov run (`results/logs/b1-gcov.txt`): `T30_pos_promote_notes_precondition_restored`, `ev_route_unavailable_and_silent_after_rollback`, `tr_unknown_event_type_unexpected`, `num_profile_max_age_against_evidence_timeout`, `inv_bi8_failed_and_timed_out_forward`; they are not in the RED run.

| requirement | positive test | negative / boundary test | evidence |
|---|---|---|---|
| SPEC §6 T-01 | `T01_pos_valid_start_enters_check` | `T01_neg_invalid_start_stays_idle` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-02 | `T02_pos_invalid_manifest_note` | `T02_neg_boundary_valid_manifest_no_note` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-03 | `T03_pos_checks_ok_mode_allowed` | `T03_neg_mode_not_allowed_no_check_passed` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-04 | `T04_pos_first_failing_check_rejects` | `T04_neg_all_checks_ok_not_rejected` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-05 | `T05_pos_mode_not_allowed_holds` | `T05_neg_mode_allowed_no_hold` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-06 | `T06_pos_hold_ends_when_mode_allowed` | `T06_neg_tick_mode_still_not_allowed` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-07 | `T07_pos_precondition_timeout_rejects` | `T07_neg_one_us_before_timeout` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-08 | `T08_pos_check_timeout_rejects` | `T08_neg_one_us_before_check_timeout` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-09 | `T09_pos_journal_failed_in_check_rejects` | `T09_neg_journal_durable_in_check_no_change` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-10 | `T10_pos_intent_durable_emits_effect` | `T10_neg_durable_below_intent_no_effect` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-11 | `T11_pos_start_recheck_mode_changed_holds` | `T11_neg_stage_not_in_recheck_effect_emitted` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-12 | `T12_pos_mode_restored_effect_emitted` | `T12_neg_mode_not_restored_no_effect` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-13 | `T13_pos_prehold_timeout_rolls_back` | `T13_neg_one_us_before_prehold_timeout` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-14 | `T14_pos_completion_ok_done` | `T14_neg_invalid_out_no_done` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-15 | `T15_pos_import_done_durable_to_stage` | `T15_neg_old_durable_does_not_advance` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-16 | `T16_pos_stage_done_durable_to_start` | `T16_neg_alive_not_subscribed_before_start` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-17 | `T17_pos_start_done_durable_to_validate`, `T17_pos_epoch_alive_not_running_in_start_then_healthy`, `T17_pos_epoch_ready_not_ready_in_start_then_healthy`, `T17_pos_epoch_priority_unavailable_in_start_then_healthy`, `T17_pos_epoch_alive_never_published_unknown_then_timeout`, `T17_pos_epoch_priority_never_published_unknown_then_timeout`, `T17_pos_epoch_ready_never_published_unknown_then_timeout`, `T17_pos_epoch_readiness_only_alive_not_running_in_start_then_healthy` | `T17_neg_crashed_start_never_validates`, `T17_neg_epoch_dead_at_entry_fail_counts`, `T17_neg_epoch_crash_in_start_still_candidate_crash`, `T17_neg_epoch_protected_evidence_not_restarted`, `T17_neg_epoch_readiness_only_dead_at_entry_fail_counts` | E-H `results/logs/b1-tests-green.txt`; Q-42 tests `results/logs/b2-q42-green.txt` |
| SPEC §6 T-81 | `T81_pos_pre_epoch_sample_delivered_after_entry_ignored`, `T81_pos_pre_epoch_sample_each_candidate_signal_ignored` | `T81_neg_sample_at_t_sub_counts`, `T81_neg_post_epoch_unavailable_counts` | E-H `results/logs/b2-q42-green.txt` |
| SPEC §6 T-18 | `T18_pos_import_failed_rolls_back` | `T18_neg_ok_completion_no_rollback` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-19 | `T19_pos_effect_deadline_rolls_back` | `T19_neg_one_us_before_effect_deadline` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-20 | `T20_pos_journal_timeout_and_failure` | `T20_neg_before_journal_deadline_and_in_rollback` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-21 | `T21_pos_any_fail_rolls_back` | `T21_neg_all_pass_no_rollback` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-22 | `T22_pos_colocated_reaction_rolls_back` | `T22_neg_one_us_before_reaction_holds` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-23 | `T23_pos_offcpu_evidence_timeout_rolls_back` | `T23_neg_offcpu_before_timeout_holds` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-24 | `T24_pos_readiness_timeout_rolls_back` | `T24_neg_before_readiness_timeout_holds` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-25 | `T25_pos_other_evidence_timeout_rolls_back` | `T25_neg_before_evidence_timeout_holds` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-26 | `T26_pos_unknown_holds_with_reason` | `T26_neg_same_key_no_repeat` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-27 | `T27_pos_hold_cleared_note` | `T27_neg_no_hold_no_note` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-28 | `T28_pos_first_all_pass_tick_sets_hold` | `T28_neg_not_all_pass_no_hold` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-29 | `T29_pos_non_pass_resets_hold` | `T29_neg_pass_event_keeps_hold` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-30 | `T30_pos_hold_down_elapsed_promotes`, `T30_pos_promote_notes_precondition_restored` | `T30_neg_one_us_short_of_hold_down` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-31 | `T31_pos_promote_boundary_mode_changed_holds` | `T31_neg_promote_not_in_recheck_promotes` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-32 | `T32_pos_mode_restored_note` | `T32_neg_mode_not_restored_no_note` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-33 | `T33_pos_precondition_timeout_rolls_back` | `T33_neg_one_us_before_precondition_timeout` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-34 | `T34_pos_switch_confirmed_done` | `T34_neg_backend_not_candidate_not_ok` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-35 | `T35_pos_done_durable_enters_watch_and_reports` | `T35_neg_done_not_durable_no_report` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-36 | `T36_pos_mode_changed_at_switch_rolls_back` | `T36_neg_sequence_changed_mode_allowed_confirms` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-37 | `T37_pos_switch_failed_holds_then_rolls_back` | `T37_neg_switch_ok_no_hold` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-38 | `T38_pos_switch_deadline_rolls_back` | `T38_neg_one_us_before_switch_deadline` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-39 | `T39_pos_validate_cause_in_promote_rolls_back` | `T39_neg_all_pass_in_promote_no_rollback` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-40 | `T40_pos_mode_left_after_switch_rolls_back` | `T40_neg_effect_wait_no_mode_rollback` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-41 | `T41_pos_watch_fail_rolls_back` | `T41_neg_offcpu_fail_in_watch_notes_only` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-42 | `T42_pos_watch_colocated_reaction_rolls_back` | `T42_neg_one_us_before_watch_reaction` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-43 | `T43_pos_watch_mode_left_rolls_back` | `T43_neg_watch_mode_still_allowed` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-44 | `T44_pos_watch_evidence_timeout_rolls_back` | `T44_neg_one_us_before_watch_evidence_timeout` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-45 | `T45_pos_offcpu_not_pass_note` | `T45_neg_noted_once_until_pass_again` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-46 | `T46_pos_window_elapsed_commits` | `T46_neg_one_us_short_of_window` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-47 | `T47_pos_remove_after_intent_durable` | `T47_neg_commit_durable_intent_not` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-48 | `T48_pos_remove_failure_noted` | `T48_neg_remove_ok_no_note` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-49 | `T49_pos_entry_abandons_and_acts_first` | `T49_neg_check_never_rolls_back` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-50 | `T50_pos_contain_resolutions` | `T50_neg_before_contain_deadline` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-51 | `T51_pos_restore_resolutions` | `T51_neg_before_restore_deadline` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-52 | `T52_pos_graceful_stop_done` | `T52_neg_still_running_not_done` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-53 | `T53_pos_graceful_failure_escalates_once` | `T53_neg_graceful_ok_no_forced` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-54 | `T54_pos_forced_stop_resolutions` | `T54_neg_no_second_forced_stop` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-55 | `T55_pos_all_resolved_rolled_back` | `T55_neg_route_failed_not_rolled_back` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-56 | `T56_pos_route_not_restored_attention` | `T56_neg_all_ok_not_attention` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-57 | `T57_pos_report_after_terminal_durable` | `T57_neg_no_report_before_durable_or_when_broken` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-58 | `T58_pos_report_blocked_note_once` | `T58_neg_before_journal_timeout` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-59 | `T59_pos_time_check` | `T59_neg_equal_and_max_now_accepted` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-60 | `T60_pos_sample_rejections` | `T60_neg_fresh_sample_accepted` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-61 | `T61_pos_wrong_txid_completion_ignored` | `T61_neg_matching_completion_processed` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-62 | `T62_pos_journal_event_rejections` | `T62_neg_valid_durable_accepted` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-63 | `T63_pos_unused_events_ignored` | `T63_neg_tick_never_ignored` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-64 | `T64_pos_containment_unavailable_recorded` | `T64_neg_without_report_contain_pending` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-65 | `T65_pos_journal_failed_in_rollback_noted` | `T65_neg_journal_failed_in_validate_rolls_back` | E-H `results/logs/b1-tests-green.txt` |
| SPEC §6 T-66 | `T66_pos_capacity_exceeded_fails_closed` | `T66_neg_capacity_sufficient` | E-H `results/logs/b1-tests-green.txt` |
| Evidence status, freshness, values (SPEC §9.1, §9.3; Q-1, Q-4, Q-5, Q-6) | `ev_status_pass_until_max_age_exclusive_q1`, `ev_unknown_observation_overrides_fresh`, `ev_fn_window_miss_boundary`, `ev_fn_warning_budget`, `ev_priority_cap_boundary`, `ev_route_expected_backend`, `ev_ready_and_alive_codes` | `ev_status_awaiting_then_never_published`, `ev_status_stale_seen_reason`, `ev_unknown_samples_never_restart_timer_q4`, `ev_late_pass_sample_is_stale`, `ev_sample_before_subscription_is_stale`, `ev_fn_incomplete_unknown_and_over_budget_fails_q5`, `ev_fn_invalid_counts_q6`, `ev_route_unavailable_and_silent_after_rollback` | E-H `results/logs/b1-tests-green.txt` |
| Aggregation, sets P and C, hold-down reset (SPEC §10, T-28/T-29) | `ev_aggregation`, `ev_offcpu_blocks_promote_not_commit` | `ev_hold_down_restarts_after_reset` | E-H `results/logs/b1-tests-green.txt` |
| UNKNOWN timer boundaries t−1 / t / t+1 and the 5 ms window (SPEC §9.2) | `ev_timer_colocated_validate`, `ev_timer_colocated_watch`, `ev_timer_offcpu_validate` | `ev_timer_readiness`, `ev_timer_other_evidence`, `ev_timer_watch_evidence`, `ev_timer_stale_threshold` | E-H `results/logs/b1-tests-green.txt` |
| Rollback entry by state and history flags (SPEC §8.1; rev 3 R1, R2) | `rb_from_import_after_effect`, `rb_from_stage_after_effect`, `rb_from_start_after_effect`, `rb_from_validate`, `rb_from_promote_before_switch_effect`, `rb_from_promote_after_switch_effect`, `rb_from_watch` | `rb_from_import_before_effect`, `rb_from_start_before_effect` | E-H `results/logs/b1-tests-green.txt` |
| Rollback progress and terminal decision (SPEC §8.2, §8.3; rev 3 R3, R4) | `rb_containment_unavailable_outcome_by_route_and_stop`, `rb_all_items_time_out` | `rb_duplicate_and_conflicting_confirmations` | E-H `results/logs/b1-tests-green.txt` |
| rev 3 R6 (a)–(i) | `R6a_switch_without_completion_restores`, `R6b_failed_switch_still_restores`, `R6d_start_without_completion_contains_and_stops`, `R6f_terminal_waits_for_containment`, `R6g_not_applicable_not_emitted` | `R6c_switch_intent_only_no_restore`, `R6e_late_switch_completion_ignored`, `R6h_restore_backend_mismatch_attention`, `R6i_stop_observes_running_failed` | E-H `results/logs/b1-tests-green.txt` |
| rev 3 R5 outcome table, every row (SPEC Appendix A; the pure outcome function on all 80 rows, `step` on every reachable row) | ROLLED_BACK rows: `R5_01`, `R5_04`, `R5_13`, `R5_16`, `R5_17`, `R5_20`, `R5_29`, `R5_32`, `R5_33`, `R5_36`, `R5_45`, `R5_48`, `R5_49`, `R5_52`, `R5_61`, `R5_64`, `R5_65`, `R5_68`, `R5_77`, `R5_80` | ATTENTION rows: `R5_02`, `R5_03`, `R5_05`, `R5_06`, `R5_07`, `R5_08`, `R5_09`, `R5_10`, `R5_11`, `R5_12`, `R5_14`, `R5_15`, `R5_18`, `R5_19`, `R5_21`, `R5_22`, `R5_23`, `R5_24`, `R5_25`, `R5_26`, `R5_27`, `R5_28`, `R5_30`, `R5_31`, `R5_34`, `R5_35`, `R5_37`, `R5_38`, `R5_39`, `R5_40`, `R5_41`, `R5_42`, `R5_43`, `R5_44`, `R5_46`, `R5_47`, `R5_50`, `R5_51`, `R5_53`, `R5_54`, `R5_55`, `R5_56`, `R5_57`, `R5_58`, `R5_59`, `R5_60`, `R5_62`, `R5_63`, `R5_66`, `R5_67`, `R5_69`, `R5_70`, `R5_71`, `R5_72`, `R5_73`, `R5_74`, `R5_75`, `R5_76`, `R5_78`, `R5_79` | E-H `results/logs/b1-tests-green.txt` |
| Forward lifecycle, journal_failed and journal timeout (SPEC §12.2) | `lc_full_forward_lifecycle` | `lc_journal_failed_before_effect`, `lc_journal_failed_with_effect_pending`, `lc_journal_timeout_done_wait` | E-H `results/logs/b1-tests-green.txt` |
| Completion-handling table rows 1–9 (SPEC §12.3) | `cmp_row9_processed` | `cmp_row1_wrong_txid`, `cmp_row2_never_issued_or_kind_differs`, `cmp_row3_invalid_values`, `cmp_row4_after_terminal`, `cmp_row5_abandoned`, `cmp_row6_resolved_by_timeout`, `cmp_row7_8_duplicate_and_conflicting` | E-H `results/logs/b1-tests-green.txt` |
| Journal events (SPEC §12.5) | `jr_jd_prefix_semantics` | `jr_jd_after_jf`, `jr_jf_classes`, `jr_jf_in_idle_unknown` | E-H `results/logs/b1-tests-green.txt` |
| BI-6 reporting gate (SPEC §12.6) | `bi6_rollback_actions_not_gated`, `bi6_late_durable_allows_report` | `bi6_no_report_before_durable` | E-H `results/logs/b1-tests-green.txt` |
| Ignored-NOTE cap, capacity fails closed (SPEC §12.4, §12.7, T-66) | `cap_ignored_notes_suppressed` | `cap_rollback_step_exceeds_act_cap`, `cap_null_arguments` | E-H `results/logs/b1-tests-green.txt` |
| Numeric boundaries (SPEC §2, §3.2–§3.4) | `num_large_times_no_overflow` | `num_config_bounds`, `num_profile_bounds`, `num_manifest_bounds`, `num_init_now_bounds`, `num_profile_max_age_against_evidence_timeout` | E-H `results/logs/b1-tests-green.txt` |
| Determinism and canonical same-now order (SPEC §1, §7.5) | `det_same_inputs_identical_trace`, `canon_same_now_exact_trace` | `canon_cmp_order` | E-H `results/logs/b1-tests-green.txt` |
| Evaluation order and tie-breaks (SPEC §7.2, §7.4; D1) | `ord_lowest_function_within_cause`, `ord_emission_order_and_record_ids` | `ord_check_timeout_wins_over_restored_mode`, `ord_evidence_fail_over_unknown_timer`, `ord_journal_timeout_first`, `ord_promote_prehold_rollback_before_restore_d1`, `ord_promote_prehold_evidence_over_precondition_timeout_d1`, `ord_promote_mode_left_before_readiness_d1` | E-H `results/logs/b1-tests-green.txt` |
| PROMOTE check-act-recheck (T-11, T-12, T-36 in PROMOTE) | `pr_recheck_hold_and_restore_at_switch` | — (the hold/restore pair is in `T11_*`, `T12_*`) | E-H `results/logs/b1-tests-green.txt` |
| Trace writer (SPEC §14.1; D3) | `tr_shortfall_text` | `tr_overflow_and_termination`, `tr_out_of_enumeration_values_decimal_d3`, `tr_unknown_event_type_unexpected` | E-H `results/logs/b1-tests-green.txt` |
| Golden traces of SPEC §14.3–§14.5, byte for byte | `golden_example1_clean_rollout`, `golden_example2_validate_rollback_lka`, `golden_example3_watch_rollback_attention` | `golden_negative_changed_input_differs` | E-H `results/logs/b1-tests-green.txt` |
| Invariant API (SPEC §13; PASS / FAIL / NOT_EVALUABLE, a stub never a pass, complete == 0 in B1) | `inv_classification_table`, `inv_examples_every_step_no_failure`, `inv_bi1_world`, `inv_bi2_promote`, `inv_bi3_unknown_to_pass`, `inv_bi4_remove_previous`, `inv_bi5_route_confirmation`, `inv_bi6_reports`, `inv_bi8_fail_closed`, `inv_bi11_world_terminal`, `inv_bi13_check_before_effect`, `inv_bi8_failed_and_timed_out_forward` | `inv_not_evaluable_in_core`, `inv_bad_id_and_missing_step`, `inv_summary_never_complete_in_b1` | E-H `results/logs/b1-tests-green.txt` |

## B2 core tests (Prompt 19 Task 2: decisions D7, D8, D9; tests written from `docs/SPEC.md` before the code)

Tests in `core/tests/test_core_b2.c` (and the purity-gate script test for the header rule), same flags as B1, run by `make verify-host`. Status at the SPEC commit: **planned, no test yet** (RED); `scripts/check-spec-trace.py` checks from Task 2 on that every SPEC T-row has a positive and a negative test listed here or in "B1 core tests" and that each named C test exists in `core/tests/`.

| requirement | positive test | negative / boundary test | evidence |
|---|---|---|---|
| SPEC §6 T-36 (D7 text) | `T36_pos_invalid_mode_changed_seq_rolls_back` | `T36_neg_invalid_mode_same_seq_confirms` | E-H `results/logs/b2-tests-green.txt` |
| SPEC §6 T-67 | `T67_pos_unknown_event_type_noted` | `T67_neg_known_event_types_not_unexpected` | E-H `results/logs/b2-tests-green.txt` |
| SPEC §6 T-68 | `T68_pos_null_arguments_e_arg` | `T68_neg_valid_arguments_ok` | E-H `results/logs/b2-tests-green.txt` |
| SPEC §6 T-69 | `T69_pos_validate_mode_timeout_rolls_back` | `T69_neg_one_us_before_mode_timeout` | E-H `results/logs/b2-tests-green.txt` |
| SPEC §6 T-70 | `T70_pos_watch_mode_timeout_rolls_back` | `T70_neg_unrestricted_watch_no_mode_timeout` | E-H `results/logs/b2-tests-green.txt` |
| SPEC §6 T-71 | `T71_pos_validate_stale_mode_holds_unknown`, `T71_pos_member_unknown_when_mode_unknown` (§10 member: unknown mode) | `T71_neg_mode_one_us_before_stale_no_hold` | E-H `results/logs/b2-tests-green.txt` |
| SPEC §6 T-72 | `T72_pos_watch_stale_mode_blocks_commit` | `T72_neg_watch_fresh_mode_commits` | E-H `results/logs/b2-tests-green.txt` |
| SPEC §6 T-73 | `T73_pos_check_stale_mode_holds_unavailable`, `T73_pos_start_stale_mode_holds`, `T73_pos_promote_stale_mode_holds` | `T73_neg_check_fresh_mode_passes` | E-H `results/logs/b2-tests-green.txt` |
| SPEC §6 T-74 | `T74_pos_unrestricted_stale_mode_ignored` | `T74_neg_restricted_stale_mode_holds` | E-H `results/logs/b2-tests-green.txt` |
| SPEC §6 T-75 | `T75_pos_bad_policy_or_mode_age_refused` | `T75_neg_valid_policy_values_accepted` | E-H `results/logs/b2-tests-green.txt` |
| SPEC §6 T-76 | `T76_pos_mode_age_not_below_timeouts_invalid` | `T76_neg_unrestricted_any_mode_age_valid` | E-H `results/logs/b2-tests-green.txt` |
| SPEC §6 T-77 | `T77_pos_readiness_only_promotes_despite_fn_fail` | `T77_neg_full_same_inputs_rolls_back` | E-H `results/logs/b2-tests-green.txt` |
| SPEC §6 T-78 | `T78_pos_readiness_only_commits_despite_fn_unknown` | `T78_neg_full_same_inputs_rolls_back` | E-H `results/logs/b2-tests-green.txt` |
| SPEC §6 T-79 | `T79_pos_readiness_only_alive_fail_rolls_back`, `T79_pos_readiness_only_crash_rolls_back`, `T79_pos_readiness_only_readiness_timeout`, `T79_pos_readiness_only_journal_failed`, `T79_pos_readiness_only_mode_precondition` | `T79_neg_readiness_only_alive_pass_no_rollback` | E-H `results/logs/b2-tests-green.txt` |
| SPEC §6 T-80 | `T80_pos_init_line_names_readiness_only` | `T80_neg_full_init_line_unchanged` | E-H `results/logs/b2-tests-green.txt` |
| SPEC §13 BI-11 observation-based shortfall (Q-44): sound and complete CONFIRMED items; no leftover, empty shortfall | `BI11_pos_confirmed_complete_shortfall_pass`, `BI11_pos_no_leftover_empty_shortfall_pass` | `BI11_neg_confirmed_item_contradicted_fail`, `BI11_neg_leftover_not_reported_fail` | E-H `results/logs/b2-bi11-green.txt` |
| SPEC §13 BI-11 UNCONFIRMED items (Q-44, Q-46): `timeout` and `error` give PASS_WITH_UNKNOWN with and without the world leftover; a late completion changes nothing | `BI11_pos_timeout_and_error_items_pass_with_unknown`, `BI11_pos_late_completion_keeps_pass_with_unknown` | `BI11_neg_confirmed_mismatch_item_is_not_unknown` | E-H `results/logs/b2-bi11-green.txt` |
| SPEC §13 summary with PASS_WITH_UNKNOWN; NOT_EVALUABLE reasons unchanged (readiness_only, external, specified later) | `BI11_pos_summary_counts_pass_with_unknown` | `BI11_neg_not_evaluable_reasons_unchanged`, `BI11_neg_pass_with_unknown_is_never_verified` | E-H `results/logs/b2-bi11-green.txt` |
| SPEC §13 BI-2, BI-8 under D9 | `inv_ro_bi2_bi8_not_evaluable` | `inv_full_bi2_bi8_evaluated` | E-H `results/logs/b2-tests-green.txt` |
| SPEC §12.8 no `core_recover` (D7; superseded by C-11, Step C recovery section below: the purity rule changes in C-12) | `test-check-core-purity.sh` `header_declares_no_recover` | `test-check-core-purity.sh` `fake_header_with_recover_refused` | E-H `results/logs/b2-tests-green.txt` |

## Step C decisions (PROMPT 23-B D2: Q-50 … Q-54, project lead 2026-12-06; tests in `core/tests/test_core_b2.c`)

| requirement | positive test | negative / boundary test | evidence |
|---|---|---|---|
| SPEC §3.6 Q-51: the `CHECK` event's mode is a mode sample under §9.3's rules, no ignored-event NOTE | `Q51_pos_check_mode_not_applicable_not_applied_no_note` | `Q51_neg_check_mode_newer_valid_applied` | E-H `results/logs/stepc-d2-sentences.txt` |
| SPEC §6 T-32 Q-52: T-30 evaluated with the would-be `hold_since` (`hold_cleared` before `precondition_restored`) | `Q52_pos_hold_down_zero_promotes_hold_cleared_first` | `Q52_neg_hold_down_nonzero_t32_restores_without_promote` | E-H `results/logs/stepc-d2-sentences.txt` |
| SPEC §9.3 Q-53: `route_confirmed` UNAVAILABLE is `unavailable` also in PROMOTE EFFECT_WAIT | `Q53_pos_route_unavailable_in_effect_wait_reason_unavailable` | `Q53_neg_route_observed_in_effect_wait_in_transition` | E-H `results/logs/stepc-d2-sentences.txt` |
| SPEC §6 T-63 Q-54: ignored-event name map, the terminal case first | `Q54_pos_repeated_cunav_after_terminal_unexpected` | `Q54_neg_repeated_cunav_before_terminal_duplicate` | E-H `results/logs/stepc-d2-sentences.txt` |
| SPEC §8.1 Q-50: ROLLBACK never removes or re-creates the previous container (core part; adapter part = step D Q-55) | `Q50_pos_rollback_never_removes_or_recreates_prev` | `Q50_neg_commit_path_removes_prev` | E-H `results/logs/stepc-d2-sentences.txt` |

## Step C recovery (PROMPT 25, C-11: Q-39 / DR-C1 option (a), project lead 2026-12-06)

Trace vocabulary added by the decision (appended after the existing values, so earlier numeric values are unchanged):

| item | name | where |
|---|---|---|
| NOTE name (informational, not capped) | `recovery` (`ref` = the `last_rec` of the journal prefix) | SPEC §12.8 RV-4, §12.4; plan §7.3 step 4 "`NOTE:recovery`" |
| rollback reason | `recovery` (`what=-`, `m1` = `intent_mask`, `m2` = `max_aid`) | SPEC §11, §12.8 RV-4 |
| core entry | `core_recover(st, in, now, out)` with input `core_recovery_in_t` | SPEC §12.8 RV-1 … RV-10 (RV-10 since C-16) |
| trace line | `EV n now RECOVER tx= last= aid= intents= terminal= recovery= route_restore= stop_graceful= stop_forced=` (the last three since C-16/C-17) | SPEC §14.1 |
| invariant reasons | `NO_RECOVERY` (NOT_EVALUABLE), `RECOVERY_MISMATCH`, `RECOVERY_NOT_IDEMPOTENT` (FAIL) | SPEC §13 BI-7, `docs/INVARIANTS.md` |

Requirement rows (tests written first in C-12, `core/tests/test_core_recover.c`; red run `results/logs/stepc-recovery-r2-red.txt`, green run `results/logs/stepc-recovery-r2-green.txt`):

| requirement | positive test | negative / boundary test | evidence |
|---|---|---|---|
| SPEC §12.8 RV-2 no action: empty journal, terminal record (C-17: the earlier-recovery case (c) is replaced by RV-10; test renamed `RV2_pos_completed_recovery_no_action`) | `RV2_pos_empty_journal_no_action`, `RV2_pos_terminal_record_no_action`, `RV2_pos_completed_recovery_no_action` | `RV2_neg_non_terminal_transaction_acts` | E-H `results/logs/stepc-recovery-r2-green.txt` |
| SPEC §12.8 RV-3, RV-4 fixed record sequence: start INTENT only; route_switch and start INTENTs; no INTENT | `RV4_pos_start_intent_only_note_decision_contain_stop`, `RV4_pos_route_switch_and_start_restore_and_stop`, `RV4_pos_no_intent_rolled_back_at_once`, `RV4_pos_import_stage_left_behind`, `RV4_pos_rollback_continues_by_core_step` | `RV4_neg_start_only_no_route_restore`, `RV4_neg_no_start_no_contain_no_stop` | E-H `results/logs/stepc-recovery-r2-green.txt` |
| SPEC §12.8 RV-5 in-flight WATCH and `commit_lost_by_design` rolled back; a rollback in progress | `RV5_pos_inflight_watch_rolled_back`, `RV5_pos_commit_lost_by_design_rolled_back`, `RV5_pos_rollback_in_progress_recovered_with_reason_recovery` | `RV5_neg_commit_durable_no_action` | E-H `results/logs/stepc-recovery-r2-green.txt` |
| SPEC §12.8 RV-6 (Q-50) recovery never emits import, stage, start or remove_previous | `RV6_pos_never_emits_forward_effects` | `RV6_neg_remove_previous_intent_sets_nothing` | E-H `results/logs/stepc-recovery-r2-green.txt` |
| SPEC §12.8 RV-7 determinism (C-17: idempotence restated as convergence, rows below; test renamed `RV7_pos_rerun_on_own_output`) | `RV7_pos_rerun_on_own_output`, `RV7_pos_deterministic` | `RV7_neg_extension_without_recovery_flag_acts_again`, `RV7_neg_different_now_changes_only_deadlines` | E-H `results/logs/stepc-recovery-r2-green.txt`; P-7 on every simulator journal prefix `results/logs/stepc-recovery-r2-props.txt` |
| SPEC §12.8 RV-8 errors | `RV8_pos_null_arguments_e_arg`, `RV8_pos_boundary_values_accepted` | `RV8_neg_invalid_inputs_e_arg_state_unchanged`, `RV8_neg_capacity_e_capacity_state_unchanged` | E-H `results/logs/stepc-recovery-r2-green.txt` |
| SPEC §12.8 C-12 purity gate: `core_recover` declared and accepted, its body held to the purity rules | `test-check-core-purity.sh` `header_declares_recover`, `fake_header_with_recover_accepted` | `test-check-core-purity.sh` `recover_body_with_stdio_refused` | E-H `results/logs/stepc-recovery-r2-green.txt` |
| SPEC §13 BI-7 recovery-step predicate | `BI7_pos_recovery_steps_pass_all_inputs` | `BI7_neg_forged_output_mismatch`, `BI7_neg_each_field_forged_mismatch`, `BI7_neg_forged_output_not_idempotent`, `BI7_neg_no_recovery_input_not_evaluable` | E-H `results/logs/stepc-recovery-r2-green.txt` |

## Step C recovery in progress (PROMPT 26, C-16: Q-57 option (b), project lead 2026-12-06)

No new record type, NOTE name, reason or invariant reason. The recovery input and the RECOVER trace line gain the
rollback items' `DONE` records after the last `DECISION rollback` (`route_restore=`, `stop_graceful=`, `stop_forced=`,
values `result:cause` of the existing DONE vocabulary; SPEC §12.8 RV-1, §14.1; J-28). Requirement rows (C-17: the
model and its tests first, `tests/ref/test_model_recover.py`; then the core tests, red on the unchanged core
`results/logs/stepc-q57-red.txt`; green `results/logs/stepc-q57-green.txt`; comparison
`results/logs/stepc-q57-refcheck.txt`):

| requirement | positive test | negative / boundary test | evidence |
|---|---|---|---|
| SPEC §12.8 RV-10 recovery in progress: contain always re-issued; route_restore and stop by their DONE records; stop_forced resumes a failed graceful stop; no NOTE and no DECISION rollback | `RV10_pos_in_progress_reissues_contain_route_stop`, `RV10_pos_route_done_not_reissued`, `RV10_pos_graceful_done_not_reissued`, `RV10_pos_contain_always_reissued`, `RV10_pos_failed_graceful_resumes_forced`, `RV10_pos_forced_done_resolves_stop`, `RV10_pos_start_only_contain_and_stop`, `RV10_pos_terminal_carries_journal_resolutions`, `RV10_pos_commit_lost_by_design_interrupted`; model test RV10_pos_* (tests/ref/test_model_recover.py) | `RV10_neg_no_note_no_decision_no_forward_effect`, `RV10_neg_failed_route_never_retried`; model test RV10_neg_no_note_no_decision_no_forward (tests/ref/test_model_recover.py) | E-H `results/logs/stepc-q57-green.txt`; ref-check sources rec2, ir1t, ir1, ir2t, ir2 `results/logs/stepc-q57-refcheck.txt` |
| SPEC §12.8 RV-10 nothing pending (no start INTENT): DECISION terminal only | `RV10_pos_nothing_pending_terminal_only`; model test RV10_pos_nothing_pending_terminal_only (tests/ref/test_model_recover.py) | `RV10_neg_no_note_no_decision_no_forward_effect` (masks without start) | E-H `results/logs/stepc-q57-green.txt` |
| SPEC §12.8 RV-2 a completed recovery (terminal record) yields nothing | `RV2_pos_completed_recovery_no_action`; model test RV2_pos_completed_recovery_nothing (tests/ref/test_model_recover.py) | `RV2_neg_non_terminal_transaction_acts` | E-H `results/logs/stepc-q57-green.txt`; `completed_prefix` in P-7 and `--conv` |
| SPEC §12.8 RV-7 convergence, result identical (every crash point inside a recovery, chains of two further crashes) | `RV7_pos_converges_every_crash_point` (success and timeout completions, depth 2), `RV7_pos_rerun_on_own_output`; P-7 interrupted recovery (real writer and reader, depth 2, cap 50000); `recprefix.py --conv` on ir1, ir2; model test RV7_pos_converges_result_identical (tests/ref/test_model_recover.py) | `RV7_neg_extension_without_recovery_flag_acts_again` | E-H `results/logs/stepc-q57-green.txt`; `results/logs/stepc-q57-refcheck.txt` |
| SPEC §13 BI-7 restated: (1) per-step evaluator, (2) convergence property | `BI7_pos_recovery_steps_pass_all_inputs`, `RV10_neg_no_note_no_decision_no_forward_effect` (BI-7 PASS on 160 in-progress inputs); (2) as the RV-7 row | `BI7_neg_forged_output_not_idempotent` (NOTE recovery, DECISION rollback prepended to an in-progress output), `BI7_neg_in_progress_forged_reissue_mismatch` (coverage-driven, after the code), `BI7_neg_forged_output_mismatch`, `BI7_neg_each_field_forged_mismatch` | E-H `results/logs/stepc-q57-green.txt`; `bi7_pass` on every recovery step of ref-check and P-7 |
| JOURNAL_FORMAT J-28 rollback-item DONEs after the last DECISION rollback | `J28_pos_rollback_dones_after_last_decision` | `J28_neg_rollback_dones_reset_by_decision_tx_and_tail` | E-H `results/logs/stepc-q57-green.txt`; red `results/logs/stepc-q57-red.txt`; `recprefix.py --check` equals the reader on sc, cp0, cp1 |

## B2 manifest parser tests (Prompt 19 Task 4: rules M-1..M-23 of `docs/MANIFEST_FORMAT.md`; tests written before the parser)

Tests in `parse/tests/test_manifest.c`, built strict and with ASan/UBSan (`make test-parse test-parse-san`). `scripts/check-spec-trace.py --rules` checks that every rule **M-n** in the format document has a row here with a positive and a negative test registered in `parse/tests/`. The template comparison (`tests/scripts/test_manifest_templates.py`) and the differential (`scripts/manifest-differential.py`) are recorded separately in `results/logs/b2-manifest-diff-part1.txt`.

| requirement | positive test | negative / boundary test | evidence |
|---|---|---|---|
| MANIFEST_FORMAT M-1 | `M1_pos_parse_fills_output` | `M1_neg_error_zeroes_output_and_null_args` | E-H `results/logs/b2-parse-green.txt` |
| MANIFEST_FORMAT M-2 | `M2_pos_allowed_mask_from_caller` | `M2_neg_cpu_outside_caller_mask` | E-H `results/logs/b2-parse-green.txt` |
| MANIFEST_FORMAT M-3 | `M3_pos_exactly_max_size` | `M3_neg_empty_and_too_long` | E-H `results/logs/b2-parse-green.txt` |
| MANIFEST_FORMAT M-4 | `M4_pos_tab_cr_lf_whitespace` | `M4_neg_non_ascii_and_control` | E-H `results/logs/b2-parse-green.txt` |
| MANIFEST_FORMAT M-5 | `M5_pos_subset_accepted` | `M5_neg_literals_numbers_escapes_syntax` | E-H `results/logs/b2-parse-green.txt` |
| MANIFEST_FORMAT M-6 | `M6_pos_surrounding_whitespace` | `M6_neg_trailing_and_non_object` | E-H `results/logs/b2-parse-green.txt` |
| MANIFEST_FORMAT M-7 | `M7_pos_depth_three` | `M7_neg_depth_four` | E-H `results/logs/b2-parse-green.txt` |
| MANIFEST_FORMAT M-8 | `M8_pos_127_bytes` | `M8_neg_128_bytes` | E-H `results/logs/b2-parse-green.txt` |
| MANIFEST_FORMAT M-9 | `M9_pos_largest_uint_reaches_field_rule` | `M9_neg_above_uint32` | E-H `results/logs/b2-parse-green.txt` |
| MANIFEST_FORMAT M-10 | `M10_pos_four_elements_reach_field_rule` | `M10_neg_five_elements` | E-H `results/logs/b2-parse-green.txt` |
| MANIFEST_FORMAT M-11 | `M11_pos_same_name_in_different_objects` | `M11_neg_duplicate_key` | E-H `results/logs/b2-parse-green.txt` |
| MANIFEST_FORMAT M-12 | `M12_pos_any_key_order` | `M12_neg_unknown_and_missing_key` | E-H `results/logs/b2-parse-green.txt` |
| MANIFEST_FORMAT M-13 | `M13_pos_example_types` | `M13_neg_wrong_types` | E-H `results/logs/b2-parse-green.txt` |
| MANIFEST_FORMAT M-14 | `M14_pos_boundaries` | `M14_neg_out_of_range` | E-H `results/logs/b2-parse-green.txt` |
| MANIFEST_FORMAT M-15 | `M15_pos_one_character` | `M15_neg_empty_string` | E-H `results/logs/b2-parse-green.txt` |
| MANIFEST_FORMAT M-16 | `M16_pos_modes_and_stages` | `M16_neg_bad_modes_and_stages` | E-H `results/logs/b2-parse-green.txt` |
| MANIFEST_FORMAT M-17 | `M17_pos_single_allowed_cpu` | `M17_neg_multi_empty_or_forbidden` | E-H `results/logs/b2-parse-green.txt` |
| MANIFEST_FORMAT M-18 | `M18_pos_non_root_10` | `M18_neg_root_or_other` | E-H `results/logs/b2-parse-green.txt` |
| MANIFEST_FORMAT M-19 | `M19_pos_placeholders_or_filled` | `M19_neg_mixed_or_malformed` | E-H `results/logs/b2-parse-green.txt` |
| MANIFEST_FORMAT M-20 | `M20_pos_slash_path` | `M20_neg_relative_path` | E-H `results/logs/b2-parse-green.txt` |
| MANIFEST_FORMAT M-21 | `M21_pos_migration_rules_met` | `M21_neg_migration_rules_broken` | E-H `results/logs/b2-parse-green.txt` |
| MANIFEST_FORMAT M-22 | `M22_pos_conversion_to_core` | `M22_neg_unknown_id_refused` | E-H `results/logs/b2-parse-green.txt` |
| MANIFEST_FORMAT M-23 | `M23_pos_parsed_manifest_rechecks` | `M23_neg_tampered_struct_refused` | E-H `results/logs/b2-parse-green.txt` |

## B2 journal codec and reader tests (Prompt 19 Task 5: rules J-1..J-29 of `docs/JOURNAL_FORMAT.md`; tests written before the code)

Tests in `parse/tests/test_journal.c`, built strict and with ASan/UBSan (`make test-parse test-parse-san`). `scripts/check-spec-trace.py --rules` checks that every rule **J-n** has a row here with a positive and a negative test registered in `parse/tests/`. The sweeps of Task 5 are rows J-13 (chain break at every position), J-22 (truncation at every byte offset; bit flip at every bit); round trip of every slot layout: `round_trip_every_layout`; real core output: J-25. Known-answer values: `tests/scripts/journal_digest_kat.py` (independent Python).

| requirement | positive test | negative / boundary test | evidence |
|---|---|---|---|
| JOURNAL_FORMAT J-1 | `J1_pos_little_endian_layout` | `J1_neg_big_endian_fields_refused` | E-H `results/logs/b2-journal-green.txt` |
| JOURNAL_FORMAT J-2 | `J2_pos_records_back_to_back` | `J2_neg_byte_between_records` | E-H `results/logs/b2-journal-green.txt` |
| JOURNAL_FORMAT J-3 | `J3_pos_magic_version_kind` | `J3_neg_bad_magic_fmt_kind` | E-H `results/logs/b2-journal-green.txt` |
| JOURNAL_FORMAT J-4 | `J4_pos_min_and_max_length` | `J4_neg_length_out_of_bounds_or_inconsistent` | E-H `results/logs/b2-journal-green.txt` |
| JOURNAL_FORMAT J-5 | `J5_pos_time_range_bounds` | `J5_neg_time_out_of_range` | E-H `results/logs/b2-journal-green.txt` |
| JOURNAL_FORMAT J-6 | `J6_pos_header_first_fields` | `J6_neg_headerless` | E-H `results/logs/b2-journal-green.txt` |
| JOURNAL_FORMAT J-7 | `J7_pos_single_header` | `J7_neg_second_header` | E-H `results/logs/b2-journal-green.txt` |
| JOURNAL_FORMAT J-8 | `J8_pos_policy_in_header` | `J8_neg_policy_or_nfn_out_of_range` | E-H `results/logs/b2-journal-green.txt` |
| JOURNAL_FORMAT J-9 | `J9_pos_slot_counts` | `J9_neg_slot_count_mismatch` | E-H `results/logs/b2-journal-green.txt` |
| JOURNAL_FORMAT J-10 | `J10_pos_enum_boundaries` | `J10_neg_enum_out_of_range` | E-H `results/logs/b2-journal-green.txt` |
| JOURNAL_FORMAT J-11 | `J11_pos_name_equals_kind` | `J11_neg_name_differs_from_kind` | E-H `results/logs/b2-journal-green.txt` |
| JOURNAL_FORMAT J-12 | `J12_pos_crc32c_check_value` | `J12_neg_crc_mismatch_refused` | E-H `results/logs/b2-journal-green.txt` |
| JOURNAL_FORMAT J-13 | `J13_pos_chain_links` | `J13_neg_chain_break_every_position` | E-H `results/logs/b2-journal-green.txt` |
| JOURNAL_FORMAT J-14 | `J14_pos_config_digest_known_answers` | `J14_neg_every_field_changes_digest` | E-H `results/logs/b2-journal-green.txt` |
| JOURNAL_FORMAT J-15 | `J15_pos_seq_strictly_increasing` | `J15_neg_seq_gap_repeat_decrease` | E-H `results/logs/b2-journal-green.txt` |
| JOURNAL_FORMAT J-16 | `J16_pos_txid_non_decreasing` | `J16_neg_txid_decrease_or_zero` | E-H `results/logs/b2-journal-green.txt` |
| JOURNAL_FORMAT J-17 | `J17_pos_rec_contiguous_within_txid` | `J17_neg_rec_gap_repeat_decrease` | E-H `results/logs/b2-journal-green.txt` |
| JOURNAL_FORMAT J-18 | `J18_pos_time_order` | `J18_neg_time_decrease_same_boot` | E-H `results/logs/b2-journal-green.txt` |
| JOURNAL_FORMAT J-19 | `J19_pos_bounded_work_exact_buffer` | `J19_neg_work_stops_at_first_bad_record` | E-H `results/logs/b2-journal-green.txt` |
| JOURNAL_FORMAT J-20 | `J20_pos_trusted_prefix_and_tail` | `J20_neg_valid_records_after_bad_one_not_returned` | E-H `results/logs/b2-journal-green.txt` |
| JOURNAL_FORMAT J-21 | `J21_pos_clean_empty_torn` | `J21_neg_corrupt_is_not_torn` | E-H `results/logs/b2-journal-green.txt` |
| JOURNAL_FORMAT J-22 | `J22_pos_truncation_every_offset` | `J22_neg_bit_flip_every_bit` | E-H `results/logs/b2-journal-green.txt` |
| JOURNAL_FORMAT J-23 | `J23_pos_iterator_in_order` | `J23_neg_null_arguments` | E-H `results/logs/b2-journal-green.txt` |
| JOURNAL_FORMAT J-24 | `J24_pos_append_after_truncating_tail` | `J24_neg_append_behind_torn_tail_hidden` | E-H `results/logs/b2-journal-green.txt` |
| JOURNAL_FORMAT J-25 | `J25_pos_real_core_output_round_trip` | `J25_neg_invalid_record_refused_nothing_written` | E-H `results/logs/b2-journal-green.txt` |
| JOURNAL_FORMAT J-26 | `J26_pos_jd_only_after_fsync` | `J26_neg_no_jd_without_fsync_or_after_failure` | E-H `results/logs/b2-journal-green.txt` |
| JOURNAL_FORMAT J-27 | `J27_pos_jd_carries_core_rec` | `J27_neg_rec_zero_or_not_increasing_refused` | E-H `results/logs/b2-journal-green.txt` |
| JOURNAL_FORMAT J-28 | `J28_pos_recovery_input_fields` | `J28_neg_tail_and_earlier_tx_not_counted` | E-H `results/logs/b2-journal-green.txt` |
| JOURNAL_FORMAT J-29 | `J29_pos_q39_restores_prev_and_stops_candidate` | `J29_neg_q39_no_action_when_terminal_or_no_tx` | E-H `results/logs/b2-journal-green.txt` |

## B2 simulator PRNG and fuzz harness tests (Prompt 19 Task 6; `docs/FUZZ.md`; tests written before the code)

PRNG tests in `sim/tests/test_prng.c` (`make test-sim test-sim-san`); every expected value is pasted from `tests/scripts/prng_kat.py` (independent Python). Fuzz harness: `tests/fuzz/fuzz.c`, its own tests in `tests/scripts/test_fuzz.sh`, both run by `make fuzz-quick` (part of `make verify-host`); the oracles are listed in `docs/FUZZ.md` §4.

| requirement | positive test | negative / boundary test | evidence |
|---|---|---|---|
| SIM_SPEC S-2 (xoshiro256\*\* seeded by splitmix64; `uniform`) | `PRNG_kat_splitmix64`, `PRNG_kat_xoshiro_state_1234`, `PRNG_kat_uniform` | `PRNG_neg_lo_above_hi_no_draw` | E-H `results/logs/b2-fuzz-green.txt` |
| SIM_SPEC S-3 (one stream per component, seeding order) | `PRNG_kat_streams` | `PRNG_neg_components_independent` | E-H `results/logs/b2-fuzz-green.txt` |
| plan §9 L1: manifest parser fuzzed (no crash, no overrun; accepted manifests re-validate) | `fuzz --target manifest` over the fixed seeds and `tests/corpus/manifest/`; `same_seed_same_summary` | `oracle_failure_writes_hex_and_exits_1`, `crash_writes_hex_and_exits_nonzero`, `usage_error_exits_2`, `corpus_out_refuses_non_empty_dir` | E-H `results/logs/b2-fuzz-green.txt`, `results/logs/b2-manifest-diff-part2.txt` |
| plan §9 L1: journal reader fuzzed (no crash, no overrun, never a record with a bad CRC or past the first bad one) | `fuzz --target journal` over the fixed seeds and `tests/corpus/journal/` | the same harness tests (the crash self-test runs on the journal target) | E-H `results/logs/b2-fuzz-green.txt` |

## B2 simulator tests (Prompt 19 Task 7 + PROMPT 19-B R3/R4/R5; `docs/SIM_SPEC.md`; tests written before the code except S-37/S-38, see below)

Machinery tests in `sim/tests/test_sim.c`, scenario tests in `sim/tests/test_sim_scenarios.c` (every row over seeds 1..50), both under `make test-sim test-sim-san`; scripts in `tests/scripts/`. Evidence `results/logs/b2-sim-green.txt` (RED before the code: `results/logs/b2-sim-red.txt`). S-37 and S-38 were added in PROMPT 19-B after their code; their tests were checked by a mutation spot-check (5 of 5 mutations caught, `results/logs/b2-sim-green.txt`).

| requirement | positive test | negative / boundary test | evidence |
|---|---|---|---|
| SIM_SPEC S-1 (same seed, same trace) | `S1_pos_same_seed_same_trace`, `tests/scripts/test_sim_determinism.sh` (every scenario, both policies, strict x2 + ASan/UBSan) | `S1_neg_another_seed_another_trace` | E-H `results/logs/b2-sim-green.txt` |
| SIM_SPEC S-5 (queue order, capacity) | `S5_pos_time_then_internal_then_canonical_then_insertion`, `S5_pos_equal_items_keep_insertion_order` | `S5_neg_overflow_is_an_error` | E-H `results/logs/b2-sim-green.txt` |
| SIM_SPEC S-6 (TICK every 5 ms) | `S6_pos_tick_every_5ms` | `S6_neg_no_tick_off_the_grid` | E-H `results/logs/b2-sim-green.txt` |
| SIM_SPEC S-8 (runtime latencies, observed state) | `S8_pos_completion_latency_inside_the_table` | `S28_neg_hang_of_another_kind_leaves_import_alone` | E-H `results/logs/b2-sim-green.txt` |
| SIM_SPEC S-9 (proxy applies the highest aid; refusal) | `S9_pos_proxy_applies_a_higher_aid`, `F09_route_switch_fails`, `F14_route_restore_fails` | `S9_neg_proxy_rejects_a_lower_or_equal_aid` | E-H `results/logs/b2-sim-green.txt` |
| SIM_SPEC S-18 (sequential sync, JD/JF) | `S18_pos_jd_only_after_a_finished_sync`, `J_sync_stalls` | `S18_neg_jfail_gives_one_jf_and_no_later_jd`, `J_write_fails` | E-H `results/logs/b2-sim-green.txt` |
| SIM_SPEC S-19 (journal reads back as the run) | `S19_pos_journal_reads_back_as_the_run` | `S19_neg_a_changed_byte_or_record_is_detected` | E-H `results/logs/b2-sim-green.txt` |
| SIM_SPEC S-20, S-21 (crash kill / power, recovery input, Q-39 default) | `S20_pos_kill_keeps_every_record_and_recovers`, `S20_pos_power_loses_unsynced_records_with_a_torn_tail`, `F10_killed_cp5`, `F10_killed_cp6`, `F10_killed_cp7`, `F12_killed_cp8`, `F17_torn_tail`, `F20_guest_reboot_cross_boot` | `S31_neg_unknown_crash_point_refused` | E-H `results/logs/b2-sim-green.txt` |
| SIM_SPEC S-22 … S-25 (trace header, body, footer, content) | `S22_pos_header_lines_exact`, `S23_pos_every_line_has_a_known_prefix`, `S24_pos_footer`, `S24_pos_footer_counts_pass_with_unknown` (Q-44: F-14 prints `pwu=` on the BI-11 and total lines) | `S22_neg_policy_always_named`, `S25_neg_no_negative_number_no_path_no_hex_in_the_body`; `S24_pos_footer` also checks that a run without PASS_WITH_UNKNOWN prints no `pwu=` | E-H `results/logs/b2-sim-green.txt`, `results/logs/b2-bi11-green.txt` |
| SIM_SPEC S-27, S-28 (named faults, hang) | `S27_pos_import_fail_injected_and_reported`, `S28_pos_hang_never_completes`, `F18_qcmctl_hangs` | `S27_neg_no_fault_no_f_line`, `S28_neg_hang_of_another_kind_leaves_import_alone` | E-H `results/logs/b2-sim-green.txt` |
| SIM_SPEC S-29 (manifests through the real parser, scenario ids) | `S29_pos_every_manifest_parses`, `S29_pos_scenario_ids_known`, `scripts/make-sim-manifests.py --check` | `S29_neg_a_bad_manifest_is_refused`, `S29_neg_unknown_scenario_id` | E-H `results/logs/b2-sim-green.txt` |
| SIM_SPEC S-31 (crash points) | `S31_pos_step_crash_before_the_named_step` | `S31_neg_unknown_crash_point_refused` | E-H `results/logs/b2-sim-green.txt` |
| SIM_SPEC S-33 (BI-1 … BI-13 every step; PASS, FAIL, NOT_EVALUABLE and PASS_WITH_UNKNOWN counted apart, Q-44) | `S33_pos_three_valued_count_every_step` (the four counts add up to the steps); every scenario row requires invariant FAIL = 0 | `S33_neg_readiness_only_never_counts_bi2_bi8_as_pass` | E-H `results/logs/b2-sim-green.txt`, `results/logs/b2-bi11-green.txt` |
| SIM_SPEC S-34 (reaction windows, simulated clock) | `F05a_*`, `F05b_*`, `F06_frozen_timestamps_*`, `F21_never_alive`, `F21_never_priority` (window PASS) | `F21_never_lka_window_outside` (outside by design, SPEC_QUESTIONS Q-43) | E-H `results/logs/b2-sim-green.txt` |
| SIM_SPEC §9 F-21 clarified window for a protected heartbeat (Q-43, P-B2-1 (a), PLAN_REVISION_LIST row 24) | `F21_lka_clarified_window_q43` (seeds 1 … 50: `DECISION rollback` in [max(`t_sub` + reaction, VALIDATE entry), +5 ms]) | `F21_neg_clarified_window_rejects_outside` (the window check refuses 1 µs before the lower bound and 1 µs after the upper bound) | E-H `results/logs/b2-bi11-green.txt` |
| SIM_SPEC S-37 (sweep mode) and SPEC Q-42 healthy-rollout sweep | `S37_pos_sweep_publishes_candidate_signals_in_start`, `S37_pos_start_duration_below_the_start_timeout`, `tests/scripts/sim_sweep.py` (1600 runs, 0 unexpected rollbacks) | `S37_neg_default_publishes_only_subscribed_and_instantly`; the sweep against the pre-fix core fails at seed 1 | E-H `results/logs/b2-sim-sweep.txt` |
| SIM_SPEC S-38 (tick parameter, fixed window width) | `S38_pos_tick_period_is_a_parameter`, `tests/scripts/sim_windows.py` | `S38_neg_window_width_does_not_follow_the_tick` | E-H `results/logs/b2-sim-f21-analysis.txt` |
| SIM_SPEC S-35, S-36 (golden traces, side-by-side script) | `tests/scripts/test_sim_golden.sh` (5 goldens regenerated byte-identical), `tests/scripts/test_sim_side_by_side.sh` (scenario 10: first diverging step marked, computed independently) | one changed byte in a golden is detected; identical traces give `# no difference` and no mark | E-H `results/logs/b2-sim-golden.txt` |
| SIM_SPEC S-39 (adversarial mode, property tests only) | `S39_pos_each_adversarial_class_injected`, `P0_every_adversarial_class_exercised` | `S39_neg_adv_off_changes_nothing`; with `adv = 0` the S-35 goldens stay byte-identical (`tests/scripts/test_sim_golden.sh`) | E-H `results/logs/b2-props.txt` |
| SIM_SPEC S-40 (step observer) | `S40_pos_observer_called_after_every_step` | `S40_neg_no_observer_no_call` | E-H `results/logs/b2-props.txt` |
| SIM_SPEC §12 P-1 (invariants, internal errors, NULL arguments; PASS_WITH_UNKNOWN runs counted on the result line) | `P1_invariants_hold_for_all_seeds` (before Q-44 was decided it FAILED on BI-11: 11 runs of seeds 1 … 100, 111 of 1 … 2000, all class A, `results/logs/b2-q44-classify-19d.txt`) | `P1_neg_invariant_fail_or_null_violation_detected` | E-H `results/logs/b2-props.txt`, `results/logs/b2-props-long.txt` |
| SIM_SPEC §12 P-2 (determinism per seed) | `P2_deterministic_per_seed` | `P2_neg_one_changed_byte_detected` | E-H `results/logs/b2-props.txt` |
| SIM_SPEC §12 P-3 (no effect or report before its record is durable) | `P3_no_effect_or_report_before_durable` | `P3_neg_effect_before_intent_durable_detected`, `P3_neg_report_before_terminal_durable_detected` | E-H `results/logs/b2-props.txt` |
| SIM_SPEC §12 P-4 (promote and commit only after the hold) | `P4_promote_and_commit_only_after_hold` | `P4_neg_promote_with_short_hold_detected`, `P4_neg_promote_with_member_not_pass_detected` | E-H `results/logs/b2-props.txt` |
| SIM_SPEC §12 P-5 (fail-closed UNKNOWN) | `P5_fail_closed_unknown_beyond_timeout` | `P5_neg_unknown_beyond_timeout_without_rollback_detected` | E-H `results/logs/b2-props.txt` |
| SIM_SPEC §12 P-6 (terminal or ATTENTION, never silent) | `P6_terminal_or_attention_never_silent` | `P6_neg_stall_and_wrong_shortfall_detected` | E-H `results/logs/b2-props.txt` |
| SIM_SPEC §12 P-7 (crash: prefix, journal, pure recovery input, fail-closed world) | `P7_crash_recovery_equivalence` | `P7_neg_changed_prefix_detected` | E-H `results/logs/b2-props.txt` |
| SIM_SPEC §12 P-8 (B1 example traces unchanged, before/after) | `tests/scripts/props_p8_hashes.sh`, `golden_example1_clean_rollout`, `golden_example2_validate_rollback_lka`, `golden_example3_watch_rollback_attention` | `golden_negative_changed_input_differs` | E-H `results/logs/b2-props.txt` |
| SIM_SPEC §12 P-9 (healthy-candidate liveness) | `P9_healthy_candidate_commits` | `P9_neg_crashing_candidate_never_commits` | E-H `results/logs/b2-props.txt` |
| plan §15 scenarios 1 … 13 (SIM_SPEC §8) | `SC_1_clean_rollout`, `SC_2_candidate_crash_at_start`, `SC_3_readiness_fails`, `SC_4_declared_interference`, `SC_5_automatic_rollback`, `SC_6_recovery_within_budget_in_tail`, `SC_7_unknown_blocks_promotion`, `SC_8_clean_without_crash`, `SC_8_crash_cp6_kill`, `SC_8_crash_cp7_kill`, `SC_9_post_promotion_failure`, `SC_10_readiness_only_commits`, `SC_12_cpu3_promoted_with_cost`, `SC_13_mode_changes_in_validate` | `SC_10_full_rolls_back`, `SC_11_tampered_digest_rejected`, `SC_11_wrong_target_rejected`, `SC_11_wrong_running_version_rejected`, `SC_12_cpu1_rolled_back` | E-H `results/logs/b2-sim-green.txt` |
| plan §9.2 F-01 … F-21 (SIM_SPEC §9, sim-injectable rows) | `F01_import_fails`, `F02_stage_fails`, `F03_crash_on_start`, `F04_readiness_never`, `F05a_lka_heartbeat_stops_validate`, `F05a_lka_heartbeat_stops_watch`, `F05b_mirror_heartbeat_stops_validate`, `F05b_mirror_heartbeat_stops_watch`, `F06_frozen_timestamps_lka`, `F06_frozen_timestamps_mirror`, `F06b_alive_stops_in_watch`, `F06c_offcpu_silent_validate`, `F07_warning_crossing`, `F08_deadline_misses`, `F09_route_switch_fails`, `F10_killed_cp5`, `F10_killed_cp6`, `F10_killed_cp7`, `F11_fails_after_promotion`, `F12_killed_cp8`, `F13_ignores_stop`, `F14_route_restore_fails`, `F17_torn_tail`, `F18_qcmctl_hangs`, `F19_start_mode_not_allowed_holds_then_times_out`, `F19_validate_mode_not_allowed_holds_then_times_out`, `F19b_mode_change_at_switch`, `F20_guest_reboot_cross_boot`, `F21_never_alive`, `F21_never_priority` | `F06c_offcpu_silent_watch_note_only` (NOTE only, COMMITTED), `F19_check_hold_ends_with_check_passed` (CHECK hold, SPEC T-05/T-06), `F21_never_lka_window_outside` | E-H `results/logs/b2-sim-green.txt` |

Rules without a dedicated test of their own (covered only through the scenario rows; listed for the Task 9 coverage classification): S-4 (clock), S-7 (runtime state), S-10 (world snapshot), S-11 … S-16 (generators), S-17 (journal append), S-26 (candidate models), S-30 (run start; the limit end has its own tests since Task 9, below), S-32 (CLI: exercised by the scripts).

## B2 coverage tests (Prompt 19 Task 9; `docs/COVERAGE_CLASSIFICATION.md`; each closes a MISSING-TEST line, all passed on unchanged code)

| Requirement | Positive test | Negative test | Evidence |
|---|---|---|---|
| SPEC §12.8 (remaining public NULL / out-of-range paths: `core_signal_status` invalid id, `core_trace_begin`, `core_shortfall_text`, BI-11 without `after`, `core_invariants_all` without summary) | `T68_pos_more_public_null_and_invalid_paths` | `T68_neg_in_range_signal_and_buffers_written` | E-H `results/logs/b2-coverage.txt` |
| JOURNAL_FORMAT J-6, J-7, J-15 on the writer side | `J6_pos_header_first_fields`, `J7_pos_single_header`, `J15_pos_seq_strictly_increasing` | `J6_neg_writer_refuses_entry_before_header`, `J7_neg_writer_refuses_second_header`, `J15_neg_writer_refuses_seq_wrap` | E-H `results/logs/b2-coverage.txt` |
| JOURNAL_FORMAT J-25 (NULL arguments, encoder refusals pass through the writer unchanged) | `J25_pos_real_core_output_round_trip` | `J25_neg_null_arguments_and_encoder_refusals` | E-H `results/logs/b2-coverage.txt` |
| JOURNAL_FORMAT J-28 (open list: any entry closed, `open_overflow`) | `J28_pos_open_list_closes_any_entry_and_reports_overflow` | `J28_neg_exactly_j_open_max_open_no_overflow` | E-H `results/logs/b2-coverage.txt` |
| JOURNAL_FORMAT J-29 (no aid left) | `J29_pos_q39_restores_prev_and_stops_candidate` | `J29_neg_q39_no_aid_left` | E-H `results/logs/b2-coverage.txt` |
| MANIFEST_FORMAT M-5 / M-9 inside `cpu_affinity` | `M9_pos_largest_uint_reaches_field_rule` | `M9_neg_cpu_list_number_errors` | E-H `results/logs/b2-coverage.txt` |
| MANIFEST_FORMAT M-22 (NULL output) | `M22_pos_conversion_to_core` | `M22_neg_null_output` | E-H `results/logs/b2-coverage.txt` |
| MANIFEST_FORMAT M-23 (string and relation rules re-checked) | `M23_pos_parsed_manifest_rechecks` | `M23_neg_string_and_relation_rules_rechecked` | E-H `results/logs/b2-coverage.txt` |
| sim.h `SIM_E_ARG` (and the NULL paths of `sim_load_manifest`, `sim_crash_parse`, `sim_campaign_setup`, `sim_journal_check`) | `API_pos_valid_run_arguments_accepted` | `API_neg_null_or_invalid_run_arguments_refused` | E-H `results/logs/b2-coverage.txt` |
| sim.h `SIM_E_TRACE` | `API_pos_exact_trace_buffer_is_enough` | `API_neg_trace_buffer_too_small_is_an_error` | E-H `results/logs/b2-coverage.txt` |
| SIM_SPEC S-30 (time / step limit: an error unless expected) | `S30_pos_expected_limit_ends_the_run_ok` | `S30_neg_limit_is_an_error_unless_expected` | E-H `results/logs/b2-coverage.txt` |
| SIM_SPEC S-31 (CP-8, step number forms) | `S31_pos_cp8_and_large_step` | `S31_neg_malformed_step_refused` | E-H `results/logs/b2-coverage.txt` |
| SIM_SPEC S-20 (power loss before the header is synced) | `S20_pos_early_power_crash_reads_back_as_a_prefix` | `S19_neg_a_changed_byte_or_record_is_detected` (the S-19 check it relies on) | E-H `results/logs/b2-coverage.txt` |

## B2 host verification (Prompt 19 Task 10; `docs/VERIFY.md`)

| Requirement | Positive test | Negative test | Evidence |
|---|---|---|---|
| `make verify-host`: the 12 steps in order, stop at the first failure, last line `# verify-host: PASS` / `# verify-host: FAIL <step>`, exit code to match | `tests/scripts/test_verify_host.sh` "all steps pass: 12 steps in order, '# verify-host: PASS', exit 0" | `tests/scripts/test_verify_host.sh` "step 1/5/12 fails: stops there, '# verify-host: FAIL N name', exit 1"; "invalid arguments are a usage error (exit 2), no step started" | E-H `results/logs/b2-verify-host-red.txt`, `results/logs/b2-verify-host.txt` |

## A12/A13 protocol tooling (PROMPT 20 Rev 2; host tests, E-H; D-5 full rigor for summarize/statistics)

| Requirement | Positive test | Negative test | Evidence |
|---|---|---|---|
| `scripts/summarize.py`: nearest-rank percentiles with n, the measured window (200 warm-up + 6000), all-cycles e2e with censored late cycles plus a fresh-only line, misses/warnings recomputed from the raw CSVs with `--warn-us`, trial as the unit (cluster bootstrap), PILOT label below 30 trials, D-4 rule max(ON) ≤ max(OFF) | `tests/scripts/test_summarize.py` `nr_p50_p99_max`, `window_denominator`, `all_cycles_n_and_censored`, `fresh_only_line`, `warn_recomputed_boundary`, `pooled_n_each`, `bootstrap_resamples_whole_trials`, `pilot_label`, `d4_keep_on`, `cli_ok_outputs` | `nr_p999_needs_1000`, `duplicate_verdict_refused`, `incomplete_flagged`, `invalid_excluded_listed`, `d4_off_when_worse`, `cli_requires_warn_us`, `cli_rejects_bad_warn`, `cli_no_trials_fails` | `results/logs/a13-summarize-red.txt` (tests first) → `a13-summarize-green.txt` (38/0); target smoke: refuses the INVALID trial, `results/logs/a13-summarize-smoke-invalid.txt` |
| `scripts/thermal-gate.py`: wait until package temp ≤ T_gate, bounded; never past the bound; lowest value kept; sampler and peak | `tests/scripts/test_thermal_gate.py` `pass_immediately`, `equality_passes_after_wait`, `zone_lookup`, `cli_pass`, `sample_and_peak` | `bound_exceeded`, `lowest_kept`, `never_past_bound`, `cli_bound_exit4`, `cli_no_zone_exit2` | `results/logs/a12-thermal-gate-tests.txt` (10/0); target use: `results/logs/a12val-b0-s1-20261206T003318.txt` |
| INVALID-TRIAL POLICY: repeat a slot at most once; stop at 3 INVALID in a block or a slot invalid twice; consistent history | `tests/scripts/test_trial_policy.py` `valid_advances`, `first_invalid_repeats`, `repeat_valid_advances`, `two_invalid_other_slots_repeats`, `cli_repeat` | `slot_invalid_twice_stops`, `third_invalid_in_block_stops`, `third_invalid_same_slot_twice_stops`, `empty_history_refused`, `third_attempt_refused`, `slot_goes_back_refused`, `repeat_after_valid_refused`, `cli_stop`, `cli_bad_input_exit2` | `results/logs/a12-4-tests-red.txt` → `a12-4-tests-green.txt` (18/0); runner smoke with the forced-invalid hook: repeat once then STOP, `results/logs/a12-4-smoke.txt` |
| P-A12-2 host turbo OFF precondition: `scripts/host-turbo.py check` passes only for `no_turbo` = 1; frequency samples recorded (diagnostic) | `tests/scripts/test_host_turbo.py` `check_on_1_ok`, `check_reports_driver`, `sample_line` | `check_off_0_refused`, `check_garbage_refused`, `check_empty_refused`, `check_missing_file_refused`, `env_hook_used`, `sample_missing_cpu_null_not_crash`, `sample_n0_usage_error` | 11/0 (`a12-4-tests-green.txt`); runner/tgate smoke on fake sysfs roots (refused exit 3 / 8, real 1 accepted): `results/logs/a12-4-smoke.txt` |
| D-6 warn_us freeze: max(1.25 × pooled C0 p99.9, 1.1 × pooled C0 max) rounded up to 100 µs, below 5000 µs, exact arithmetic, frozen once | `tests/scripts/test_warn_freeze.py` `max_dominates_exact_float_trap`, `p999_dominates`, `round_up_next_100`, `exact_multiple_kept`, `max_rounding`, `just_below_ok`, `from_report_c0_only`, `cli_writes_md` | `at_limit_5000_stops`, `censored_max_stops`, `none_p999_error`, `negative_error`, `bool_error`, `p999_missing_refused`, `no_c0_refused`, `cli_refuses_overwrite_exit3`, `cli_limit_exit4_no_file`, `cli_bad_json_exit2` | `results/logs/a13-warn-freeze-red.txt` → `a13-warn-freeze-green.txt` (18/0); target use: `results/qnx/a13-warn-us.md` |
| rc3 busy_us choice: smallest value whose every trial has ≥ 1 warning at the frozen warn_us and 0 misses (≥ 2 trials); confirmation trials meet the same test | `tests/scripts/test_rc3_choose.py` `smallest_qualifying`, `table_all_values_sorted`, `larger_value_with_miss_does_not_block_smaller`, `non_ladder_groups_ignored`, `confirm_ok`, `cli_choose`, `cli_confirm_ok` | `one_trial_without_warning_disqualifies`, `a_miss_disqualifies`, `none_qualifies`, `too_few_trials_disqualify`, `warn_mismatch_refused`, `no_ladder_refused`, `confirm_fails_on_miss`, `confirm_fails_on_no_warning`, `confirm_needs_2`, `cli_none_exit4`, `cli_warn_mismatch_exit2` | `results/logs/a13-rc3-choose-red.txt` → `a13-rc3-choose-green.txt` (18/0); target use: `results/qnx/a13-rc3-tuning.md` |
| P-A13-1 rc2/rc3 worker period_us default 10050 µs (WORKLOAD-MODEL decision; plan "per 10 ms" = nominal period, revision row 29); period 1000..1000000 µs and > busy_us; integer or digit string only; other variants' rendered arguments unchanged | `tests/scripts/test_candidate_configs.py` `p_a13_1_default_10050_150rc2_0x2` (and the other three rc2/rc3 × mask), `busy_rc2_6000_rc3_tuned_2500`, `period_parse_int_and_digit_string`, `period_bounds_inclusive`, `period_override_rendered`, `unchanged_exact_args_140` (and 150, 150rc4, 150rc5, 200), `unchanged_tags_and_no_worker` | `period_rejects_below_min`, `period_rejects_above_max`, `period_rejects_zero`, `period_rejects_negative`, `period_rejects_non_numeric`, `period_rejects_decimal_string`, `period_rejects_float`, `period_rejects_empty`, `period_rejects_bool`, `period_rejects_none`, `period_rejects_spaces`, `period_override_must_exceed_busy`, `period_override_rejects_non_numeric`, `period_override_refused_without_worker`, `table_period_validated` | E-H `results/logs/a13-w2-tests-green.txt` (red: `results/logs/a13-w2-tests-red.txt`) |
