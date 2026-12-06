/* core/tests/test_core_invariants.c: the invariant API of SPEC §13 and docs/INVARIANTS.md. Three-valued results;
 * a NOT_EVALUABLE result never counts as a pass; complete == 0 in B1 (BI-7, BI-9, BI-10, BI-12 are not core
 * executable). Each CORE-EXECUTABLE invariant has a PASS case from a real step and a FAIL case from a forged
 * snapshot; BI-1 and BI-11 are NOT_EVALUABLE without an observed world. Every step of the SPEC §14 examples
 * must give fail == 0. */
#include "th.h"

static core_state_t before_st, after_st;
static core_event_t ev_saved;
static core_output_t out_saved;
static int64_t now_saved;

/* deliver one event and keep (before, event, now, output, after) */
static void step_keep(int64_t now, core_event_t e)
{
    before_st = T->st;
    CK(S(now, e) == CORE_OK);
    after_st = T->st;
    ev_saved = e;
    out_saved = T->out;
    now_saved = now;
}
static core_snapshot_t snap(const core_world_t *w)
{
    core_snapshot_t s;
    s.before = &before_st;
    s.after = &after_st;
    s.event = &ev_saved;
    s.now_us = now_saved;
    s.output = &out_saved;
    s.world = w;
    s.recovery = NULL; /* C-11: a core_step snapshot */
    return s;
}
static uint32_t inv(uint32_t bi, const core_snapshot_t *s, uint32_t want_reason)
{
    uint32_t r = 0xFFu, v = core_invariant(bi, s, &r);
    if (want_reason != 0xFFFFu)
        CK(r == want_reason);
    return v;
}
#define ANY 0xFFFFu

/* ---- classification and the summary ---- */
static void inv_classification_table(void)
{
    static const char *const want[14] = {"?", "CORE-EXECUTABLE", "CORE-EXECUTABLE", "CORE-EXECUTABLE",
                                         "CORE-EXECUTABLE", "CORE-EXECUTABLE", "CORE-EXECUTABLE", "CORE-EXECUTABLE", /* BI-7 since C-11 */
                                         "CORE-EXECUTABLE", "EXTERNAL", "EXTERNAL", "CORE-EXECUTABLE", "EXTERNAL",
                                         "CORE-EXECUTABLE"};
    uint32_t i;
    for (i = 0; i < 14; i++)
        CK_STR(core_invariant_class(i), want[i]);
    CK_STR(core_invariant_class(14), "?");
}
static void inv_not_evaluable_in_core(void)
{
    core_manifest_t m = th_m1();
    core_snapshot_t s;
    th_init_mirror();
    th_to_check(&m);
    step_keep(2000, e_check(1, 1, 1, CORE_MODE_DRIVE, 5, 1500));
    s = snap(NULL);
    CK(inv(7, &s, CORE_IR_NO_RECOVERY) == CORE_INV_NOT_EVALUABLE); /* C-11: BI-7 only on a recovery step */
    CK(inv(9, &s, CORE_IR_EXTERNAL) == CORE_INV_NOT_EVALUABLE);
    CK(inv(10, &s, CORE_IR_EXTERNAL) == CORE_INV_NOT_EVALUABLE);
    CK(inv(12, &s, CORE_IR_EXTERNAL) == CORE_INV_NOT_EVALUABLE);
    CK(inv(1, &s, CORE_IR_NO_WORLD) == CORE_INV_NOT_EVALUABLE);
    CK(inv(11, &s, CORE_IR_NO_WORLD) == CORE_INV_NOT_EVALUABLE);
}
static void inv_bad_id_and_missing_step(void)
{
    core_snapshot_t s;
    uint32_t r = 0;
    memset(&s, 0, sizeof s);
    CK(inv(0, &s, CORE_IR_BAD_ID) == CORE_INV_NOT_EVALUABLE);
    CK(inv(14, &s, CORE_IR_BAD_ID) == CORE_INV_NOT_EVALUABLE);
    CK(core_invariant(2, NULL, &r) == CORE_INV_NOT_EVALUABLE && r == CORE_IR_NO_STEP);
    CK(core_invariant(13, &s, NULL) == CORE_INV_NOT_EVALUABLE); /* NULL reason pointer allowed */
    CK(inv(13, &s, CORE_IR_NO_STEP) == CORE_INV_NOT_EVALUABLE);
}
static void inv_summary_never_complete_in_b1(void)
{
    core_manifest_t m = th_m1();
    core_world_t w;
    core_snapshot_t s;
    core_inv_summary_t sum;
    uint32_t i, p = 0, f = 0, n = 0;
    memset(&w, 0, sizeof w);
    w.present = 1;
    w.authoritative_prev = 1;
    th_init_mirror();
    th_to_check(&m);
    step_keep(2000, e_check(1, 1, 1, CORE_MODE_DRIVE, 5, 1500));
    s = snap(&w);
    core_invariants_all(&s, &sum);
    for (i = 1; i <= 13; i++) {
        p += sum.result[i] == CORE_INV_PASS;
        f += sum.result[i] == CORE_INV_FAIL;
        n += sum.result[i] == CORE_INV_NOT_EVALUABLE;
    }
    CK(sum.pass == p && sum.fail == f && sum.not_evaluable == n && p + f + n == 13);
    CK(sum.fail == 0 && sum.pass == 9 && sum.not_evaluable == 4);
    CK(sum.complete == 0 && sum.verified == 0);
    /* a stub is never a pass: BI-9, BI-10, BI-12 and (outside a recovery step, C-11) BI-7 stay NOT_EVALUABLE */
    CK(sum.result[7] == CORE_INV_NOT_EVALUABLE && sum.result[9] == CORE_INV_NOT_EVALUABLE &&
       sum.result[10] == CORE_INV_NOT_EVALUABLE && sum.result[12] == CORE_INV_NOT_EVALUABLE);
    s = snap(NULL);
    core_invariants_all(&s, &sum);
    CK(sum.not_evaluable == 6 && sum.pass == 7 && sum.complete == 0 && sum.verified == 0);
}

