/* core/tests/test_core_rows_b.c: positive and negative tests for transition rows T-34 … T-66 of docs/SPEC.md §6
 * (part A: test_core_rows_a.c). Configuration and schedule of SPEC §14.2 unless stated; "*" = step number. */
#include "th.h"

static void to_committed(void) /* Example 1 to step 53: COMMITTED at 2120000 (commit rec 12, remove INTENT rec 13, aid 5) */
{
    core_manifest_t m = th_m1();
    th_to_watch(&m);
    th_feed(1120000, 1120000);
    S(1120000, e_tick());
    th_feed(1220000, 2120000);
    S(2120000, e_tick());
    CK(T->st.state == CORE_COMMITTED);
}
static void to_rejected(void) /* REJECTED at 2000 (target mismatch, terminal rec 2) */
{
    core_manifest_t m = th_m1();
    th_to_check(&m);
    S(2000, e_check(0, 1, 1, CORE_MODE_DRIVE, 5, 1500));
    CK(T->st.state == CORE_REJECTED && T->st.term_rec == 2);
}

/* T-34 … T-40: PROMOTE */
static void T34_pos_switch_confirmed_done(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_switch(&m);
    S(1022000, e_cmp(4, CORE_K_ROUTE_SWITCH, 1, CORE_BACKEND_CAND, 0, CORE_MODE_DRIVE, 5));
    CK_LAST("AC * 0 J rec=11 tx=7 type=DONE name=route_switch aid=4 result=ok cause=-\n");
    CK(T->st.phase == CORE_PH_DONE_WAIT && T->st.switch_done == 1);
}
static void T34_neg_backend_not_candidate_not_ok(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_switch(&m);
    S(1022000, e_cmp(4, CORE_K_ROUTE_SWITCH, 1, CORE_BACKEND_PREV, 0, CORE_MODE_DRIVE, 5));
    CK(th_j(CORE_J_DONE, CORE_K_ROUTE_SWITCH) != NULL && th_j(CORE_J_DONE, CORE_K_ROUTE_SWITCH)->j.result == CORE_RES_FAILED);
    CK(T->st.state == CORE_ROLLBACK);
}
static void T35_pos_done_durable_enters_watch_and_reports(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_watch(&m);
    CK_LAST("ST * PROMOTE WATCH\n"
            "AC * 0 REPORT tx=7 what=promotion_successful rec=11\n");
    CK(T->st.t_watch_us == 1023000 && T->st.cpass_set == 0);
}
static void T35_neg_done_not_durable_no_report(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_switch(&m);
    S(1022000, e_cmp(4, CORE_K_ROUTE_SWITCH, 1, CORE_BACKEND_CAND, 0, CORE_MODE_DRIVE, 5));
    S(1023000, e_jd(10));
    CK_LAST("AC * 0 J rec=12 tx=7 type=NOTE name=duplicate_durable ref=10\n");
    CK(T->st.state == CORE_PROMOTE && th_rep(CORE_REP_PROMOTION_SUCCESSFUL) == NULL);
}
static void T36_pos_mode_changed_at_switch_rolls_back(void)
{
    core_manifest_t m = th_m_drive_only();
    th_init_mirror();
    th_to_switch(&m);
    S(1022000, e_cmp(4, CORE_K_ROUTE_SWITCH, 1, CORE_BACKEND_CAND, 0, CORE_MODE_PARKED, 6));
    CK_LAST("ST * PROMOTE ROLLBACK\n"
            "AC * 0 J rec=11 tx=7 type=DONE name=route_switch aid=4 result=ok cause=-\n"
            "AC * 1 J rec=12 tx=7 type=DECISION name=rollback reason=mode_changed_at_switch what=- fn=- m1=1 m2=6 m3=0 contain=pending route=pending stop=pending\n"
            "AC * 2 EFF kind=contain tx=7 aid=5 deadline=1072000 arg=0\n"
            "AC * 3 EFF kind=route_restore tx=7 aid=6 deadline=1122000 arg=0\n"
            "AC * 4 EFF kind=stop_graceful tx=7 aid=7 deadline=1222000 arg=0\n");
}
static void T36_neg_sequence_changed_mode_allowed_confirms(void)
{
    core_manifest_t m = th_m_drive_only();
    th_init_mirror();
    th_to_switch(&m);
    S(1022000, e_cmp(4, CORE_K_ROUTE_SWITCH, 1, CORE_BACKEND_CAND, 0, CORE_MODE_DRIVE, 6));
    CK_LAST("AC * 0 J rec=11 tx=7 type=DONE name=route_switch aid=4 result=ok cause=-\n");
    CK(T->st.state == CORE_PROMOTE && T->st.mode_seq == 6);
}
static void T37_pos_switch_failed_holds_then_rolls_back(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_switch(&m);
    S(1022000, e_cmp(4, CORE_K_ROUTE_SWITCH, 2, 0, 0, 0, 0));
    CK_LAST("ST * PROMOTE ROLLBACK\n"
            "AC * 0 J rec=11 tx=7 type=DONE name=route_switch aid=4 result=failed cause=error\n"
            "AC * 1 J rec=12 tx=7 type=HOLD name=route_switch_failed what=- fn=- reason=error\n"
            "AC * 2 J rec=13 tx=7 type=DECISION name=rollback reason=route_switch_failed what=route_switch fn=- m1=4 m2=0 m3=0 contain=pending route=pending stop=pending\n"
            "AC * 3 EFF kind=contain tx=7 aid=5 deadline=1072000 arg=0\n"
            "AC * 4 EFF kind=route_restore tx=7 aid=6 deadline=1122000 arg=0\n"
            "AC * 5 EFF kind=stop_graceful tx=7 aid=7 deadline=1222000 arg=0\n");
    th_init_mirror();
    th_to_switch(&m);
    S(1022000, e_cmp(4, CORE_K_ROUTE_SWITCH, 1, CORE_BACKEND_PREV, 0, CORE_MODE_DRIVE, 5));
    CK(strstr(T->last, "type=DONE name=route_switch aid=4 result=failed cause=mismatch\n") != NULL);
    CK(strstr(T->last, "type=HOLD name=route_switch_failed what=- fn=- reason=mismatch\n") != NULL);
}
static void T37_neg_switch_ok_no_hold(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_switch(&m);
    S(1022000, e_cmp(4, CORE_K_ROUTE_SWITCH, 1, CORE_BACKEND_CAND, 0, CORE_MODE_DRIVE, 5));
    CK(th_j(CORE_J_HOLD, CORE_H_ROUTE_SWITCH_FAILED) == NULL);
}
static void T38_pos_switch_deadline_rolls_back(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_switch(&m);
    S(1121000, e_tick());
    CK_LAST("ST * PROMOTE ROLLBACK\n"
            "AC * 0 J rec=11 tx=7 type=DONE name=route_switch aid=4 result=timeout cause=timeout\n"
            "AC * 1 J rec=12 tx=7 type=HOLD name=route_switch_failed what=- fn=- reason=timeout\n"
            "AC * 2 J rec=13 tx=7 type=DECISION name=rollback reason=action_timeout what=route_switch fn=- m1=4 m2=0 m3=0 contain=pending route=pending stop=pending\n"
            "AC * 3 EFF kind=contain tx=7 aid=5 deadline=1171000 arg=0\n"
            "AC * 4 EFF kind=route_restore tx=7 aid=6 deadline=1221000 arg=0\n"
            "AC * 5 EFF kind=stop_graceful tx=7 aid=7 deadline=1321000 arg=0\n");
}
static void T38_neg_one_us_before_switch_deadline(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_switch(&m);
    S(1120999, e_tick());
    CK_LAST("");
}
static void T39_pos_validate_cause_in_promote_rolls_back(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_promote(&m);
    S(1020500, e_smp(CORE_SIG_ALIVE, 0, 1020500, CORE_NOT_RUNNING, 0, 0));
    S(1020500, e_tick());
    CK_LAST("ST * PROMOTE ROLLBACK\n"
            "AC * 0 J rec=11 tx=7 type=DECISION name=rollback reason=evidence_fail what=candidate_alive fn=- m1=2 m2=0 m3=0 contain=pending route=not_needed stop=pending\n"
            "AC * 1 EFF kind=contain tx=7 aid=5 deadline=1070500 arg=0\n"
            "AC * 2 EFF kind=stop_graceful tx=7 aid=6 deadline=1220500 arg=0\n");
    S(1021000, e_jd(10)); /* the abandoned switch INTENT becomes durable: no switch */
    CK(th_eff(CORE_K_ROUTE_SWITCH) == NULL);
}
static void T39_neg_all_pass_in_promote_no_rollback(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_promote(&m);
    S(1020500, e_tick());
    CK_LAST("");
    CK(T->st.state == CORE_PROMOTE);
}
static void T40_pos_mode_left_after_switch_rolls_back(void)
{
    core_manifest_t m = th_m_drive_only();
    th_init_mirror();
    th_to_switch(&m);
    S(1022000, e_cmp(4, CORE_K_ROUTE_SWITCH, 1, CORE_BACKEND_CAND, 0, CORE_MODE_DRIVE, 5));
    S(1022500, e_mode(CORE_MODE_PARKED, 6, 1022500));
    S(1022500, e_tick());
    CK_LAST("ST * PROMOTE ROLLBACK\n"
            "AC * 0 J rec=12 tx=7 type=DECISION name=rollback reason=mode_left_allowed what=- fn=- m1=1 m2=6 m3=0 contain=pending route=pending stop=pending\n"
            "AC * 1 EFF kind=contain tx=7 aid=5 deadline=1072500 arg=0\n"
            "AC * 2 EFF kind=route_restore tx=7 aid=6 deadline=1122500 arg=0\n"
            "AC * 3 EFF kind=stop_graceful tx=7 aid=7 deadline=1222500 arg=0\n");
}
static void T40_neg_effect_wait_no_mode_rollback(void)
{
    core_manifest_t m = th_m_drive_only();
    th_init_mirror();
    th_to_switch(&m);
    S(1021500, e_mode(CORE_MODE_PARKED, 6, 1021500));
    S(1021500, e_tick());
    CK_LAST("");
    CK(T->st.state == CORE_PROMOTE);
}

