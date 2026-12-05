/* core/tests/test_core_evidence.c: evidence status, freshness and UNKNOWN timers (docs/SPEC.md §9, §10): the five
 * status rules, Q-1 (stale at age = max_age), Q-4 (UNKNOWN-valued samples never fresh), Q-5, Q-6, the per-signal
 * value rules, aggregation, the candidate-relevant set C versus all protected functions P, the hold-down reset, and
 * every UNKNOWN timer at t-1, t, t+1 and inside the [t, t + 5 ms] observation window of the 5 ms tick. */
#include "th.h"

static uint32_t st_of(uint32_t sig, uint32_t fn, int64_t now, uint32_t *reason)
{
    return core_signal_status(&T->st, sig, fn, now, reason);
}

static void ev_status_awaiting_then_never_published(void)
{
    core_manifest_t m = th_m1();
    uint32_t r;
    th_init_mirror();
    th_to_validate(&m); /* ready subscribed at 11000, max_age 1000 ms */
    CK(st_of(CORE_SIG_READY, 0, 11000, &r) == CORE_UNKNOWN && r == CORE_R_AWAITING_FIRST_SAMPLE);
    CK(st_of(CORE_SIG_READY, 0, 1010999, &r) == CORE_UNKNOWN && r == CORE_R_AWAITING_FIRST_SAMPLE);
    CK(st_of(CORE_SIG_READY, 0, 1011000, &r) == CORE_UNKNOWN && r == CORE_R_NEVER_PUBLISHED);
}
static void ev_status_pass_until_max_age_exclusive_q1(void)
{
    core_manifest_t m = th_m1();
    uint32_t r;
    th_init_mirror();
    th_to_validate(&m);
    S(20000, e_smp(CORE_SIG_FN, 0, 20000, 20, 0, 0));
    CK(st_of(CORE_SIG_FN, 0, 169999, &r) == CORE_PASS && r == CORE_R_NONE);
    CK(st_of(CORE_SIG_FN, 0, 170000, &r) == CORE_UNKNOWN && r == CORE_R_MISSING_HEARTBEAT);
    CK(st_of(CORE_SIG_FN, 0, 170001, &r) == CORE_UNKNOWN && r == CORE_R_MISSING_HEARTBEAT);
}
static void ev_status_stale_seen_reason(void)
{
    core_manifest_t m = th_m1();
    uint32_t r;
    th_init_mirror();
    th_to_validate(&m);
    S(20000, e_smp(CORE_SIG_FN, 0, 20000, 20, 0, 0));
    S(30000, e_smp(CORE_SIG_FN, 0, 20000, 20, 0, 0)); /* stale (ts <= last fresh) */
    CK(T->st.fn[0].stale_seen == 1);
    CK(st_of(CORE_SIG_FN, 0, 30000, &r) == CORE_PASS);  /* rule 2 still applies */
    CK(st_of(CORE_SIG_FN, 0, 170000, &r) == CORE_UNKNOWN && r == CORE_R_STALE_SAMPLE); /* rule 3 */
    /* never fresh: stale_seen gives stale_sample instead of never_published (rule 5) */
    th_init_mirror();
    th_to_validate(&m);
    S(12000, e_smp(CORE_SIG_READY, 0, 10000, CORE_READY, 0, 0)); /* ts < t_sub (11000): stale */
    CK(st_of(CORE_SIG_READY, 0, 1011000, &r) == CORE_UNKNOWN && r == CORE_R_STALE_SAMPLE);
}
static void ev_unknown_observation_overrides_fresh(void)
{
    core_manifest_t m = th_m1();
    uint32_t r;
    th_init_mirror();
    th_to_validate(&m);
    S(20000, e_smp(CORE_SIG_FN, 0, 20000, 20, 0, 0));
    S(30000, e_smp(CORE_SIG_FN, 0, 30000, 19, 0, 0)); /* incomplete window: UNKNOWN at once (rule 1) */
    CK(st_of(CORE_SIG_FN, 0, 30000, &r) == CORE_UNKNOWN && r == CORE_R_INCOMPLETE);
    CK(T->st.fn[0].last_fresh_us == 20000);
    S(40000, e_smp(CORE_SIG_FN, 0, 40000, 20, 0, 0)); /* a fresh PASS clears the observation */
    CK(st_of(CORE_SIG_FN, 0, 40000, &r) == CORE_PASS);
}
static void ev_unknown_samples_never_restart_timer_q4(void)
{
    core_manifest_t m = th_m1();
    int64_t t;
    th_init_mirror();
    th_to_validate(&m);
    th_all_pass(20000);
    S(20000, e_tick());
    for (t = 120000; t <= 500000; t += 100000) { /* incomplete windows keep arriving */
        S(t, e_smp(CORE_SIG_FN, 0, t, 19, 0, 0));
        S(t, e_tick());
        CK(T->st.state == CORE_VALIDATE);
    }
    S(520000, e_tick());
    CK(T->st.state == CORE_ROLLBACK && T->st.rb_reason == CORE_R_PROTECTED_EVIDENCE_UNKNOWN);
}
static void ev_late_pass_sample_is_stale(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_validate(&m);
    S(170000, e_smp(CORE_SIG_FN, 0, 20000, 20, 0, 0)); /* age 150 ms = max_age: stale on arrival */
    CK_LAST("AC * 0 J rec=9 tx=7 type=NOTE name=stale_sample ref=4\n");
    CK(T->st.fn[0].has_fresh == 0 && T->st.fn[0].stale_seen == 1);
    S(170000, e_smp(CORE_SIG_FN, 0, 20001, 20, 0, 0)); /* age 149999: fresh */
    CK_LAST("");
    CK(T->st.fn[0].has_fresh == 1);
}
static void ev_sample_before_subscription_is_stale(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_switch(&m); /* route re-subscribed at 1021000 */
    S(1021500, e_smp(CORE_SIG_ROUTE, 0, 1020999, CORE_OBSERVED, 1, 0));
    CK_LAST("AC * 0 J rec=11 tx=7 type=NOTE name=stale_sample ref=3\n");
}
static void ev_fn_window_miss_boundary(void)
{
    core_manifest_t m = th_m1();
    uint32_t r;
    th_init_mirror(); /* mirror: 2 misses allowed */
    th_to_validate(&m);
    S(20000, e_smp(CORE_SIG_FN, 0, 20000, 20, 2, 0));
    CK(st_of(CORE_SIG_FN, 0, 20000, &r) == CORE_PASS);
    S(30000, e_smp(CORE_SIG_FN, 0, 30000, 20, 3, 0));
    CK(st_of(CORE_SIG_FN, 0, 30000, &r) == CORE_FAIL);
    CK(T->st.fn[0].m1 == 3 && T->st.fn[0].m2 == 0 && T->st.fn[0].m3 == 20);
}
static void ev_fn_warning_budget(void)
{
    core_manifest_t m = th_m2();
    uint32_t r;
    th_init_lka(); /* LKA: warning budget 0 */
    th_to_validate(&m);
    S(20000, e_smp(CORE_SIG_FN, 0, 20000, 100, 0, 1));
    CK(st_of(CORE_SIG_FN, 0, 20000, &r) == CORE_FAIL && T->st.fn[0].m2 == 1);
    m = th_m1();
    th_init_mirror(); /* mirror: no warning budget */
    th_to_validate(&m);
    S(20000, e_smp(CORE_SIG_FN, 0, 20000, 20, 0, 20));
    CK(st_of(CORE_SIG_FN, 0, 20000, &r) == CORE_PASS);
}
static void ev_fn_incomplete_unknown_and_over_budget_fails_q5(void)
{
    core_manifest_t m = th_m1();
    uint32_t r;
    th_init_mirror();
    th_to_validate(&m);
    S(20000, e_smp(CORE_SIG_FN, 0, 20000, 19, 2, 0));
    CK(st_of(CORE_SIG_FN, 0, 20000, &r) == CORE_UNKNOWN && r == CORE_R_INCOMPLETE);
    S(30000, e_smp(CORE_SIG_FN, 0, 30000, 10, 3, 0));
    CK(st_of(CORE_SIG_FN, 0, 30000, &r) == CORE_FAIL);
}
static void ev_fn_invalid_counts_q6(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_validate(&m);
    S(20000, e_smp(CORE_SIG_FN, 0, 20000, 21, 0, 0)); /* more samples than the window holds */
    CK(th_note(CORE_N_INVALID_SAMPLE));
    S(21000, e_smp(CORE_SIG_FN, 0, 21000, 5, 6, 0)); /* late > samples */
    CK(th_note(CORE_N_INVALID_SAMPLE));
    S(22000, e_smp(CORE_SIG_FN, 0, 22000, 5, 0, 6)); /* warnings > samples */
    CK(th_note(CORE_N_INVALID_SAMPLE));
    CK(T->st.fn[0].has_fresh == 0 && T->st.fn[0].unk_obs == 0);
}
static void ev_priority_cap_boundary(void)
{
    core_manifest_t m = th_m1();
    uint32_t r;
    th_init_mirror();
    th_to_validate(&m);
    S(20000, e_smp(CORE_SIG_PRIORITY, 0, 20000, CORE_OBSERVED, 60, 0));
    CK(st_of(CORE_SIG_PRIORITY, 0, 20000, &r) == CORE_PASS);
    S(30000, e_smp(CORE_SIG_PRIORITY, 0, 30000, CORE_OBSERVED, 61, 0));
    CK(st_of(CORE_SIG_PRIORITY, 0, 30000, &r) == CORE_FAIL);
    CK(T->st.sig[CORE_SIG_PRIORITY].m1 == 61 && T->st.sig[CORE_SIG_PRIORITY].m2 == 60);
    S(40000, e_smp(CORE_SIG_PRIORITY, 0, 40000, CORE_SIG_UNAVAILABLE, 0, 0));
    CK(st_of(CORE_SIG_PRIORITY, 0, 40000, &r) == CORE_UNKNOWN && r == CORE_R_UNAVAILABLE);
    S(50000, e_smp(CORE_SIG_PRIORITY, 0, 50000, 2, 0, 0));
    CK(th_note(CORE_N_INVALID_SAMPLE));
}
static void ev_route_expected_backend(void)
{
    core_manifest_t m = th_m1();
    uint32_t r;
    th_init_mirror();
    th_to_validate(&m);
    S(20000, e_smp(CORE_SIG_ROUTE, 0, 20000, CORE_OBSERVED, CORE_BACKEND_PREV, 0));
    CK(st_of(CORE_SIG_ROUTE, 0, 20000, &r) == CORE_PASS);
    S(30000, e_smp(CORE_SIG_ROUTE, 0, 30000, CORE_OBSERVED, CORE_BACKEND_CAND, 0));
    CK(st_of(CORE_SIG_ROUTE, 0, 30000, &r) == CORE_FAIL);
    CK(T->st.sig[CORE_SIG_ROUTE].m1 == 2 && T->st.sig[CORE_SIG_ROUTE].m2 == 1);
    th_init_mirror();
    th_to_switch(&m);
    S(1021500, e_smp(CORE_SIG_ROUTE, 0, 1021500, CORE_OBSERVED, CORE_BACKEND_CAND, 0));
    CK(st_of(CORE_SIG_ROUTE, 0, 1021500, &r) == CORE_UNKNOWN && r == CORE_R_ROUTE_IN_TRANSITION);
    S(1022000, e_cmp(4, CORE_K_ROUTE_SWITCH, 1, CORE_BACKEND_CAND, 0, CORE_MODE_DRIVE, 5));
    S(1022500, e_smp(CORE_SIG_ROUTE, 0, 1022500, CORE_OBSERVED, CORE_BACKEND_CAND, 0));
    CK(st_of(CORE_SIG_ROUTE, 0, 1022500, &r) == CORE_PASS);
}
static void ev_route_unavailable_and_silent_after_rollback(void)
{
    core_manifest_t m = th_m1();
    uint32_t r;
    uint64_t n;
    th_init_mirror();
    th_to_validate(&m);
    S(20000, e_smp(CORE_SIG_ROUTE, 0, 20000, CORE_SIG_UNAVAILABLE, 0, 0));
    CK(st_of(CORE_SIG_ROUTE, 0, 20000, &r) == CORE_UNKNOWN && r == CORE_R_UNAVAILABLE);
    th_init_mirror();
    th_validate_rollback();
    n = T->st.ignored_events;
    S(31000, e_mode(CORE_MODE_PARKED, 9, 31000));
    CK_LAST("");
    S(31000, e_smp(CORE_SIG_ALIVE, 0, 31000, CORE_RUNNING, 0, 0));
    CK_LAST("");
    CK(T->st.ignored_events == n + 2 && T->st.mode_seq == 5 && T->st.ignored_notes == 0);
    S(32000, e_cmp(4, CORE_K_CONTAIN, 1, 0, 0, 0, 0));
    S(33000, e_cmp(5, CORE_K_STOP_GRACEFUL, 1, 0, 0, 0, 0));
    CK(T->st.state == CORE_ROLLED_BACK);
    S(34000, e_mode(CORE_MODE_PARKED, 9, 34000));
    CK_LAST("");
    CK(T->st.ignored_events == n + 3 && T->st.mode_seq == 5);
}
static void ev_ready_and_alive_codes(void)
{
    core_manifest_t m = th_m1();
    uint32_t r;
    th_init_mirror();
    th_to_validate(&m);
    S(20000, e_smp(CORE_SIG_READY, 0, 20000, CORE_NOT_READY, 0, 0));
    CK(st_of(CORE_SIG_READY, 0, 20000, &r) == CORE_UNKNOWN && r == CORE_R_NOT_READY);
    S(21000, e_smp(CORE_SIG_READY, 0, 21000, CORE_PROBE_TIMEOUT, 0, 0));
    CK(st_of(CORE_SIG_READY, 0, 21000, &r) == CORE_UNKNOWN && r == CORE_R_PROBE_TIMEOUT);
    S(22000, e_smp(CORE_SIG_READY, 0, 22000, 4, 0, 0));
    CK(th_note(CORE_N_INVALID_SAMPLE));
    S(23000, e_smp(CORE_SIG_ALIVE, 0, 23000, CORE_SIG_UNAVAILABLE, 0, 0));
    CK(st_of(CORE_SIG_ALIVE, 0, 23000, &r) == CORE_UNKNOWN && r == CORE_R_UNAVAILABLE);
    S(24000, e_smp(CORE_SIG_ALIVE, 0, 24000, CORE_NOT_RUNNING, 0, 0));
    CK(st_of(CORE_SIG_ALIVE, 0, 24000, &r) == CORE_FAIL && T->st.sig[CORE_SIG_ALIVE].m1 == 2);
    S(25000, e_smp(9, 0, 25000, 1, 0, 0));
    CK_LAST("AC * 0 J rec=10 tx=7 type=NOTE name=invalid_sample ref=9\n");
}
static void ev_aggregation(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_validate(&m);
    th_all_pass(20000);
    CK(core_set_status(&T->st, CORE_SET_P, 20000) == CORE_PASS);
    S(21000, e_smp(CORE_SIG_READY, 0, 21000, CORE_NOT_READY, 0, 0));
    CK(core_set_status(&T->st, CORE_SET_P, 21000) == CORE_UNKNOWN);
    S(22000, e_smp(CORE_SIG_ALIVE, 0, 22000, CORE_NOT_RUNNING, 0, 0));
    CK(core_set_status(&T->st, CORE_SET_P, 22000) == CORE_FAIL); /* FAIL dominates UNKNOWN */
}
static void ev_offcpu_blocks_promote_not_commit(void)
{
    core_manifest_t m = th_m1();
    int64_t t;
    th_init_both(); /* fn0 off-CPU */
    th_to_validate(&m);
    th_all_pass(20000);
    S(20000, e_tick());
    for (t = 120000; t <= 1020000; t += 100000) /* fn0 never again: P is not all PASS */
        S(t, e_smp(CORE_SIG_FN, 1, t, 20, 0, 0));
    th_all_pass(1020000); /* every member of P fresh again only now: the hold restarts here */
    S(1020000, e_tick());
    CK(T->st.state == CORE_VALIDATE && T->st.hold_since_us == 1020000);
    /* WATCH: an off-CPU UNKNOWN does not block COMMITTED */
    th_init_both();
    th_to_watch(&m);
    th_all_pass(1120000);
    S(1120000, e_tick());
    for (t = 1220000; t <= 2120000; t += 100000) {
        if (t == 1620000) {
            S(t, e_smp(CORE_SIG_READY, 0, t, 1, 0, 0));
            S(t, e_smp(CORE_SIG_ALIVE, 0, t, 1, 0, 0));
            S(t, e_smp(CORE_SIG_PRIORITY, 0, t, 1, 10, 0));
            S(t, e_smp(CORE_SIG_ROUTE, 0, t, 1, 2, 0));
        }
        S(t, e_smp(CORE_SIG_FN, 1, t, 20, 0, 0));
    }
    S(2120000, e_tick());
    CK_LAST("ST * WATCH COMMITTED\n"
            "AC * 0 J rec=12 tx=7 type=NOTE name=offcpu_not_pass ref=0\n"
            "AC * 1 J rec=13 tx=7 type=DECISION name=commit pass_us=1000000 offcpu=1 ignored=0 suppressed=0\n"
            "AC * 2 J rec=14 tx=7 type=INTENT name=remove_previous aid=5\n");
}
static void ev_hold_down_restarts_after_reset(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_validate(&m);
    th_feed(20000, 20000);
    S(20000, e_tick());
    th_feed(120000, 500000);
    S(500000, e_smp(CORE_SIG_ALIVE, 0, 500000, CORE_SIG_UNAVAILABLE, 0, 0));
    CK(T->st.hold_set == 0);
    th_feed(600000, 600000);
    S(600000, e_tick());
    CK(T->st.hold_set == 1 && T->st.hold_since_us == 600000);
    th_feed(700000, 1020000);
    S(1020000, e_tick());
    CK(T->st.state == CORE_VALIDATE);
    th_feed(1120000, 1600000);
    S(1600000, e_tick());
    CK(T->st.state == CORE_PROMOTE);
    CK(th_j(CORE_J_DECISION, CORE_D_PROMOTE) != NULL && th_j(CORE_J_DECISION, CORE_D_PROMOTE)->j.dur_us == 1000000);
}