/* ---- BI-1 (observed world) ---- */
static void inv_bi1_world(void)
{
    core_world_t w;
    core_snapshot_t s;
    memset(&s, 0, sizeof s);
    s.world = &w;
    memset(&w, 0, sizeof w);
    w.present = 1;
    w.authoritative_prev = 1;
    CK(inv(1, &s, CORE_IR_OK) == CORE_INV_PASS);
    w.authoritative_prev = 0;
    w.authoritative_cand = 1;
    CK(inv(1, &s, CORE_IR_OK) == CORE_INV_PASS);
    w.authoritative_prev = 1;
    CK(inv(1, &s, CORE_IR_TWO_AUTHORITATIVE) == CORE_INV_FAIL);
    w.authoritative_prev = w.authoritative_cand = 0;
    CK(inv(1, &s, CORE_IR_NONE_AUTHORITATIVE) == CORE_INV_FAIL);
    w.proxy_closed = 1;
    CK(inv(1, &s, CORE_IR_OK) == CORE_INV_PASS);
    w.proxy_closed = 0;
    w.authoritative_cand = 1;
    w.old_backend_open_connections = 3;
    w.drain_limit_us = 1000;
    w.drain_elapsed_us = 1000;
    CK(inv(1, &s, CORE_IR_OK) == CORE_INV_PASS);
    w.drain_elapsed_us = 1001;
    CK(inv(1, &s, CORE_IR_DRAIN_EXCEEDED) == CORE_INV_FAIL);
    w.present = 0;
    CK(inv(1, &s, CORE_IR_NO_WORLD) == CORE_INV_NOT_EVALUABLE);
}