/* T-41 … T-46: WATCH */
static void T41_pos_watch_fail_rolls_back(void)
{
    th_init_mirror();
    th_watch_rollback();
    CK_LAST("ST * WATCH ROLLBACK\n"
            "AC * 0 J rec=12 tx=7 type=DECISION name=rollback reason=evidence_fail what=candidate_alive fn=- m1=2 m2=0 m3=0 contain=pending route=pending stop=pending\n"
            "AC * 1 EFF kind=contain tx=7 aid=5 deadline=1200000 arg=0\n"
            "AC * 2 EFF kind=route_restore tx=7 aid=6 deadline=1250000 arg=0\n"
            "AC * 3 EFF kind=stop_graceful tx=7 aid=7 deadline=1350000 arg=0\n");
}
static void T41_neg_offcpu_fail_in_watch_notes_only(void)
{
    core_manifest_t m = th_m1();
    th_init_both();
    th_to_watch(&m);
    S(1150000, e_smp(CORE_SIG_FN, 0, 1150000, 20, 3, 0));
    S(1150000, e_tick());
    CK_LAST("AC * 0 J rec=12 tx=7 type=NOTE name=offcpu_not_pass ref=0\n");
    CK(T->st.state == CORE_WATCH);
}
static void T42_pos_watch_colocated_reaction_rolls_back(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_watch(&m);
    S(1520000, e_tick());
    CK_LAST("ST * WATCH ROLLBACK\n"
            "AC * 0 J rec=12 tx=7 type=DECISION name=rollback reason=protected_evidence_unknown what=fn fn=0 m1=500000 m2=500000 m3=0 contain=pending route=pending stop=pending\n"
            "AC * 1 EFF kind=contain tx=7 aid=5 deadline=1570000 arg=0\n"
            "AC * 2 EFF kind=route_restore tx=7 aid=6 deadline=1620000 arg=0\n"
            "AC * 3 EFF kind=stop_graceful tx=7 aid=7 deadline=1720000 arg=0\n");
}
static void T42_neg_one_us_before_watch_reaction(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_watch(&m);
    S(1519999, e_tick());
    CK_LAST("");
    CK(T->st.state == CORE_WATCH);
}
static void T43_pos_watch_mode_left_rolls_back(void)
{
    core_manifest_t m = th_m_drive_only();
    th_init_mirror();
    th_to_watch(&m);
    S(1100000, e_mode(CORE_MODE_PARKED, 6, 1100000));
    S(1100000, e_tick());
    CK_LAST("ST * WATCH ROLLBACK\n"
            "AC * 0 J rec=12 tx=7 type=DECISION name=rollback reason=mode_left_allowed what=- fn=- m1=1 m2=6 m3=0 contain=pending route=pending stop=pending\n"
            "AC * 1 EFF kind=contain tx=7 aid=5 deadline=1150000 arg=0\n"
            "AC * 2 EFF kind=route_restore tx=7 aid=6 deadline=1200000 arg=0\n"
            "AC * 3 EFF kind=stop_graceful tx=7 aid=7 deadline=1300000 arg=0\n");
}
static void T43_neg_watch_mode_still_allowed(void)
{
    core_manifest_t m = th_m_drive_only();
    th_init_mirror();
    th_to_watch(&m);
    S(1100000, e_mode(CORE_MODE_DRIVE, 6, 1100000));
    S(1100000, e_tick());
    CK_LAST("");
    CK(T->st.state == CORE_WATCH);
}
static void fns_only(int64_t t0, int64_t t1)
{
    int64_t t;
    for (t = t0; t <= t1; t += 100000)
        S(t, e_smp(CORE_SIG_FN, 0, t, 20, 0, 0));
}
static void T44_pos_watch_evidence_timeout_rolls_back(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_watch(&m);
    fns_only(1120000, 5620000);
    S(5620000, e_tick());
    CK_LAST("ST * WATCH ROLLBACK\n"
            "AC * 0 J rec=12 tx=7 type=DECISION name=rollback reason=watch_evidence_unavailable what=candidate_ready fn=- m1=5000000 m2=5000000 m3=0 contain=pending route=pending stop=pending\n"
            "AC * 1 EFF kind=contain tx=7 aid=5 deadline=5670000 arg=0\n"
            "AC * 2 EFF kind=route_restore tx=7 aid=6 deadline=5720000 arg=0\n"
            "AC * 3 EFF kind=stop_graceful tx=7 aid=7 deadline=5820000 arg=0\n");
}
static void T44_neg_one_us_before_watch_evidence_timeout(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_watch(&m);
    fns_only(1120000, 5520000);
    S(5619999, e_tick());
    CK_LAST("");
}
static void T45_pos_offcpu_not_pass_note(void)
{
    core_manifest_t m = th_m1();
    th_init_both();
    th_to_watch(&m);
    S(1200000, e_smp(CORE_SIG_FN, 1, 1200000, 20, 0, 0));
    S(1200000, e_tick());
    CK_LAST("AC * 0 J rec=12 tx=7 type=NOTE name=offcpu_not_pass ref=0\n");
    CK(T->st.offcpu_mask == 1u && T->st.offcpu_noted_mask == 1u);
}
static void T45_neg_noted_once_until_pass_again(void)
{
    core_manifest_t m = th_m1();
    th_init_both();
    th_to_watch(&m);
    S(1200000, e_smp(CORE_SIG_FN, 1, 1200000, 20, 0, 0));
    S(1200000, e_tick());
    S(1205000, e_tick());
    CK_LAST("");
    S(1210000, e_smp(CORE_SIG_FN, 0, 1210000, 20, 0, 0)); /* PASS again: the noted bit clears at the next tick */
    S(1210000, e_tick());
    CK(T->st.offcpu_noted_mask == 0u && T->st.offcpu_mask == 1u);
}
static void T46_pos_window_elapsed_commits(void)
{
    th_init_mirror();
    to_committed();
    CK_LAST("ST * WATCH COMMITTED\n"
            "AC * 0 J rec=12 tx=7 type=DECISION name=commit pass_us=1000000 offcpu=0 ignored=0 suppressed=0\n"
            "AC * 1 J rec=13 tx=7 type=INTENT name=remove_previous aid=5\n");
}
static void T46_neg_one_us_short_of_window(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_watch(&m);
    th_feed(1120000, 1120000);
    S(1120000, e_tick());
    th_feed(1220000, 2020000);
    S(2119999, e_smp(CORE_SIG_FN, 0, 2119999, 20, 0, 0));
    S(2119999, e_tick());
    CK_LAST("");
    CK(T->st.state == CORE_WATCH);
}