/* UNKNOWN timers at t-1, t, t+1 (inclusive >=) */
typedef void (*setup_fn)(void);
static int64_t g_t0, g_x; /* timer origin and threshold of the running setup */
static uint32_t g_reason, g_state;

static void timer_case(setup_fn setup, int64_t delta, int expect_rollback)
{
    setup();
    S(g_t0 + g_x + delta, e_tick());
    if (expect_rollback)
        CK(T->st.state == CORE_ROLLBACK && T->st.rb_reason == g_reason);
    else
        CK(T->st.state == g_state);
}
static void timer_triple(setup_fn setup)
{
    timer_case(setup, -1, 0);
    timer_case(setup, 0, 1);
    timer_case(setup, 1, 1);
}
/* the 5 ms tick: the first tick at or after the threshold lies in [t0 + X, t0 + X + 5 ms] and fires; the one
 * before it does not */
static void timer_tick_window(setup_fn setup, int64_t phase)
{
    int64_t t, first = -1;
    setup();
    for (t = T->now + phase; t <= g_t0 + g_x + 5000; t += 5000) {
        S(t, e_tick());
        if (T->st.state == CORE_ROLLBACK) {
            first = t;
            break;
        }
    }
    CK(first >= g_t0 + g_x && first <= g_t0 + g_x + 5000);
    CK(T->st.rb_reason == g_reason);
}
static void setup_colocated_validate(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_validate(&m);
    th_all_pass(20000);
    g_t0 = 20000; g_x = 500000; g_reason = CORE_R_PROTECTED_EVIDENCE_UNKNOWN; g_state = CORE_VALIDATE;
}
static void setup_colocated_watch(void)
{
    core_manifest_t m = th_m1();
    th_init_mirror();
    th_to_watch(&m); /* fn last fresh 1020000 */
    g_t0 = 1020000; g_x = 500000; g_reason = CORE_R_PROTECTED_EVIDENCE_UNKNOWN; g_state = CORE_WATCH;
}
static void setup_offcpu_validate(void)
{
    core_manifest_t m = th_m1();
    int64_t t;
    m.evidence_timeout_s = 2;
    th_init_both();
    th_to_validate(&m);
    for (t = 20000; t <= 1920000; t += 100000) {
        if ((t - 20000) % 500000 == 0) {
            S(t, e_smp(CORE_SIG_READY, 0, t, 1, 0, 0));
            S(t, e_smp(CORE_SIG_ALIVE, 0, t, 1, 0, 0));
            S(t, e_smp(CORE_SIG_PRIORITY, 0, t, 1, 10, 0));
            S(t, e_smp(CORE_SIG_ROUTE, 0, t, 1, 1, 0));
        }
        S(t, e_smp(CORE_SIG_FN, 1, t, 20, 0, 0));
    }
    S(1990000, e_smp(CORE_SIG_FN, 1, 1990000, 20, 0, 0));
    g_t0 = 0; g_x = 2000000; g_reason = CORE_R_OFFCPU_PROTECTED_UNKNOWN; g_state = CORE_VALIDATE;
}
static void setup_readiness(void)
{
    core_manifest_t m = th_m1();
    int64_t t;
    m.readiness_timeout_s = 2;
    th_init_mirror();
    th_to_validate(&m);
    for (t = 20000; t <= 2000000; t += 100000) {
        if ((t - 20000) % 500000 == 0) {
            S(t, e_smp(CORE_SIG_ALIVE, 0, t, 1, 0, 0));
            S(t, e_smp(CORE_SIG_PRIORITY, 0, t, 1, 10, 0));
            S(t, e_smp(CORE_SIG_ROUTE, 0, t, 1, 1, 0));
        }
        S(t, e_smp(CORE_SIG_FN, 0, t, 20, 0, 0));
    }
    g_t0 = 11000; g_x = 2000000; g_reason = CORE_R_READINESS_TIMEOUT; g_state = CORE_VALIDATE;
}
static void setup_other_evidence(void)
{
    core_manifest_t m = th_m1();
    int64_t t;
    m.evidence_timeout_s = 2;
    th_init_mirror();
    th_to_validate(&m);
    for (t = 20000; t <= 2000000; t += 100000) {
        if ((t - 20000) % 500000 == 0) {
            S(t, e_smp(CORE_SIG_READY, 0, t, 1, 0, 0));
            S(t, e_smp(CORE_SIG_PRIORITY, 0, t, 1, 10, 0));
            S(t, e_smp(CORE_SIG_ROUTE, 0, t, 1, 1, 0));
        }
        S(t, e_smp(CORE_SIG_FN, 0, t, 20, 0, 0));
    }
    /* candidate_alive is never sampled; its timer origin is the candidate evidence epoch at VALIDATE entry (T-17,
     * 11000; Q-42 decided, SPEC §9.2). B1 used the START subscription (T-16, 8000); only the origin moved. */
    g_t0 = 11000; g_x = 2000000; g_reason = CORE_R_EVIDENCE_UNAVAILABLE; g_state = CORE_VALIDATE;
}
static void setup_watch_evidence(void)
{
    core_manifest_t m = th_m1();
    int64_t t;
    th_init_mirror();
    th_to_watch(&m); /* ready/alive/priority last fresh 620000 */
    for (t = 1120000; t <= 5520000; t += 100000)
        S(t, e_smp(CORE_SIG_FN, 0, t, 20, 0, 0));
    g_t0 = 620000; g_x = 5000000; g_reason = CORE_R_WATCH_EVIDENCE_UNAVAILABLE; g_state = CORE_WATCH;
}
static void ev_timer_colocated_validate(void) { timer_triple(setup_colocated_validate); timer_tick_window(setup_colocated_validate, 3000); }
static void ev_timer_colocated_watch(void) { timer_triple(setup_colocated_watch); timer_tick_window(setup_colocated_watch, 2000); }
static void ev_timer_offcpu_validate(void) { timer_triple(setup_offcpu_validate); timer_tick_window(setup_offcpu_validate, 4999); }
static void ev_timer_readiness(void) { timer_triple(setup_readiness); timer_tick_window(setup_readiness, 1); }
static void ev_timer_other_evidence(void) { timer_triple(setup_other_evidence); timer_tick_window(setup_other_evidence, 2500); }
static void ev_timer_watch_evidence(void) { timer_triple(setup_watch_evidence); timer_tick_window(setup_watch_evidence, 4000); }
static void ev_timer_stale_threshold(void)
{
    core_manifest_t m = th_m1();
    uint32_t r;
    th_init_lka(); /* LKA max_age 30 ms */
    m = th_m2();
    th_to_validate(&m);
    S(20000, e_smp(CORE_SIG_FN, 0, 20000, 100, 0, 0));
    CK(st_of(CORE_SIG_FN, 0, 49999, &r) == CORE_PASS);
    CK(st_of(CORE_SIG_FN, 0, 50000, &r) == CORE_UNKNOWN);
    CK(st_of(CORE_SIG_FN, 0, 50001, &r) == CORE_UNKNOWN);
    CK(core_signal_elapsed(&T->st, CORE_SIG_FN, 0, 50000) == 30000);
}

