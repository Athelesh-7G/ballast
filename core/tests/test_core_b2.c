/* core/tests/test_core_b2.c: B2 decisions D7, D8, D9 (docs/SPEC.md T-36 text, T-67 … T-80, §3.6, §10, §12.8, §13).
 * Written from the SPEC before the code (Prompt 19 Task 2). Configuration: SPEC §14.2 (mode_max_age_ms = 3000,
 * policy_mode = full) unless a test sets readiness_only. The drive-only manifest is "restricted" (§3.6). */
#include "th.h"

/* ---------------------------------------------------------------- helpers */
static int init_p(const core_profile_t *p, uint32_t policy)
{
    core_config_t c = th_cfg();
    c.policy_mode = policy;
    return th_init_cfg(p, 1, &c);
}
static int init_mirror_p(uint32_t policy)
{
    core_profile_t p = th_mirror();
    return init_p(&p, policy);
}
static int init_lka_p(uint32_t policy)
{
    core_profile_t p = th_lka();
    return init_p(&p, policy);
}
/* the four candidate signals PASS at t (route: the backend expected in the current phase) */
static void cand4(int64_t t)
{
    S(t, e_smp(CORE_SIG_READY, 0, t, CORE_READY, 0, 0));
    S(t, e_smp(CORE_SIG_ALIVE, 0, t, CORE_RUNNING, 0, 0));
    S(t, e_smp(CORE_SIG_PRIORITY, 0, t, CORE_OBSERVED, 10, 0));
    S(t, e_smp(CORE_SIG_ROUTE, 0, t, CORE_OBSERVED, T->st.switch_done ? CORE_BACKEND_CAND : CORE_BACKEND_PREV, 0));
}
static char saved[16384];
static void save_last(void) { snprintf(saved, sizeof saved, "%s", T->last); }

/* ---------------------------------------------------------------- D7: T-36 text, T-67, T-68 */
static void T36_pos_invalid_mode_changed_seq_rolls_back(void)
{
    core_manifest_t m = th_m_drive_only();
    th_init_mirror();
    th_to_switch(&m);
    S(1022000, e_cmp(4, CORE_K_ROUTE_SWITCH, 1, CORE_BACKEND_CAND, 0, 3, 6)); /* mode 3: not a mode */
    CK_LAST("ST * PROMOTE ROLLBACK\n"
            "AC * 0 J rec=11 tx=7 type=DONE name=route_switch aid=4 result=ok cause=-\n"
            "AC * 1 J rec=12 tx=7 type=DECISION name=rollback reason=mode_changed_at_switch what=- fn=- m1=3 m2=6 m3=0 contain=pending route=pending stop=pending\n"
            "AC * 2 EFF kind=contain tx=7 aid=5 deadline=1072000 arg=0\n"
            "AC * 3 EFF kind=route_restore tx=7 aid=6 deadline=1122000 arg=0\n"
            "AC * 4 EFF kind=stop_graceful tx=7 aid=7 deadline=1222000 arg=0\n");
    CK(T->st.mode == CORE_MODE_DRIVE && T->st.mode_seq == 5); /* an invalid value never updates the record */
}
static void T36_neg_invalid_mode_same_seq_confirms(void)
{
    core_manifest_t m = th_m_drive_only();
    th_init_mirror();
    th_to_switch(&m);
    S(1022000, e_cmp(4, CORE_K_ROUTE_SWITCH, 1, CORE_BACKEND_CAND, 0, 3, 5)); /* sequence unchanged */
    CK_LAST("AC * 0 J rec=11 tx=7 type=DONE name=route_switch aid=4 result=ok cause=-\n");
    CK(T->st.state == CORE_PROMOTE && T->st.phase == CORE_PH_DONE_WAIT && T->st.mode == CORE_MODE_DRIVE);
}

static void T67_pos_unknown_event_type_noted(void)
{
    core_manifest_t m = th_m1();
    core_event_t e = e_tick();
    th_init_mirror();
    e.type = 0;
    CK(S(100, e) == CORE_OK);
    CK_LAST("AC * 0 J rec=1 tx=7 type=NOTE name=unexpected_event ref=0\n");
    e.type = 10;
    CK(S(200, e) == CORE_OK);
    CK_LAST("AC * 0 J rec=2 tx=7 type=NOTE name=unexpected_event ref=0\n");
    CK(strstr(T->full, "EV 1 100 0\n") != NULL && strstr(T->full, "EV 2 200 10\n") != NULL);
    CK(T->st.state == CORE_IDLE && T->st.ignored_events == 2);
    th_init_mirror(); /* also outside IDLE: no state change (fresh core: th_to_validate expects record 1 first) */
    th_to_validate(&m);
    e.type = 0xFFFFFFFFu;
    CK(S(12000, e) == CORE_OK);
    CK(th_note(CORE_N_UNEXPECTED_EVENT) && T->out.n_trans == 0 && T->st.state == CORE_VALIDATE);
}
static void T67_neg_known_event_types_not_unexpected(void)
{
    th_init_mirror();
    S(100, e_tick());
    CK_LAST("");
    S(200, e_cunav());
    CK_LAST("AC * 0 J rec=1 tx=7 type=NOTE name=containment_unavailable ref=0\n");
    CK(T->st.ignored_events == 0);
}

static void T68_pos_null_arguments_e_arg(void)
{
    core_profile_t p = th_mirror();
    core_config_t c = th_cfg();
    core_manifest_t m = th_m1();
    core_state_t keep;
    core_event_t e = e_tick();
    core_output_t o;
    core_trace_t t;
    char buf[256];
    uint32_t r = 0xFFu;
    core_snapshot_t s;
    th_init_mirror();
    keep = T->st;
    CK(core_init(NULL, 7, 1, &p, &c, 0) == CORE_E_ARG);
    CK(core_init(&T->st, 7, 1, NULL, &c, 0) == CORE_E_ARG);
    CK(core_init(&T->st, 7, 1, &p, NULL, 0) == CORE_E_ARG);
    CK(core_step(NULL, &e, 1, &o) == CORE_E_ARG);
    CK(core_step(&T->st, NULL, 1, &o) == CORE_E_ARG);
    CK(core_step(&T->st, &e, 1, NULL) == CORE_E_ARG);
    CK(memcmp(&keep, &T->st, sizeof keep) == 0 && T->st.step_count == 0);
    CK(core_config_valid(NULL) == 0 && core_profiles_valid(1, NULL) == 0);
    CK(core_manifest_valid(NULL, &m) == 0 && core_manifest_valid(&T->st, NULL) == 0);
    CK(core_signal_status(NULL, CORE_SIG_READY, 0, 1, &r) == CORE_UNKNOWN && r == CORE_R_NEVER_PUBLISHED);
    CK(core_signal_status(NULL, CORE_SIG_READY, 0, 1, NULL) == CORE_UNKNOWN);
    CK(core_set_status(NULL, CORE_SET_P, 1) == CORE_UNKNOWN);
    CK(core_event_canon_cmp(NULL, &e) == 0 && core_event_canon_cmp(&e, NULL) == 0);
    core_trace_begin(&t, buf, sizeof buf);
    core_trace_step(NULL, 1, 1, &e, NULL);
    core_trace_step(&t, 1, 1, NULL, NULL);
    CK(t.len == 0 && buf[0] == '\0');
    core_trace_step(&t, 1, 5, &e, NULL);
    CK_STR(buf, "EV 1 5 TICK\n");
    memset(&s, 0, sizeof s);
    CK(core_invariant(2, &s, &r) == CORE_INV_NOT_EVALUABLE && r == CORE_IR_NO_STEP);
    CK(core_invariant(1, &s, &r) == CORE_INV_NOT_EVALUABLE && r == CORE_IR_NO_WORLD);
}
static void T68_neg_valid_arguments_ok(void)
{
    core_profile_t p = th_mirror();
    core_config_t c = th_cfg();
    core_manifest_t m = th_m1();
    core_state_t st;
    core_event_t e = e_tick();
    core_output_t o;
    CK(core_init(&st, 7, 1, &p, &c, 0) == CORE_OK);
    CK(core_step(&st, &e, 1, &o) == CORE_OK && st.step_count == 1);
    CK(core_config_valid(&c) == 1 && core_profiles_valid(1, &p) == 1 && core_manifest_valid(&st, &m) == 1);
}
/* Task 9 coverage (docs/COVERAGE_CLASSIFICATION.md): the remaining public paths of §12.8 */
static void T68_pos_more_public_null_and_invalid_paths(void)
{
    core_trace_t t;
    char buf[64];
    uint32_t r = 0xFFu;
    core_snapshot_t s;
    core_world_t w;
    CK(th_init_mirror() == CORE_OK);
    /* a signal or function id outside the subscribed ones is an unsubscribed signal: UNKNOWN, never_published */
    CK(core_signal_status(&T->st, CORE_SIG_FN, T->st.nfn, 1, &r) == CORE_UNKNOWN && r == CORE_R_NEVER_PUBLISHED);
    r = 0xFFu;
    CK(core_signal_status(&T->st, 1000u, 0, 1, &r) == CORE_UNKNOWN && r == CORE_R_NEVER_PUBLISHED);
    /* a trace with no buffer (or no trace object) writes nothing and does not fault */
    core_trace_begin(NULL, buf, sizeof buf);
    core_trace_begin(&t, NULL, 0);
    core_trace_init_line(&t, 0, 7, 1);
    CK(t.len == 0);
    /* the shortfall text with no buffer: length written 0 */
    CK(core_shortfall_text(CORE_CAUSE_TIMEOUT, CORE_CAUSE_NONE, NULL, 0) == 0);
    CK(core_shortfall_text(CORE_CAUSE_TIMEOUT, CORE_CAUSE_NONE, buf, 0) == 0);
    /* BI-11 with an observed world but no state after the step: NOT_EVALUABLE, NO_STEP (§12.8 last row, §13) */
    memset(&s, 0, sizeof s);
    memset(&w, 0, sizeof w);
    w.present = 1;
    w.authoritative_prev = 1;
    s.world = &w;
    CK(core_invariant(11, &s, &r) == CORE_INV_NOT_EVALUABLE && r == CORE_IR_NO_STEP);
    core_invariants_all(&s, NULL); /* no summary: nothing written, no fault */
}
static void T68_neg_in_range_signal_and_buffers_written(void)
{
    core_trace_t t;
    char buf[64];
    uint32_t r = 0xFFu;
    core_snapshot_t s;
    core_world_t w;
    core_inv_summary_t sum;
    CK(th_init_mirror() == CORE_OK);
    CK(core_signal_status(&T->st, CORE_SIG_FN, 0, 1, &r) == CORE_UNKNOWN); /* in range: the normal evaluation */
    core_trace_begin(&t, buf, sizeof buf);
    core_trace_init_line(&t, 0, 7, 1);
    CK(t.len > 0 && strncmp(buf, "EV 0 0 INIT tx=7 nfn=1", 22) == 0);
    CK(core_shortfall_text(CORE_CAUSE_TIMEOUT, CORE_CAUSE_NONE, buf, sizeof buf) == strlen(buf) &&
       strcmp(buf, "route_not_restored:timeout") == 0);
    memset(&s, 0, sizeof s);
    memset(&w, 0, sizeof w);
    w.present = 1;
    w.authoritative_prev = 1;
    s.world = &w;
    s.after = &T->st; /* IDLE: neither ROLLED_BACK nor ATTENTION, so BI-11 holds */
    CK(core_invariant(11, &s, &r) == CORE_INV_PASS);
    memset(&sum, 0xA5, sizeof sum);
    core_invariants_all(&s, &sum);
    CK(sum.result[11] == CORE_INV_PASS && sum.pass + sum.fail + sum.not_evaluable == 13u);
}

