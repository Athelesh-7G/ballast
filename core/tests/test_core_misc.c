/* core/tests/test_core_misc.c: forward lifecycle with journal failures (§12.2), the completion-handling table
 * (§12.3), journal events (§12.5), the BI-6 reporting gate (§12.6), the ignored-NOTE cap (§12.4), capacity (§12.7),
 * numeric boundaries (§2, §3), determinism (§1), canonical same-now order (§7.5), evaluation order and tie-breaks
 * (§7.2, §7.4, D1), PROMOTE check-act-recheck (T-11/T-12 in PROMOTE, T-36) and the trace writer (§14). */
#include "th.h"

/* ---- forward lifecycle ---- */
static void lc_full_forward_lifecycle(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_import(&m);
    CK(T->st.phase == CORE_PH_INTENT_WAIT && T->st.awaiting && T->st.awaited_rec == 3);
    S(3000, e_jd(3));
    CK(T->st.phase == CORE_PH_EFFECT_WAIT && !T->st.awaiting);
    S(4000, e_cmp(1, CORE_K_IMPORT, 1, 0, 0, 0, 0));
    CK(T->st.phase == CORE_PH_DONE_WAIT && T->st.awaited_rec == 4);
    S(5000, e_jd(4));
    CK(T->st.state == CORE_STAGE && T->st.phase == CORE_PH_INTENT_WAIT && T->st.awaited_rec == 5);
    CK(T->st.import_attempted == 1 && T->st.stage_attempted == 0);
}
static void lc_journal_failed_before_effect(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_import(&m);
    S(2500, e_jf(3));
    CK_LAST("ST * IMPORT ROLLBACK\n"
            "ST * ROLLBACK ROLLED_BACK\n"
            "AC * 0 J rec=4 tx=7 type=DECISION name=rollback reason=journal_failed what=- fn=- m1=3 m2=0 m3=0 contain=not_needed route=not_needed stop=not_needed\n"
            "AC * 1 J rec=5 tx=7 type=DECISION name=terminal outcome=ROLLED_BACK contain=not_needed route=not_needed stop=not_needed shortfall=- left=- ignored=0 suppressed=0\n");
    S(3000, e_jd(3));
    CK(th_eff(CORE_K_IMPORT) == NULL && T->st.import_attempted == 0);
}
static void lc_journal_failed_with_effect_pending(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_import_effect(&m);
    S(3500, e_smp(CORE_SIG_READY, 0, 3500, CORE_READY, 0, 0)); /* NOTE rec 4 */
    S(3600, e_jf(4));
    CK(T->st.state == CORE_ROLLED_BACK);
    CK(strstr(T->last, "reason=journal_failed what=- fn=- m1=4 ") != NULL);
    CK(strstr(T->last, " left=image ignored=1 suppressed=0\n") != NULL);
    CK(T->st.actions[0].aid == 1 && T->st.actions[0].status == CORE_AS_ABANDONED);
    S(4000, e_cmp(1, CORE_K_IMPORT, 1, 0, 0, 0, 0));
    CK(th_note(CORE_N_LATE_COMPLETION) && th_j(CORE_J_DONE, CORE_K_IMPORT) == NULL);
}
static void lc_journal_timeout_done_wait(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_import_done(&m);
    S(103999, e_tick());
    CK(T->st.state == CORE_IMPORT);
    S(104000, e_tick());
    CK(T->st.state == CORE_ROLLED_BACK && T->st.rb_reason == CORE_R_JOURNAL_TIMEOUT);
    CK(strstr(T->last, "m1=4 ") != NULL && strstr(T->last, " left=image ") != NULL);
}