/* T-47, T-48: COMMITTED */
static void T47_pos_remove_after_intent_durable(void)
{
    th_init_mirror();
    to_committed();
    S(2121000, e_jd(13));
    CK_LAST("AC * 0 EFF kind=remove_previous tx=7 aid=5 deadline=7121000 arg=0\n"
            "AC * 1 REPORT tx=7 what=committed rec=12\n");
}
static void T47_neg_commit_durable_intent_not(void)
{
    th_init_mirror();
    to_committed();
    S(2121000, e_jd(12));
    CK_LAST("AC * 0 REPORT tx=7 what=committed rec=12\n");
    CK(th_eff(CORE_K_REMOVE_PREVIOUS) == NULL);
}
static void T48_pos_remove_failure_noted(void)
{
    th_init_mirror();
    to_committed();
    S(2121000, e_jd(13));
    S(2122000, e_cmp(5, CORE_K_REMOVE_PREVIOUS, 2, 0, 0, 0, 0));
    CK_LAST("AC * 0 J rec=14 tx=7 type=DONE name=remove_previous aid=5 result=failed cause=error\n"
            "AC * 1 J rec=15 tx=7 type=NOTE name=remove_previous_failed ref=5\n");
    CK(T->st.state == CORE_COMMITTED);
    th_init_mirror();
    to_committed();
    S(2121000, e_jd(13));
    S(7121000, e_tick());
    CK_LAST("AC * 0 J rec=14 tx=7 type=DONE name=remove_previous aid=5 result=timeout cause=timeout\n"
            "AC * 1 J rec=15 tx=7 type=NOTE name=remove_previous_failed ref=5\n");
}
static void T48_neg_remove_ok_no_note(void)
{
    th_init_mirror();
    to_committed();
    S(2121000, e_jd(13));
    S(2122000, e_cmp(5, CORE_K_REMOVE_PREVIOUS, 1, 0, 0, 0, 0));
    CK_LAST("AC * 0 J rec=14 tx=7 type=DONE name=remove_previous aid=5 result=ok cause=-\n");
}