/* ---------------------------------------------------------------- D8: T-69 … T-76 */
static void T69_pos_validate_mode_timeout_rolls_back(void)
{
    core_manifest_t m = th_m_drive_only();
    th_init_mirror();
    th_to_validate(&m);
    th_feed(20000, 30001500); /* every signal fresh; the mode (ts 1500) is never re-sampled */
    S(30001500, e_tick());
    CK_LAST("ST * VALIDATE ROLLBACK\n"
            "AC * 0 J rec=9 tx=7 type=DECISION name=rollback reason=mode_unavailable what=vehicle_mode fn=- m1=30000000 m2=30000000 m3=0 contain=pending route=not_needed stop=pending\n"
            "AC * 1 EFF kind=contain tx=7 aid=4 deadline=30051500 arg=0\n"
            "AC * 2 EFF kind=stop_graceful tx=7 aid=5 deadline=30201500 arg=0\n");
}
static void T69_neg_one_us_before_mode_timeout(void)
{
    core_manifest_t m = th_m_drive_only();
    th_init_mirror();
    th_to_validate(&m);
    th_feed(20000, 30001499);
    S(30001499, e_tick());
    CK_LAST("AC * 0 J rec=9 tx=7 type=HOLD name=unknown what=vehicle_mode fn=- reason=mode_unavailable\n");
    CK(T->st.state == CORE_VALIDATE);
}
static void T70_pos_watch_mode_timeout_rolls_back(void)
{
    core_manifest_t m = th_m_drive_only();
    th_init_mirror();
    th_to_watch(&m); /* the switch completion's seq 5 is not newer: mode_ts stays 1500 */
    th_feed(1120000, 5001500);
    S(5001500, e_tick());
    CK_LAST("ST * WATCH ROLLBACK\n"
            "AC * 0 J rec=12 tx=7 type=DECISION name=rollback reason=mode_unavailable what=vehicle_mode fn=- m1=5000000 m2=5000000 m3=0 contain=pending route=pending stop=pending\n"
            "AC * 1 EFF kind=contain tx=7 aid=5 deadline=5051500 arg=0\n"
            "AC * 2 EFF kind=route_restore tx=7 aid=6 deadline=5101500 arg=0\n"
            "AC * 3 EFF kind=stop_graceful tx=7 aid=7 deadline=5201500 arg=0\n");
}
static void T70_neg_unrestricted_watch_no_mode_timeout(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_watch(&m);
    th_feed(1120000, 5001500);
    S(5001500, e_tick());
    CK_LAST("");
    CK(T->st.state == CORE_WATCH);
}
static void T71_pos_validate_stale_mode_holds_unknown(void)
{
    core_manifest_t m = th_m_drive_only();
    th_init_mirror();
    th_to_validate(&m);
    th_feed(20000, 3001500);
    S(3001500, e_tick()); /* mode age 3000000 = mode_max_age: stale */
    CK_LAST("AC * 0 J rec=9 tx=7 type=HOLD name=unknown what=vehicle_mode fn=- reason=mode_unavailable\n");
    CK(T->st.state == CORE_VALIDATE && T->st.hold_set == 0);
    CK(core_set_status(&T->st, CORE_SET_P, 3001500) == CORE_UNKNOWN);
}
static void T71_neg_mode_one_us_before_stale_no_hold(void)
{
    core_manifest_t m = th_m_drive_only();
    th_init_mirror();
    th_to_validate(&m);
    th_feed(20000, 3001499);
    S(3001499, e_tick());
    CK_LAST("");
    CK(T->st.hold_set == 1 && T->st.hold_since_us == 3001499);
    CK(core_set_status(&T->st, CORE_SET_P, 3001499) == CORE_PASS);
}
/* §10: the vehicle_mode member is PASS iff the mode is known and not stale. core_step never reaches VALIDATE with an
 * unknown mode (CHECK requires it, mode_known never returns to 0), so the public core_set_status is probed directly. */
static void T71_pos_member_unknown_when_mode_unknown(void)
{
    core_manifest_t m = th_m_drive_only();
    core_state_t u;
    th_init_mirror();
    th_to_validate(&m);
    th_feed(20000, 1000000);
    S(1000000, e_tick());
    CK(core_set_status(&T->st, CORE_SET_P, 1000000) == CORE_PASS);
    u = T->st;
    u.mode_known = 0;
    CK(core_set_status(&u, CORE_SET_P, 1000000) == CORE_UNKNOWN);
    CK(core_set_status(&u, CORE_SET_C, 1000000) == CORE_UNKNOWN);
    u.man.allowed_modes = 6u; /* unrestricted: no vehicle_mode member */
    CK(core_set_status(&u, CORE_SET_P, 1000000) == CORE_PASS);
}
static void T72_pos_watch_stale_mode_blocks_commit(void)
{
    core_manifest_t m = th_m_drive_only();
    th_init_mirror();
    th_to_watch(&m);
    th_feed(1120000, 1120000);
    S(1120000, e_tick());
    CK(T->st.cpass_set == 1 && T->st.cpass_since_us == 1120000);
    th_feed(1220000, 3001500);
    S(3001500, e_tick());
    CK_LAST("");
    CK(T->st.state == CORE_WATCH && T->st.cpass_set == 0);
}
static void T72_neg_watch_fresh_mode_commits(void)
{
    core_manifest_t m = th_m_drive_only();
    th_init_mirror();
    th_to_watch(&m);
    th_feed(1120000, 1120000);
    S(1120000, e_tick());
    th_feed(1220000, 2820000);
    S(2900000, e_mode(CORE_MODE_DRIVE, 6, 2900000));
    th_feed(2920000, 3001500);
    S(3001500, e_tick());
    CK_LAST("ST * WATCH COMMITTED\n"
            "AC * 0 J rec=12 tx=7 type=DECISION name=commit pass_us=1881500 offcpu=0 ignored=0 suppressed=0\n"
            "AC * 1 J rec=13 tx=7 type=INTENT name=remove_previous aid=5\n");
}
static void T73_pos_check_stale_mode_holds_unavailable(void)
{
    core_manifest_t m = th_m_drive_only();
    th_init_mirror();
    th_to_check(&m);
    S(3001500, e_check(1, 1, 1, CORE_MODE_DRIVE, 5, 1500));
    CK_LAST("AC * 0 J rec=2 tx=7 type=HOLD name=precondition what=- fn=- reason=mode_unavailable\n");
    CK(T->st.state == CORE_CHECK && T->st.phase == CORE_PH_CHECK_HOLD && T->st.check_passed == 0);
}
static void T73_pos_start_stale_mode_holds(void)
{
    core_manifest_t m = th_m_drive_only();
    th_init_mirror();
    th_to_start_intent(&m);
    S(3001500, e_jd(7)); /* START is in recheck; the mode (ts 1500) is stale */
    CK_LAST("AC * 0 J rec=8 tx=7 type=HOLD name=precondition_changed what=- fn=- reason=mode_unavailable\n");
    CK(T->st.phase == CORE_PH_PRE_HOLD && T->st.start_attempted == 0);
}
static void T73_pos_promote_stale_mode_holds(void)
{
    core_manifest_t m = th_m_drive_only();
    th_init_mirror();
    th_to_promote(&m);
    S(3001500, e_jd(10)); /* PROMOTE is in recheck */
    CK_LAST("AC * 0 J rec=11 tx=7 type=HOLD name=precondition_changed what=- fn=- reason=mode_unavailable\n");
    CK(T->st.phase == CORE_PH_PRE_HOLD && T->st.route_switch_attempted == 0);
}
static void T73_neg_check_fresh_mode_passes(void)
{
    core_manifest_t m = th_m_drive_only();
    th_init_mirror();
    th_to_check(&m);
    S(3001500, e_check(1, 1, 1, CORE_MODE_DRIVE, 5, 1501)); /* age 2999999 */
    CK_LAST("ST * CHECK IMPORT\n"
            "AC * 0 J rec=2 tx=7 type=DECISION name=check_passed mode=2 seq=5\n"
            "AC * 1 J rec=3 tx=7 type=INTENT name=import aid=1\n");
}
static void T74_pos_unrestricted_stale_mode_ignored(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_check(&m);
    S(3001500, e_check(1, 1, 1, CORE_MODE_DRIVE, 5, 1500));
    CK_LAST("ST * CHECK IMPORT\n"
            "AC * 0 J rec=2 tx=7 type=DECISION name=check_passed mode=2 seq=5\n"
            "AC * 1 J rec=3 tx=7 type=INTENT name=import aid=1\n");
    /* the age is never consulted for an unrestricted manifest, also not in VALIDATE */
    th_init_mirror();
    th_to_validate(&m);
    th_feed(20000, 3001500);
    S(3001500, e_tick());
    CK_LAST("");
    CK(T->st.hold_set == 1 && core_set_status(&T->st, CORE_SET_P, 3001500) == CORE_PASS);
}
static void T74_neg_restricted_stale_mode_holds(void)
{
    core_manifest_t m = th_m_drive_only();
    th_init_mirror();
    th_to_check(&m);
    S(3001500, e_check(1, 1, 1, CORE_MODE_DRIVE, 5, 1500));
    CK(T->st.phase == CORE_PH_CHECK_HOLD);
}
static void T75_pos_bad_policy_or_mode_age_refused(void)
{
    core_profile_t p = th_mirror();
    core_config_t c = th_cfg();
    core_state_t s;
    c.policy_mode = 2;
    CK(core_config_valid(&c) == 0 && core_init(&s, 7, 1, &p, &c, 0) == CORE_E_CONFIG);
    c.policy_mode = 0xFFFFFFFFu;
    CK(core_config_valid(&c) == 0);
    c = th_cfg();
    c.mode_max_age_ms = 0;
    CK(core_config_valid(&c) == 0 && core_init(&s, 7, 1, &p, &c, 0) == CORE_E_CONFIG);
    c.mode_max_age_ms = CORE_MS_MAX + 1;
    CK(core_config_valid(&c) == 0);
}
static void T75_neg_valid_policy_values_accepted(void)
{
    core_profile_t p = th_mirror();
    core_config_t c = th_cfg();
    core_state_t s;
    CK(c.policy_mode == CORE_POLICY_FULL && core_config_valid(&c) == 1);
    c.policy_mode = CORE_POLICY_READINESS_ONLY;
    CK(core_config_valid(&c) == 1 && core_init(&s, 7, 1, &p, &c, 0) == CORE_OK);
    CK(s.cfg.policy_mode == CORE_POLICY_READINESS_ONLY);
    c.mode_max_age_ms = 1;
    CK(core_config_valid(&c) == 1);
    c.mode_max_age_ms = CORE_MS_MAX;
    CK(core_config_valid(&c) == 1);
}
static void T76_pos_mode_age_not_below_timeouts_invalid(void)
{
    core_profile_t p = th_mirror();
    core_config_t c = th_cfg();
    core_manifest_t m = th_m_drive_only(); /* watch_evidence_timeout_s 5, evidence_timeout_s 30 */
    c.mode_max_age_ms = 5000;
    th_init_cfg(&p, 1, &c);
    CK(core_manifest_valid(&T->st, &m) == 0);
    S(1000, e_start(&m));
    CK_LAST("AC * 0 J rec=1 tx=7 type=NOTE name=invalid_manifest ref=0\n");
    CK(T->st.state == CORE_IDLE);
    m.watch_evidence_timeout_s = 30;
    c.mode_max_age_ms = 30000; /* not < evidence_timeout_s × 1000 */
    th_init_cfg(&p, 1, &c);
    CK(core_manifest_valid(&T->st, &m) == 0);
    c.mode_max_age_ms = 4999; /* boundary: valid with the drive-only manifest */
    m = th_m_drive_only();
    th_init_cfg(&p, 1, &c);
    CK(core_manifest_valid(&T->st, &m) == 1);
}
static void T76_neg_unrestricted_any_mode_age_valid(void)
{
    core_profile_t p = th_mirror();
    core_config_t c = th_cfg();
    core_manifest_t m = th_m1();
    c.mode_max_age_ms = CORE_MS_MAX;
    th_init_cfg(&p, 1, &c);
    CK(core_manifest_valid(&T->st, &m) == 1);
    S(1000, e_start(&m));
    CK(T->st.state == CORE_CHECK);
}

