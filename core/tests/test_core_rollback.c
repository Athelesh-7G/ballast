/* core/tests/test_core_rollback.c: rollback (docs/SPEC.md §8; Prompt 18 rev 3 R1-R6): the R6 tests (a)-(j), the
 * entry table of §8.1 (rollback from each state), containment unavailable, duplicate and conflicting confirmations,
 * and one test per row R5-01 … R5-80 of Appendix A. Reachable rows are driven through core_step and the terminal
 * record is checked; rows marked unreachable are checked on the pure outcome function core_rollback_outcome. */
#include "th.h"

/* R6 (a): the switch effect was emitted, its completion never arrives, rollback begins: ROUTE_RESTORE emitted */
static void R6a_switch_without_completion_restores(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_switch(&m);
    S(1021500, e_smp(CORE_SIG_ALIVE, 0, 1021500, CORE_NOT_RUNNING, 0, 0));
    S(1021500, e_tick());
    CK(T->st.route_switch_attempted == 1);
    CK(th_eff(CORE_K_ROUTE_RESTORE) != NULL && T->st.rb_route == CORE_RT_PENDING);
}
/* (b): the switch completion reports failure, rollback begins: ROUTE_RESTORE still emitted */
static void R6b_failed_switch_still_restores(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_switch(&m);
    S(1022000, e_cmp(4, CORE_K_ROUTE_SWITCH, 2, 0, 0, 0, 0));
    CK(th_eff(CORE_K_ROUTE_RESTORE) != NULL);
}
/* (c): INTENT for the switch emitted, EFFECT not: route not_needed, no restore */
static void R6c_switch_intent_only_no_restore(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_promote(&m);
    S(1020500, e_smp(CORE_SIG_ALIVE, 0, 1020500, CORE_NOT_RUNNING, 0, 0));
    S(1020500, e_tick());
    CK(T->st.route_switch_attempted == 0);
    CK(th_eff(CORE_K_ROUTE_RESTORE) == NULL && T->st.rb_route == CORE_RT_NOT_NEEDED);
    CK(strstr(T->last, "route=not_needed") != NULL);
}
/* (d): a START effect emitted with no completion, rollback begins: CONTAIN and STOP_GRACEFUL emitted */
static void R6d_start_without_completion_contains_and_stops(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_start_effect(&m);
    S(5009000, e_tick());
    CK_LAST("ST * START ROLLBACK\n"
            "AC * 0 J rec=8 tx=7 type=DONE name=start aid=3 result=timeout cause=timeout\n"
            "AC * 1 J rec=9 tx=7 type=DECISION name=rollback reason=action_timeout what=start fn=- m1=3 m2=0 m3=0 contain=pending route=not_needed stop=pending\n"
            "AC * 2 EFF kind=contain tx=7 aid=4 deadline=5059000 arg=0\n"
            "AC * 3 EFF kind=stop_graceful tx=7 aid=5 deadline=5209000 arg=0\n");
}
/* (e): a late completion of the abandoned switch after the restore is ignored and cannot change the route status */
static void R6e_late_switch_completion_ignored(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_switch(&m);
    S(1021500, e_smp(CORE_SIG_ALIVE, 0, 1021500, CORE_NOT_RUNNING, 0, 0));
    S(1021500, e_tick()); /* restore aid 6 */
    S(1022000, e_cmp(6, CORE_K_ROUTE_RESTORE, 1, CORE_BACKEND_PREV, 0, 0, 0));
    CK(T->st.rb_route == CORE_RT_RESTORED);
    S(1023000, e_cmp(4, CORE_K_ROUTE_SWITCH, 1, CORE_BACKEND_CAND, 0, CORE_MODE_DRIVE, 5));
    CK(th_note(CORE_N_OBSOLETE_COMPLETION));
    CK(T->st.rb_route == CORE_RT_RESTORED && T->st.switch_done == 0);
    CK(T->st.rb_route_aid > 4); /* R4: the restore carries a higher aid than the switch */
}
/* (f): no terminal while containment is pending; its timeout resolves it; ROLLED_BACK when route and stop succeeded */
static void R6f_terminal_waits_for_containment(void)
{
    th_init_mirror();
    th_watch_rollback();
    S(1151000, e_cmp(6, CORE_K_ROUTE_RESTORE, 1, CORE_BACKEND_PREV, 0, 0, 0));
    S(1152000, e_cmp(7, CORE_K_STOP_GRACEFUL, 1, 0, 0, 0, 0));
    CK(T->st.state == CORE_ROLLBACK && th_j(CORE_J_DECISION, CORE_D_TERMINAL) == NULL);
    S(1199999, e_tick());
    CK(T->st.state == CORE_ROLLBACK);
    S(1200000, e_tick());
    CK_LAST("ST * ROLLBACK ROLLED_BACK\n"
            "AC * 0 J rec=15 tx=7 type=DONE name=contain aid=5 result=timeout cause=timeout\n"
            "AC * 1 J rec=16 tx=7 type=NOTE name=containment_not_effective ref=0\n"
            "AC * 2 J rec=17 tx=7 type=DECISION name=terminal outcome=ROLLED_BACK contain=timeout route=restored stop=graceful_done shortfall=- left=image,container ignored=0 suppressed=0\n");
}
/* (g): not-applicable operations are neither emitted nor counted and show not_needed */
static void R6g_not_applicable_not_emitted(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_validate_rollback();
    CK(th_eff(CORE_K_ROUTE_RESTORE) == NULL && th_count(CORE_ACT_EFF) == 2);
    CK(T->st.rb_contain_aid == 4 && T->st.rb_graceful_aid == 5 && T->st.next_aid == 6); /* no aid spent */
    CK(strstr(T->last, "contain=pending route=not_needed stop=pending") != NULL);
    th_init_mirror();
    th_to_import_effect(&m);
    S(4000, e_cmp(1, CORE_K_IMPORT, 2, 0, 0, 0, 0));
    CK(th_count(CORE_ACT_EFF) == 0);
    CK(strstr(T->last, "contain=not_needed route=not_needed stop=not_needed shortfall=-") != NULL);
}
/* (h): a ROUTE_RESTORE completion whose observed backend is not last-known-good is failed and leads to ATTENTION */
static void R6h_restore_backend_mismatch_attention(void)
{
    th_init_mirror();
    th_watch_rollback();
    S(1151000, e_cmp(6, CORE_K_ROUTE_RESTORE, 1, CORE_BACKEND_CAND, 0, 0, 0));
    S(1152000, e_cmp(5, CORE_K_CONTAIN, 1, 0, 0, 0, 0));
    S(1153000, e_cmp(7, CORE_K_STOP_GRACEFUL, 1, 0, 0, 0, 0));
    CK(T->st.state == CORE_ATTENTION);
    CK(strstr(T->last, "shortfall=route_not_restored:mismatch ") != NULL);
    S(1154000, e_cmp(6, CORE_K_ROUTE_RESTORE, 1, CORE_BACKEND_NONE, 0, 0, 0)); /* out=1 with backend NONE */
    CK(th_note(CORE_N_LATE_COMPLETION));
}
/* (i): a stop completion that observes the candidate still running is failed */
static void R6i_stop_observes_running_failed(void)
{
    th_init_mirror();
    th_validate_rollback();
    S(31000, e_cmp(5, CORE_K_STOP_GRACEFUL, 1, 0, 1, 0, 0));
    CK(strstr(T->last, "name=stop_graceful aid=5 result=failed cause=mismatch") != NULL);
    S(32000, e_cmp(4, CORE_K_CONTAIN, 1, 0, 0, 0, 0));
    S(33000, e_cmp(6, CORE_K_STOP_FORCED, 1, 0, 1, 0, 0));
    CK(T->st.state == CORE_ATTENTION && T->st.rb_stop == CORE_SP_FAILED);
}