static const th_case_t cases[] = {
    {"ev_status_awaiting_then_never_published", ev_status_awaiting_then_never_published},
    {"ev_status_pass_until_max_age_exclusive_q1", ev_status_pass_until_max_age_exclusive_q1},
    {"ev_status_stale_seen_reason", ev_status_stale_seen_reason},
    {"ev_unknown_observation_overrides_fresh", ev_unknown_observation_overrides_fresh},
    {"ev_unknown_samples_never_restart_timer_q4", ev_unknown_samples_never_restart_timer_q4},
    {"ev_late_pass_sample_is_stale", ev_late_pass_sample_is_stale},
    {"ev_sample_before_subscription_is_stale", ev_sample_before_subscription_is_stale},
    {"ev_fn_window_miss_boundary", ev_fn_window_miss_boundary},
    {"ev_fn_warning_budget", ev_fn_warning_budget},
    {"ev_fn_incomplete_unknown_and_over_budget_fails_q5", ev_fn_incomplete_unknown_and_over_budget_fails_q5},
    {"ev_fn_invalid_counts_q6", ev_fn_invalid_counts_q6},
    {"ev_priority_cap_boundary", ev_priority_cap_boundary},
    {"ev_route_expected_backend", ev_route_expected_backend},
    {"ev_route_unavailable_and_silent_after_rollback", ev_route_unavailable_and_silent_after_rollback},
    {"ev_ready_and_alive_codes", ev_ready_and_alive_codes},
    {"ev_aggregation", ev_aggregation},
    {"ev_offcpu_blocks_promote_not_commit", ev_offcpu_blocks_promote_not_commit},
    {"ev_hold_down_restarts_after_reset", ev_hold_down_restarts_after_reset},
    {"ev_timer_colocated_validate", ev_timer_colocated_validate},
    {"ev_timer_colocated_watch", ev_timer_colocated_watch},
    {"ev_timer_offcpu_validate", ev_timer_offcpu_validate},
    {"ev_timer_readiness", ev_timer_readiness},
    {"ev_timer_other_evidence", ev_timer_other_evidence},
    {"ev_timer_watch_evidence", ev_timer_watch_evidence},
    {"ev_timer_stale_threshold", ev_timer_stale_threshold},
};

int main(void) { return th_run("test_core_evidence", cases, sizeof cases / sizeof cases[0]); }