/* ---------------------------------------------------------------- D9: T-77 … T-80 */
/* M2 (cpu 1) beside lka_steer: a deadline-miss window and a priority above the cap at 20000 */
static void interference_validate(uint32_t policy)
{
    core_manifest_t m = th_m2();
    init_lka_p(policy);
    th_to_validate(&m);
    S(20000, e_smp(CORE_SIG_READY, 0, 20000, CORE_READY, 0, 0));
    S(20000, e_smp(CORE_SIG_ALIVE, 0, 20000, CORE_RUNNING, 0, 0));
    S(20000, e_smp(CORE_SIG_PRIORITY, 0, 20000, CORE_OBSERVED, 70, 0));
    S(20000, e_smp(CORE_SIG_ROUTE, 0, 20000, CORE_OBSERVED, CORE_BACKEND_PREV, 0));
    S(20000, e_smp(CORE_SIG_FN, 0, 20000, 100, 3, 0));
    S(20000, e_tick());
}
/* readiness, liveness and route only, every 500 ms up to 1020000 (no TICK at 1020000) */
static void ro_feed_to_promote(void)
{
    int64_t t;
    for (t = 520000; t <= 1020000; t += 500000) {
        S(t, e_smp(CORE_SIG_READY, 0, t, CORE_READY, 0, 0));
        S(t, e_smp(CORE_SIG_ALIVE, 0, t, CORE_RUNNING, 0, 0));
        S(t, e_smp(CORE_SIG_ROUTE, 0, t, CORE_OBSERVED, CORE_BACKEND_PREV, 0));
    }
}
static void T77_pos_readiness_only_promotes_despite_fn_fail(void)
{
    interference_validate(CORE_POLICY_READINESS_ONLY);
    CK_LAST("");
    CK(T->st.state == CORE_VALIDATE && T->st.hold_set == 1 && T->st.hold_since_us == 20000);
    ro_feed_to_promote();
    S(1020000, e_tick()); /* lka_steer silent since 20000 and its last window failed; priority FAIL: not consulted */
    CK_LAST("ST * VALIDATE PROMOTE\n"
            "AC * 0 J rec=9 tx=7 type=DECISION name=promote hold_us=1000000 f0=3/0/100\n"
            "AC * 1 J rec=10 tx=7 type=INTENT name=route_switch aid=4\n");
}
static void T77_neg_full_same_inputs_rolls_back(void)
{
    interference_validate(CORE_POLICY_FULL);
    CK_LAST("ST * VALIDATE ROLLBACK\n"
            "AC * 0 J rec=9 tx=7 type=DECISION name=rollback reason=evidence_fail what=candidate_priority fn=- m1=70 m2=60 m3=0 contain=pending route=not_needed stop=pending\n"
            "AC * 1 EFF kind=contain tx=7 aid=4 deadline=70000 arg=0\n"
            "AC * 2 EFF kind=stop_graceful tx=7 aid=5 deadline=220000 arg=0\n");
}
/* WATCH with the candidate signals only: the co-located mirror_ctl goes silent after 1020000 */
static void watch_without_functions(uint32_t policy)
{
    core_manifest_t m = th_m1();
    init_mirror_p(policy);
    th_to_watch(&m);
    cand4(1120000);
    S(1120000, e_tick());
    cand4(1620000);
    cand4(2120000);
    S(2120000, e_tick());
}
static void T78_pos_readiness_only_commits_despite_fn_unknown(void)
{
    watch_without_functions(CORE_POLICY_READINESS_ONLY);
    CK_LAST("ST * WATCH COMMITTED\n"
            "AC * 0 J rec=12 tx=7 type=DECISION name=commit pass_us=1000000 offcpu=0 ignored=0 suppressed=0\n"
            "AC * 1 J rec=13 tx=7 type=INTENT name=remove_previous aid=5\n");
}
static void T78_neg_full_same_inputs_rolls_back(void)
{
    watch_without_functions(CORE_POLICY_FULL);
    CK_LAST("ST * WATCH ROLLBACK\n"
            "AC * 0 J rec=12 tx=7 type=DECISION name=rollback reason=protected_evidence_unknown what=fn fn=0 m1=1100000 m2=500000 m3=0 contain=pending route=pending stop=pending\n"
            "AC * 1 EFF kind=contain tx=7 aid=5 deadline=2170000 arg=0\n"
            "AC * 2 EFF kind=route_restore tx=7 aid=6 deadline=2220000 arg=0\n"
            "AC * 3 EFF kind=stop_graceful tx=7 aid=7 deadline=2320000 arg=0\n");
}
/* T-79: a rule of both policies gives the same step output under readiness_only as under full */
static void alive_fail(void)
{
    core_manifest_t m = th_m1();
    th_to_validate(&m);
    th_all_pass(20000);
    S(20000, e_tick());
    S(30000, e_smp(CORE_SIG_ALIVE, 0, 30000, CORE_NOT_RUNNING, 0, 0));
    S(30000, e_tick());
}
static void crash_at_start(void)
{
    core_manifest_t m = th_m1();
    th_to_start_effect(&m);
    S(10000, e_cmp(3, CORE_K_START, 1, 0, 0, 0, 0));
}
static void journal_failed_import(void)
{
    core_manifest_t m = th_m1();
    th_to_import(&m);
    S(2500, e_jf(3));
}
static void mode_precondition_start(void) { th_to_start_prehold(); }
static void same_under_both(void (*scenario)(void), uint32_t want_state)
{
    init_mirror_p(CORE_POLICY_FULL);
    scenario();
    save_last();
    CK(T->st.state == want_state);
    init_mirror_p(CORE_POLICY_READINESS_ONLY);
    scenario();
    CK(T->st.state == want_state);
    CK_STR(T->last, saved);
}
static void T79_pos_readiness_only_alive_fail_rolls_back(void)
{
    same_under_both(alive_fail, CORE_ROLLBACK);
    CK(T->st.rb_reason == CORE_R_EVIDENCE_FAIL && strstr(T->last, "what=candidate_alive") != NULL);
}
static void T79_pos_readiness_only_crash_rolls_back(void)
{
    same_under_both(crash_at_start, CORE_ROLLBACK);
    CK(T->st.rb_reason == CORE_R_CANDIDATE_CRASH);
}
static void T79_pos_readiness_only_readiness_timeout(void)
{
    core_manifest_t m = th_m1();
    int64_t t;
    init_mirror_p(CORE_POLICY_READINESS_ONLY);
    th_to_validate(&m);
    for (t = 20000; t <= 30011000; t += 500000) { /* alive and route only: readiness never answers */
        S(t, e_smp(CORE_SIG_ALIVE, 0, t, CORE_RUNNING, 0, 0));
        S(t, e_smp(CORE_SIG_ROUTE, 0, t, CORE_OBSERVED, CORE_BACKEND_PREV, 0));
    }
    S(30010999, e_tick());
    CK(T->st.state == CORE_VALIDATE);
    S(30011000, e_tick());
    CK(T->st.state == CORE_ROLLBACK && T->st.rb_reason == CORE_R_READINESS_TIMEOUT);
    CK(strstr(T->last, "reason=readiness_timeout what=candidate_ready fn=- m1=30000000 m2=30000000") != NULL);
}
static void T79_pos_readiness_only_journal_failed(void)
{
    same_under_both(journal_failed_import, CORE_ROLLED_BACK);
    CK(T->st.rb_reason == CORE_R_JOURNAL_FAILED);
}
static void T79_pos_readiness_only_mode_precondition(void)
{
    same_under_both(mode_precondition_start, CORE_START);
    CK(T->st.phase == CORE_PH_PRE_HOLD);
}
static void T79_neg_readiness_only_alive_pass_no_rollback(void)
{
    core_manifest_t m = th_m1();
    init_mirror_p(CORE_POLICY_READINESS_ONLY);
    th_to_validate(&m);
    th_all_pass(20000);
    S(20000, e_tick());
    S(30000, e_smp(CORE_SIG_ALIVE, 0, 30000, CORE_RUNNING, 0, 0));
    S(30000, e_smp(CORE_SIG_FN, 0, 30000, 20, 3, 0)); /* mirror misses above its budget: FAIL under full */
    S(30000, e_tick());
    CK_LAST("");
    CK(T->st.state == CORE_VALIDATE && T->st.hold_set == 1);
}
static void T80_pos_init_line_names_readiness_only(void)
{
    core_trace_t t;
    char buf[128];
    init_mirror_p(CORE_POLICY_READINESS_ONLY);
    CK(strncmp(T->full, "EV 0 0 INIT tx=7 nfn=1 policy=readiness_only\n", 45) == 0);
    core_trace_begin(&t, buf, sizeof buf);
    core_trace_init_line_p(&t, 5, 9, 2, CORE_POLICY_READINESS_ONLY);
    CK_STR(buf, "EV 0 5 INIT tx=9 nfn=2 policy=readiness_only\n");
}
static void T80_neg_full_init_line_unchanged(void)
{
    core_trace_t t;
    char buf[128];
    init_mirror_p(CORE_POLICY_FULL);
    CK(strcmp(T->full, "EV 0 0 INIT tx=7 nfn=1\n") == 0);
    core_trace_begin(&t, buf, sizeof buf);
    core_trace_init_line_p(&t, 5, 9, 2, CORE_POLICY_FULL);
    CK_STR(buf, "EV 0 5 INIT tx=9 nfn=2\n");
}

