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
| A11 test configs (0x8; rc4/rc5 without data or worker; P-A9-1 variants X/Y) | `test_candidate_configs.py` `a11_variants_known`, `variant_x_same_path_both_sides`, `variant_y_same_path_and_env`, `a11_names`, `a11_cli_data_variant` | `a11_refuses_data_variant_for_rc4`, `a11_refuses_bad_data_variant`, `a11_refuses_both_mount_kinds`, `a11_mask_only_0x8` | `a11-validate.sh datadir X` and `datadir Y` (both failed at step a, P-A9-1) |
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
| P63-07 | START | candidate running | T-17 |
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
| BI-7 | SPECIFIED-LATER | recovery: step C explorer (CP-1…CP-18), step D/E; interface only in B1 |
| BI-8 | CORE-EXECUTABLE | `core/src/invariants.c` step predicate |
| BI-9 | EXTERNAL | B2 journal-record parser + fuzzing; step D journal adapter |
| BI-10 | EXTERNAL | step D supervisor structure, F-16, mutant M-09 |
| BI-11 | CORE-EXECUTABLE | `core/src/invariants.c` on the observed world |
| BI-12 | EXTERNAL | explainer and console tests (steps D/G) |
| BI-13 | CORE-EXECUTABLE | `core/src/invariants.c` step predicate |