/* ---- completion-handling table §12.3 ---- */
static void cmp_row1_wrong_txid(void)
{
    th_init_mirror();
    th_validate_rollback();
    S(31000, e_cmptx(9, 4, CORE_K_CONTAIN, 1, 0, 0));
    CK_LAST("AC * 0 J rec=10 tx=7 type=NOTE name=unknown_completion ref=4\n");
    CK(T->st.rb_contain == CORE_CT_PENDING);
}
static void cmp_row2_never_issued_or_kind_differs(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_validate_rollback();
    S(31000, e_cmp(9, CORE_K_CONTAIN, 1, 0, 0, 0, 0));
    CK_LAST("AC * 0 J rec=10 tx=7 type=NOTE name=unknown_completion ref=9\n");
    S(32000, e_cmp(4, CORE_K_STOP_GRACEFUL, 1, 0, 0, 0, 0));
    CK_LAST("AC * 0 J rec=11 tx=7 type=NOTE name=unknown_completion ref=4\n");
    CK(T->st.rb_contain == CORE_CT_PENDING && T->st.rb_stop == CORE_SP_PENDING);
    th_init_mirror();
    th_to_import(&m); /* aid 1 allocated with its INTENT, EFFECT not emitted */
    S(2500, e_cmp(1, CORE_K_IMPORT, 1, 0, 0, 0, 0));
    CK_LAST("AC * 0 J rec=4 tx=7 type=NOTE name=unknown_completion ref=1\n");
}
static void cmp_row3_invalid_values(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_validate_rollback();
    S(31000, e_cmp(4, CORE_K_CONTAIN, 5, 0, 0, 0, 0));
    CK_LAST("AC * 0 J rec=10 tx=7 type=NOTE name=invalid_completion ref=4\n");
    CK(T->st.rb_contain == CORE_CT_PENDING);
    th_init_mirror();
    th_to_start_effect(&m);
    S(9500, e_cmp(3, CORE_K_START, 1, 0, 2, 0, 0)); /* D2: running outside {0, 1} */
    CK_LAST("AC * 0 J rec=8 tx=7 type=NOTE name=invalid_completion ref=3\n");
    CK(T->st.phase == CORE_PH_EFFECT_WAIT);
}
static void cmp_row4_after_terminal(void)
{
    th_init_mirror();
    th_validate_rollback();
    S(31000, e_cmp(4, CORE_K_CONTAIN, 1, 0, 0, 0, 0));
    S(32000, e_cmp(5, CORE_K_STOP_GRACEFUL, 1, 0, 0, 0, 0));
    CK(T->st.state == CORE_ROLLED_BACK);
    S(33000, e_cmp(4, CORE_K_CONTAIN, 1, 0, 0, 0, 0));
    CK_LAST("AC * 0 J rec=13 tx=7 type=NOTE name=late_completion ref=4\n");
}
static void cmp_row5_abandoned(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_switch(&m);
    S(1021500, e_smp(CORE_SIG_ALIVE, 0, 1021500, CORE_NOT_RUNNING, 0, 0));
    S(1021500, e_tick());
    S(1022000, e_cmp(4, CORE_K_ROUTE_SWITCH, 2, 0, 0, 0, 0));
    CK_LAST("AC * 0 J rec=12 tx=7 type=NOTE name=obsolete_completion ref=4\n");
}
static void cmp_row6_resolved_by_timeout(void)
{
    th_init_mirror();
    th_validate_rollback();
    S(80000, e_tick());
    S(90000, e_cmp(4, CORE_K_CONTAIN, 1, 0, 0, 0, 0));
    CK_LAST("AC * 0 J rec=11 tx=7 type=NOTE name=obsolete_completion ref=4\n");
    CK(T->st.rb_contain == CORE_CT_TIMEOUT);
}
static void cmp_row7_8_duplicate_and_conflicting(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_import_effect(&m);
    S(4000, e_cmp(1, CORE_K_IMPORT, 1, 0, 0, 0, 0));
    S(4500, e_cmp(1, CORE_K_IMPORT, 1, 0, 0, 0, 0));
    CK_LAST("AC * 0 J rec=5 tx=7 type=NOTE name=duplicate_completion ref=1\n");
    S(4600, e_cmp(1, CORE_K_IMPORT, 2, 0, 0, 0, 0));
    CK_LAST("AC * 0 J rec=6 tx=7 type=NOTE name=conflicting_completion ref=1\n");
    CK(T->st.state == CORE_IMPORT && T->st.phase == CORE_PH_DONE_WAIT);
}
static void cmp_row9_processed(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_import_effect(&m);
    S(4000, e_cmp(1, CORE_K_IMPORT, 1, 0, 0, 0, 0));
    CK(th_j(CORE_J_DONE, CORE_K_IMPORT) != NULL && T->st.actions[0].status == CORE_AS_RESOLVED);
}

/* ---- journal events §12.5 ---- */
static void jr_jd_prefix_semantics(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_import(&m);
    S(3000, e_jd(3));
    CK(T->st.durable_upto == 3 && th_eff(CORE_K_IMPORT) != NULL);
}
static void jr_jd_after_jf(void)
{
    th_init_mirror();
    th_validate_rollback();
    S(31000, e_jf(9));
    S(32000, e_jd(9));
    CK_LAST("AC * 0 J rec=11 tx=7 type=NOTE name=conflicting_journal ref=9\n");
    S(33000, e_jd(8));
    CK_LAST("AC * 0 J rec=12 tx=7 type=NOTE name=duplicate_durable ref=8\n");
}
static void jr_jf_classes(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_import(&m);
    S(2100, e_jf(50));
    CK_LAST("AC * 0 J rec=4 tx=7 type=NOTE name=unknown_record ref=50\n");
    S(3000, e_jd(3));
    S(3100, e_jf(2));
    CK_LAST("AC * 0 J rec=5 tx=7 type=NOTE name=conflicting_journal ref=2\n");
    CK(T->st.journal_broken == 0);
    th_init_mirror();
    th_validate_rollback();
    S(31000, e_jf(9));
    S(32000, e_jf(10));
    CK_LAST("AC * 0 J rec=11 tx=7 type=NOTE name=duplicate_event ref=10\n");
}
static void jr_jf_in_idle_unknown(void)
{
    core_manifest_t m = th_m1();
    m.priority_cap = 0;
    th_init_mirror();
    S(1000, e_start(&m)); /* NOTE rec 1 */
    S(1100, e_jf(1));
    CK_LAST("AC * 0 J rec=2 tx=7 type=NOTE name=unknown_record ref=1\n");
    CK(T->st.journal_broken == 0 && T->st.state == CORE_IDLE);
}

