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