/* §8.1 entry table: rollback from each state */
static void entry_check(uint32_t contain, uint32_t route, uint32_t stop)
{
    CK(T->st.rb_contain == contain);
    CK(T->st.rb_route == route);
    CK(T->st.rb_stop == stop || (stop == CORE_SP_NOT_NEEDED && T->st.rb_stop == CORE_SP_NOT_NEEDED));
}
static void rb_from_import_before_effect(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_import(&m);
    S(102000, e_tick());
    entry_check(CORE_CT_NOT_NEEDED, CORE_RT_NOT_NEEDED, CORE_SP_NOT_NEEDED);
    CK(strstr(T->last, " left=- ") != NULL && T->st.state == CORE_ROLLED_BACK);
}
static void rb_from_import_after_effect(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_import_effect(&m);
    S(5003000, e_tick());
    entry_check(CORE_CT_NOT_NEEDED, CORE_RT_NOT_NEEDED, CORE_SP_NOT_NEEDED);
    CK(strstr(T->last, " left=image ") != NULL);
}
static void rb_from_stage_after_effect(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_import_done(&m);
    S(5000, e_jd(4));
    S(6000, e_jd(5));
    S(7000, e_cmp(2, CORE_K_STAGE, 2, 0, 0, 0, 0));
    entry_check(CORE_CT_NOT_NEEDED, CORE_RT_NOT_NEEDED, CORE_SP_NOT_NEEDED);
    CK(strstr(T->last, "reason=stage_failed what=stage") != NULL && strstr(T->last, " left=image,container ") != NULL);
}
static void rb_from_start_before_effect(void)
{
    th_init_mirror();
    th_to_start_prehold();
    S(120009000, e_tick());
    entry_check(CORE_CT_NOT_NEEDED, CORE_RT_NOT_NEEDED, CORE_SP_NOT_NEEDED);
    CK(strstr(T->last, " left=image,container ") != NULL && T->st.state == CORE_ROLLED_BACK);
}
static void rb_from_start_after_effect(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_start_effect(&m);
    S(9500, e_cmp(3, CORE_K_START, 2, 0, 0, 0, 0)); /* start failed (error) */
    entry_check(CORE_CT_PENDING, CORE_RT_NOT_NEEDED, CORE_SP_PENDING);
    CK(strstr(T->last, "reason=start_failed what=start fn=- m1=3") != NULL);
}
static void rb_from_validate(void)
{
    th_init_mirror();
    th_validate_rollback();
    entry_check(CORE_CT_PENDING, CORE_RT_NOT_NEEDED, CORE_SP_PENDING);
}
static void rb_from_promote_before_switch_effect(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_promote(&m);
    S(1100000, e_tick());
    S(1120000, e_tick()); /* the switch INTENT (rec 10, emitted 1020000) is not durable 100 ms later */
    CK(T->st.rb_reason == CORE_R_JOURNAL_TIMEOUT);
    entry_check(CORE_CT_PENDING, CORE_RT_NOT_NEEDED, CORE_SP_PENDING);
}
static void rb_from_promote_after_switch_effect(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_switch(&m);
    S(1022000, e_cmp(4, CORE_K_ROUTE_SWITCH, 1, CORE_BACKEND_CAND, 0, CORE_MODE_DRIVE, 5));
    S(1122000, e_tick()); /* DONE rec 11 (1022000) never durable: journal timeout */
    CK(T->st.rb_reason == CORE_R_JOURNAL_TIMEOUT);
    entry_check(CORE_CT_PENDING, CORE_RT_PENDING, CORE_SP_PENDING);
}
static void rb_from_watch(void)
{
    th_init_mirror();
    th_watch_rollback();
    entry_check(CORE_CT_PENDING, CORE_RT_PENDING, CORE_SP_PENDING);
}
static void rb_containment_unavailable_outcome_by_route_and_stop(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_watch(&m);
    S(1100000, e_cunav());
    S(1150000, e_smp(CORE_SIG_ALIVE, 0, 1150000, CORE_NOT_RUNNING, 0, 0));
    S(1150000, e_tick());
    CK(th_eff(CORE_K_CONTAIN) == NULL && T->st.rb_contain == CORE_CT_UNAVAILABLE);
    CK(strstr(T->last, "contain=unavailable route=pending stop=pending") != NULL);
    S(1151000, e_cmp(T->st.rb_route_aid, CORE_K_ROUTE_RESTORE, 1, CORE_BACKEND_PREV, 0, 0, 0));
    S(1152000, e_cmp(T->st.rb_graceful_aid, CORE_K_STOP_GRACEFUL, 1, 0, 0, 0, 0));
    CK(T->st.state == CORE_ROLLED_BACK && th_note(CORE_N_CONTAINMENT_NOT_EFFECTIVE));
}
static void rb_duplicate_and_conflicting_confirmations(void)
{
    th_init_mirror();
    th_validate_rollback();
    S(31000, e_cmp(4, CORE_K_CONTAIN, 1, 0, 0, 0, 0));
    S(32000, e_cmp(4, CORE_K_CONTAIN, 1, 0, 0, 0, 0));
    CK_LAST("AC * 0 J rec=11 tx=7 type=NOTE name=duplicate_completion ref=4\n");
    S(33000, e_cmp(4, CORE_K_CONTAIN, 2, 0, 0, 0, 0));
    CK_LAST("AC * 0 J rec=12 tx=7 type=NOTE name=conflicting_completion ref=4\n");
    CK(T->st.rb_contain == CORE_CT_DONE); /* the first resolution stands */
}
static void rb_all_items_time_out(void)
{
    th_init_mirror();
    th_watch_rollback();
    S(1200000, e_tick());
    S(1250000, e_tick());
    S(1350000, e_tick()); /* graceful timeout: forced aid 8, deadline 1400000 */
    CK(th_eff(CORE_K_STOP_FORCED) != NULL);
    S(1400000, e_tick());
    CK(T->st.state == CORE_ATTENTION);
    CK(strstr(T->last, "contain=timeout route=timeout stop=timeout shortfall=route_not_restored:timeout,candidate_not_stopped:timeout ") != NULL);
}