/* ---- BI-6 reporting gate ---- */
static void bi6_no_report_before_durable(void)
{
    th_init_mirror();
    th_validate_rollback();
    S(31000, e_cmp(4, CORE_K_CONTAIN, 1, 0, 0, 0, 0));
    S(32000, e_cmp(5, CORE_K_STOP_GRACEFUL, 1, 0, 0, 0, 0));
    CK(T->st.state == CORE_ROLLED_BACK && th_count(CORE_ACT_REPORT) == 0);
    S(33000, e_jd(11));
    CK(th_count(CORE_ACT_REPORT) == 0);
    S(34000, e_jd(12));
    CK_LAST("AC * 0 REPORT tx=7 what=rolled_back rec=12\n");
}
static void bi6_rollback_actions_not_gated(void)
{
    th_init_mirror();
    th_validate_rollback();
    CK(T->st.durable_upto == 8 && th_j(CORE_J_DECISION, CORE_D_ROLLBACK)->j.rec == 9);
    CK(th_eff(CORE_K_CONTAIN) != NULL && th_eff(CORE_K_STOP_GRACEFUL) != NULL);
}
static void bi6_late_durable_allows_report(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_check(&m);
    S(2000, e_check(0, 1, 1, CORE_MODE_DRIVE, 5, 1500));
    S(102000, e_tick());
    CK(th_note(CORE_N_REPORT_BLOCKED));
    S(200000, e_jd(3));
    CK_LAST("AC * 0 REPORT tx=7 what=rejected rec=2\n");
}

/* ---- ignored-event NOTE cap §12.4 ---- */
static void cap_ignored_notes_suppressed(void)
{
    core_manifest_t m = th_m1();
    core_config_t c = th_cfg();
    core_profile_t p = th_mirror();
    c.ignored_note_cap = 2;
    th_init_cfg(&p, 1, &c);
    th_to_check(&m);
    S(1100, e_jd(99));
    CK_LAST("AC * 0 J rec=2 tx=7 type=NOTE name=unknown_record ref=99\n");
    S(1200, e_jd(99));
    CK_LAST("AC * 0 J rec=3 tx=7 type=NOTE name=unknown_record ref=99\n");
    S(1300, e_jd(99));
    CK_LAST("");
    CK(T->st.ignored_events == 3 && T->st.ignored_notes == 2 && T->st.ignored_suppressed == 1);
    S(2000, e_check(0, 1, 1, CORE_MODE_DRIVE, 5, 1500));
    CK_LAST("ST * CHECK REJECTED\n"
            "AC * 0 J rec=4 tx=7 type=DECISION name=reject reason=target_mismatch ignored=3 suppressed=1\n");
}

/* ---- capacity §12.7 ---- */
static void cap_rollback_step_exceeds_act_cap(void)
{
    core_manifest_t m = th_m1();
    core_config_t c = th_cfg();
    core_profile_t p = th_mirror();
    core_state_t before;
    c.act_cap = 3;
    th_init_cfg(&p, 1, &c);
    th_to_watch(&m);
    S(1150000, e_smp(CORE_SIG_ALIVE, 0, 1150000, CORE_NOT_RUNNING, 0, 0));
    before = T->st;
    CK(S(1150000, e_tick()) == CORE_E_CAPACITY); /* DECISION + 3 effects = 4 actions */
    CK(memcmp(&before, &T->st, sizeof before) == 0 && T->out.n_act == 0);
}
static void cap_null_arguments(void)
{
    core_event_t e = e_tick();
    core_output_t o;
    th_init_mirror();
    CK(core_step(NULL, &e, 1, &o) == CORE_E_ARG);
    CK(core_step(&T->st, NULL, 1, &o) == CORE_E_ARG);
    CK(core_step(&T->st, &e, 1, NULL) == CORE_E_ARG);
    CK(core_init(NULL, 7, 1, NULL, NULL, 0) == CORE_E_ARG);
}

