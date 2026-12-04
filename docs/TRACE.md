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