/* Appendix A (rev 3 R5): one test per row */
enum { C_DONE, C_UNAV, C_FAILED, C_TIMEOUT, C_NN };
enum { R_RESTORED, R_FAILED, R_TIMEOUT, R_NN };
enum { P_DONE, P_FAILED, P_TIMEOUT, P_NN };
static const char *const cname[] = {"done", "unavailable", "failed", "timeout", "not_needed"};
static const char *const rname[] = {"restored", "failed", "timeout", "not_needed"};
static const char *const pname_step[] = {"graceful_done", "failed", "timeout", "not_needed"};
static const uint32_t cval[] = {CORE_CT_DONE, CORE_CT_UNAVAILABLE, CORE_CT_FAILED, CORE_CT_TIMEOUT, CORE_CT_NOT_NEEDED};
static const uint32_t rval[] = {CORE_RT_RESTORED, CORE_RT_FAILED, CORE_RT_TIMEOUT, CORE_RT_NOT_NEEDED};
static const uint32_t pval[] = {CORE_SP_DONE, CORE_SP_FAILED, CORE_SP_TIMEOUT, CORE_SP_NOT_NEEDED};

/* the row's expected outcome, from Appendix A (rule of §8.3), with <cause> instantiated */
static void r5_expect(int r, int p, const char *cause, int *rolled_back, char *shortfall, size_t cap)
{
    char a[64] = "", b[64] = "";
    *rolled_back = (r == R_RESTORED || r == R_NN) && (p == P_DONE || p == P_NN);
    if (r == R_FAILED)
        snprintf(a, sizeof a, "route_not_restored:%s", cause);
    if (r == R_TIMEOUT)
        snprintf(a, sizeof a, "route_not_restored:timeout");
    if (p == P_FAILED)
        snprintf(b, sizeof b, "candidate_not_stopped:%s", cause);
    if (p == P_TIMEOUT)
        snprintf(b, sizeof b, "candidate_not_stopped:timeout");
    if (!a[0] && !b[0])
        snprintf(shortfall, cap, "-");
    else
        snprintf(shortfall, cap, "%s%s%s", a, (a[0] && b[0]) ? "," : "", b);
}