/* ---- numeric boundaries ---- */
static void num_config_bounds(void)
{
    core_config_t c = th_cfg();
    uint32_t *d[] = {&c.journal_timeout_ms, &c.check_timeout_ms, &c.import_timeout_ms, &c.stage_timeout_ms,
                     &c.start_timeout_ms, &c.route_switch_timeout_ms, &c.remove_timeout_ms, &c.contain_timeout_ms,
                     &c.route_restore_timeout_ms, &c.stop_grace_ms, &c.stop_forced_timeout_ms, &c.ready_max_age_ms};
    size_t i;
    core_profile_t p = th_mirror();
    core_state_t s;
    CK(core_config_valid(&c) == 1);
    for (i = 0; i < sizeof d / sizeof d[0]; i++) {
        uint32_t keep = *d[i];
        *d[i] = 0;          CK(core_config_valid(&c) == 0);
        *d[i] = 1;          CK(core_config_valid(&c) == 1);
        *d[i] = CORE_MS_MAX; CK(core_config_valid(&c) == 1);
        *d[i] = CORE_MS_MAX + 1; CK(core_config_valid(&c) == 0);
        CK(core_init(&s, 7, 1, &p, &c, 0) == CORE_E_CONFIG);
        *d[i] = keep;
    }
    c.ignored_note_cap = 0; CK(core_config_valid(&c) == 0);
    c.ignored_note_cap = 1; CK(core_config_valid(&c) == 1);
    c.ignored_note_cap = CORE_NOTE_CAP_MAX; CK(core_config_valid(&c) == 1);
    c.ignored_note_cap = CORE_NOTE_CAP_MAX + 1; CK(core_config_valid(&c) == 0);
    c.ignored_note_cap = 16;
    c.act_cap = 0; CK(core_config_valid(&c) == 0);
    c.act_cap = 1; CK(core_config_valid(&c) == 1);
    c.act_cap = CORE_ACT_CAP_MAX; CK(core_config_valid(&c) == 1);
    c.act_cap = CORE_ACT_CAP_MAX + 1; CK(core_config_valid(&c) == 0);
}
static void num_profile_bounds(void)
{
    core_profile_t p[5];
    core_config_t c = th_cfg();
    core_state_t s;
    size_t i;
    for (i = 0; i < 5; i++)
        p[i] = th_mirror();
    CK(core_profiles_valid(1, p) == 1 && core_profiles_valid(4, p) == 1);
    CK(core_profiles_valid(0, p) == 0 && core_profiles_valid(5, p) == 0);
    CK(core_init(&s, 7, 5, p, &c, 0) == CORE_E_CONFIG);
    p[0].max_age_ms = p[0].unknown_reaction_ms;      CK(core_profiles_valid(1, p) == 0);
    p[0].max_age_ms = p[0].unknown_reaction_ms - 1;  CK(core_profiles_valid(1, p) == 1);
    p[0] = th_mirror(); p[0].budget_samples = 21;    CK(core_profiles_valid(1, p) == 0); /* 1000 ms != 21 x 50 ms */
    p[0] = th_mirror(); p[0].period_us = 0;          CK(core_profiles_valid(1, p) == 0);
    p[0] = th_mirror(); p[0].period_us = CORE_MS_MAX + 1; CK(core_profiles_valid(1, p) == 0);
    p[0] = th_mirror(); p[0].window_ms = 0;          CK(core_profiles_valid(1, p) == 0);
    p[0] = th_mirror(); p[0].deadline_us = 0;        CK(core_profiles_valid(1, p) == 0);
    p[0] = th_mirror(); p[0].safety_relevant = 2;    CK(core_profiles_valid(1, p) == 0);
    p[0] = th_mirror(); p[0].has_warn_budget = 2;    CK(core_profiles_valid(1, p) == 0);
    p[0] = th_mirror(); p[0].max_age_ms = 0;         CK(core_profiles_valid(1, p) == 0);
    p[0] = th_mirror(); p[0].unknown_reaction_ms = CORE_MS_MAX + 1; CK(core_profiles_valid(1, p) == 0);
    CK(core_init(&s, 7, 1, p, &c, 0) == CORE_E_CONFIG);
}
static void num_manifest_bounds(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
#define V(expr, want) do { m = th_m1(); expr; CK(core_manifest_valid(&T->st, &m) == (want)); } while (0)
    V((void)0, 1);
    V(m.precondition_timeout_s = 0, 0); V(m.precondition_timeout_s = 1, 1);
    V(m.precondition_timeout_s = CORE_S_MAX, 1); V(m.precondition_timeout_s = CORE_S_MAX + 1, 0);
    V(m.hold_down_s = 0, 1); V(m.hold_down_s = CORE_S_MAX, 1); V(m.hold_down_s = CORE_S_MAX + 1, 0);
    V(m.rollback_window_s = 0, 1); V(m.rollback_window_s = CORE_S_MAX + 1, 0);
    V(m.evidence_timeout_s = 1, 0); /* OTHER_MAX_AGE_MS 1000 is not < 1000 */
    V(m.evidence_timeout_s = 2, 1); V(m.evidence_timeout_s = CORE_S_MAX, 1); V(m.evidence_timeout_s = CORE_S_MAX + 1, 0);
    V(m.watch_evidence_timeout_s = 1, 0); V(m.watch_evidence_timeout_s = 2, 1);
    V(m.watch_evidence_timeout_s = CORE_S_MAX + 1, 0);
    V(m.readiness_timeout_s = 1, 0); /* ready_max_age_ms 1000 is not < 1000 */
    V(m.readiness_timeout_s = 2, 1); V(m.readiness_timeout_s = CORE_S_MAX + 1, 0);
    V(m.window_ms = 999, 0); V(m.window_ms = 0, 0);
    V(m.probe_timeout_ms = 0, 0); V(m.probe_timeout_ms = CORE_MS_MAX, 1); V(m.probe_timeout_ms = CORE_MS_MAX + 1, 0);
    V(m.allowed_modes = 0, 0); V(m.allowed_modes = 1, 0); V(m.allowed_modes = 2, 1); V(m.allowed_modes = 4, 1);
    V(m.allowed_modes = 6, 1); V(m.allowed_modes = 7, 0); V(m.allowed_modes = 8, 0);
    V(m.recheck = 0, 1); V(m.recheck = 3, 1); V(m.recheck = 4, 0);
    V(m.priority_cap = 0, 0); V(m.priority_cap = 1, 1); V(m.priority_cap = 255, 1); V(m.priority_cap = 256, 0);
    V(m.cpu_affinity = 2, 0); V(m.cpu_affinity = 1, 1); V(m.cpu_affinity = 32, 0); V(m.cpu_affinity = 0xFFFFFFFFu, 0);
#undef V
}
static void num_init_now_bounds(void)
{
    core_profile_t p = th_mirror();
    core_config_t c = th_cfg();
    core_state_t s;
    CK(core_init(&s, 7, 1, &p, &c, -1) == CORE_E_CONFIG);
    CK(core_init(&s, 7, 1, &p, &c, CORE_NOW_MAX_US + 1) == CORE_E_CONFIG);
    CK(core_init(&s, 7, 1, &p, &c, CORE_NOW_MAX_US) == CORE_OK);
    CK(core_init(&s, 7, 1, &p, &c, 0) == CORE_OK && s.state == CORE_IDLE && s.next_aid == 1 && s.next_rec == 1);
}
static void num_large_times_no_overflow(void)
{
    const int64_t B = CORE_NOW_MAX_US - INT64_C(2000000000000);
    core_manifest_t m = th_m1();
    core_profile_t p = th_mirror();
    core_config_t c = th_cfg();
    m.precondition_timeout_s = m.hold_down_s = m.rollback_window_s = CORE_S_MAX;
    m.evidence_timeout_s = m.watch_evidence_timeout_s = m.readiness_timeout_s = CORE_S_MAX;
    memset(T, 0, sizeof *T);
    CK(core_init(&T->st, 7, 1, &p, &c, B) == CORE_OK);
    core_trace_begin(&T->trace, T->full, sizeof T->full);
    S(B + 1000, e_start(&m));
    S(B + 2000, e_check(1, 1, 1, CORE_MODE_DRIVE, 5, B + 1500));
    S(B + 3000, e_jd(3));
    S(B + 4000, e_cmp(1, CORE_K_IMPORT, 1, 0, 0, 0, 0));
    S(B + 5000, e_jd(4));
    S(B + 6000, e_jd(5));
    S(B + 7000, e_cmp(2, CORE_K_STAGE, 1, 0, 0, 0, 0));
    S(B + 8000, e_jd(6));
    S(B + 9000, e_jd(7));
    S(B + 10000, e_cmp(3, CORE_K_START, 1, 0, 1, 0, 0));
    S(B + 11000, e_jd(8));
    CK(T->st.state == CORE_VALIDATE);
    S(CORE_NOW_MAX_US, e_tick());
    CK(T->st.state == CORE_ROLLBACK && T->st.rb_reason == CORE_R_PROTECTED_EVIDENCE_UNKNOWN);
    CK(strstr(T->last, " m1=2000000000000 m2=500000 ") != NULL);
    CK(th_eff(CORE_K_CONTAIN) && th_eff(CORE_K_CONTAIN)->eff.deadline_us == CORE_NOW_MAX_US + 50000);
}