/* the promote step of Example 1 (step 32) */
static void promote_step(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_validate(&m);
    th_feed(20000, 20000);
    S(20000, e_tick());
    th_feed(120000, 1020000);
    step_keep(1020000, e_tick());
    CK(th_j(CORE_J_DECISION, CORE_D_PROMOTE) != NULL);
}
static void inv_bi2_promote(void)
{
    core_snapshot_t s;
    promote_step();
    s = snap(NULL);
    CK(inv(2, &s, CORE_IR_OK) == CORE_INV_PASS);
    after_st.promote_hold_since_us = 1020000 - 999999;
    CK(inv(2, &s, CORE_IR_PROMOTE_HOLD_SHORT) == CORE_INV_FAIL);
    promote_step();
    after_st.fn[0].last_fresh_us = 1020000 - 150000; /* age = max_age: stale (Q-1) */
    s = snap(NULL);
    CK(inv(2, &s, CORE_IR_PROMOTE_NOT_ALL_PASS) == CORE_INV_FAIL);
}
static void inv_bi3_unknown_to_pass(void)
{
    core_manifest_t m = th_m1();
    core_snapshot_t s;
    th_init_mirror();
    th_to_validate(&m);
    step_keep(20000, e_smp(CORE_SIG_FN, 0, 20000, 20, 0, 0)); /* UNKNOWN (awaiting_first_sample) -> PASS by its own sample */
    s = snap(NULL);
    CK(inv(3, &s, CORE_IR_OK) == CORE_INV_PASS);
    step_keep(20000, e_tick());
    before_st.fn[0].has_fresh = 0; /* forged: UNKNOWN before, PASS after, event not a sample of it */
    s = snap(NULL);
    CK(inv(3, &s, CORE_IR_UNKNOWN_TO_PASS_WITHOUT_SAMPLE) == CORE_INV_FAIL);
    ev_saved = e_smp(CORE_SIG_READY, 0, 20000, CORE_READY, 0, 0); /* a sample of another signal */
    CK(inv(3, &s, CORE_IR_UNKNOWN_TO_PASS_WITHOUT_SAMPLE) == CORE_INV_FAIL);
}
static void commit_and_remove(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_watch(&m);
    th_feed(1120000, 1120000);
    S(1120000, e_tick());
    th_feed(1220000, 2120000);
    S(2120000, e_tick());
    step_keep(2121000, e_jd(13));
    CK(th_eff(CORE_K_REMOVE_PREVIOUS) != NULL);
}
static void inv_bi4_remove_previous(void)
{
    core_snapshot_t s;
    commit_and_remove();
    s = snap(NULL);
    CK(inv(4, &s, CORE_IR_OK) == CORE_INV_PASS);
    after_st.durable_upto = after_st.term_rec - 1;
    CK(inv(4, &s, CORE_IR_REMOVE_BEFORE_COMMIT_DURABLE) == CORE_INV_FAIL);
    commit_and_remove();
    after_st.state = CORE_WATCH;
    s = snap(NULL);
    CK(inv(4, &s, CORE_IR_REMOVE_BEFORE_COMMIT_DURABLE) == CORE_INV_FAIL);
}
static void inv_bi5_route_confirmation(void)
{
    core_manifest_t m = th_m1();
    core_snapshot_t s;
    th_init_mirror();
    th_to_switch(&m);
    step_keep(1022000, e_cmp(4, CORE_K_ROUTE_SWITCH, 1, CORE_BACKEND_CAND, 0, CORE_MODE_DRIVE, 5));
    s = snap(NULL);
    CK(inv(5, &s, CORE_IR_OK) == CORE_INV_PASS);
    ev_saved.backend = CORE_BACKEND_PREV; /* forged: DONE ok without a CAND confirmation */
    CK(inv(5, &s, CORE_IR_SWITCH_OK_WITHOUT_CONFIRMATION) == CORE_INV_FAIL);
    ev_saved = e_tick();
    CK(inv(5, &s, CORE_IR_SWITCH_OK_WITHOUT_CONFIRMATION) == CORE_INV_FAIL);
    step_keep(1023000, e_jd(11));
    s = snap(NULL);
    CK(th_rep(CORE_REP_PROMOTION_SUCCESSFUL) != NULL);
    CK(inv(5, &s, CORE_IR_OK) == CORE_INV_PASS);
    after_st.durable_upto = 10;
    CK(inv(5, &s, CORE_IR_PROMOTION_REPORTED_UNDURABLE) == CORE_INV_FAIL);
}
static void inv_bi6_reports(void)
{
    core_snapshot_t s;
    commit_and_remove();
    s = snap(NULL);
    CK(th_rep(CORE_REP_COMMITTED) != NULL);
    CK(inv(6, &s, CORE_IR_OK) == CORE_INV_PASS);
    after_st.journal_broken = 1;
    CK(inv(6, &s, CORE_IR_REPORT_UNDURABLE) == CORE_INV_FAIL);
    after_st.journal_broken = 0;
    after_st.durable_upto = 11;
    CK(inv(6, &s, CORE_IR_REPORT_UNDURABLE) == CORE_INV_FAIL);
}
static void inv_bi8_fail_closed(void)
{
    core_snapshot_t s;
    promote_step();
    s = snap(NULL);
    CK(inv(8, &s, CORE_IR_OK) == CORE_INV_PASS);
    before_st.fn[0].last_fresh_us = 0; /* forged: P not all PASS before the promoting TICK */
    before_st.fn[0].has_fresh = 0;
    CK(inv(8, &s, CORE_IR_FAILED_TRANSITION_ADVANCED) == CORE_INV_FAIL);
    promote_step();
    ev_saved = e_jf(9); /* forged: a journal failure accepted in the promoting step */
    after_st.journal_broken = 1;
    s = snap(NULL);
    CK(inv(8, &s, CORE_IR_FAILED_TRANSITION_ADVANCED) == CORE_INV_FAIL);
}
static void forge_promote(void)
{
    core_action_t *a = &out_saved.act[out_saved.n_act++];
    memset(a, 0, sizeof *a);
    a->cls = CORE_ACT_J;
    a->j.type = CORE_J_DECISION;
    a->j.name = CORE_D_PROMOTE;
}
static void inv_bi8_failed_and_timed_out_forward(void)
{
    core_manifest_t m = th_m1();
    core_snapshot_t s;
    core_inv_summary_t sum;
    th_init_mirror();
    th_to_import_effect(&m);
    step_keep(4000, e_cmp(1, CORE_K_IMPORT, 2, 0, 0, 0, 0)); /* failed forward completion */
    s = snap(NULL);
    CK(inv(8, &s, CORE_IR_OK) == CORE_INV_PASS);
    forge_promote();
    CK(inv(8, &s, CORE_IR_FAILED_TRANSITION_ADVANCED) == CORE_INV_FAIL);
    core_invariants_all(&s, &sum);
    CK(sum.fail >= 1 && sum.result[8] == CORE_INV_FAIL && sum.verified == 0 && sum.complete == 0);
    CK(sum.pass + sum.fail + sum.not_evaluable == 13);
    th_init_mirror();
    th_to_import_effect(&m);
    step_keep(5003000, e_tick()); /* the import deadline: DONE timeout */
    s = snap(NULL);
    CK(inv(8, &s, CORE_IR_OK) == CORE_INV_PASS);
    after_st.state = CORE_PROMOTE; /* forged: the timed-out step entered PROMOTE */
    CK(inv(8, &s, CORE_IR_FAILED_TRANSITION_ADVANCED) == CORE_INV_FAIL);
}
static void inv_bi11_world_terminal(void)
{
    core_world_t w;
    core_snapshot_t s;
    th_init_mirror();
    th_validate_rollback();
    step_keep(31000, e_cmp(4, CORE_K_CONTAIN, 1, 0, 0, 0, 0));
    step_keep(32000, e_cmp(5, CORE_K_STOP_GRACEFUL, 1, 0, 0, 0, 0));
    CK(after_st.state == CORE_ROLLED_BACK);
    memset(&w, 0, sizeof w);
    w.present = 1;
    w.authoritative_prev = 1;
    s = snap(&w);
    CK(inv(11, &s, CORE_IR_OK) == CORE_INV_PASS);
    w.candidate_running = 1;
    CK(inv(11, &s, CORE_IR_ROLLED_BACK_WORLD_MISMATCH) == CORE_INV_FAIL);
    w.candidate_running = 0;
    w.authoritative_prev = 0;
    w.authoritative_cand = 1;
    CK(inv(11, &s, CORE_IR_ROLLED_BACK_WORLD_MISMATCH) == CORE_INV_FAIL);
    /* ATTENTION: Example 3 (route failed, candidate stopped) */
    th_init_mirror();
    th_watch_rollback();
    S(1151000, e_cmp(6, CORE_K_ROUTE_RESTORE, 1, CORE_BACKEND_CAND, 0, 0, 0));
    S(1152000, e_cmp(5, CORE_K_CONTAIN, 1, 0, 0, 0, 0));
    S(1153000, e_cmp(7, CORE_K_STOP_GRACEFUL, 1, 0, 1, 0, 0));
    step_keep(1160000, e_cmp(8, CORE_K_STOP_FORCED, 1, 0, 0, 0, 0));
    CK(after_st.state == CORE_ATTENTION);
    memset(&w, 0, sizeof w);
    w.present = 1;
    w.authoritative_cand = 1;
    s = snap(&w);
    CK(inv(11, &s, CORE_IR_OK) == CORE_INV_PASS);
    w.authoritative_cand = 0;
    w.authoritative_prev = 1; /* world restored, but the record says route_not_restored */
    CK(inv(11, &s, CORE_IR_ATTENTION_SHORTFALL_MISMATCH) == CORE_INV_FAIL);
    w.authoritative_prev = 0;
    w.authoritative_cand = 1;
    w.candidate_running = 1; /* candidate running, but no candidate_not_stopped in the record */
    CK(inv(11, &s, CORE_IR_ATTENTION_SHORTFALL_MISMATCH) == CORE_INV_FAIL);
    /* not terminal: PASS */
    {
        core_manifest_t m = th_m1();
        th_init_mirror();
        th_to_check(&m);
    }
    step_keep(1500, e_tick());
    s = snap(&w);
    CK(inv(11, &s, CORE_IR_OK) == CORE_INV_PASS);
}
static void inv_bi13_check_before_effect(void)
{
    core_manifest_t m = th_m1();
    core_snapshot_t s;
    th_init_mirror();
    th_to_import(&m);
    step_keep(3000, e_jd(3));
    CK(th_eff(CORE_K_IMPORT) != NULL);
    s = snap(NULL);
    CK(inv(13, &s, CORE_IR_OK) == CORE_INV_PASS);
    after_st.check_passed = 0;
    CK(inv(13, &s, CORE_IR_EFFECT_WITHOUT_CHECK) == CORE_INV_FAIL);
    after_st.check_passed = 1;
    after_st.check_passed_rec = 0;
    CK(inv(13, &s, CORE_IR_EFFECT_WITHOUT_CHECK) == CORE_INV_FAIL);
}