static void r5_pure(int c, int r, int p)
{
    int rb;
    char want[160], got[160];
    core_rb_outcome_t o = core_rollback_outcome(cval[c], rval[r], CORE_CAUSE_ERROR, pval[p], CORE_CAUSE_ERROR);
    r5_expect(r, p, "error", &rb, want, sizeof want);
    core_shortfall_text(o.route_short, o.stop_short, got, sizeof got);
    CK(o.outcome == (rb ? (uint32_t)CORE_ROLLED_BACK : (uint32_t)CORE_ATTENTION));
    CK_STR(got, want);
    /* the graceful variant of "done" gives the same outcome */
    if (p == P_DONE) {
        o = core_rollback_outcome(cval[c], rval[r], CORE_CAUSE_ERROR, CORE_SP_GRACEFUL_DONE, CORE_CAUSE_NONE);
        CK(o.outcome == (rb ? (uint32_t)CORE_ROLLED_BACK : (uint32_t)CORE_ATTENTION));
    }
}

/* Drive a reachable row through core_step and check the terminal record. */
static void r5_step(int c, int r, int p)
{
    core_manifest_t m = th_m1();
    int rb;
    int64_t t0;
    char want[512], sf[160];
    const char *term;
    th_init_mirror();
    if (c == C_NN) { /* R5-80: nothing was started */
        th_to_import_effect(&m);
        S(4000, e_cmp(1, CORE_K_IMPORT, 2, 0, 0, 0, 0));
    } else if (r == R_NN) { /* VALIDATE: the route was never switched */
        th_to_validate(&m);
        th_all_pass(20000);
        S(20000, e_tick());
        if (c == C_UNAV)
            S(25000, e_cunav());
        S(30000, e_smp(CORE_SIG_ALIVE, 0, 30000, CORE_NOT_RUNNING, 0, 0));
        S(30000, e_tick());
    } else { /* WATCH: the route was switched */
        th_to_watch(&m);
        if (c == C_UNAV)
            S(1100000, e_cunav());
        S(1150000, e_smp(CORE_SIG_ALIVE, 0, 1150000, CORE_NOT_RUNNING, 0, 0));
        S(1150000, e_tick());
    }
    t0 = T->now;
    if (c != C_NN) {
        CK(T->st.state == CORE_ROLLBACK);
        if (c == C_DONE)
            S(t0 + 1000, e_cmp(T->st.rb_contain_aid, CORE_K_CONTAIN, 1, 0, 0, 0, 0));
        if (c == C_FAILED)
            S(t0 + 1000, e_cmp(T->st.rb_contain_aid, CORE_K_CONTAIN, 4, 0, 0, 0, 0));
        if (r == R_RESTORED)
            S(t0 + 2000, e_cmp(T->st.rb_route_aid, CORE_K_ROUTE_RESTORE, 1, CORE_BACKEND_PREV, 0, 0, 0));
        if (r == R_FAILED)
            S(t0 + 2000, e_cmp(T->st.rb_route_aid, CORE_K_ROUTE_RESTORE, 1, CORE_BACKEND_CAND, 0, 0, 0));
        if (p == P_DONE)
            S(t0 + 3000, e_cmp(T->st.rb_graceful_aid, CORE_K_STOP_GRACEFUL, 1, 0, 0, 0, 0));
        if (p == P_FAILED) {
            S(t0 + 3000, e_cmp(T->st.rb_graceful_aid, CORE_K_STOP_GRACEFUL, 1, 0, 1, 0, 0));
            S(t0 + 4000, e_cmp(T->st.rb_forced_aid, CORE_K_STOP_FORCED, 1, 0, 1, 0, 0));
        }
        S(t0 + 50000, e_tick());  /* contain deadline */
        S(t0 + 100000, e_tick()); /* restore deadline */
        S(t0 + 200000, e_tick()); /* graceful deadline -> forced (deadline t0 + 250000) */
        S(t0 + 250000, e_tick());
    }
    CK(T->st.state == CORE_ROLLED_BACK || T->st.state == CORE_ATTENTION);
    r5_expect(r, p, "mismatch", &rb, sf, sizeof sf);
    CK(T->st.state == (rb ? (uint32_t)CORE_ROLLED_BACK : (uint32_t)CORE_ATTENTION));
    snprintf(want, sizeof want, "name=terminal outcome=%s contain=%s route=%s stop=%s shortfall=%s ",
             rb ? "ROLLED_BACK" : "ATTENTION", cname[c], rname[r], pname_step[p], sf);
    term = strstr(T->full, want);
    CK(term != NULL);
    if (!term)
        printf("    expected terminal record containing: %s\n", want);
}