/* ---- determinism ---- */
static char det_a[1 << 18], det_b[1 << 18];
static void run_commit_scenario(char *dst)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_watch(&m);
    th_feed(1120000, 1120000);
    S(1120000, e_tick());
    th_feed(1220000, 2120000);
    S(2120000, e_tick());
    S(2121000, e_jd(13));
    memcpy(dst, T->full, sizeof det_a);
}
static void run_rollback_scenario(char *dst)
{
    th_init_mirror();
    th_watch_rollback();
    S(1151000, e_cmp(6, CORE_K_ROUTE_RESTORE, 1, CORE_BACKEND_CAND, 0, 0, 0));
    S(1153000, e_cmp(7, CORE_K_STOP_GRACEFUL, 2, 0, 0, 0, 0));
    S(1250000, e_tick());
    memcpy(dst, T->full, sizeof det_a);
}
static void det_same_inputs_identical_trace(void)
{
    run_commit_scenario(det_a);
    run_commit_scenario(det_b);
    CK(strlen(det_a) > 1000 && strcmp(det_a, det_b) == 0);
    run_rollback_scenario(det_a);
    run_rollback_scenario(det_b);
    CK(strlen(det_a) > 1000 && strcmp(det_a, det_b) == 0);
}

/* ---- canonical same-now order §7.5 ---- */
static void sort_canon(core_event_t *e, size_t n)
{
    size_t i, j;
    for (i = 1; i < n; i++)
        for (j = i; j > 0 && core_event_canon_cmp(&e[j - 1], &e[j]) > 0; j--) {
            core_event_t t = e[j];
            e[j] = e[j - 1];
            e[j - 1] = t;
        }
}
static void canon_cmp_order(void)
{
    core_manifest_t m = th_m1();
    core_event_t want[14], got[14];
    static const size_t perm[14] = {13, 7, 2, 11, 0, 9, 4, 12, 6, 1, 10, 3, 8, 5};
    size_t i;
    want[0] = e_jd(5);
    want[1] = e_jf(5);
    want[2] = e_jd(7);
    want[3] = e_cmp(2, CORE_K_CONTAIN, 1, 0, 0, 0, 0);
    want[4] = e_cmp(3, CORE_K_CONTAIN, 1, 0, 0, 0, 0);
    want[5] = e_check(1, 1, 1, 2, 5, 0);
    want[6] = e_cunav();
    want[7] = e_smp(CORE_SIG_READY, 0, 0, 1, 0, 0);
    want[8] = e_smp(CORE_SIG_FN, 0, 0, 20, 0, 0);
    want[9] = e_smp(CORE_SIG_FN, 1, 0, 20, 0, 0);
    want[10] = e_mode(2, 3, 0);
    want[11] = e_mode(2, 4, 0);
    want[12] = e_tick();
    want[13] = e_start(&m);
    for (i = 0; i < 14; i++)
        got[i] = want[perm[i]];
    sort_canon(got, 14);
    for (i = 0; i < 14; i++)
        CK(memcmp(&got[i], &want[i], sizeof got[i]) == 0);
    CK(core_event_canon_cmp(&want[3], &want[3]) == 0);
}
static void canon_same_now_exact_trace(void)
{
    core_manifest_t m = th_m1();
    core_event_t ev[4];
    char want[2048];
    const char *tail;
    uint64_t n;
    size_t i;
    th_init_mirror();
    th_to_watch(&m);
    ev[0] = e_tick();
    ev[1] = e_mode(CORE_MODE_DRIVE, 6, 1150000);
    ev[2] = e_smp(CORE_SIG_FN, 0, 1150000, 20, 0, 0);
    ev[3] = e_smp(CORE_SIG_ALIVE, 0, 1150000, CORE_NOT_RUNNING, 0, 0);
    sort_canon(ev, 4);
    tail = T->full + strlen(T->full);
    n = T->st.step_count + 1;
    for (i = 0; i < 4; i++)
        S(1150000, ev[i]);
    snprintf(want, sizeof want,
             "EV %llu 1150000 SMP sig=candidate_alive fn=- ts=1150000 a=2 b=0 c=0\n"
             "EV %llu 1150000 SMP sig=fn fn=0 ts=1150000 a=20 b=0 c=0\n"
             "EV %llu 1150000 MODE mode=2 seq=6 ts=1150000\n"
             "EV %llu 1150000 TICK\n"
             "ST %llu WATCH ROLLBACK\n"
             "AC %llu 0 J rec=12 tx=7 type=DECISION name=rollback reason=evidence_fail what=candidate_alive fn=- m1=2 m2=0 m3=0 contain=pending route=pending stop=pending\n"
             "AC %llu 1 EFF kind=contain tx=7 aid=5 deadline=1200000 arg=0\n"
             "AC %llu 2 EFF kind=route_restore tx=7 aid=6 deadline=1250000 arg=0\n"
             "AC %llu 3 EFF kind=stop_graceful tx=7 aid=7 deadline=1350000 arg=0\n",
             (unsigned long long)n, (unsigned long long)n + 1, (unsigned long long)n + 2,
             (unsigned long long)n + 3, (unsigned long long)n + 3, (unsigned long long)n + 3,
             (unsigned long long)n + 3, (unsigned long long)n + 3, (unsigned long long)n + 3);
    CK_STR(tail, want);
}

