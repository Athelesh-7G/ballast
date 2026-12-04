/* core/tests/test_core_rows.c: one positive and one negative test per transition row T-01 … T-66 of
 * docs/SPEC.md §6. Configuration and schedule of SPEC §14.2 (Example 1) unless stated. Expected traces are derived
 * from the SPEC rows by hand; "*" stands for the step number (th.h). */
#include "th.h"

/* T-01 / T-02: START */
static void T01_pos_valid_start_enters_check(void)
{
    core_manifest_t m = th_m1();
    CK(th_init_mirror() == CORE_OK);
    CK(S(1000, e_start(&m)) == CORE_OK);
    CK_LAST("ST * IDLE CHECK\n"
            "AC * 0 J rec=1 tx=7 type=DECISION name=update_request update=42 from=140 to=150\n");
    CK(T->st.state == CORE_CHECK);
}
static void T01_neg_invalid_start_stays_idle(void)
{
    core_manifest_t m = th_m1();
    m.priority_cap = 0;
    th_init_mirror();
    CK(S(1000, e_start(&m)) == CORE_OK);
    CK(T->st.state == CORE_IDLE && T->st.step_count == 1 && T->out.n_trans == 0);
    CK(th_j(CORE_J_DECISION, CORE_D_UPDATE_REQUEST) == NULL);
}
static void T02_pos_invalid_manifest_note(void)
{
    core_manifest_t m = th_m1();
    m.priority_cap = 0;
    th_init_mirror();
    S(1000, e_start(&m));
    CK_LAST("AC * 0 J rec=1 tx=7 type=NOTE name=invalid_manifest ref=0\n");
    CK(T->st.state == CORE_IDLE);
}
static void T02_neg_boundary_valid_manifest_no_note(void)
{
    core_manifest_t m = th_m1();
    m.priority_cap = 255;
    th_init_mirror();
    S(1000, e_start(&m));
    CK(!th_note(CORE_N_INVALID_MANIFEST));
    CK(T->st.state == CORE_CHECK);
}

/* T-03 … T-09: CHECK */
static void T03_pos_checks_ok_mode_allowed(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_check(&m);
    S(2000, e_check(1, 1, 1, CORE_MODE_DRIVE, 5, 1500));
    CK_LAST("ST * CHECK IMPORT\n"
            "AC * 0 J rec=2 tx=7 type=DECISION name=check_passed mode=2 seq=5\n"
            "AC * 1 J rec=3 tx=7 type=INTENT name=import aid=1\n");
    CK(T->st.check_passed == 1 && T->st.check_passed_rec == 2);
}
static void T03_neg_mode_not_allowed_no_check_passed(void)
{
    core_manifest_t m = th_m_drive_only();
    th_init_mirror();
    th_to_check(&m);
    S(2000, e_check(1, 1, 1, CORE_MODE_PARKED, 5, 1500));
    CK(T->st.state == CORE_CHECK);
    CK(th_j(CORE_J_DECISION, CORE_D_CHECK_PASSED) == NULL);
}
static void T04_pos_first_failing_check_rejects(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_check(&m);
    S(2000, e_check(0, 1, 1, CORE_MODE_DRIVE, 5, 1500));
    CK_LAST("ST * CHECK REJECTED\n"
            "AC * 0 J rec=2 tx=7 type=DECISION name=reject reason=target_mismatch ignored=0 suppressed=0\n");
    th_init_mirror();
    th_to_check(&m);
    S(2000, e_check(1, 0, 0, CORE_MODE_DRIVE, 5, 1500)); /* version before digest */
    CK_LAST("ST * CHECK REJECTED\n"
            "AC * 0 J rec=2 tx=7 type=DECISION name=reject reason=running_version_mismatch ignored=0 suppressed=0\n");
    th_init_mirror();
    th_to_check(&m);
    S(2000, e_check(1, 1, 2, CORE_MODE_DRIVE, 5, 1500)); /* D2: only 1 is ok */
    CK_LAST("ST * CHECK REJECTED\n"
            "AC * 0 J rec=2 tx=7 type=DECISION name=reject reason=digest_mismatch ignored=0 suppressed=0\n");
    CK(T->st.term_rec == 2);
}
static void T04_neg_all_checks_ok_not_rejected(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_check(&m);
    S(2000, e_check(1, 1, 1, CORE_MODE_DRIVE, 5, 1500));
    CK(T->st.state != CORE_REJECTED);
    CK(th_j(CORE_J_DECISION, CORE_D_REJECT) == NULL);
}
static void T05_pos_mode_not_allowed_holds(void)
{
    core_manifest_t m;
    th_init_mirror();
    th_check_hold(&m);
    CK_LAST("AC * 0 J rec=2 tx=7 type=HOLD name=precondition what=- fn=- reason=mode_not_allowed\n");
    CK(T->st.state == CORE_CHECK && T->st.pre_hold_since_us == 2000);
    /* a mode that cannot be applied (future timestamp) leaves the mode unknown: not allowed either */
    th_init_mirror();
    m = th_m1();
    th_to_check(&m);
    S(2000, e_check(1, 1, 1, CORE_MODE_DRIVE, 5, 2500));
    CK_LAST("AC * 0 J rec=2 tx=7 type=HOLD name=precondition what=- fn=- reason=mode_not_allowed\n");
}
static void T05_neg_mode_allowed_no_hold(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_check(&m);
    S(2000, e_check(1, 1, 1, CORE_MODE_PARKED, 5, 1500));
    CK(th_j(CORE_J_HOLD, CORE_H_PRECONDITION) == NULL);
    CK(T->st.state == CORE_IMPORT);
}
static void T06_pos_hold_ends_when_mode_allowed(void)
{
    core_manifest_t m;
    th_init_mirror();
    th_check_hold(&m);
    S(3000, e_mode(CORE_MODE_DRIVE, 6, 2500));
    CK_LAST("");
    S(4000, e_tick());
    CK_LAST("ST * CHECK IMPORT\n"
            "AC * 0 J rec=3 tx=7 type=DECISION name=check_passed mode=2 seq=6\n"
            "AC * 1 J rec=4 tx=7 type=INTENT name=import aid=1\n");
}
static void T06_neg_tick_mode_still_not_allowed(void)
{
    core_manifest_t m;
    th_init_mirror();
    th_check_hold(&m);
    S(4000, e_tick());
    CK_LAST("");
    CK(T->st.state == CORE_CHECK);
}
static void T07_pos_precondition_timeout_rejects(void)
{
    core_manifest_t m;
    th_init_mirror();
    th_check_hold(&m);
    S(120002000, e_tick());
    CK_LAST("ST * CHECK REJECTED\n"
            "AC * 0 J rec=3 tx=7 type=DECISION name=reject reason=precondition_timeout ignored=0 suppressed=0\n");
}
static void T07_neg_one_us_before_timeout(void)
{
    core_manifest_t m;
    th_init_mirror();
    th_check_hold(&m);
    S(120001999, e_tick());
    CK_LAST("");
    CK(T->st.state == CORE_CHECK);
}
static void T08_pos_check_timeout_rejects(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_check(&m);
    S(1001000, e_tick());
    CK_LAST("ST * CHECK REJECTED\n"
            "AC * 0 J rec=2 tx=7 type=DECISION name=reject reason=check_timeout ignored=0 suppressed=0\n");
}
static void T08_neg_one_us_before_check_timeout(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_check(&m);
    S(1000999, e_tick());
    CK_LAST("");
}
static void T09_pos_journal_failed_in_check_rejects(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_check(&m);
    S(1500, e_jf(1));
    CK_LAST("ST * CHECK REJECTED\n"
            "AC * 0 J rec=2 tx=7 type=DECISION name=reject reason=journal_failed ignored=0 suppressed=0\n");
    CK(T->st.journal_broken == 1 && T->st.failed_rec == 1);
}
static void T09_neg_journal_durable_in_check_no_change(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_check(&m);
    S(1500, e_jd(1));
    CK_LAST("");
    CK(T->st.state == CORE_CHECK && T->st.durable_upto == 1);
}