/* ---------------------------------------------------------------- §13 under D9 */
static core_state_t b_st, a_st;
static core_event_t ev_k;
static core_output_t out_k;
static void step_keep(int64_t now, core_event_t e)
{
    b_st = T->st;
    CK(S(now, e) == CORE_OK);
    a_st = T->st;
    ev_k = e;
    out_k = T->out;
}
static core_snapshot_t snap(int64_t now)
{
    core_snapshot_t s;
    memset(&s, 0, sizeof s);
    s.before = &b_st;
    s.after = &a_st;
    s.event = &ev_k;
    s.now_us = now;
    s.output = &out_k;
    return s;
}
static void inv_ro_bi2_bi8_not_evaluable(void)
{
    core_snapshot_t s;
    core_inv_summary_t sum;
    uint32_t r = 0;
    interference_validate(CORE_POLICY_READINESS_ONLY);
    ro_feed_to_promote();
    step_keep(1020000, e_tick()); /* the readiness-only promotion of T77 */
    CK(th_j(CORE_J_DECISION, CORE_D_PROMOTE) != NULL);
    s = snap(1020000);
    CK(core_invariant(2, &s, &r) == CORE_INV_NOT_EVALUABLE && r == CORE_IR_POLICY_READINESS_ONLY);
    CK(core_invariant(8, &s, &r) == CORE_INV_NOT_EVALUABLE && r == CORE_IR_POLICY_READINESS_ONLY);
    CK(core_invariant(3, &s, &r) == CORE_INV_PASS && core_invariant(5, &s, &r) == CORE_INV_PASS);
    core_invariants_all(&s, &sum);
    CK(sum.fail == 0 && sum.complete == 0 && sum.verified == 0);
    CK(sum.reason[2] == CORE_IR_POLICY_READINESS_ONLY && sum.reason[8] == CORE_IR_POLICY_READINESS_ONLY);
}
static void inv_full_bi2_bi8_evaluated(void)
{
    core_manifest_t m = th_m1();
    core_snapshot_t s;
    uint32_t r = 0;
    init_mirror_p(CORE_POLICY_FULL);
    th_to_validate(&m);
    th_feed(20000, 20000);
    S(20000, e_tick());
    th_feed(120000, 1020000);
    step_keep(1020000, e_tick()); /* Example 1 step 32 */
    CK(th_j(CORE_J_DECISION, CORE_D_PROMOTE) != NULL);
    s = snap(1020000);
    CK(core_invariant(2, &s, &r) == CORE_INV_PASS && r == CORE_IR_OK);
    CK(core_invariant(8, &s, &r) == CORE_INV_PASS && r == CORE_IR_OK);
}

/* ---------------------------------------------------------------- Q-42: candidate evidence epoch (T-17, T-81) */
/* Example 1 schedule to VALIDATE at 11000 (START entry 8000, start effect 9000, CMP 10000, JD 8 at 11000), with an
 * optional sample delivered during START at 9500. */
static void to_validate_inj(const core_manifest_t *m, const core_event_t *in_start)
{
    th_to_import(m);
    S(3000, e_jd(3));
    S(4000, e_cmp(1, CORE_K_IMPORT, 1, 0, 0, 0, 0));
    S(5000, e_jd(4));
    S(6000, e_jd(5));
    S(7000, e_cmp(2, CORE_K_STAGE, 1, 0, 0, 0, 0));
    S(8000, e_jd(6));
    S(9000, e_jd(7));
    if (in_start) {
        S(9500, *in_start);
        CK(T->st.state == CORE_START);
    }
    S(10000, e_cmp(3, CORE_K_START, 1, 0, 1, 0, 0));
    S(11000, e_jd(T->st.next_rec - 1u)); /* the DONE start (a NOTE written in START shifts the record numbers) */
    CK(T->st.state == CORE_VALIDATE);
}
static void feed_except(uint32_t missing, int64_t t0, int64_t t1);
static int full_has(const char *needle) { return strstr(T->full, needle) != NULL; }
static int last_has(const char *needle) { return strstr(T->last, needle) != NULL; }
/* a "not yet" sample in START, then a tick right after VALIDATE entry, then a healthy candidate: no rollback, PROMOTE
 * at 1020000 (hold-down from the first all-PASS tick at 20000) */
static void healthy_after_not_yet(uint32_t policy, uint32_t sig, uint32_t a, uint32_t b)
{
    core_manifest_t m = th_m1();
    core_event_t e = e_smp(sig, 0, 9500, a, b, 0);
    init_mirror_p(policy);
    to_validate_inj(&m, &e);
    S(15000, e_tick()); /* before any post-entry sample: the START sample must not count */
    CK(T->st.state == CORE_VALIDATE);
    th_feed(20000, 20000);
    S(20000, e_tick());
    th_feed(120000, 1020000);
    S(1020000, e_tick());
    CK(T->st.state == CORE_PROMOTE);
    CK(!full_has("name=rollback"));
}
static void T17_pos_epoch_alive_not_running_in_start_then_healthy(void)
{
    healthy_after_not_yet(CORE_POLICY_FULL, CORE_SIG_ALIVE, CORE_NOT_RUNNING, 0);
}
static void T17_pos_epoch_ready_not_ready_in_start_then_healthy(void)
{
    healthy_after_not_yet(CORE_POLICY_FULL, CORE_SIG_READY, CORE_NOT_READY, 0);
}
static void T17_pos_epoch_priority_unavailable_in_start_then_healthy(void)
{
    healthy_after_not_yet(CORE_POLICY_FULL, CORE_SIG_PRIORITY, CORE_SIG_UNAVAILABLE, 0);
}
static void T17_pos_epoch_readiness_only_alive_not_running_in_start_then_healthy(void)
{
    healthy_after_not_yet(CORE_POLICY_READINESS_ONLY, CORE_SIG_ALIVE, CORE_NOT_RUNNING, 0);
    healthy_after_not_yet(CORE_POLICY_READINESS_ONLY, CORE_SIG_READY, CORE_NOT_READY, 0);
    healthy_after_not_yet(CORE_POLICY_READINESS_ONLY, CORE_SIG_PRIORITY, CORE_SIG_UNAVAILABLE, 0);
}
/* the candidate is dead at VALIDATE entry: a counted NOT_RUNNING after entry rolls back (the epoch hides nothing) */
static void dead_at_entry(uint32_t policy)
{
    core_manifest_t m = th_m1();
    core_event_t e = e_smp(CORE_SIG_ALIVE, 0, 9500, CORE_NOT_RUNNING, 0, 0);
    init_mirror_p(policy);
    to_validate_inj(&m, &e);
    feed_except(CORE_SIG_ALIVE, 20000, 20000);
    S(20000, e_smp(CORE_SIG_ALIVE, 0, 20000, CORE_NOT_RUNNING, 0, 0)); /* counted: ts >= t_sub */
    S(20000, e_tick());
    CK(T->st.state == CORE_ROLLBACK);
    CK(last_has("type=DECISION name=rollback reason=evidence_fail what=candidate_alive fn=- m1=2 "));
}
static void T17_neg_epoch_dead_at_entry_fail_counts(void) { dead_at_entry(CORE_POLICY_FULL); }
static void T17_neg_epoch_readiness_only_dead_at_entry_fail_counts(void) { dead_at_entry(CORE_POLICY_READINESS_ONLY); }

/* every candidate signal PASS at t except `missing`, and the function window every 100 ms, over [t0, t1] */
static void feed_except(uint32_t missing, int64_t t0, int64_t t1)
{
    int64_t t;
    for (t = t0; t <= t1; t += 100000) {
        if ((t - t0) % 500000 == 0) {
            if (missing != CORE_SIG_READY)
                S(t, e_smp(CORE_SIG_READY, 0, t, CORE_READY, 0, 0));
            if (missing != CORE_SIG_ALIVE)
                S(t, e_smp(CORE_SIG_ALIVE, 0, t, CORE_RUNNING, 0, 0));
            if (missing != CORE_SIG_PRIORITY)
                S(t, e_smp(CORE_SIG_PRIORITY, 0, t, CORE_OBSERVED, 10, 0));
            S(t, e_smp(CORE_SIG_ROUTE, 0, t, CORE_OBSERVED, CORE_BACKEND_PREV, 0));
        }
        S(t, e_smp(CORE_SIG_FN, 0, t, 20, 0, 0));
    }
}
/* the signal never publishes after VALIDATE entry (t_sub = 11000): awaiting_first_sample until el < max_age (1 s),
 * never_published from el >= max_age (inclusive, Q-1), and the timer outcome exactly at el >= 2 s (manifest timeouts
 * shortened to 2 s) */