/* ---- evaluation order and tie-breaks ---- */
static void ord_check_timeout_wins_over_restored_mode(void)
{
    core_manifest_t m;
    th_init_mirror();
    th_check_hold(&m);
    S(120002000, e_mode(CORE_MODE_DRIVE, 6, 120002000));
    S(120002000, e_tick());
    CK(T->st.state == CORE_REJECTED && strstr(T->last, "reason=precondition_timeout") != NULL);
}
static void ord_evidence_fail_over_unknown_timer(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_validate(&m);
    th_all_pass(20000);
    S(20000, e_tick());
    S(520000, e_smp(CORE_SIG_ALIVE, 0, 520000, CORE_NOT_RUNNING, 0, 0));
    S(520000, e_tick()); /* fn el = 500 ms as well */
    CK(T->st.rb_reason == CORE_R_EVIDENCE_FAIL);
}
static void ord_journal_timeout_first(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_switch(&m);
    S(1022000, e_cmp(4, CORE_K_ROUTE_SWITCH, 1, CORE_BACKEND_CAND, 0, CORE_MODE_DRIVE, 5));
    S(1122000, e_smp(CORE_SIG_ALIVE, 0, 1122000, CORE_NOT_RUNNING, 0, 0));
    S(1122000, e_tick());
    CK(T->st.rb_reason == CORE_R_JOURNAL_TIMEOUT);
}
static void to_promote_prehold(const core_manifest_t *m) /* PROMOTE PRE_HOLD since 1021000 (HOLD rec 11) */
{
    th_to_promote(m);
    S(1020500, e_mode(CORE_MODE_PARKED, 6, 1020500));
    S(1021000, e_jd(10));
    CK(T->st.state == CORE_PROMOTE && T->st.phase == CORE_PH_PRE_HOLD);
}
static void ord_promote_prehold_rollback_before_restore_d1(void)
{
    core_manifest_t m = th_m_drive_only();
    th_init_mirror();
    to_promote_prehold(&m);
    S(1022000, e_smp(CORE_SIG_ALIVE, 0, 1022000, CORE_NOT_RUNNING, 0, 0));
    S(1022000, e_mode(CORE_MODE_DRIVE, 7, 1022000));
    S(1022000, e_tick());
    CK(T->st.state == CORE_ROLLBACK && T->st.rb_reason == CORE_R_EVIDENCE_FAIL);
    CK(th_eff(CORE_K_ROUTE_SWITCH) == NULL && !th_note(CORE_N_PRECONDITION_RESTORED));
    CK(T->st.route_switch_attempted == 0 && T->st.rb_route == CORE_RT_NOT_NEEDED);
}
static void ord_promote_prehold_evidence_over_precondition_timeout_d1(void)
{
    core_manifest_t m = th_m_drive_only();
    m.precondition_timeout_s = 1;
    th_init_mirror();
    to_promote_prehold(&m);
    th_feed(1120000, 1920000);
    th_feed(2020000, 2020000);
    S(2021000, e_smp(CORE_SIG_ALIVE, 0, 2021000, CORE_NOT_RUNNING, 0, 0));
    S(2021000, e_tick()); /* precondition timeout (since 1021000) and evidence FAIL at once */
    CK(T->st.rb_reason == CORE_R_EVIDENCE_FAIL);
}
static void ord_promote_mode_left_before_readiness_d1(void)
{
    core_manifest_t m = th_m_drive_only();
    core_config_t c = th_cfg();
    core_profile_t p = th_mirror();
    int64_t t;
    c.journal_timeout_ms = 10000;
    m.readiness_timeout_s = 2;
    th_init_cfg(&p, 1, &c);
    th_to_switch(&m);
    S(1022000, e_cmp(4, CORE_K_ROUTE_SWITCH, 1, CORE_BACKEND_CAND, 0, CORE_MODE_DRIVE, 5));
    for (t = 1120000; t <= 2620000; t += 100000) {
        if ((t - 1120000) % 500000 == 0) {
            S(t, e_smp(CORE_SIG_ALIVE, 0, t, 1, 0, 0));
            S(t, e_smp(CORE_SIG_PRIORITY, 0, t, 1, 10, 0));
            S(t, e_smp(CORE_SIG_ROUTE, 0, t, 1, 2, 0));
        }
        S(t, e_smp(CORE_SIG_FN, 0, t, 20, 0, 0));
    }
    S(2620000, e_mode(CORE_MODE_PARKED, 6, 2620000));
    S(2620000, e_tick()); /* readiness (ready last fresh 620000) and the mode change at once */
    CK(T->st.state == CORE_ROLLBACK && T->st.rb_reason == CORE_R_MODE_LEFT_ALLOWED);
}
static void ord_lowest_function_within_cause(void)
{
    core_manifest_t m = th_m1();
    core_profile_t p[2];
    p[0] = th_mirror();
    p[1] = th_mirror();
    th_init(p, 2);
    th_to_validate(&m);
    th_all_pass(20000);
    S(520000, e_tick());
    CK(T->st.rb_reason == CORE_R_PROTECTED_EVIDENCE_UNKNOWN && strstr(T->last, "what=fn fn=0 ") != NULL);
}
static void ord_emission_order_and_record_ids(void)
{
    uint32_t i, last_rec = 0;
    int seen_eff = 0;
    th_init_mirror();
    th_watch_rollback();
    for (i = 0; i < T->out.n_act; i++) {
        if (T->out.act[i].cls == CORE_ACT_J) {
            CK(!seen_eff && T->out.act[i].j.rec > last_rec);
            last_rec = T->out.act[i].j.rec;
        } else {
            seen_eff = 1;
        }
    }
    CK(T->out.act[1].eff.kind == CORE_K_CONTAIN && T->out.act[2].eff.kind == CORE_K_ROUTE_RESTORE &&
       T->out.act[3].eff.kind == CORE_K_STOP_GRACEFUL);
    CK(T->out.act[1].eff.aid < T->out.act[2].eff.aid && T->out.act[2].eff.aid < T->out.act[3].eff.aid);
}