/* T-10 … T-20: forward lifecycle */
static void T10_pos_intent_durable_emits_effect(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_import(&m);
    S(3000, e_jd(3));
    CK_LAST("AC * 0 EFF kind=import tx=7 aid=1 deadline=5003000 arg=0\n");
    CK(T->st.import_attempted == 1 && T->st.phase == CORE_PH_EFFECT_WAIT);
}
static void T10_neg_durable_below_intent_no_effect(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_import(&m);
    S(3000, e_jd(2));
    CK_LAST("");
    CK(T->st.import_attempted == 0 && T->st.phase == CORE_PH_INTENT_WAIT);
}
static void T11_pos_start_recheck_mode_changed_holds(void)
{
    th_init_mirror();
    th_to_start_prehold();
    CK_LAST("AC * 0 J rec=8 tx=7 type=HOLD name=precondition_changed what=- fn=- reason=mode_not_allowed\n");
    CK(T->st.phase == CORE_PH_PRE_HOLD && T->st.start_attempted == 0);
}
static void T11_neg_stage_not_in_recheck_effect_emitted(void)
{
    core_manifest_t m = th_m_drive_only();
    m.recheck = CORE_RECHECK_PROMOTE;
    th_init_mirror();
    th_to_start_intent(&m);
    S(8500, e_mode(CORE_MODE_PARKED, 6, 8500));
    S(9000, e_jd(7));
    CK_LAST("AC * 0 EFF kind=start tx=7 aid=3 deadline=5009000 arg=0\n");
}
static void T12_pos_mode_restored_effect_emitted(void)
{
    th_init_mirror();
    th_to_start_prehold();
    S(9500, e_mode(CORE_MODE_DRIVE, 7, 9500));
    CK_LAST("");
    S(10000, e_tick());
    CK_LAST("AC * 0 J rec=9 tx=7 type=NOTE name=precondition_restored ref=0\n"
            "AC * 1 EFF kind=start tx=7 aid=3 deadline=5010000 arg=0\n");
    CK(T->st.phase == CORE_PH_EFFECT_WAIT && T->st.start_attempted == 1);
}
static void T12_neg_mode_not_restored_no_effect(void)
{
    th_init_mirror();
    th_to_start_prehold();
    S(10000, e_tick());
    CK_LAST("");
    CK(T->st.phase == CORE_PH_PRE_HOLD);
}
static void T13_pos_prehold_timeout_rolls_back(void)
{
    th_init_mirror();
    th_to_start_prehold();
    S(120009000, e_tick());
    CK_LAST("ST * START ROLLBACK\n"
            "ST * ROLLBACK ROLLED_BACK\n"
            "AC * 0 J rec=9 tx=7 type=DECISION name=rollback reason=precondition_timeout what=- fn=- m1=120000000 m2=120000000 m3=0 contain=not_needed route=not_needed stop=not_needed\n"
            "AC * 1 J rec=10 tx=7 type=DECISION name=terminal outcome=ROLLED_BACK contain=not_needed route=not_needed stop=not_needed shortfall=- left=image,container ignored=0 suppressed=0\n");
}
static void T13_neg_one_us_before_prehold_timeout(void)
{
    th_init_mirror();
    th_to_start_prehold();
    S(120008999, e_tick());
    CK_LAST("");
}
static void T14_pos_completion_ok_done(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_import_effect(&m);
    S(4000, e_cmp(1, CORE_K_IMPORT, 1, 0, 0, 0, 0));
    CK_LAST("AC * 0 J rec=4 tx=7 type=DONE name=import aid=1 result=ok cause=-\n");
    CK(T->st.phase == CORE_PH_DONE_WAIT && T->st.awaiting == 1 && T->st.awaited_rec == 4);
}
static void T14_neg_invalid_out_no_done(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_import_effect(&m);
    S(4000, e_cmp(1, CORE_K_IMPORT, 5, 0, 0, 0, 0));
    CK_LAST("AC * 0 J rec=4 tx=7 type=NOTE name=invalid_completion ref=1\n");
    CK(T->st.phase == CORE_PH_EFFECT_WAIT);
}
static void T15_pos_import_done_durable_to_stage(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_import_done(&m);
    S(5000, e_jd(4));
    CK_LAST("ST * IMPORT STAGE\n"
            "AC * 0 J rec=5 tx=7 type=INTENT name=stage aid=2\n");
}
static void T15_neg_old_durable_does_not_advance(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_import_done(&m);
    S(5000, e_jd(3));
    CK_LAST("AC * 0 J rec=5 tx=7 type=NOTE name=duplicate_durable ref=3\n");
    CK(T->st.state == CORE_IMPORT);
}
static void T16_pos_stage_done_durable_to_start(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_stage_done(&m);
    S(8000, e_jd(6));
    CK_LAST("ST * STAGE START\n"
            "AC * 0 J rec=7 tx=7 type=INTENT name=start aid=3\n");
    CK(T->st.sig[CORE_SIG_ALIVE].subscribed == 1 && T->st.sig[CORE_SIG_ALIVE].t_sub_us == 8000);
}
static void T16_neg_alive_not_subscribed_before_start(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_stage_done(&m);
    S(7500, e_smp(CORE_SIG_ALIVE, 0, 7500, CORE_RUNNING, 0, 0));
    CK_LAST("AC * 0 J rec=7 tx=7 type=NOTE name=not_subscribed ref=1\n");
}
static void T17_pos_start_done_durable_to_validate(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_validate(&m);
    CK_LAST("ST * START VALIDATE\n");
    CK(T->st.sig[CORE_SIG_READY].subscribed && T->st.sig[CORE_SIG_READY].t_sub_us == 11000);
    CK(T->st.sig[CORE_SIG_PRIORITY].subscribed && T->st.sig[CORE_SIG_ROUTE].subscribed);
    CK(T->st.hold_set == 0);
}
static void T17_neg_crashed_start_never_validates(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_start_effect(&m);
    S(10000, e_cmp(3, CORE_K_START, 1, 0, 0, 0, 0));
    CK(T->st.state == CORE_ROLLBACK);
    S(11000, e_jd(8));
    CK(T->st.state != CORE_VALIDATE);
}
static void T18_pos_import_failed_rolls_back(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_import_effect(&m);
    S(4000, e_cmp(1, CORE_K_IMPORT, 2, 0, 0, 0, 0));
    CK_LAST("ST * IMPORT ROLLBACK\n"
            "ST * ROLLBACK ROLLED_BACK\n"
            "AC * 0 J rec=4 tx=7 type=DONE name=import aid=1 result=failed cause=error\n"
            "AC * 1 J rec=5 tx=7 type=DECISION name=rollback reason=import_failed what=import fn=- m1=1 m2=0 m3=0 contain=not_needed route=not_needed stop=not_needed\n"
            "AC * 2 J rec=6 tx=7 type=DECISION name=terminal outcome=ROLLED_BACK contain=not_needed route=not_needed stop=not_needed shortfall=- left=image ignored=0 suppressed=0\n");
    /* START: the candidate crashed (out=1, running=0, plan F-03) */
    th_init_mirror();
    th_to_start_effect(&m);
    S(10000, e_cmp(3, CORE_K_START, 1, 0, 0, 0, 0));
    CK_LAST("ST * START ROLLBACK\n"
            "AC * 0 J rec=8 tx=7 type=DONE name=start aid=3 result=failed cause=candidate_crash\n"
            "AC * 1 J rec=9 tx=7 type=DECISION name=rollback reason=candidate_crash what=start fn=- m1=3 m2=0 m3=0 contain=pending route=not_needed stop=pending\n"
            "AC * 2 EFF kind=contain tx=7 aid=4 deadline=60000 arg=0\n"
            "AC * 3 EFF kind=stop_graceful tx=7 aid=5 deadline=210000 arg=0\n");
}
static void T18_neg_ok_completion_no_rollback(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_import_effect(&m);
    S(4000, e_cmp(1, CORE_K_IMPORT, 1, 0, 0, 0, 0));
    CK(T->st.state == CORE_IMPORT);
    CK(th_j(CORE_J_DECISION, CORE_D_ROLLBACK) == NULL);
}
static void T19_pos_effect_deadline_rolls_back(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_import_effect(&m);
    S(5003000, e_tick());
    CK_LAST("ST * IMPORT ROLLBACK\n"
            "ST * ROLLBACK ROLLED_BACK\n"
            "AC * 0 J rec=4 tx=7 type=DONE name=import aid=1 result=timeout cause=timeout\n"
            "AC * 1 J rec=5 tx=7 type=DECISION name=rollback reason=action_timeout what=import fn=- m1=1 m2=0 m3=0 contain=not_needed route=not_needed stop=not_needed\n"
            "AC * 2 J rec=6 tx=7 type=DECISION name=terminal outcome=ROLLED_BACK contain=not_needed route=not_needed stop=not_needed shortfall=- left=image ignored=0 suppressed=0\n");
}
static void T19_neg_one_us_before_effect_deadline(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_import_effect(&m);
    S(5002999, e_tick());
    CK_LAST("");
}
static void T20_pos_journal_timeout_and_failure(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_import(&m); /* INTENT rec 3 emitted at 2000: awaited until 102000 */
    S(102000, e_tick());
    CK_LAST("ST * IMPORT ROLLBACK\n"
            "ST * ROLLBACK ROLLED_BACK\n"
            "AC * 0 J rec=4 tx=7 type=DECISION name=rollback reason=journal_timeout what=- fn=- m1=3 m2=0 m3=0 contain=not_needed route=not_needed stop=not_needed\n"
            "AC * 1 J rec=5 tx=7 type=DECISION name=terminal outcome=ROLLED_BACK contain=not_needed route=not_needed stop=not_needed shortfall=- left=- ignored=0 suppressed=0\n");
    /* VALIDATE: a JF of any record of the transaction (Q-26) */
    th_init_mirror();
    th_to_validate(&m);
    S(12000, e_tick()); /* HOLD unknown rec 9 */
    S(13000, e_jf(9));
    CK_LAST("ST * VALIDATE ROLLBACK\n"
            "AC * 0 J rec=10 tx=7 type=DECISION name=rollback reason=journal_failed what=- fn=- m1=9 m2=0 m3=0 contain=pending route=not_needed stop=pending\n"
            "AC * 1 EFF kind=contain tx=7 aid=4 deadline=63000 arg=0\n"
            "AC * 2 EFF kind=stop_graceful tx=7 aid=5 deadline=213000 arg=0\n");
}
static void T20_neg_before_journal_deadline_and_in_rollback(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_import(&m);
    S(101999, e_tick());
    CK_LAST("");
    th_init_mirror();
    th_validate_rollback();
    S(31000, e_jf(9));
    CK(th_j(CORE_J_DECISION, CORE_D_ROLLBACK) == NULL); /* T-65 in ROLLBACK, not a second rollback */
}