/* T-49 … T-56: ROLLBACK */
static void T49_pos_entry_abandons_and_acts_first(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_switch(&m);
    S(1021500, e_smp(CORE_SIG_ALIVE, 0, 1021500, CORE_NOT_RUNNING, 0, 0));
    S(1021500, e_tick());
    CK_LAST("ST * PROMOTE ROLLBACK\n"
            "AC * 0 J rec=11 tx=7 type=DECISION name=rollback reason=evidence_fail what=candidate_alive fn=- m1=2 m2=0 m3=0 contain=pending route=pending stop=pending\n"
            "AC * 1 EFF kind=contain tx=7 aid=5 deadline=1071500 arg=0\n"
            "AC * 2 EFF kind=route_restore tx=7 aid=6 deadline=1121500 arg=0\n"
            "AC * 3 EFF kind=stop_graceful tx=7 aid=7 deadline=1221500 arg=0\n");
    CK(T->st.durable_upto == 10); /* emitted without waiting for the DECISION to be durable */
    S(1022000, e_cmp(4, CORE_K_ROUTE_SWITCH, 1, CORE_BACKEND_CAND, 0, CORE_MODE_DRIVE, 5));
    CK_LAST("AC * 0 J rec=12 tx=7 type=NOTE name=obsolete_completion ref=4\n");
    CK(T->st.rb_route == CORE_RT_PENDING);
}
static void T49_neg_check_never_rolls_back(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_check(&m);
    S(1500, e_jf(1));
    CK(T->st.state == CORE_REJECTED && th_j(CORE_J_DECISION, CORE_D_ROLLBACK) == NULL);
}
static void T50_pos_contain_resolutions(void)
{
    th_init_mirror();
    th_validate_rollback();
    S(31000, e_cmp(4, CORE_K_CONTAIN, 1, 0, 0, 0, 0));
    CK_LAST("AC * 0 J rec=10 tx=7 type=DONE name=contain aid=4 result=ok cause=-\n");
    CK(T->st.rb_contain == CORE_CT_DONE);
    th_init_mirror();
    th_validate_rollback();
    S(31000, e_cmp(4, CORE_K_CONTAIN, 3, 0, 0, 0, 0));
    CK_LAST("AC * 0 J rec=10 tx=7 type=DONE name=contain aid=4 result=unavailable cause=-\n");
    CK(T->st.rb_contain == CORE_CT_UNAVAILABLE);
    th_init_mirror();
    th_validate_rollback();
    S(31000, e_cmp(4, CORE_K_CONTAIN, 4, 0, 0, 0, 0));
    CK_LAST("AC * 0 J rec=10 tx=7 type=DONE name=contain aid=4 result=failed cause=mismatch\n");
    th_init_mirror();
    th_validate_rollback();
    S(31000, e_cmp(4, CORE_K_CONTAIN, 2, 0, 0, 0, 0));
    CK_LAST("AC * 0 J rec=10 tx=7 type=DONE name=contain aid=4 result=failed cause=error\n");
    CK(T->st.rb_contain == CORE_CT_FAILED);
    th_init_mirror();
    th_validate_rollback();
    S(80000, e_tick());
    CK_LAST("AC * 0 J rec=10 tx=7 type=DONE name=contain aid=4 result=timeout cause=timeout\n");
    CK(T->st.rb_contain == CORE_CT_TIMEOUT);
}
static void T50_neg_before_contain_deadline(void)
{
    th_init_mirror();
    th_validate_rollback();
    S(79999, e_tick());
    CK_LAST("");
    CK(T->st.rb_contain == CORE_CT_PENDING);
}
static void T51_pos_restore_resolutions(void)
{
    th_init_mirror();
    th_watch_rollback();
    S(1151000, e_cmp(6, CORE_K_ROUTE_RESTORE, 1, CORE_BACKEND_PREV, 0, 0, 0));
    CK_LAST("AC * 0 J rec=13 tx=7 type=DONE name=route_restore aid=6 result=ok cause=-\n");
    CK(T->st.rb_route == CORE_RT_RESTORED);
    th_init_mirror();
    th_watch_rollback();
    S(1151000, e_cmp(6, CORE_K_ROUTE_RESTORE, 1, CORE_BACKEND_CAND, 0, 0, 0));
    CK_LAST("AC * 0 J rec=13 tx=7 type=DONE name=route_restore aid=6 result=failed cause=mismatch\n");
    CK(T->st.rb_route == CORE_RT_FAILED);
    th_init_mirror();
    th_watch_rollback();
    S(1151000, e_cmp(6, CORE_K_ROUTE_RESTORE, 2, 0, 0, 0, 0));
    CK_LAST("AC * 0 J rec=13 tx=7 type=DONE name=route_restore aid=6 result=failed cause=error\n");
    th_init_mirror();
    th_watch_rollback();
    S(1151000, e_cmp(5, CORE_K_CONTAIN, 1, 0, 0, 0, 0));
    S(1250000, e_tick());
    CK_LAST("AC * 0 J rec=14 tx=7 type=DONE name=route_restore aid=6 result=timeout cause=timeout\n");
    CK(T->st.rb_route == CORE_RT_TIMEOUT);
}
static void T51_neg_before_restore_deadline(void)
{
    th_init_mirror();
    th_watch_rollback();
    S(1151000, e_cmp(5, CORE_K_CONTAIN, 1, 0, 0, 0, 0));
    S(1249999, e_tick());
    CK_LAST("");
    CK(T->st.rb_route == CORE_RT_PENDING);
}
static void T52_pos_graceful_stop_done(void)
{
    th_init_mirror();
    th_validate_rollback();
    S(31000, e_cmp(5, CORE_K_STOP_GRACEFUL, 1, 0, 0, 0, 0));
    CK_LAST("AC * 0 J rec=10 tx=7 type=DONE name=stop_graceful aid=5 result=ok cause=-\n");
    CK(T->st.rb_stop == CORE_SP_GRACEFUL_DONE);
}
static void T52_neg_still_running_not_done(void)
{
    th_init_mirror();
    th_validate_rollback();
    S(31000, e_cmp(5, CORE_K_STOP_GRACEFUL, 1, 0, 1, 0, 0));
    CK(T->st.rb_stop == CORE_SP_FORCED_PENDING);
}
static void T53_pos_graceful_failure_escalates_once(void)
{
    th_init_mirror();
    th_validate_rollback();
    S(31000, e_cmp(5, CORE_K_STOP_GRACEFUL, 1, 0, 1, 0, 0));
    CK_LAST("AC * 0 J rec=10 tx=7 type=DONE name=stop_graceful aid=5 result=failed cause=mismatch\n"
            "AC * 1 EFF kind=stop_forced tx=7 aid=6 deadline=81000 arg=0\n");
    th_init_mirror();
    th_validate_rollback();
    S(31000, e_cmp(5, CORE_K_STOP_GRACEFUL, 2, 0, 0, 0, 0));
    CK_LAST("AC * 0 J rec=10 tx=7 type=DONE name=stop_graceful aid=5 result=failed cause=error\n"
            "AC * 1 EFF kind=stop_forced tx=7 aid=6 deadline=81000 arg=0\n");
    th_init_mirror();
    th_validate_rollback();
    S(31000, e_cmp(4, CORE_K_CONTAIN, 1, 0, 0, 0, 0));
    S(230000, e_tick());
    CK_LAST("AC * 0 J rec=11 tx=7 type=DONE name=stop_graceful aid=5 result=timeout cause=timeout\n"
            "AC * 1 EFF kind=stop_forced tx=7 aid=6 deadline=280000 arg=0\n");
    CK(T->st.rb_stop == CORE_SP_FORCED_PENDING);
}
static void T53_neg_graceful_ok_no_forced(void)
{
    th_init_mirror();
    th_validate_rollback();
    S(31000, e_cmp(5, CORE_K_STOP_GRACEFUL, 1, 0, 0, 0, 0));
    CK(th_eff(CORE_K_STOP_FORCED) == NULL);
}
static void to_forced(void) /* contain ok (rec 10), graceful failed (rec 11), forced aid 6 dl 82000 */
{
    th_validate_rollback();
    S(31000, e_cmp(4, CORE_K_CONTAIN, 1, 0, 0, 0, 0));
    S(32000, e_cmp(5, CORE_K_STOP_GRACEFUL, 2, 0, 0, 0, 0));
}
static void T54_pos_forced_stop_resolutions(void)
{
    th_init_mirror();
    to_forced();
    S(33000, e_cmp(6, CORE_K_STOP_FORCED, 1, 0, 0, 0, 0));
    CK_LAST("ST * ROLLBACK ROLLED_BACK\n"
            "AC * 0 J rec=12 tx=7 type=DONE name=stop_forced aid=6 result=ok cause=-\n"
            "AC * 1 J rec=13 tx=7 type=DECISION name=terminal outcome=ROLLED_BACK contain=done route=not_needed stop=done shortfall=- left=image,container ignored=0 suppressed=0\n");
    th_init_mirror();
    to_forced();
    S(33000, e_cmp(6, CORE_K_STOP_FORCED, 1, 0, 1, 0, 0));
    CK_LAST("ST * ROLLBACK ATTENTION\n"
            "AC * 0 J rec=12 tx=7 type=DONE name=stop_forced aid=6 result=failed cause=mismatch\n"
            "AC * 1 J rec=13 tx=7 type=DECISION name=terminal outcome=ATTENTION contain=done route=not_needed stop=failed shortfall=candidate_not_stopped:mismatch left=image,container ignored=0 suppressed=0\n");
    th_init_mirror();
    to_forced();
    S(82000, e_tick());
    CK_LAST("ST * ROLLBACK ATTENTION\n"
            "AC * 0 J rec=12 tx=7 type=DONE name=stop_forced aid=6 result=timeout cause=timeout\n"
            "AC * 1 J rec=13 tx=7 type=DECISION name=terminal outcome=ATTENTION contain=done route=not_needed stop=timeout shortfall=candidate_not_stopped:timeout left=image,container ignored=0 suppressed=0\n");
}
static void T54_neg_no_second_forced_stop(void)
{
    th_init_mirror();
    to_forced();
    S(33000, e_cmp(6, CORE_K_STOP_FORCED, 2, 0, 0, 0, 0));
    CK(th_eff(CORE_K_STOP_FORCED) == NULL);
    S(500000, e_tick());
    CK(th_eff(CORE_K_STOP_FORCED) == NULL);
    CK(T->st.state == CORE_ATTENTION);
}
static void T55_pos_all_resolved_rolled_back(void)
{
    th_init_mirror();
    th_validate_rollback();
    S(31000, e_cmp(4, CORE_K_CONTAIN, 1, 0, 0, 0, 0));
    S(32000, e_cmp(5, CORE_K_STOP_GRACEFUL, 1, 0, 0, 0, 0));
    CK_LAST("ST * ROLLBACK ROLLED_BACK\n"
            "AC * 0 J rec=11 tx=7 type=DONE name=stop_graceful aid=5 result=ok cause=-\n"
            "AC * 1 J rec=12 tx=7 type=DECISION name=terminal outcome=ROLLED_BACK contain=done route=not_needed stop=graceful_done shortfall=- left=image,container ignored=0 suppressed=0\n");
    th_init_mirror();
    th_validate_rollback();
    S(31000, e_cmp(4, CORE_K_CONTAIN, 2, 0, 0, 0, 0));
    S(32000, e_cmp(5, CORE_K_STOP_GRACEFUL, 1, 0, 0, 0, 0));
    CK_LAST("ST * ROLLBACK ROLLED_BACK\n"
            "AC * 0 J rec=11 tx=7 type=DONE name=stop_graceful aid=5 result=ok cause=-\n"
            "AC * 1 J rec=12 tx=7 type=NOTE name=containment_not_effective ref=0\n"
            "AC * 2 J rec=13 tx=7 type=DECISION name=terminal outcome=ROLLED_BACK contain=failed route=not_needed stop=graceful_done shortfall=- left=image,container ignored=0 suppressed=0\n");
}
static void T55_neg_route_failed_not_rolled_back(void)
{
    th_init_mirror();
    th_watch_rollback();
    S(1151000, e_cmp(6, CORE_K_ROUTE_RESTORE, 1, CORE_BACKEND_CAND, 0, 0, 0));
    S(1152000, e_cmp(5, CORE_K_CONTAIN, 1, 0, 0, 0, 0));
    S(1153000, e_cmp(7, CORE_K_STOP_GRACEFUL, 1, 0, 0, 0, 0));
    CK(T->st.state == CORE_ATTENTION);
}
static void T56_pos_route_not_restored_attention(void)
{
    th_init_mirror();
    th_watch_rollback();
    S(1151000, e_cmp(6, CORE_K_ROUTE_RESTORE, 1, CORE_BACKEND_CAND, 0, 0, 0));
    S(1152000, e_cmp(5, CORE_K_CONTAIN, 1, 0, 0, 0, 0));
    S(1153000, e_cmp(7, CORE_K_STOP_GRACEFUL, 1, 0, 1, 0, 0));
    S(1160000, e_cmp(8, CORE_K_STOP_FORCED, 1, 0, 0, 0, 0));
    CK_LAST("ST * ROLLBACK ATTENTION\n"
            "AC * 0 J rec=16 tx=7 type=DONE name=stop_forced aid=8 result=ok cause=-\n"
            "AC * 1 J rec=17 tx=7 type=DECISION name=terminal outcome=ATTENTION contain=done route=failed stop=done shortfall=route_not_restored:mismatch left=image,container ignored=0 suppressed=0\n");
}
static void T56_neg_all_ok_not_attention(void)
{
    th_init_mirror();
    th_watch_rollback();
    S(1151000, e_cmp(6, CORE_K_ROUTE_RESTORE, 1, CORE_BACKEND_PREV, 0, 0, 0));
    S(1152000, e_cmp(5, CORE_K_CONTAIN, 1, 0, 0, 0, 0));
    S(1153000, e_cmp(7, CORE_K_STOP_GRACEFUL, 1, 0, 0, 0, 0));
    CK(T->st.state == CORE_ROLLED_BACK);
}