static void never_published(uint32_t sig, const char *want)
{
    core_manifest_t m = th_m1();
    uint32_t r = 0;
    m.evidence_timeout_s = 2;
    m.readiness_timeout_s = 2;
    init_mirror_p(CORE_POLICY_FULL);
    to_validate_inj(&m, NULL);
    CK(T->st.sig[sig].t_sub_us == 11000);
    feed_except(sig, 20000, 920000);
    CK(core_signal_status(&T->st, sig, 0, 1010999, &r) == CORE_UNKNOWN && r == CORE_R_AWAITING_FIRST_SAMPLE);
    CK(core_signal_status(&T->st, sig, 0, 1011000, &r) == CORE_UNKNOWN && r == CORE_R_NEVER_PUBLISHED);
    feed_except(sig, 1020000, 1920000);
    S(2010999, e_tick());
    CK(T->st.state == CORE_VALIDATE);
    S(2011000, e_tick());
    CK(T->st.state == CORE_ROLLBACK);
    CK(last_has(want));
}
static void T17_pos_epoch_alive_never_published_unknown_then_timeout(void)
{
    never_published(CORE_SIG_ALIVE, "reason=evidence_unavailable what=candidate_alive fn=- m1=2000000 m2=2000000 ");
}
static void T17_pos_epoch_priority_never_published_unknown_then_timeout(void)
{
    never_published(CORE_SIG_PRIORITY, "reason=evidence_unavailable what=candidate_priority fn=- m1=2000000 m2=2000000 ");
}
static void T17_pos_epoch_ready_never_published_unknown_then_timeout(void)
{
    never_published(CORE_SIG_READY, "reason=readiness_timeout what=candidate_ready fn=- m1=2000000 m2=2000000 ");
}
/* T-18 unchanged: a crash during START (completion running=0) rolls back with candidate_crash, whatever alive said */
static void T17_neg_epoch_crash_in_start_still_candidate_crash(void)
{
    uint32_t pol;
    for (pol = CORE_POLICY_FULL; pol <= CORE_POLICY_READINESS_ONLY; pol++) {
        core_manifest_t m = th_m1();
        init_mirror_p(pol);
        th_to_start_effect(&m);
        S(9500, e_smp(CORE_SIG_ALIVE, 0, 9500, CORE_NOT_RUNNING, 0, 0));
        S(10000, e_cmp(3, CORE_K_START, 1, 0, 0, 0, 0));
        CK(T->st.state == CORE_ROLLBACK);
        CK(last_has("type=DONE name=start aid=3 result=failed cause=candidate_crash"));
        CK(last_has("type=DECISION name=rollback reason=candidate_crash "));
    }
}
/* protected-function evidence is continuous: a FAIL window received in START is still the function's evidence in
 * VALIDATE (subscription and last fresh sample unchanged) and rolls back at the first VALIDATE tick */
static void T17_neg_epoch_protected_evidence_not_restarted(void)
{
    core_manifest_t m = th_m1();
    core_event_t e = e_smp(CORE_SIG_FN, 0, 9500, 20, 5, 0); /* 5 late > max_misses 2 */
    init_mirror_p(CORE_POLICY_FULL);
    to_validate_inj(&m, &e);
    CK(T->st.fn[0].subscribed && T->st.fn[0].t_sub_us == 0);
    CK(T->st.fn[0].has_fresh && T->st.fn[0].last_fresh_us == 9500 && T->st.fn[0].value == CORE_FAIL);
    S(12000, e_tick());
    CK(T->st.state == CORE_ROLLBACK);
    CK(last_has("reason=evidence_fail what=fn fn=0 m1=5 "));
}
/* T-81: a candidate-scoped sample taken before VALIDATE entry (ts < t_sub) but delivered after it is ignored */
static void T81_pos_pre_epoch_sample_delivered_after_entry_ignored(void)
{
    core_manifest_t m = th_m1();
    uint32_t r = 0;
    init_mirror_p(CORE_POLICY_FULL);
    to_validate_inj(&m, NULL);
    S(12000, e_smp(CORE_SIG_ALIVE, 0, 10500, CORE_NOT_RUNNING, 0, 0));
    CK(last_has("type=NOTE name=stale_sample ref=1"));
    CK(T->st.sig[CORE_SIG_ALIVE].has_fresh == 0 && T->st.sig[CORE_SIG_ALIVE].stale_seen == 1);
    CK(core_signal_status(&T->st, CORE_SIG_ALIVE, 0, 12000, &r) == CORE_UNKNOWN && r == CORE_R_AWAITING_FIRST_SAMPLE);
    S(12000, e_tick());
    CK(T->st.state == CORE_VALIDATE);
}
static void T81_pos_pre_epoch_sample_each_candidate_signal_ignored(void)
{
    static const uint32_t sig[3] = {CORE_SIG_READY, CORE_SIG_ALIVE, CORE_SIG_PRIORITY};
    static const uint32_t val[3] = {CORE_READY, CORE_RUNNING, CORE_OBSERVED};
    uint32_t i, pol;
    for (pol = CORE_POLICY_FULL; pol <= CORE_POLICY_READINESS_ONLY; pol++)
        for (i = 0; i < 3; i++) {
            core_manifest_t m = th_m1();
            uint32_t r = 0;
            init_mirror_p(pol);
            to_validate_inj(&m, NULL);
            S(12000, e_smp(sig[i], 0, 10999, val[i], 10, 0)); /* a PASS value taken 1 us before entry */
            CK(T->st.sig[sig[i]].has_fresh == 0);
            CK(core_signal_status(&T->st, sig[i], 0, 12000, &r) == CORE_UNKNOWN);
        }
}
static void T81_neg_sample_at_t_sub_counts(void)
{
    core_manifest_t m = th_m1();
    init_mirror_p(CORE_POLICY_FULL);
    to_validate_inj(&m, NULL);
    S(12000, e_smp(CORE_SIG_ALIVE, 0, 11000, CORE_RUNNING, 0, 0)); /* ts = t_sub counts */
    CK(T->st.sig[CORE_SIG_ALIVE].has_fresh == 1 && T->st.sig[CORE_SIG_ALIVE].last_fresh_us == 11000);
    CK(core_signal_status(&T->st, CORE_SIG_ALIVE, 0, 12000, NULL) == CORE_PASS);
    init_mirror_p(CORE_POLICY_FULL);
    to_validate_inj(&m, NULL);
    S(12000, e_smp(CORE_SIG_ALIVE, 0, 11000, CORE_NOT_RUNNING, 0, 0));
    S(12000, e_tick());
    CK(T->st.state == CORE_ROLLBACK);
    CK(last_has("reason=evidence_fail what=candidate_alive fn=- m1=2 "));
}
static void T81_neg_post_epoch_unavailable_counts(void)
{
    core_manifest_t m = th_m1();
    uint32_t r = 0;
    init_mirror_p(CORE_POLICY_FULL);
    to_validate_inj(&m, NULL);
    S(12000, e_smp(CORE_SIG_ALIVE, 0, 11500, CORE_SIG_UNAVAILABLE, 0, 0));
    CK(T->st.sig[CORE_SIG_ALIVE].unk_obs == 1);
    CK(core_signal_status(&T->st, CORE_SIG_ALIVE, 0, 12000, &r) == CORE_UNKNOWN && r == CORE_R_UNAVAILABLE);
}

/* ---------------------------------------------------------------- Q-44 / Q-46: BI-11 observation-based (SPEC §8.3, §13) */
/* Written from docs/SPEC.md §13 and docs/INVARIANTS.md (PROMPT 19-D S3) before the evaluator change. Items: route and
 * stop. CONFIRMED: an out=1 completion observed the state (restored, graceful_done/done, or a mismatch shortfall).
 * UNCONFIRMED: a timeout or error shortfall. World leftovers: authoritative[PREV] != 1; candidate_running = 1. */
static core_state_t q_before, q_after;
static core_event_t q_ev;
static core_output_t q_out;
static int64_t q_now;
static core_world_t q_w;
static void q_step(int64_t now, core_event_t e)
{
    q_before = T->st;
    CK(S(now, e) == CORE_OK);
    q_after = T->st;
    q_ev = e;
    q_out = T->out;
    q_now = now;
}
/* the snapshot of the last q_step with world (prev, cand, running) */
static core_snapshot_t q_snap(uint32_t prev, uint32_t cand, uint32_t running)
{
    core_snapshot_t s;
    memset(&q_w, 0, sizeof q_w);
    q_w.present = 1;
    q_w.authoritative_prev = prev;
    q_w.authoritative_cand = cand;
    q_w.candidate_running = running;
    s.before = &q_before;
    s.after = &q_after;
    s.event = &q_ev;
    s.now_us = q_now;
    s.output = &q_out;
    s.world = &q_w;
    s.recovery = NULL; /* C-11: a core_step snapshot */
    return s;
}
static uint32_t q_bi11(const core_snapshot_t *s, uint32_t *r)
{
    *r = 0xFFu;
    return core_invariant(11, s, r);
}
/* Example 3: WATCH rollback; route restore observed backend CAND (mismatch, CONFIRMED leftover), graceful stop observed
 * running (mismatch), forced stop observed stopped (done, CONFIRMED) -> ATTENTION route_not_restored:mismatch */