/* ---- every step of the SPEC §14 examples: fail == 0 ---- */
static core_world_t *hook_world;
static uint32_t hook_steps, hook_fail, hook_pass_total;
static void inv_hook(const core_state_t *before, const core_event_t *ev, int64_t now)
{
    core_snapshot_t s;
    core_inv_summary_t sum;
    s.before = before;
    s.after = &T->st;
    s.event = ev;
    s.now_us = now;
    s.output = &T->out;
    s.world = hook_world;
    s.recovery = NULL; /* C-11: a core_step snapshot */
    core_invariants_all(&s, &sum);
    hook_steps++;
    hook_fail += sum.fail;
    hook_pass_total += sum.pass;
    if (sum.fail) {
        uint32_t i;
        for (i = 1; i <= 13; i++)
            if (sum.result[i] == CORE_INV_FAIL)
                printf("    BI-%u FAIL at step %llu reason %u\n", i, (unsigned long long)T->st.step_count,
                       sum.reason[i]);
    }
    CK(sum.complete == 0 && sum.verified == 0);
}
static void inv_examples_every_step_no_failure(void)
{
    core_manifest_t m = th_m1();
    core_world_t w;
    hook_steps = hook_fail = hook_pass_total = 0;
    hook_world = NULL;
    th_hook = inv_hook;
    /* Example 1 */
    th_init_mirror();
    th_to_watch(&m);
    th_feed(1120000, 1120000);
    S(1120000, e_tick());
    th_feed(1220000, 2120000);
    S(2120000, e_tick());
    S(2121000, e_jd(13));
    S(2122000, e_cmp(5, CORE_K_REMOVE_PREVIOUS, 1, 0, 0, 0, 0));
    S(2123000, e_jd(14));
    CK(T->st.state == CORE_COMMITTED);
    /* Example 2 (world after the rollback: previous authoritative, candidate stopped) */
    memset(&w, 0, sizeof w);
    w.present = 1;
    w.authoritative_prev = 1;
    hook_world = &w;
    m = th_m2();
    th_init_lka();
    th_to_validate(&m);
    S(20000, e_smp(CORE_SIG_FN, 0, 20000, 100, 3, 0));
    S(20000, e_tick());
    S(21000, e_cmp(4, CORE_K_CONTAIN, 1, 0, 0, 0, 0));
    S(22000, e_cmp(5, CORE_K_STOP_GRACEFUL, 1, 0, 0, 0, 0));
    S(23000, e_jd(12));
    CK(T->st.state == CORE_ROLLED_BACK);
    /* Example 3 (world: candidate still authoritative, candidate stopped) */
    hook_world = NULL;
    th_init_mirror();
    th_watch_rollback();
    S(1151000, e_cmp(6, CORE_K_ROUTE_RESTORE, 1, CORE_BACKEND_CAND, 0, 0, 0));
    S(1152000, e_cmp(5, CORE_K_CONTAIN, 1, 0, 0, 0, 0));
    S(1153000, e_cmp(7, CORE_K_STOP_GRACEFUL, 1, 0, 1, 0, 0));
    memset(&w, 0, sizeof w);
    w.present = 1;
    w.authoritative_cand = 1;
    hook_world = &w;
    S(1160000, e_cmp(8, CORE_K_STOP_FORCED, 1, 0, 0, 0, 0));
    S(1161000, e_jd(17));
    CK(T->st.state == CORE_ATTENTION);
    th_hook = NULL;
    hook_world = NULL;
    CK(hook_steps > 100 && hook_fail == 0 && hook_pass_total > 0);
    printf("    invariant summary over %u example steps: fail=%u\n", hook_steps, hook_fail);
}