/* T-57, T-58: reporting gate */
static void T57_pos_report_after_terminal_durable(void)
{
    th_init_mirror();
    to_rejected();
    S(3000, e_jd(2));
    CK_LAST("AC * 0 REPORT tx=7 what=rejected rec=2\n");
    CK(T->st.report_done == 1);
}
static void T57_neg_no_report_before_durable_or_when_broken(void)
{
    th_init_mirror();
    to_rejected();
    S(3000, e_jd(1));
    CK_LAST("");
    S(4000, e_jf(2));
    CK_LAST("AC * 0 J rec=3 tx=7 type=NOTE name=journal_failed ref=2\n");
    S(5000, e_jd(2));
    CK_LAST("AC * 0 J rec=4 tx=7 type=NOTE name=conflicting_journal ref=2\n");
    CK(T->st.report_done == 0 && th_rep(CORE_REP_REJECTED) == NULL);
}
static void T58_pos_report_blocked_note_once(void)
{
    th_init_mirror();
    to_rejected();
    S(102000, e_tick());
    CK_LAST("AC * 0 J rec=3 tx=7 type=NOTE name=report_blocked ref=2\n");
    S(103000, e_tick());
    CK_LAST("");
}
static void T58_neg_before_journal_timeout(void)
{
    th_init_mirror();
    to_rejected();
    S(101999, e_tick());
    CK_LAST("");
}