static void r5_row(int row)
{
    int i = row - 1, c = i / 16, r = (i / 4) % 4, p = i % 4;
    int reachable = (c != C_NN && p != P_NN) || (c == C_NN && r == R_NN && p == P_NN);
    r5_pure(c, r, p);
    if (reachable)
        r5_step(c, r, p);
}

#define R5(n) static void R5_##n(void) { r5_row(1##n - 100); } /* 1##n: no octal literal for 08, 09 */
R5(01) R5(02) R5(03) R5(04) R5(05) R5(06) R5(07) R5(08) R5(09) R5(10) R5(11) R5(12) R5(13) R5(14) R5(15) R5(16)
R5(17) R5(18) R5(19) R5(20) R5(21) R5(22) R5(23) R5(24) R5(25) R5(26) R5(27) R5(28) R5(29) R5(30) R5(31) R5(32)
R5(33) R5(34) R5(35) R5(36) R5(37) R5(38) R5(39) R5(40) R5(41) R5(42) R5(43) R5(44) R5(45) R5(46) R5(47) R5(48)
R5(49) R5(50) R5(51) R5(52) R5(53) R5(54) R5(55) R5(56) R5(57) R5(58) R5(59) R5(60) R5(61) R5(62) R5(63) R5(64)
R5(65) R5(66) R5(67) R5(68) R5(69) R5(70) R5(71) R5(72) R5(73) R5(74) R5(75) R5(76) R5(77) R5(78) R5(79) R5(80)
#define R5C(n) {"R5_" #n, R5_##n}