static const th_case_t cases[] = {
    {"inv_classification_table", inv_classification_table},
    {"inv_not_evaluable_in_core", inv_not_evaluable_in_core},
    {"inv_bad_id_and_missing_step", inv_bad_id_and_missing_step},
    {"inv_summary_never_complete_in_b1", inv_summary_never_complete_in_b1},
    {"inv_bi1_world", inv_bi1_world},
    {"inv_bi2_promote", inv_bi2_promote},
    {"inv_bi3_unknown_to_pass", inv_bi3_unknown_to_pass},
    {"inv_bi4_remove_previous", inv_bi4_remove_previous},
    {"inv_bi5_route_confirmation", inv_bi5_route_confirmation},
    {"inv_bi6_reports", inv_bi6_reports},
    {"inv_bi8_fail_closed", inv_bi8_fail_closed},
    {"inv_bi8_failed_and_timed_out_forward", inv_bi8_failed_and_timed_out_forward},
    {"inv_bi11_world_terminal", inv_bi11_world_terminal},
    {"inv_bi13_check_before_effect", inv_bi13_check_before_effect},
    {"inv_examples_every_step_no_failure", inv_examples_every_step_no_failure},
};

int main(void) { return th_run("test_core_invariants", cases, sizeof cases / sizeof cases[0]); }