/* T-59 … T-66: ignored events, capability, journal failure, capacity */
static void T59_pos_time_check(void)
{
    core_manifest_t m = th_m1();
    uint64_t n;
    th_init_mirror();
    th_to_check(&m);
    n = T->st.step_count;
    S(999, e_tick());
    CK_LAST("AC * 0 J rec=2 tx=7 type=NOTE name=out_of_order_time ref=0\n");
    CK(T->st.step_count == n + 1 && T->st.last_now_us == 1000 && T->st.state == CORE_CHECK);
    S(CORE_NOW_MAX_US + 1, e_tick());
    CK_LAST("AC * 0 J rec=3 tx=7 type=NOTE name=now_out_of_range ref=0\n");
    CK(T->st.last_now_us == 1000);
}
static void T59_neg_equal_and_max_now_accepted(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_check(&m);
    S(1000, e_tick());
    CK_LAST("");
    S(CORE_NOW_MAX_US, e_tick());
    CK(!th_note(CORE_N_NOW_OUT_OF_RANGE) && T->st.state == CORE_REJECTED); /* processed: check timeout */
}
static void T60_pos_sample_rejections(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_validate(&m);
    S(11500, e_smp(CORE_SIG_FN, 0, 12000, 20, 0, 0));
    CK_LAST("AC * 0 J rec=9 tx=7 type=NOTE name=future_timestamp ref=4\n");
    S(12000, e_smp(CORE_SIG_FN, 1, 12000, 20, 0, 0));
    CK_LAST("AC * 0 J rec=10 tx=7 type=NOTE name=invalid_sample ref=5\n");
    S(20000, e_smp(CORE_SIG_FN, 0, 20000, 20, 0, 0));
    CK_LAST("");
    S(21000, e_smp(CORE_SIG_FN, 0, 20000, 20, 0, 0));
    CK_LAST("AC * 0 J rec=11 tx=7 type=NOTE name=stale_sample ref=4\n");
    S(22000, e_mode(CORE_MODE_DRIVE, 5, 22000));
    CK_LAST("AC * 0 J rec=12 tx=7 type=NOTE name=mode_stale ref=5\n");
    th_init_mirror();
    th_to_check(&m);
    S(1500, e_smp(CORE_SIG_READY, 0, 1500, CORE_READY, 0, 0));
    CK_LAST("AC * 0 J rec=2 tx=7 type=NOTE name=not_subscribed ref=0\n");
}
static void T60_neg_fresh_sample_accepted(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_validate(&m);
    S(12000, e_smp(CORE_SIG_FN, 0, 12000, 20, 0, 0));
    CK_LAST("");
    CK(T->st.fn[0].has_fresh == 1 && T->st.fn[0].last_fresh_us == 12000);
}
static void T61_pos_wrong_txid_completion_ignored(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_import_effect(&m);
    S(4000, e_cmptx(8, 1, CORE_K_IMPORT, 1, 0, 0));
    CK_LAST("AC * 0 J rec=4 tx=7 type=NOTE name=unknown_completion ref=1\n");
    CK(T->st.phase == CORE_PH_EFFECT_WAIT);
}
static void T61_neg_matching_completion_processed(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_import_effect(&m);
    S(4000, e_cmptx(7, 1, CORE_K_IMPORT, 1, 0, 0));
    CK(!th_note(CORE_N_UNKNOWN_COMPLETION) && T->st.phase == CORE_PH_DONE_WAIT);
}
static void T62_pos_journal_event_rejections(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_check(&m);
    S(1500, e_jd(5));
    CK_LAST("AC * 0 J rec=2 tx=7 type=NOTE name=unknown_record ref=5\n");
    S(1600, e_jd(1));
    CK_LAST("");
    S(1700, e_jd(1));
    CK_LAST("AC * 0 J rec=3 tx=7 type=NOTE name=duplicate_durable ref=1\n");
}
static void T62_neg_valid_durable_accepted(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_check(&m);
    S(1600, e_jd(1));
    CK_LAST("");
    CK(T->st.durable_upto == 1);
}
static void T63_pos_unused_events_ignored(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_check(&m);
    S(1500, e_start(&m));
    CK_LAST("AC * 0 J rec=2 tx=7 type=NOTE name=busy ref=0\n");
    th_init_mirror();
    th_to_import(&m);
    S(2500, e_check(1, 1, 1, CORE_MODE_DRIVE, 6, 2500));
    CK_LAST("AC * 0 J rec=4 tx=7 type=NOTE name=unexpected_event ref=0\n");
    th_init_mirror();
    th_to_check(&m);
    S(1500, e_cunav());
    S(1600, e_cunav());
    CK_LAST("AC * 0 J rec=3 tx=7 type=NOTE name=duplicate_event ref=0\n");
    th_init_mirror();
    to_rejected();
    S(3000, e_cunav());
    CK_LAST("AC * 0 J rec=3 tx=7 type=NOTE name=unexpected_event ref=0\n");
}
static void T63_neg_tick_never_ignored(void)
{
    th_init_mirror();
    CK(S(500, e_tick()) == CORE_OK);
    CK_LAST("");
    CK(T->st.ignored_events == 0 && T->st.step_count == 1 && T->st.last_now_us == 500);
    CK(strstr(T->full, "EV 1 500 TICK\n") != NULL);
}
static void T64_pos_containment_unavailable_recorded(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_validate(&m);
    S(12000, e_cunav());
    CK_LAST("AC * 0 J rec=9 tx=7 type=NOTE name=containment_unavailable ref=0\n");
    th_all_pass(20000);
    S(20000, e_tick());
    S(30000, e_smp(CORE_SIG_ALIVE, 0, 30000, CORE_NOT_RUNNING, 0, 0));
    S(30000, e_tick());
    CK_LAST("ST * VALIDATE ROLLBACK\n"
            "AC * 0 J rec=10 tx=7 type=DECISION name=rollback reason=evidence_fail what=candidate_alive fn=- m1=2 m2=0 m3=0 contain=unavailable route=not_needed stop=pending\n"
            "AC * 1 EFF kind=stop_graceful tx=7 aid=4 deadline=230000 arg=0\n");
}
static void T64_neg_without_report_contain_pending(void)
{
    th_init_mirror();
    th_validate_rollback();
    CK(th_eff(CORE_K_CONTAIN) != NULL && T->st.rb_contain == CORE_CT_PENDING);
}
static void T65_pos_journal_failed_in_rollback_noted(void)
{
    th_init_mirror();
    th_validate_rollback();
    S(31000, e_jf(9));
    CK_LAST("AC * 0 J rec=10 tx=7 type=NOTE name=journal_failed ref=9\n");
    CK(T->st.journal_broken == 1 && T->st.state == CORE_ROLLBACK);
    S(32000, e_cmp(4, CORE_K_CONTAIN, 1, 0, 0, 0, 0)); /* act-first rollback continues */
    CK_LAST("AC * 0 J rec=11 tx=7 type=DONE name=contain aid=4 result=ok cause=-\n");
}
static void T65_neg_journal_failed_in_validate_rolls_back(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_validate(&m);
    S(12000, e_tick());
    S(13000, e_jf(9));
    CK(!th_note(CORE_N_JOURNAL_FAILED) && T->st.state == CORE_ROLLBACK);
}
static void T66_pos_capacity_exceeded_fails_closed(void)
{
    core_manifest_t m = th_m1();
    core_config_t c = th_cfg();
    core_profile_t p = th_mirror();
    core_state_t before;
    c.act_cap = 1;
    th_init_cfg(&p, 1, &c);
    th_to_check(&m);
    before = T->st;
    CK(S(2000, e_check(1, 1, 1, CORE_MODE_DRIVE, 5, 1500)) == CORE_E_CAPACITY);
    CK(memcmp(&before, &T->st, sizeof before) == 0);
    CK(T->out.n_act == 0 && T->out.n_trans == 0);
}
static void T66_neg_capacity_sufficient(void)
{
    core_manifest_t m = th_m1();
    core_config_t c = th_cfg();
    core_profile_t p = th_mirror();
    c.act_cap = 2;
    th_init_cfg(&p, 1, &c);
    th_to_check(&m);
    CK(S(2000, e_check(1, 1, 1, CORE_MODE_DRIVE, 5, 1500)) == CORE_OK);
    CK(T->st.state == CORE_IMPORT);
}