/* T-21 … T-33: VALIDATE */
static void T21_pos_any_fail_rolls_back(void)
{
    th_init_mirror();
    th_validate_rollback();
    CK_LAST("ST * VALIDATE ROLLBACK\n"
            "AC * 0 J rec=9 tx=7 type=DECISION name=rollback reason=evidence_fail what=candidate_alive fn=- m1=2 m2=0 m3=0 contain=pending route=not_needed stop=pending\n"
            "AC * 1 EFF kind=contain tx=7 aid=4 deadline=80000 arg=0\n"
            "AC * 2 EFF kind=stop_graceful tx=7 aid=5 deadline=230000 arg=0\n");
}
static void T21_neg_all_pass_no_rollback(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_validate(&m);
    th_all_pass(20000);
    S(30000, e_tick());
    CK(T->st.state == CORE_VALIDATE);
}
static void T22_pos_colocated_reaction_rolls_back(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_validate(&m);
    th_all_pass(20000);
    S(20000, e_tick());
    S(520000, e_tick());
    CK_LAST("ST * VALIDATE ROLLBACK\n"
            "AC * 0 J rec=9 tx=7 type=DECISION name=rollback reason=protected_evidence_unknown what=fn fn=0 m1=500000 m2=500000 m3=0 contain=pending route=not_needed stop=pending\n"
            "AC * 1 EFF kind=contain tx=7 aid=4 deadline=570000 arg=0\n"
            "AC * 2 EFF kind=stop_graceful tx=7 aid=5 deadline=720000 arg=0\n");
}
static void T22_neg_one_us_before_reaction_holds(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_validate(&m);
    th_all_pass(20000);
    S(20000, e_tick());
    S(519999, e_tick());
    CK_LAST("AC * 0 J rec=9 tx=7 type=HOLD name=unknown what=fn fn=0 reason=missing_heartbeat\n");
    CK(T->st.state == CORE_VALIDATE);
}
/* feed the candidate signals (except `skip`) every 500 ms and function `fn` every 100 ms over [t0, t1] */
static void feed_except(int64_t t0, int64_t t1, uint32_t skip, uint32_t fn)
{
    int64_t t;
    uint32_t s;
    for (t = t0; t <= t1; t += 100000) {
        if ((t - t0) % 500000 == 0)
            for (s = 0; s < CORE_NSIG_CAND; s++) {
                if (s == skip)
                    continue;
                if (s == CORE_SIG_PRIORITY)
                    S(t, e_smp(s, 0, t, CORE_OBSERVED, 10, 0));
                else if (s == CORE_SIG_ROUTE)
                    S(t, e_smp(s, 0, t, CORE_OBSERVED, T->st.switch_done ? 2u : 1u, 0));
                else
                    S(t, e_smp(s, 0, t, 1, 0, 0));
            }
        S(t, e_smp(CORE_SIG_FN, fn, t, T->st.prof[fn].budget_samples, 0, 0));
    }
}
static void T23_pos_offcpu_evidence_timeout_rolls_back(void)
{
    core_manifest_t m = th_m1();
    m.evidence_timeout_s = 2;
    th_init_both(); /* fn0 off-CPU (cpu 1), fn1 co-located (cpu 3) */
    th_to_validate(&m);
    feed_except(20000, 1920000, CORE_NONE, 1);
    S(2000000, e_tick());
    CK_LAST("ST * VALIDATE ROLLBACK\n"
            "AC * 0 J rec=9 tx=7 type=DECISION name=rollback reason=offcpu_protected_unknown what=fn fn=0 m1=2000000 m2=2000000 m3=0 contain=pending route=not_needed stop=pending\n"
            "AC * 1 EFF kind=contain tx=7 aid=4 deadline=2050000 arg=0\n"
            "AC * 2 EFF kind=stop_graceful tx=7 aid=5 deadline=2200000 arg=0\n");
}
static void T23_neg_offcpu_before_timeout_holds(void)
{
    core_manifest_t m = th_m1();
    m.evidence_timeout_s = 2;
    th_init_both();
    th_to_validate(&m);
    feed_except(20000, 1920000, CORE_NONE, 1);
    S(1999999, e_tick());
    CK_LAST("AC * 0 J rec=9 tx=7 type=HOLD name=unknown what=fn fn=0 reason=never_published\n");
}
static void T24_pos_readiness_timeout_rolls_back(void)
{
    core_manifest_t m = th_m1();
    m.readiness_timeout_s = 2;
    th_init_mirror();
    th_to_validate(&m);
    feed_except(20000, 1920000, CORE_SIG_READY, 0);
    S(2011000, e_tick());
    CK_LAST("ST * VALIDATE ROLLBACK\n"
            "AC * 0 J rec=9 tx=7 type=DECISION name=rollback reason=readiness_timeout what=candidate_ready fn=- m1=2000000 m2=2000000 m3=0 contain=pending route=not_needed stop=pending\n"
            "AC * 1 EFF kind=contain tx=7 aid=4 deadline=2061000 arg=0\n"
            "AC * 2 EFF kind=stop_graceful tx=7 aid=5 deadline=2211000 arg=0\n");
}
static void T24_neg_before_readiness_timeout_holds(void)
{
    core_manifest_t m = th_m1();
    m.readiness_timeout_s = 2;
    th_init_mirror();
    th_to_validate(&m);
    feed_except(20000, 1920000, CORE_SIG_READY, 0);
    S(2010999, e_tick());
    CK_LAST("AC * 0 J rec=9 tx=7 type=HOLD name=unknown what=candidate_ready fn=- reason=never_published\n");
}
static void T25_pos_other_evidence_timeout_rolls_back(void)
{
    core_manifest_t m = th_m1();
    m.evidence_timeout_s = 2;
    th_init_mirror();
    th_to_validate(&m);
    feed_except(20000, 1920000, CORE_SIG_PRIORITY, 0);
    S(2011000, e_tick());
    CK_LAST("ST * VALIDATE ROLLBACK\n"
            "AC * 0 J rec=9 tx=7 type=DECISION name=rollback reason=evidence_unavailable what=candidate_priority fn=- m1=2000000 m2=2000000 m3=0 contain=pending route=not_needed stop=pending\n"
            "AC * 1 EFF kind=contain tx=7 aid=4 deadline=2061000 arg=0\n"
            "AC * 2 EFF kind=stop_graceful tx=7 aid=5 deadline=2211000 arg=0\n");
}
static void T25_neg_before_evidence_timeout_holds(void)
{
    core_manifest_t m = th_m1();
    m.evidence_timeout_s = 2;
    th_init_mirror();
    th_to_validate(&m);
    feed_except(20000, 1920000, CORE_SIG_PRIORITY, 0);
    S(2010999, e_tick());
    CK_LAST("AC * 0 J rec=9 tx=7 type=HOLD name=unknown what=candidate_priority fn=- reason=never_published\n");
}
static void T26_pos_unknown_holds_with_reason(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_validate(&m);
    S(12000, e_tick());
    CK_LAST("AC * 0 J rec=9 tx=7 type=HOLD name=unknown what=candidate_ready fn=- reason=awaiting_first_sample\n");
    S(14000, e_smp(CORE_SIG_READY, 0, 14000, CORE_NOT_READY, 0, 0)); /* the key changes: a new HOLD */
    S(14000, e_tick());
    CK_LAST("AC * 0 J rec=10 tx=7 type=HOLD name=unknown what=candidate_ready fn=- reason=not_ready\n");
}
static void T26_neg_same_key_no_repeat(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_validate(&m);
    S(12000, e_tick());
    S(13000, e_tick());
    CK_LAST("");
}
static void T27_pos_hold_cleared_note(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_validate(&m);
    S(12000, e_tick());
    th_all_pass(20000);
    S(20000, e_tick());
    CK_LAST("AC * 0 J rec=10 tx=7 type=NOTE name=hold_cleared ref=0\n");
    CK(T->st.last_hold_set == 0);
}
static void T27_neg_no_hold_no_note(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_validate(&m);
    th_all_pass(20000);
    S(20000, e_tick());
    CK_LAST("");
}
static void T28_pos_first_all_pass_tick_sets_hold(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_validate(&m);
    th_all_pass(20000);
    CK(T->st.hold_set == 0);
    S(20000, e_tick());
    CK(T->st.hold_set == 1 && T->st.hold_since_us == 20000);
}
static void T28_neg_not_all_pass_no_hold(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_validate(&m);
    th_all_pass(20000);
    /* a newer UNKNOWN observation (ts 20000 would be stale: ts <= last_fresh, SPEC §9.3) */
    S(20500, e_smp(CORE_SIG_READY, 0, 20500, CORE_PROBE_TIMEOUT, 0, 0));
    CK(core_signal_status(&T->st, CORE_SIG_READY, 0, 20500, NULL) == CORE_UNKNOWN);
    S(20500, e_tick());
    CK(T->st.hold_set == 0);
}
static void T29_pos_non_pass_resets_hold(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_validate(&m);
    th_all_pass(20000);
    S(20000, e_tick());
    S(200000, e_mode(CORE_MODE_DRIVE, 6, 200000)); /* pre-check: the function window is stale (180 ms) */
    CK(T->st.hold_set == 0);
    th_init_mirror();
    th_to_validate(&m);
    th_all_pass(20000);
    S(20000, e_tick());
    S(30000, e_smp(CORE_SIG_ALIVE, 0, 30000, CORE_SIG_UNAVAILABLE, 0, 0)); /* post-check */
    CK(T->st.hold_set == 0);
}
static void T29_neg_pass_event_keeps_hold(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_validate(&m);
    th_all_pass(20000);
    S(20000, e_tick());
    S(100000, e_mode(CORE_MODE_DRIVE, 6, 100000));
    CK(T->st.hold_set == 1 && T->st.hold_since_us == 20000);
}
static void T30_pos_hold_down_elapsed_promotes(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_promote(&m);
    CK_LAST("ST * VALIDATE PROMOTE\n"
            "AC * 0 J rec=9 tx=7 type=DECISION name=promote hold_us=1000000 f0=0/0/20\n"
            "AC * 1 J rec=10 tx=7 type=INTENT name=route_switch aid=4\n");
    CK(T->st.promote_hold_since_us == 20000);
}
static void T30_neg_one_us_short_of_hold_down(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_validate(&m);
    th_feed(20000, 20000);
    S(20000, e_tick());
    th_feed(120000, 920000);
    S(1019999, e_smp(CORE_SIG_FN, 0, 1019999, 20, 0, 0));
    S(1019999, e_tick());
    CK_LAST("");
    CK(T->st.state == CORE_VALIDATE);
}
static void to_validate_boundary(const core_manifest_t *m) /* VALIDATE with P all PASS for 1 s at 1020000, then MODE PARKED + TICK */
{
    th_to_validate(m);
    th_feed(20000, 20000);
    S(20000, e_tick());
    th_feed(120000, 1020000);
    S(1020000, e_mode(CORE_MODE_PARKED, 6, 1020000));
    S(1020000, e_tick());
}
static void T30_pos_promote_notes_precondition_restored(void)
{
    core_manifest_t m = th_m_drive_only();
    th_init_mirror();
    to_validate_boundary(&m); /* precondition hold active since 1020000 (HOLD rec 9) */
    S(1050000, e_mode(CORE_MODE_DRIVE, 7, 1050000));
    S(1050000, e_tick());
    CK_LAST("ST * VALIDATE PROMOTE\n"
            "AC * 0 J rec=10 tx=7 type=NOTE name=precondition_restored ref=0\n"
            "AC * 1 J rec=11 tx=7 type=DECISION name=promote hold_us=1030000 f0=0/0/20\n"
            "AC * 2 J rec=12 tx=7 type=INTENT name=route_switch aid=4\n");
    CK(T->st.pre_hold == 0);
}
static void T31_pos_promote_boundary_mode_changed_holds(void)
{
    core_manifest_t m = th_m_drive_only();
    th_init_mirror();
    to_validate_boundary(&m);
    CK_LAST("AC * 0 J rec=9 tx=7 type=HOLD name=precondition_changed what=- fn=- reason=mode_not_allowed\n");
    CK(T->st.state == CORE_VALIDATE && T->st.pre_hold == 1);
}
static void T31_neg_promote_not_in_recheck_promotes(void)
{
    core_manifest_t m = th_m_drive_only();
    m.recheck = CORE_RECHECK_START;
    th_init_mirror();
    to_validate_boundary(&m);
    CK(T->st.state == CORE_PROMOTE);
}
static void T32_pos_mode_restored_note(void)
{
    core_manifest_t m = th_m_drive_only();
    th_init_mirror();
    to_validate_boundary(&m);
    S(1050000, e_smp(CORE_SIG_ALIVE, 0, 1050000, CORE_SIG_UNAVAILABLE, 0, 0));
    S(1050000, e_mode(CORE_MODE_DRIVE, 7, 1050000));
    S(1050000, e_tick());
    CK_LAST("AC * 0 J rec=10 tx=7 type=NOTE name=precondition_restored ref=0\n"
            "AC * 1 J rec=11 tx=7 type=HOLD name=unknown what=candidate_alive fn=- reason=unavailable\n");
    CK(T->st.pre_hold == 0);
}
static void T32_neg_mode_not_restored_no_note(void)
{
    core_manifest_t m = th_m_drive_only();
    th_init_mirror();
    to_validate_boundary(&m);
    S(1050000, e_smp(CORE_SIG_ALIVE, 0, 1050000, CORE_SIG_UNAVAILABLE, 0, 0));
    S(1050000, e_tick());
    CK_LAST("AC * 0 J rec=10 tx=7 type=HOLD name=unknown what=candidate_alive fn=- reason=unavailable\n");
    CK(T->st.pre_hold == 1);
}
static void T33_pos_precondition_timeout_rolls_back(void)
{
    core_manifest_t m = th_m_drive_only();
    m.precondition_timeout_s = 1;
    th_init_mirror();
    to_validate_boundary(&m);
    th_feed(1120000, 1920000);
    th_feed(2020000, 2020000);
    S(2020000, e_tick());
    CK_LAST("ST * VALIDATE ROLLBACK\n"
            "AC * 0 J rec=10 tx=7 type=DECISION name=rollback reason=precondition_timeout what=- fn=- m1=1000000 m2=1000000 m3=0 contain=pending route=not_needed stop=pending\n"
            "AC * 1 EFF kind=contain tx=7 aid=4 deadline=2070000 arg=0\n"
            "AC * 2 EFF kind=stop_graceful tx=7 aid=5 deadline=2220000 arg=0\n");
}
static void T33_neg_one_us_before_precondition_timeout(void)
{
    core_manifest_t m = th_m_drive_only();
    m.precondition_timeout_s = 1;
    th_init_mirror();
    to_validate_boundary(&m);
    th_feed(1120000, 1920000);
    S(2019999, e_tick());
    CK_LAST("");
    CK(T->st.state == CORE_VALIDATE);
}