static void q_attention_route_mismatch(void)
{
    th_init_mirror();
    th_watch_rollback();
    S(1151000, e_cmp(6, CORE_K_ROUTE_RESTORE, 1, CORE_BACKEND_CAND, 0, 0, 0));
    S(1152000, e_cmp(5, CORE_K_CONTAIN, 1, 0, 0, 0, 0));
    S(1153000, e_cmp(7, CORE_K_STOP_GRACEFUL, 1, 0, 1, 0, 0));
    q_step(1160000, e_cmp(8, CORE_K_STOP_FORCED, 1, 0, 0, 0, 0));
    CK(q_after.state == CORE_ATTENTION && q_after.rb_route == CORE_RT_FAILED &&
       q_after.rb_route_cause == CORE_CAUSE_MISMATCH && q_after.rb_stop == CORE_SP_DONE);
}
/* WATCH rollback; no route-restore completion by its deadline (timeout, UNCONFIRMED), graceful stop observed stopped
 * -> ATTENTION route_not_restored:timeout */
static void q_attention_route_timeout(void)
{
    th_init_mirror();
    th_watch_rollback();
    S(1151000, e_cmp(5, CORE_K_CONTAIN, 1, 0, 0, 0, 0));
    S(1152000, e_cmp(7, CORE_K_STOP_GRACEFUL, 1, 0, 0, 0, 0));
    q_step(1250000, e_tick()); /* the route-restore deadline */
    CK(q_after.state == CORE_ATTENTION && q_after.rb_route == CORE_RT_TIMEOUT && q_after.rb_stop == CORE_SP_GRACEFUL_DONE);
}
/* VALIDATE rollback (no route switch: route not_needed); graceful and forced stop report out=2 (error, UNCONFIRMED)
 * -> ATTENTION candidate_not_stopped:error */
static void q_attention_stop_error(void)
{
    th_init_mirror();
    th_validate_rollback();
    S(31000, e_cmp(4, CORE_K_CONTAIN, 1, 0, 0, 0, 0));
    S(32000, e_cmp(5, CORE_K_STOP_GRACEFUL, 2, 0, 1, 0, 0));
    q_step(33000, e_cmp(6, CORE_K_STOP_FORCED, 2, 0, 1, 0, 0));
    CK(q_after.state == CORE_ATTENTION && q_after.rb_route == CORE_RT_NOT_NEEDED && q_after.rb_stop == CORE_SP_FAILED &&
       q_after.rb_stop_cause == CORE_CAUSE_ERROR);
}
/* (i) a complete and sound CONFIRMED shortfall: PASS (ATTENTION with the observed leftover; ROLLED_BACK) */
static void BI11_pos_confirmed_complete_shortfall_pass(void)
{
    core_snapshot_t s;
    uint32_t r;
    q_attention_route_mismatch();
    s = q_snap(0, 1, 0); /* the candidate is authoritative (observed), the candidate stopped (observed) */
    CK(q_bi11(&s, &r) == CORE_INV_PASS && r == CORE_IR_OK);
    th_init_mirror();
    th_validate_rollback();
    S(31000, e_cmp(4, CORE_K_CONTAIN, 1, 0, 0, 0, 0));
    q_step(32000, e_cmp(5, CORE_K_STOP_GRACEFUL, 1, 0, 0, 0, 0));
    CK(q_after.state == CORE_ROLLED_BACK);
    s = q_snap(1, 0, 0);
    CK(q_bi11(&s, &r) == CORE_INV_PASS && r == CORE_IR_OK);
}
/* (vi) no leftover in the world, empty shortfall (ROLLED_BACK): PASS */
static void BI11_pos_no_leftover_empty_shortfall_pass(void)
{
    core_snapshot_t s;
    uint32_t r;
    th_init_mirror();
    th_validate_rollback();
    S(31000, e_cmp(4, CORE_K_CONTAIN, 1, 0, 0, 0, 0));
    q_step(32000, e_cmp(5, CORE_K_STOP_GRACEFUL, 1, 0, 0, 0, 0));
    CK(q_after.state == CORE_ROLLED_BACK && q_after.rb_route == CORE_RT_NOT_NEEDED);
    s = q_snap(1, 0, 0);
    CK(q_bi11(&s, &r) == CORE_INV_PASS && r == CORE_IR_OK);
}
/* (ii) a CONFIRMED item that the world contradicts: FAIL */
static void BI11_neg_confirmed_item_contradicted_fail(void)
{
    core_snapshot_t s;
    uint32_t r;
    q_attention_route_mismatch();
    s = q_snap(1, 0, 0); /* route mismatch was observed, but the world serves PREV */
    CK(q_bi11(&s, &r) == CORE_INV_FAIL && r == CORE_IR_ATTENTION_SHORTFALL_MISMATCH);
    s = q_snap(0, 1, 1); /* stop done was observed, but the candidate runs */
    CK(q_bi11(&s, &r) == CORE_INV_FAIL && r == CORE_IR_ATTENTION_SHORTFALL_MISMATCH);
    q_attention_route_timeout(); /* stop graceful_done is CONFIRMED: a running candidate contradicts it */
    s = q_snap(1, 0, 1);
    CK(q_bi11(&s, &r) == CORE_INV_FAIL && r == CORE_IR_ATTENTION_SHORTFALL_MISMATCH);
}
/* (iii) a real leftover absent from the shortfall and not flagged: FAIL */
static void BI11_neg_leftover_not_reported_fail(void)
{
    core_snapshot_t s;
    uint32_t r;
    q_attention_stop_error(); /* route not_needed: nothing reported about the route */
    s = q_snap(0, 1, 0);
    CK(q_bi11(&s, &r) == CORE_INV_FAIL && r == CORE_IR_ATTENTION_SHORTFALL_MISMATCH);
}
/* (iv) timeout and error items are UNCONFIRMED: PASS_WITH_UNKNOWN, with and without the leftover in the world */
static void BI11_pos_timeout_and_error_items_pass_with_unknown(void)
{
    core_snapshot_t s;
    uint32_t r;
    q_attention_route_timeout();
    s = q_snap(1, 0, 0); /* the restore took effect (unknown to the core) */
    CK(q_bi11(&s, &r) == CORE_INV_PASS_WITH_UNKNOWN && r == CORE_IR_UNCONFIRMED_ITEM);
    s = q_snap(0, 1, 0); /* the restore did not take effect */
    CK(q_bi11(&s, &r) == CORE_INV_PASS_WITH_UNKNOWN && r == CORE_IR_UNCONFIRMED_ITEM);
    q_attention_stop_error();
    s = q_snap(1, 0, 0); /* the candidate stopped anyway */
    CK(q_bi11(&s, &r) == CORE_INV_PASS_WITH_UNKNOWN && r == CORE_IR_UNCONFIRMED_ITEM);
    s = q_snap(1, 0, 1); /* the candidate still runs */
    CK(q_bi11(&s, &r) == CORE_INV_PASS_WITH_UNKNOWN && r == CORE_IR_UNCONFIRMED_ITEM);
}
/* (v) a late completion after the timeout DONE is discarded (§12.3) and changes nothing: still PASS_WITH_UNKNOWN */
static void BI11_pos_late_completion_keeps_pass_with_unknown(void)
{
    core_snapshot_t s;
    uint32_t r;
    q_attention_route_timeout();
    q_step(1260000, e_cmp(6, CORE_K_ROUTE_RESTORE, 1, CORE_BACKEND_PREV, 0, 0, 0));
    CK(q_after.state == CORE_ATTENTION && q_after.rb_route == CORE_RT_TIMEOUT);
    CK(last_has("name=late_completion"));
    s = q_snap(1, 0, 0);
    CK(q_bi11(&s, &r) == CORE_INV_PASS_WITH_UNKNOWN && r == CORE_IR_UNCONFIRMED_ITEM);
}
/* a CONFIRMED (mismatch) item matching the world is a plain PASS, not PASS_WITH_UNKNOWN */
static void BI11_neg_confirmed_mismatch_item_is_not_unknown(void)
{
    core_snapshot_t s;
    uint32_t r;
    q_attention_route_mismatch();
    s = q_snap(0, 1, 0);
    CK(q_bi11(&s, &r) != CORE_INV_PASS_WITH_UNKNOWN && r != CORE_IR_UNCONFIRMED_ITEM);
}
/* the summary counts PASS_WITH_UNKNOWN separately, never as pass */
static void BI11_pos_summary_counts_pass_with_unknown(void)
{
    core_snapshot_t s;
    core_inv_summary_t sum;
    q_attention_route_timeout();
    s = q_snap(1, 0, 0);
    memset(&sum, 0xA5, sizeof sum);
    core_invariants_all(&s, &sum);
    CK(sum.result[11] == CORE_INV_PASS_WITH_UNKNOWN && sum.reason[11] == CORE_IR_UNCONFIRMED_ITEM);
    CK(sum.pass_with_unknown == 1u && sum.fail == 0u);
    CK(sum.pass + sum.fail + sum.not_evaluable + sum.pass_with_unknown == 13u);
}
/* (vii) NOT_EVALUABLE reasons unchanged: readiness_only (BI-2, BI-8), specified later (BI-7), external (BI-9, 10, 12),
 * BI-11 without a world or without the state after */
static void BI11_neg_not_evaluable_reasons_unchanged(void)
{
    core_snapshot_t s;
    uint32_t r;
    init_mirror_p(CORE_POLICY_READINESS_ONLY);
    q_step(1000, e_tick());
    s = q_snap(1, 0, 0);
    CK(core_invariant(2, &s, &r) == CORE_INV_NOT_EVALUABLE && r == CORE_IR_POLICY_READINESS_ONLY);
    CK(core_invariant(8, &s, &r) == CORE_INV_NOT_EVALUABLE && r == CORE_IR_POLICY_READINESS_ONLY);
    CK(core_invariant(7, &s, &r) == CORE_INV_NOT_EVALUABLE && r == CORE_IR_NO_RECOVERY); /* C-11 */
    CK(core_invariant(9, &s, &r) == CORE_INV_NOT_EVALUABLE && r == CORE_IR_EXTERNAL);
    CK(core_invariant(10, &s, &r) == CORE_INV_NOT_EVALUABLE && r == CORE_IR_EXTERNAL);
    CK(core_invariant(12, &s, &r) == CORE_INV_NOT_EVALUABLE && r == CORE_IR_EXTERNAL);
    q_attention_route_timeout();
    s = q_snap(1, 0, 0);
    s.world = NULL;
    CK(q_bi11(&s, &r) == CORE_INV_NOT_EVALUABLE && r == CORE_IR_NO_WORLD);
    s = q_snap(1, 0, 0);
    s.after = NULL;
    CK(q_bi11(&s, &r) == CORE_INV_NOT_EVALUABLE && r == CORE_IR_NO_STEP);
}
/* PASS_WITH_UNKNOWN is never "verified" and never counted as a pass */
static void BI11_neg_pass_with_unknown_is_never_verified(void)
{
    core_snapshot_t s;
    core_inv_summary_t a, b;
    q_attention_route_timeout();
    s = q_snap(1, 0, 0);
    core_invariants_all(&s, &a);
    q_attention_route_mismatch();
    s = q_snap(0, 1, 0);
    core_invariants_all(&s, &b);
    CK(a.verified == 0u && a.pass_with_unknown == 1u);
    CK(b.pass_with_unknown == 0u && b.result[11] == CORE_INV_PASS);
    CK(a.pass + 1u == b.pass); /* the same invariants pass, except BI-11, which is not counted as a pass in a */
}