/* ---- PROMOTE check-act-recheck ---- */
static void pr_recheck_hold_and_restore_at_switch(void)
{
    core_manifest_t m = th_m_drive_only();
    th_init_mirror();
    to_promote_prehold(&m);
    CK_LAST("AC * 0 J rec=11 tx=7 type=HOLD name=precondition_changed what=- fn=- reason=mode_not_allowed\n");
    S(1021500, e_mode(CORE_MODE_DRIVE, 7, 1021500));
    S(1021500, e_tick());
    CK_LAST("AC * 0 J rec=12 tx=7 type=NOTE name=precondition_restored ref=0\n"
            "AC * 1 EFF kind=route_switch tx=7 aid=4 deadline=1121500 arg=7\n");
    CK(T->st.seq_pre == 7 && T->st.sig[CORE_SIG_ROUTE].t_sub_us == 1021500);
}

/* ---- trace writer ---- */
static void tr_overflow_and_termination(void)
{
    char small[20], ok[64];
    core_trace_t t;
    core_trace_begin(&t, small, sizeof small);
    core_trace_init_line(&t, 0, 7, 1); /* 23 bytes do not fit */
    CK(t.overflow == 1 && t.len == 0 && small[0] == '\0');
    core_trace_begin(&t, ok, sizeof ok);
    core_trace_init_line(&t, 0, 7, 1);
    CK(t.overflow == 0);
    CK_STR(ok, "EV 0 0 INIT tx=7 nfn=1\n");
}
static void tr_shortfall_text(void)
{
    char b[96];
    core_shortfall_text(CORE_CAUSE_NONE, CORE_CAUSE_NONE, b, sizeof b);
    CK_STR(b, "-");
    core_shortfall_text(CORE_CAUSE_MISMATCH, CORE_CAUSE_NONE, b, sizeof b);
    CK_STR(b, "route_not_restored:mismatch");
    core_shortfall_text(CORE_CAUSE_TIMEOUT, CORE_CAUSE_ERROR, b, sizeof b);
    CK_STR(b, "route_not_restored:timeout,candidate_not_stopped:error");
    core_shortfall_text(CORE_CAUSE_NONE, CORE_CAUSE_TIMEOUT, b, 8);
    CK(strlen(b) < 8);
}
static void tr_out_of_enumeration_values_decimal_d3(void)
{
    th_init_mirror();
    S(100, e_smp(9, 0, 100, 1, 0, 0));
    S(200, e_cmp(1, 12, 1, 0, 0, 0, 0));
    CK(strstr(T->full, "EV 1 100 SMP sig=9 fn=- ts=100 a=1 b=0 c=0\n") != NULL);
    CK(strstr(T->full, "EV 2 200 CMP tx=7 aid=1 kind=12 out=1 backend=0 running=0 mode=0 seq=0\n") != NULL);
}