static const th_case_t cases[] = {
    {"T01_pos_valid_start_enters_check", T01_pos_valid_start_enters_check},
    {"T01_neg_invalid_start_stays_idle", T01_neg_invalid_start_stays_idle},
    {"T02_pos_invalid_manifest_note", T02_pos_invalid_manifest_note},
    {"T02_neg_boundary_valid_manifest_no_note", T02_neg_boundary_valid_manifest_no_note},
    {"T03_pos_checks_ok_mode_allowed", T03_pos_checks_ok_mode_allowed},
    {"T03_neg_mode_not_allowed_no_check_passed", T03_neg_mode_not_allowed_no_check_passed},
    {"T04_pos_first_failing_check_rejects", T04_pos_first_failing_check_rejects},
    {"T04_neg_all_checks_ok_not_rejected", T04_neg_all_checks_ok_not_rejected},
    {"T05_pos_mode_not_allowed_holds", T05_pos_mode_not_allowed_holds},
    {"T05_neg_mode_allowed_no_hold", T05_neg_mode_allowed_no_hold},
    {"T06_pos_hold_ends_when_mode_allowed", T06_pos_hold_ends_when_mode_allowed},
    {"T06_neg_tick_mode_still_not_allowed", T06_neg_tick_mode_still_not_allowed},
    {"T07_pos_precondition_timeout_rejects", T07_pos_precondition_timeout_rejects},
    {"T07_neg_one_us_before_timeout", T07_neg_one_us_before_timeout},
    {"T08_pos_check_timeout_rejects", T08_pos_check_timeout_rejects},
    {"T08_neg_one_us_before_check_timeout", T08_neg_one_us_before_check_timeout},
    {"T09_pos_journal_failed_in_check_rejects", T09_pos_journal_failed_in_check_rejects},
    {"T09_neg_journal_durable_in_check_no_change", T09_neg_journal_durable_in_check_no_change},
    {"T10_pos_intent_durable_emits_effect", T10_pos_intent_durable_emits_effect},
    {"T10_neg_durable_below_intent_no_effect", T10_neg_durable_below_intent_no_effect},
    {"T11_pos_start_recheck_mode_changed_holds", T11_pos_start_recheck_mode_changed_holds},
    {"T11_neg_stage_not_in_recheck_effect_emitted", T11_neg_stage_not_in_recheck_effect_emitted},
    {"T12_pos_mode_restored_effect_emitted", T12_pos_mode_restored_effect_emitted},
    {"T12_neg_mode_not_restored_no_effect", T12_neg_mode_not_restored_no_effect},
    {"T13_pos_prehold_timeout_rolls_back", T13_pos_prehold_timeout_rolls_back},
    {"T13_neg_one_us_before_prehold_timeout", T13_neg_one_us_before_prehold_timeout},
    {"T14_pos_completion_ok_done", T14_pos_completion_ok_done},
    {"T14_neg_invalid_out_no_done", T14_neg_invalid_out_no_done},
    {"T15_pos_import_done_durable_to_stage", T15_pos_import_done_durable_to_stage},
    {"T15_neg_old_durable_does_not_advance", T15_neg_old_durable_does_not_advance},
    {"T16_pos_stage_done_durable_to_start", T16_pos_stage_done_durable_to_start},
    {"T16_neg_alive_not_subscribed_before_start", T16_neg_alive_not_subscribed_before_start},
    {"T17_pos_start_done_durable_to_validate", T17_pos_start_done_durable_to_validate},
    {"T17_neg_crashed_start_never_validates", T17_neg_crashed_start_never_validates},
    {"T18_pos_import_failed_rolls_back", T18_pos_import_failed_rolls_back},
    {"T18_neg_ok_completion_no_rollback", T18_neg_ok_completion_no_rollback},
    {"T19_pos_effect_deadline_rolls_back", T19_pos_effect_deadline_rolls_back},
    {"T19_neg_one_us_before_effect_deadline", T19_neg_one_us_before_effect_deadline},
    {"T20_pos_journal_timeout_and_failure", T20_pos_journal_timeout_and_failure},
    {"T20_neg_before_journal_deadline_and_in_rollback", T20_neg_before_journal_deadline_and_in_rollback},
    {"T21_pos_any_fail_rolls_back", T21_pos_any_fail_rolls_back},
    {"T21_neg_all_pass_no_rollback", T21_neg_all_pass_no_rollback},
    {"T22_pos_colocated_reaction_rolls_back", T22_pos_colocated_reaction_rolls_back},
    {"T22_neg_one_us_before_reaction_holds", T22_neg_one_us_before_reaction_holds},
    {"T23_pos_offcpu_evidence_timeout_rolls_back", T23_pos_offcpu_evidence_timeout_rolls_back},
    {"T23_neg_offcpu_before_timeout_holds", T23_neg_offcpu_before_timeout_holds},
    {"T24_pos_readiness_timeout_rolls_back", T24_pos_readiness_timeout_rolls_back},
    {"T24_neg_before_readiness_timeout_holds", T24_neg_before_readiness_timeout_holds},
    {"T25_pos_other_evidence_timeout_rolls_back", T25_pos_other_evidence_timeout_rolls_back},
    {"T25_neg_before_evidence_timeout_holds", T25_neg_before_evidence_timeout_holds},
    {"T26_pos_unknown_holds_with_reason", T26_pos_unknown_holds_with_reason},
    {"T26_neg_same_key_no_repeat", T26_neg_same_key_no_repeat},
    {"T27_pos_hold_cleared_note", T27_pos_hold_cleared_note},
    {"T27_neg_no_hold_no_note", T27_neg_no_hold_no_note},
    {"T28_pos_first_all_pass_tick_sets_hold", T28_pos_first_all_pass_tick_sets_hold},
    {"T28_neg_not_all_pass_no_hold", T28_neg_not_all_pass_no_hold},
    {"T29_pos_non_pass_resets_hold", T29_pos_non_pass_resets_hold},
    {"T29_neg_pass_event_keeps_hold", T29_neg_pass_event_keeps_hold},
    {"T30_pos_hold_down_elapsed_promotes", T30_pos_hold_down_elapsed_promotes},
    {"T30_neg_one_us_short_of_hold_down", T30_neg_one_us_short_of_hold_down},
    {"T30_pos_promote_notes_precondition_restored", T30_pos_promote_notes_precondition_restored},
    {"T31_pos_promote_boundary_mode_changed_holds", T31_pos_promote_boundary_mode_changed_holds},
    {"T31_neg_promote_not_in_recheck_promotes", T31_neg_promote_not_in_recheck_promotes},
    {"T32_pos_mode_restored_note", T32_pos_mode_restored_note},
    {"T32_neg_mode_not_restored_no_note", T32_neg_mode_not_restored_no_note},
    {"T33_pos_precondition_timeout_rolls_back", T33_pos_precondition_timeout_rolls_back},
    {"T33_neg_one_us_before_precondition_timeout", T33_neg_one_us_before_precondition_timeout},
};

int main(void) { return th_run("test_core_rows_a", cases, sizeof cases / sizeof cases[0]); }