static const th_case_t cases[] = {
    {"R6a_switch_without_completion_restores", R6a_switch_without_completion_restores},
    {"R6b_failed_switch_still_restores", R6b_failed_switch_still_restores},
    {"R6c_switch_intent_only_no_restore", R6c_switch_intent_only_no_restore},
    {"R6d_start_without_completion_contains_and_stops", R6d_start_without_completion_contains_and_stops},
    {"R6e_late_switch_completion_ignored", R6e_late_switch_completion_ignored},
    {"R6f_terminal_waits_for_containment", R6f_terminal_waits_for_containment},
    {"R6g_not_applicable_not_emitted", R6g_not_applicable_not_emitted},
    {"R6h_restore_backend_mismatch_attention", R6h_restore_backend_mismatch_attention},
    {"R6i_stop_observes_running_failed", R6i_stop_observes_running_failed},
    {"rb_from_import_before_effect", rb_from_import_before_effect},
    {"rb_from_import_after_effect", rb_from_import_after_effect},
    {"rb_from_stage_after_effect", rb_from_stage_after_effect},
    {"rb_from_start_before_effect", rb_from_start_before_effect},
    {"rb_from_start_after_effect", rb_from_start_after_effect},
    {"rb_from_validate", rb_from_validate},
    {"rb_from_promote_before_switch_effect", rb_from_promote_before_switch_effect},
    {"rb_from_promote_after_switch_effect", rb_from_promote_after_switch_effect},
    {"rb_from_watch", rb_from_watch},
    {"rb_containment_unavailable_outcome_by_route_and_stop", rb_containment_unavailable_outcome_by_route_and_stop},
    {"rb_duplicate_and_conflicting_confirmations", rb_duplicate_and_conflicting_confirmations},
    {"rb_all_items_time_out", rb_all_items_time_out},
    R5C(01), R5C(02), R5C(03), R5C(04), R5C(05), R5C(06), R5C(07), R5C(08), R5C(09), R5C(10), R5C(11), R5C(12),
    R5C(13), R5C(14), R5C(15), R5C(16), R5C(17), R5C(18), R5C(19), R5C(20), R5C(21), R5C(22), R5C(23), R5C(24),
    R5C(25), R5C(26), R5C(27), R5C(28), R5C(29), R5C(30), R5C(31), R5C(32), R5C(33), R5C(34), R5C(35), R5C(36),
    R5C(37), R5C(38), R5C(39), R5C(40), R5C(41), R5C(42), R5C(43), R5C(44), R5C(45), R5C(46), R5C(47), R5C(48),
    R5C(49), R5C(50), R5C(51), R5C(52), R5C(53), R5C(54), R5C(55), R5C(56), R5C(57), R5C(58), R5C(59), R5C(60),
    R5C(61), R5C(62), R5C(63), R5C(64), R5C(65), R5C(66), R5C(67), R5C(68), R5C(69), R5C(70), R5C(71), R5C(72),
    R5C(73), R5C(74), R5C(75), R5C(76), R5C(77), R5C(78), R5C(79), R5C(80),
};

int main(void) { return th_run("test_core_rollback", cases, sizeof cases / sizeof cases[0]); }