static void tr_unknown_event_type_unexpected(void)
{
    core_event_t e = e_tick();
    e.type = 99;
    th_init_mirror();
    CK(S(100, e) == CORE_OK);
    CK_LAST("AC * 0 J rec=1 tx=7 type=NOTE name=unexpected_event ref=0\n");
    CK(strstr(T->full, "EV 1 100 99\n") != NULL && T->st.ignored_events == 1 && T->st.state == CORE_IDLE);
}
static void num_profile_max_age_against_evidence_timeout(void)
{
    core_profile_t p = th_mirror();
    core_manifest_t m = th_m1();
    p.max_age_ms = 1500;
    p.unknown_reaction_ms = 2000;
    th_init(&p, 1);
    m.evidence_timeout_s = 1; /* 1500 ms is not < 1000 ms */
    CK(core_manifest_valid(&T->st, &m) == 0);
    m.evidence_timeout_s = 2;
    CK(core_manifest_valid(&T->st, &m) == 1);
}

static const th_case_t cases[] = {
    {"lc_full_forward_lifecycle", lc_full_forward_lifecycle},
    {"lc_journal_failed_before_effect", lc_journal_failed_before_effect},
    {"lc_journal_failed_with_effect_pending", lc_journal_failed_with_effect_pending},
    {"lc_journal_timeout_done_wait", lc_journal_timeout_done_wait},
    {"cmp_row1_wrong_txid", cmp_row1_wrong_txid},
    {"cmp_row2_never_issued_or_kind_differs", cmp_row2_never_issued_or_kind_differs},
    {"cmp_row3_invalid_values", cmp_row3_invalid_values},
    {"cmp_row4_after_terminal", cmp_row4_after_terminal},
    {"cmp_row5_abandoned", cmp_row5_abandoned},
    {"cmp_row6_resolved_by_timeout", cmp_row6_resolved_by_timeout},
    {"cmp_row7_8_duplicate_and_conflicting", cmp_row7_8_duplicate_and_conflicting},
    {"cmp_row9_processed", cmp_row9_processed},
    {"jr_jd_prefix_semantics", jr_jd_prefix_semantics},
    {"jr_jd_after_jf", jr_jd_after_jf},
    {"jr_jf_classes", jr_jf_classes},
    {"jr_jf_in_idle_unknown", jr_jf_in_idle_unknown},
    {"bi6_no_report_before_durable", bi6_no_report_before_durable},
    {"bi6_rollback_actions_not_gated", bi6_rollback_actions_not_gated},
    {"bi6_late_durable_allows_report", bi6_late_durable_allows_report},
    {"cap_ignored_notes_suppressed", cap_ignored_notes_suppressed},
    {"cap_rollback_step_exceeds_act_cap", cap_rollback_step_exceeds_act_cap},
    {"cap_null_arguments", cap_null_arguments},
    {"num_config_bounds", num_config_bounds},
    {"num_profile_bounds", num_profile_bounds},
    {"num_manifest_bounds", num_manifest_bounds},
    {"num_init_now_bounds", num_init_now_bounds},
    {"num_large_times_no_overflow", num_large_times_no_overflow},
    {"det_same_inputs_identical_trace", det_same_inputs_identical_trace},
    {"canon_cmp_order", canon_cmp_order},
    {"canon_same_now_exact_trace", canon_same_now_exact_trace},
    {"ord_check_timeout_wins_over_restored_mode", ord_check_timeout_wins_over_restored_mode},
    {"ord_evidence_fail_over_unknown_timer", ord_evidence_fail_over_unknown_timer},
    {"ord_journal_timeout_first", ord_journal_timeout_first},
    {"ord_promote_prehold_rollback_before_restore_d1", ord_promote_prehold_rollback_before_restore_d1},
    {"ord_promote_prehold_evidence_over_precondition_timeout_d1", ord_promote_prehold_evidence_over_precondition_timeout_d1},
    {"ord_promote_mode_left_before_readiness_d1", ord_promote_mode_left_before_readiness_d1},
    {"ord_lowest_function_within_cause", ord_lowest_function_within_cause},
    {"ord_emission_order_and_record_ids", ord_emission_order_and_record_ids},
    {"pr_recheck_hold_and_restore_at_switch", pr_recheck_hold_and_restore_at_switch},
    {"tr_overflow_and_termination", tr_overflow_and_termination},
    {"tr_shortfall_text", tr_shortfall_text},
    {"tr_out_of_enumeration_values_decimal_d3", tr_out_of_enumeration_values_decimal_d3},
    {"tr_unknown_event_type_unexpected", tr_unknown_event_type_unexpected},
    {"num_profile_max_age_against_evidence_timeout", num_profile_max_age_against_evidence_timeout},
};

int main(void) { return th_run("test_core_misc", cases, sizeof cases / sizeof cases[0]); }