/* ---------------------------------------------------------------- step C decisions (project lead 2026-12-06):
 * Q-50 (DR-C2 option c), Q-51 … Q-54 (DR-C3 option a); docs/SPEC_QUESTIONS.md. Each pins the decided reading. */

/* Q-51: the CHECK event's mode is a mode sample under §9.3's rules, without an ignored-event NOTE: a carried mode
 * that a MODE event could not apply (future ts, invalid mode, not newer) is not applied and the check is decided on
 * the current mode (drive-only manifest: the carried PARKED would hold, the current DRIVE passes). */
static void q51_check(uint32_t mode, uint32_t seq, int64_t ts)
{
    core_manifest_t m = th_m_drive_only();
    th_init_mirror();
    th_to_check(&m);
    S(1200, e_mode(CORE_MODE_DRIVE, 5, 1200));
    S(2000, e_check(1, 1, 1, mode, seq, ts));
    CK_LAST("ST * CHECK IMPORT\n"
            "AC * 0 J rec=2 tx=7 type=DECISION name=check_passed mode=2 seq=5\n"
            "AC * 1 J rec=3 tx=7 type=INTENT name=import aid=1\n");
    CK(T->st.mode == CORE_MODE_DRIVE && T->st.mode_seq == 5 && T->st.mode_ts_us == 1200);
    CK(T->st.ignored_events == 0);
}
static void Q51_pos_check_mode_not_applicable_not_applied_no_note(void)
{
    q51_check(CORE_MODE_PARKED, 6, 2500); /* future ts */
    q51_check(3, 6, 1500);                /* invalid mode */
    q51_check(CORE_MODE_PARKED, 5, 1500); /* not newer (same seq) */
    q51_check(CORE_MODE_PARKED, 4, 1500); /* older seq */
}
static void Q51_neg_check_mode_newer_valid_applied(void)
{
    core_manifest_t m = th_m_drive_only();
    th_init_mirror();
    th_to_check(&m);
    S(1200, e_mode(CORE_MODE_DRIVE, 5, 1200));
    S(2000, e_check(1, 1, 1, CORE_MODE_PARKED, 6, 1500));
    CK_LAST("AC * 0 J rec=2 tx=7 type=HOLD name=precondition what=- fn=- reason=mode_not_allowed\n");
    CK(T->st.mode == CORE_MODE_PARKED && T->st.mode_seq == 6 && T->st.mode_ts_us == 1500);
}

/* Q-52: T-32 needs "T-30 not met (with hold_since as T-28 would set it on this tick)": with hold_down_s = 0 the tick
 * that restores the mode and makes P all PASS promotes, T-27 hold_cleared first, then precondition_restored. */
static void q52_to_prehold_with_unknown_hold(core_manifest_t *m)
{
    *m = th_m_drive_only();
    m->hold_down_s = 0;
    th_init_mirror();
    th_to_validate(m);
    S(20000, e_mode(CORE_MODE_PARKED, 6, 20000));
    th_all_pass(20000);
    S(20000, e_tick()); /* T-31: the promote boundary with the mode not allowed */
    CK_LAST("AC * 0 J rec=9 tx=7 type=HOLD name=precondition_changed what=- fn=- reason=mode_not_allowed\n");
    S(30000, e_smp(CORE_SIG_ALIVE, 0, 30000, CORE_SIG_UNAVAILABLE, 0, 0));
    S(30000, e_tick());
    CK_LAST("AC * 0 J rec=10 tx=7 type=HOLD name=unknown what=candidate_alive fn=- reason=unavailable\n");
    CK(T->st.state == CORE_VALIDATE && T->st.pre_hold == 1 && T->st.hold_set == 0);
}
static void Q52_pos_hold_down_zero_promotes_hold_cleared_first(void)
{
    core_manifest_t m;
    q52_to_prehold_with_unknown_hold(&m);
    S(40000, e_mode(CORE_MODE_DRIVE, 7, 40000));
    th_all_pass(40000);
    S(40000, e_tick());
    CK_LAST("ST * VALIDATE PROMOTE\n"
            "AC * 0 J rec=11 tx=7 type=NOTE name=hold_cleared ref=0\n"
            "AC * 1 J rec=12 tx=7 type=NOTE name=precondition_restored ref=0\n"
            "AC * 2 J rec=13 tx=7 type=DECISION name=promote hold_us=0 f0=0/0/20\n"
            "AC * 3 J rec=14 tx=7 type=INTENT name=route_switch aid=4\n");
}
static void Q52_neg_hold_down_nonzero_t32_restores_without_promote(void)
{
    core_manifest_t m;
    q52_to_prehold_with_unknown_hold(&m);
    T->st.man.hold_down_s = 1; /* same state, hold_down 1 s: T-30 not met even with hold_since = now */
    S(40000, e_mode(CORE_MODE_DRIVE, 7, 40000));
    th_all_pass(40000);
    S(40000, e_tick());
    CK_LAST("AC * 0 J rec=11 tx=7 type=NOTE name=precondition_restored ref=0\n"
            "AC * 1 J rec=12 tx=7 type=NOTE name=hold_cleared ref=0\n");
    CK(T->st.state == CORE_VALIDATE && T->st.pre_hold == 0 && T->st.hold_set == 1);
}

/* Q-53: route_confirmed UNAVAILABLE stays UNKNOWN unavailable in PROMOTE EFFECT_WAIT (value before phase) */
static void Q53_pos_route_unavailable_in_effect_wait_reason_unavailable(void)
{
    core_manifest_t m = th_m1();
    uint32_t r = 0;
    th_init_mirror();
    th_to_switch(&m);
    S(1021500, e_smp(CORE_SIG_ROUTE, 0, 1021500, CORE_SIG_UNAVAILABLE, 0, 0));
    CK(core_signal_status(&T->st, CORE_SIG_ROUTE, 0, 1021500, &r) == CORE_UNKNOWN);
    CK(r == CORE_R_UNAVAILABLE);
}
static void Q53_neg_route_observed_in_effect_wait_in_transition(void)
{
    core_manifest_t m = th_m1();
    uint32_t r = 0;
    th_init_mirror();
    th_to_switch(&m);
    S(1021500, e_smp(CORE_SIG_ROUTE, 0, 1021500, CORE_OBSERVED, CORE_BACKEND_CAND, 0));
    CK(core_signal_status(&T->st, CORE_SIG_ROUTE, 0, 1021500, &r) == CORE_UNKNOWN);
    CK(r == CORE_R_ROUTE_IN_TRANSITION);
}

/* Q-54: T-63 map, the terminal case first: a CUNAV in a terminal state is unexpected_event even when repeated */
static void Q54_pos_repeated_cunav_after_terminal_unexpected(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_check(&m);
    S(1500, e_cunav());
    CK_LAST("AC * 0 J rec=2 tx=7 type=NOTE name=containment_unavailable ref=0\n");
    S(2000, e_check(0, 1, 1, CORE_MODE_DRIVE, 5, 1500));
    CK(T->st.state == CORE_REJECTED);
    S(3000, e_cunav());
    CK_LAST("AC * 0 J rec=4 tx=7 type=NOTE name=unexpected_event ref=0\n");
    CK(!th_note(CORE_N_DUPLICATE_EVENT));
}
static void Q54_neg_repeated_cunav_before_terminal_duplicate(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_check(&m);
    S(1500, e_cunav());
    S(1600, e_cunav());
    CK_LAST("AC * 0 J rec=3 tx=7 type=NOTE name=duplicate_event ref=0\n");
    CK(T->st.state == CORE_CHECK);
}

/* Q-50: ROLLBACK restarts the existing previous container object; it never removes or re-creates it. The core's
 * rollback emits only contain, route_restore and the candidate stops: never import/stage/start/remove_previous. */
static int q50_prev_ops(void) /* INTENT or EFF that removes or (re-)creates a container in the last step's output */
{
    int n = 0;
    uint32_t i;
    for (i = 0; i < T->out.n_act; i++) {
        const core_action_t *a = &T->out.act[i];
        uint32_t k = a->cls == CORE_ACT_EFF ? a->eff.kind
                   : (a->cls == CORE_ACT_J && a->j.type == CORE_J_INTENT) ? a->j.kind : CORE_K_COUNT;
        if (k == CORE_K_IMPORT || k == CORE_K_STAGE || k == CORE_K_START || k == CORE_K_REMOVE_PREVIOUS)
            n++;
    }
    return n;
}
static void Q50_pos_rollback_never_removes_or_recreates_prev(void)
{
    int n = 0;
    th_init_mirror();
    th_watch_rollback();
    n += q50_prev_ops();
    CK(th_eff(CORE_K_ROUTE_RESTORE) != NULL);
    S(1150000, e_jd(12)); n += q50_prev_ops();
    S(1151000, e_cmp(5, CORE_K_CONTAIN, 1, 0, 0, 0, 0)); n += q50_prev_ops();
    S(1152000, e_cmp(6, CORE_K_ROUTE_RESTORE, 1, CORE_BACKEND_PREV, 0, 0, 0)); n += q50_prev_ops();
    S(1153000, e_cmp(7, CORE_K_STOP_GRACEFUL, 1, 0, 0, 0, 0)); n += q50_prev_ops();
    CK(T->st.state == CORE_ROLLED_BACK);
    S(1160000, e_jd(T->st.next_rec - 1)); n += q50_prev_ops();
    S(2160000, e_tick()); n += q50_prev_ops();
    CK(n == 0);
    th_init_mirror();
    th_validate_rollback();
    n += q50_prev_ops();
    S(31000, e_cmp(4, CORE_K_CONTAIN, 1, 0, 0, 0, 0)); n += q50_prev_ops();
    S(32000, e_cmp(5, CORE_K_STOP_GRACEFUL, 1, 0, 0, 0, 0)); n += q50_prev_ops();
    CK(T->st.state == CORE_ROLLED_BACK);
    S(40000, e_tick()); n += q50_prev_ops();
    CK(n == 0);
}
static void Q50_neg_commit_path_removes_prev(void) /* the detector sees remove_previous where the SPEC emits it */
{
    core_manifest_t m = th_m1();
    int n = 0;
    th_init_mirror();
    th_to_watch(&m);
    th_feed(1120000, 1120000);
    S(1120000, e_tick());
    th_feed(1220000, 2120000);
    S(2120000, e_tick()); n += q50_prev_ops(); /* INTENT remove_previous */
    CK(T->st.state == CORE_COMMITTED);
    S(2121000, e_jd(13)); n += q50_prev_ops(); /* EFF remove_previous */
    CK(n == 2);
}