static const th_case_t cases[] = {
    {"T34_pos_switch_confirmed_done", T34_pos_switch_confirmed_done},
    {"T34_neg_backend_not_candidate_not_ok", T34_neg_backend_not_candidate_not_ok},
    {"T35_pos_done_durable_enters_watch_and_reports", T35_pos_done_durable_enters_watch_and_reports},
    {"T35_neg_done_not_durable_no_report", T35_neg_done_not_durable_no_report},
    {"T36_pos_mode_changed_at_switch_rolls_back", T36_pos_mode_changed_at_switch_rolls_back},
    {"T36_neg_sequence_changed_mode_allowed_confirms", T36_neg_sequence_changed_mode_allowed_confirms},
    {"T37_pos_switch_failed_holds_then_rolls_back", T37_pos_switch_failed_holds_then_rolls_back},
    {"T37_neg_switch_ok_no_hold", T37_neg_switch_ok_no_hold},
    {"T38_pos_switch_deadline_rolls_back", T38_pos_switch_deadline_rolls_back},
    {"T38_neg_one_us_before_switch_deadline", T38_neg_one_us_before_switch_deadline},
    {"T39_pos_validate_cause_in_promote_rolls_back", T39_pos_validate_cause_in_promote_rolls_back},
    {"T39_neg_all_pass_in_promote_no_rollback", T39_neg_all_pass_in_promote_no_rollback},
    {"T40_pos_mode_left_after_switch_rolls_back", T40_pos_mode_left_after_switch_rolls_back},
    {"T40_neg_effect_wait_no_mode_rollback", T40_neg_effect_wait_no_mode_rollback},
    {"T41_pos_watch_fail_rolls_back", T41_pos_watch_fail_rolls_back},
    {"T41_neg_offcpu_fail_in_watch_notes_only", T41_neg_offcpu_fail_in_watch_notes_only},
    {"T42_pos_watch_colocated_reaction_rolls_back", T42_pos_watch_colocated_reaction_rolls_back},
    {"T42_neg_one_us_before_watch_reaction", T42_neg_one_us_before_watch_reaction},
    {"T43_pos_watch_mode_left_rolls_back", T43_pos_watch_mode_left_rolls_back},
    {"T43_neg_watch_mode_still_allowed", T43_neg_watch_mode_still_allowed},
    {"T44_pos_watch_evidence_timeout_rolls_back", T44_pos_watch_evidence_timeout_rolls_back},
    {"T44_neg_one_us_before_watch_evidence_timeout", T44_neg_one_us_before_watch_evidence_timeout},
    {"T45_pos_offcpu_not_pass_note", T45_pos_offcpu_not_pass_note},
    {"T45_neg_noted_once_until_pass_again", T45_neg_noted_once_until_pass_again},
    {"T46_pos_window_elapsed_commits", T46_pos_window_elapsed_commits},
    {"T46_neg_one_us_short_of_window", T46_neg_one_us_short_of_window},
    {"T47_pos_remove_after_intent_durable", T47_pos_remove_after_intent_durable},
    {"T47_neg_commit_durable_intent_not", T47_neg_commit_durable_intent_not},
    {"T48_pos_remove_failure_noted", T48_pos_remove_failure_noted},
    {"T48_neg_remove_ok_no_note", T48_neg_remove_ok_no_note},
    {"T49_pos_entry_abandons_and_acts_first", T49_pos_entry_abandons_and_acts_first},
    {"T49_neg_check_never_rolls_back", T49_neg_check_never_rolls_back},
    {"T50_pos_contain_resolutions", T50_pos_contain_resolutions},
    {"T50_neg_before_contain_deadline", T50_neg_before_contain_deadline},
    {"T51_pos_restore_resolutions", T51_pos_restore_resolutions},
    {"T51_neg_before_restore_deadline", T51_neg_before_restore_deadline},
    {"T52_pos_graceful_stop_done", T52_pos_graceful_stop_done},
    {"T52_neg_still_running_not_done", T52_neg_still_running_not_done},
    {"T53_pos_graceful_failure_escalates_once", T53_pos_graceful_failure_escalates_once},
    {"T53_neg_graceful_ok_no_forced", T53_neg_graceful_ok_no_forced},
    {"T54_pos_forced_stop_resolutions", T54_pos_forced_stop_resolutions},
    {"T54_neg_no_second_forced_stop", T54_neg_no_second_forced_stop},
    {"T55_pos_all_resolved_rolled_back", T55_pos_all_resolved_rolled_back},
    {"T55_neg_route_failed_not_rolled_back", T55_neg_route_failed_not_rolled_back},
    {"T56_pos_route_not_restored_attention", T56_pos_route_not_restored_attention},
    {"T56_neg_all_ok_not_attention", T56_neg_all_ok_not_attention},
    {"T57_pos_report_after_terminal_durable", T57_pos_report_after_terminal_durable},
    {"T57_neg_no_report_before_durable_or_when_broken", T57_neg_no_report_before_durable_or_when_broken},
    {"T58_pos_report_blocked_note_once", T58_pos_report_blocked_note_once},
    {"T58_neg_before_journal_timeout", T58_neg_before_journal_timeout},
    {"T59_pos_time_check", T59_pos_time_check},
    {"T59_neg_equal_and_max_now_accepted", T59_neg_equal_and_max_now_accepted},
    {"T60_pos_sample_rejections", T60_pos_sample_rejections},
    {"T60_neg_fresh_sample_accepted", T60_neg_fresh_sample_accepted},
    {"T61_pos_wrong_txid_completion_ignored", T61_pos_wrong_txid_completion_ignored},
    {"T61_neg_matching_completion_processed", T61_neg_matching_completion_processed},
    {"T62_pos_journal_event_rejections", T62_pos_journal_event_rejections},
    {"T62_neg_valid_durable_accepted", T62_neg_valid_durable_accepted},
    {"T63_pos_unused_events_ignored", T63_pos_unused_events_ignored},
    {"T63_neg_tick_never_ignored", T63_neg_tick_never_ignored},
    {"T64_pos_containment_unavailable_recorded", T64_pos_containment_unavailable_recorded},
    {"T64_neg_without_report_contain_pending", T64_neg_without_report_contain_pending},
    {"T65_pos_journal_failed_in_rollback_noted", T65_pos_journal_failed_in_rollback_noted},
    {"T65_neg_journal_failed_in_validate_rolls_back", T65_neg_journal_failed_in_validate_rolls_back},
    {"T66_pos_capacity_exceeded_fails_closed", T66_pos_capacity_exceeded_fails_closed},
    {"T66_neg_capacity_sufficient", T66_neg_capacity_sufficient},
};

int main(void) { return th_run("test_core_rows_b", cases, sizeof cases / sizeof cases[0]); }