static const th_case_t cases[] = {
    {"T36_pos_invalid_mode_changed_seq_rolls_back", T36_pos_invalid_mode_changed_seq_rolls_back},
    {"T36_neg_invalid_mode_same_seq_confirms", T36_neg_invalid_mode_same_seq_confirms},
    {"T67_pos_unknown_event_type_noted", T67_pos_unknown_event_type_noted},
    {"T67_neg_known_event_types_not_unexpected", T67_neg_known_event_types_not_unexpected},
    {"T68_pos_null_arguments_e_arg", T68_pos_null_arguments_e_arg},
    {"T68_pos_more_public_null_and_invalid_paths", T68_pos_more_public_null_and_invalid_paths},
    {"T68_neg_in_range_signal_and_buffers_written", T68_neg_in_range_signal_and_buffers_written},
    {"T68_neg_valid_arguments_ok", T68_neg_valid_arguments_ok},
    {"T69_pos_validate_mode_timeout_rolls_back", T69_pos_validate_mode_timeout_rolls_back},
    {"T69_neg_one_us_before_mode_timeout", T69_neg_one_us_before_mode_timeout},
    {"T70_pos_watch_mode_timeout_rolls_back", T70_pos_watch_mode_timeout_rolls_back},
    {"T70_neg_unrestricted_watch_no_mode_timeout", T70_neg_unrestricted_watch_no_mode_timeout},
    {"T71_pos_validate_stale_mode_holds_unknown", T71_pos_validate_stale_mode_holds_unknown},
    {"T71_neg_mode_one_us_before_stale_no_hold", T71_neg_mode_one_us_before_stale_no_hold},
    {"T71_pos_member_unknown_when_mode_unknown", T71_pos_member_unknown_when_mode_unknown},
    {"T72_pos_watch_stale_mode_blocks_commit", T72_pos_watch_stale_mode_blocks_commit},
    {"T72_neg_watch_fresh_mode_commits", T72_neg_watch_fresh_mode_commits},
    {"T73_pos_check_stale_mode_holds_unavailable", T73_pos_check_stale_mode_holds_unavailable},
    {"T73_pos_start_stale_mode_holds", T73_pos_start_stale_mode_holds},
    {"T73_pos_promote_stale_mode_holds", T73_pos_promote_stale_mode_holds},
    {"T73_neg_check_fresh_mode_passes", T73_neg_check_fresh_mode_passes},
    {"T74_pos_unrestricted_stale_mode_ignored", T74_pos_unrestricted_stale_mode_ignored},
    {"T74_neg_restricted_stale_mode_holds", T74_neg_restricted_stale_mode_holds},
    {"T75_pos_bad_policy_or_mode_age_refused", T75_pos_bad_policy_or_mode_age_refused},
    {"T75_neg_valid_policy_values_accepted", T75_neg_valid_policy_values_accepted},
    {"T76_pos_mode_age_not_below_timeouts_invalid", T76_pos_mode_age_not_below_timeouts_invalid},
    {"T76_neg_unrestricted_any_mode_age_valid", T76_neg_unrestricted_any_mode_age_valid},
    {"T77_pos_readiness_only_promotes_despite_fn_fail", T77_pos_readiness_only_promotes_despite_fn_fail},
    {"T77_neg_full_same_inputs_rolls_back", T77_neg_full_same_inputs_rolls_back},
    {"T78_pos_readiness_only_commits_despite_fn_unknown", T78_pos_readiness_only_commits_despite_fn_unknown},
    {"T78_neg_full_same_inputs_rolls_back", T78_neg_full_same_inputs_rolls_back},
    {"T79_pos_readiness_only_alive_fail_rolls_back", T79_pos_readiness_only_alive_fail_rolls_back},
    {"T79_pos_readiness_only_crash_rolls_back", T79_pos_readiness_only_crash_rolls_back},
    {"T79_pos_readiness_only_readiness_timeout", T79_pos_readiness_only_readiness_timeout},
    {"T79_pos_readiness_only_journal_failed", T79_pos_readiness_only_journal_failed},
    {"T79_pos_readiness_only_mode_precondition", T79_pos_readiness_only_mode_precondition},
    {"T79_neg_readiness_only_alive_pass_no_rollback", T79_neg_readiness_only_alive_pass_no_rollback},
    {"T80_pos_init_line_names_readiness_only", T80_pos_init_line_names_readiness_only},
    {"T80_neg_full_init_line_unchanged", T80_neg_full_init_line_unchanged},
    {"inv_ro_bi2_bi8_not_evaluable", inv_ro_bi2_bi8_not_evaluable},
    {"inv_full_bi2_bi8_evaluated", inv_full_bi2_bi8_evaluated},
    {"T17_pos_epoch_alive_not_running_in_start_then_healthy", T17_pos_epoch_alive_not_running_in_start_then_healthy},
    {"T17_pos_epoch_ready_not_ready_in_start_then_healthy", T17_pos_epoch_ready_not_ready_in_start_then_healthy},
    {"T17_pos_epoch_priority_unavailable_in_start_then_healthy", T17_pos_epoch_priority_unavailable_in_start_then_healthy},
    {"T17_pos_epoch_readiness_only_alive_not_running_in_start_then_healthy", T17_pos_epoch_readiness_only_alive_not_running_in_start_then_healthy},
    {"T17_neg_epoch_dead_at_entry_fail_counts", T17_neg_epoch_dead_at_entry_fail_counts},
    {"T17_neg_epoch_readiness_only_dead_at_entry_fail_counts", T17_neg_epoch_readiness_only_dead_at_entry_fail_counts},
    {"T17_pos_epoch_alive_never_published_unknown_then_timeout", T17_pos_epoch_alive_never_published_unknown_then_timeout},
    {"T17_pos_epoch_priority_never_published_unknown_then_timeout", T17_pos_epoch_priority_never_published_unknown_then_timeout},
    {"T17_pos_epoch_ready_never_published_unknown_then_timeout", T17_pos_epoch_ready_never_published_unknown_then_timeout},
    {"T17_neg_epoch_crash_in_start_still_candidate_crash", T17_neg_epoch_crash_in_start_still_candidate_crash},
    {"T17_neg_epoch_protected_evidence_not_restarted", T17_neg_epoch_protected_evidence_not_restarted},
    {"T81_pos_pre_epoch_sample_delivered_after_entry_ignored", T81_pos_pre_epoch_sample_delivered_after_entry_ignored},
    {"T81_pos_pre_epoch_sample_each_candidate_signal_ignored", T81_pos_pre_epoch_sample_each_candidate_signal_ignored},
    {"T81_neg_sample_at_t_sub_counts", T81_neg_sample_at_t_sub_counts},
    {"T81_neg_post_epoch_unavailable_counts", T81_neg_post_epoch_unavailable_counts},
    {"BI11_pos_confirmed_complete_shortfall_pass", BI11_pos_confirmed_complete_shortfall_pass},
    {"BI11_pos_no_leftover_empty_shortfall_pass", BI11_pos_no_leftover_empty_shortfall_pass},
    {"BI11_neg_confirmed_item_contradicted_fail", BI11_neg_confirmed_item_contradicted_fail},
    {"BI11_neg_leftover_not_reported_fail", BI11_neg_leftover_not_reported_fail},
    {"BI11_pos_timeout_and_error_items_pass_with_unknown", BI11_pos_timeout_and_error_items_pass_with_unknown},
    {"BI11_pos_late_completion_keeps_pass_with_unknown", BI11_pos_late_completion_keeps_pass_with_unknown},
    {"BI11_neg_confirmed_mismatch_item_is_not_unknown", BI11_neg_confirmed_mismatch_item_is_not_unknown},
    {"BI11_pos_summary_counts_pass_with_unknown", BI11_pos_summary_counts_pass_with_unknown},
    {"BI11_neg_not_evaluable_reasons_unchanged", BI11_neg_not_evaluable_reasons_unchanged},
    {"BI11_neg_pass_with_unknown_is_never_verified", BI11_neg_pass_with_unknown_is_never_verified},
    {"Q51_pos_check_mode_not_applicable_not_applied_no_note", Q51_pos_check_mode_not_applicable_not_applied_no_note},
    {"Q51_neg_check_mode_newer_valid_applied", Q51_neg_check_mode_newer_valid_applied},
    {"Q52_pos_hold_down_zero_promotes_hold_cleared_first", Q52_pos_hold_down_zero_promotes_hold_cleared_first},
    {"Q52_neg_hold_down_nonzero_t32_restores_without_promote", Q52_neg_hold_down_nonzero_t32_restores_without_promote},
    {"Q53_pos_route_unavailable_in_effect_wait_reason_unavailable", Q53_pos_route_unavailable_in_effect_wait_reason_unavailable},
    {"Q53_neg_route_observed_in_effect_wait_in_transition", Q53_neg_route_observed_in_effect_wait_in_transition},
    {"Q54_pos_repeated_cunav_after_terminal_unexpected", Q54_pos_repeated_cunav_after_terminal_unexpected},
    {"Q54_neg_repeated_cunav_before_terminal_duplicate", Q54_neg_repeated_cunav_before_terminal_duplicate},
    {"Q50_pos_rollback_never_removes_or_recreates_prev", Q50_pos_rollback_never_removes_or_recreates_prev},
    {"Q50_neg_commit_path_removes_prev", Q50_neg_commit_path_removes_prev},
};

int main(void) { return th_run("test_core_b2", cases, sizeof cases / sizeof cases[0]); }
