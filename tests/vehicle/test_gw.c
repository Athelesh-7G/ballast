/* actuator_gw logic tests. Boundary comments: visible_us is an observation taken just before the head
 * release store, so on the target a boundary decision is resolved no better than the measured
 * visible -> post-publish gap (PLATFORM_FACTS A8 (i)); these tests pin the rule itself. */
#include <string.h>

#include "../../vehicle/common/bv_gw.h"
#include "bvparams_load.h"
#include "bvtest.h"

static bv_params P;
static bv_gw G;
static const int64_t T0 = 1000000;
#define REL(c) (T0 + (int64_t)(c) * P.period_us)
#define DL(c) (REL(c) + P.deadline_us)

static bv_cmd cmd(int64_t cycle, uint32_t seq, int64_t visible, double d) {
    bv_cmd c;
    memset(&c, 0, sizeof c);
    c.cycle = cycle;
    c.cmd_seq = seq;
    c.release_us = REL(cycle);
    c.visible_us = visible;
    c.delta_lka = d;
    return c;
}
static void init(void) { bv_gw_init(&G, &P, T0, P.period_us); }
static bv_verdict V[600];
TEST(freshness_boundary_inclusive_deadline) {
    init();
    bv_cmd a = cmd(0, 1, DL(0), 0.01); /* visible exactly at D: FRESH */
    bv_gw_ingest(&G, &a);
    CHECK(bv_gw_decide(&G, DL(0), V, 4) == 1 && V[0].fresh && V[0].e2e_us == P.deadline_us);
    bv_cmd b = cmd(1, 2, DL(1) + 1, 0.02); /* 1 us after D: LATE, discarded */
    bv_gw_ingest(&G, &b);
    CHECK(bv_gw_decide(&G, DL(1) + 1, V, 4) == 1 && V[0].late && !V[0].fresh);
    CHECK(G.discarded == 1);
    CHECK_NEAR(V[0].applied_delta, 0.01, 0); /* held */
}

TEST(warning_boundary) {
    init();
    bv_cmd a = cmd(0, 1, REL(0) + P.warn_us, 0.0); /* exactly 3 ms: no warning */
    bv_gw_ingest(&G, &a);
    bv_gw_decide(&G, REL(0) + P.warn_us, V, 1);
    CHECK(V[0].fresh && !V[0].warn);
    bv_cmd b = cmd(1, 2, REL(1) + P.warn_us + 1, 0.0);
    bv_gw_ingest(&G, &b);
    bv_gw_decide(&G, REL(1) + P.warn_us + 1, V, 1);
    CHECK(V[0].fresh && V[0].warn);
}

TEST(event_path_decides_before_deadline_and_not_earlier_cycles_out_of_order) {
    init();
    bv_cmd a = cmd(0, 1, REL(0) + 1200, 0.03);
    bv_gw_ingest(&G, &a);
    CHECK(bv_gw_decide(&G, REL(0) + 1300, V, 4) == 1 && V[0].fresh && !V[0].gw_late_handling && V[0].rx_delay_us == 100);
    CHECK_NEAR(V[0].applied_delta, 0.03, 0); /* applied at once */
    /* a command for cycle 2 while cycle 1 is undecided and its deadline not reached: nothing decided */
    bv_cmd c2 = cmd(2, 3, REL(1) + 2000, 0.04);
    bv_gw_ingest(&G, &c2);
    CHECK(bv_gw_decide(&G, REL(1) + 2100, V, 4) == 0);
    /* at D_1 cycle 1 is LATE, then cycle 2 (attached, visible <= D_2) is FRESH, in order */
    CHECK(bv_gw_decide(&G, DL(1), V, 4) == 2 && V[0].cycle == 1 && V[0].late && V[1].cycle == 2 && V[1].fresh);
}

TEST(empty_ring_gives_late_at_deadline_only) {
    init();
    CHECK(bv_gw_decide(&G, DL(0) - 1, V, 4) == 0);
    CHECK(bv_gw_decide(&G, DL(0), V, 4) == 1 && V[0].late && V[0].e2e_us == -1 && V[0].cmd_seq == 0);
}

TEST(timer_handling_with_multiple_queued_commands) {
    /* gw delayed: handles once at D_2 with three entries queued -> three verdicts in cycle order */
    init();
    for (int c = 0; c < 3; c++) { bv_cmd x = cmd(c, (uint32_t)(c + 1), REL(c) + 1000, 0.01 * (c + 1)); bv_gw_ingest(&G, &x); }
    int n = bv_gw_decide(&G, DL(2), V, 8);
    CHECK(n == 3);
    for (int c = 0; c < 3; c++) CHECK(V[c].cycle == c && V[c].fresh);
    CHECK(V[0].gw_late_handling && V[1].gw_late_handling && V[2].gw_late_handling == 0); /* handled at D_2: not after it */
    CHECK_NEAR(V[2].applied_delta, 0.03, 1e-12);
}

TEST(a4_fresh_applied_even_when_handled_after_deadline) {
    init();
    bv_cmd a = cmd(0, 1, REL(0) + 4000, 0.05); /* visible before D */
    bv_gw_ingest(&G, &a);
    CHECK(bv_gw_decide(&G, DL(0) + 700, V, 4) == 1); /* gw ran late */
    CHECK(V[0].fresh && V[0].gw_late_handling == 1);
    CHECK_NEAR(V[0].applied_delta, 0.05, 0);
    CHECK(V[0].rx_delay_us == 1700);
}

TEST(a4_late_holds_and_late_command_discarded) {
    init();
    bv_cmd a = cmd(0, 1, REL(0) + 1000, 0.05);
    bv_gw_ingest(&G, &a);
    bv_gw_decide(&G, REL(0) + 1000, V, 4);
    CHECK(bv_gw_decide(&G, DL(1), V, 4) == 1 && V[0].late); /* cycle 1: nothing by D_1 */
    CHECK_NEAR(V[0].applied_delta, 0.05, 0);                 /* last value held */
    bv_cmd late = cmd(1, 2, DL(1) + 300, 0.09);              /* arrives after its verdict */
    CHECK(bv_gw_ingest(&G, &late) == BV_IN_DISCARDED);
    CHECK(G.discarded == 1 && G.race_discarded == 0); /* not a race: it was visible after D_1 */
    CHECK(bv_gw_decide(&G, REL(2) + 100, V, 4) == 0);
    CHECK_NEAR(G.applied, 0.05, 0); /* never applied */
}

TEST(race_discarded_counts_entries_visible_in_time_but_seen_after_late) {
    init();
    CHECK(bv_gw_decide(&G, DL(0), V, 4) == 1 && V[0].late); /* ring looked empty */
    bv_cmd a = cmd(0, 1, DL(0) - 10, 0.05);                  /* stamped before D_0, head stored later */
    CHECK(bv_gw_ingest(&G, &a) == BV_IN_DISCARDED);
    CHECK(G.discarded == 1 && G.race_discarded == 1);
}

TEST(duplicate_decreasing_and_duplicate_cycle) {
    init();
    bv_cmd a = cmd(0, 1, REL(0) + 1000, 0.01);
    CHECK(bv_gw_ingest(&G, &a) == BV_IN_ATTACHED);
    CHECK(bv_gw_ingest(&G, &a) == BV_IN_DUP && G.dup_ignored == 1); /* same seq */
    bv_cmd dec = cmd(0, 0, REL(0) + 1100, 0.02);
    CHECK(bv_gw_ingest(&G, &dec) == BV_IN_DEC && G.dec_rejected == 1); /* seq went backwards */
    bv_cmd samecyc = cmd(0, 2, REL(0) + 1200, 0.03);                  /* new seq, cycle already holds an entry */
    CHECK(bv_gw_ingest(&G, &samecyc) == BV_IN_DUP && G.dup_ignored == 2);
    bv_gw_decide(&G, REL(0) + 1300, V, 4);
    CHECK(V[0].fresh && V[0].cmd_seq == 1);
    CHECK_NEAR(V[0].applied_delta, 0.01, 0); /* the first entry wins */
    bv_cmd old = cmd(0, 3, REL(0) + 1400, 0.04); /* entry for a decided cycle */
    CHECK(bv_gw_ingest(&G, &old) == BV_IN_DISCARDED && G.race_discarded == 0);
    bv_cmd far = cmd(BV_PEND + 5, 4, REL(0) + 1500, 0.0);
    CHECK(bv_gw_ingest(&G, &far) == BV_IN_MALFORMED && G.malformed == 1);
}

TEST(sequence_wraps_at_2_pow_32) {
    init();
    bv_cmd a = cmd(0, 0xFFFFFFFEu, REL(0) + 1000, 0.0), b = cmd(1, 0xFFFFFFFFu, REL(1) + 1000, 0.0), c = cmd(2, 0u, REL(2) + 1000, 0.0),
           d = cmd(3, 1u, REL(3) + 1000, 0.0);
    CHECK(bv_gw_ingest(&G, &a) == BV_IN_ATTACHED);
    CHECK(bv_gw_ingest(&G, &b) == BV_IN_ATTACHED);
    CHECK(bv_gw_ingest(&G, &c) == BV_IN_ATTACHED); /* 0 follows 0xFFFFFFFF */
    CHECK(bv_gw_ingest(&G, &d) == BV_IN_ATTACHED);
    bv_cmd back = cmd(4, 0xFFFFFFFFu, REL(4) + 1000, 0.0); /* behind 1 across the wrap */
    CHECK(bv_gw_ingest(&G, &back) == BV_IN_DEC);
    CHECK(bv_gw_decide(&G, REL(3) + 1000, V, 8) == 4);
}

/* ---- state machine ---- */
static void run_pattern(const char *pat, int64_t start_cycle, bv_verdict *last) {
    /* '.' fresh, 'L' late; one verdict per char */
    for (size_t i = 0; pat[i]; i++) {
        int64_t c = start_cycle + (int64_t)i;
        if (pat[i] == '.') { bv_cmd x = cmd(c, (uint32_t)(c + 1), REL(c) + 1000, 0.02); bv_gw_ingest(&G, &x); bv_gw_decide(&G, REL(c) + 1000, V, 1); }
        else bv_gw_decide(&G, DL(c), V, 1);
        if (last) *last = V[0];
    }
}

TEST(sm_two_of_ten_stays_active_three_degrades) {
    init();
    bv_verdict v;
    run_pattern("L...L.....", 0, &v); /* 2 late in 10 */
    CHECK(v.state == BV_ACTIVE && G.state == BV_ACTIVE);
    run_pattern("L", 10, &v); /* window 1..10 now holds L(4) and L(10): still 2 */
    CHECK(G.state == BV_ACTIVE);
    run_pattern("L", 11, &v); /* 3 late in the last 10 (4, 10, 11) */
    CHECK(G.state == BV_DEGRADED && v.state == BV_DEGRADED);
}

TEST(sm_tenth_late_of_fifty_lands_at_90_ms) {
    init();
    bv_verdict v;
    int degraded_at = -1, unav_at = -1;
    for (int c = 0; c < 12; c++) {
        run_pattern("L", c, &v);
        if (degraded_at < 0 && G.state == BV_DEGRADED) degraded_at = c;
        if (unav_at < 0 && G.state == BV_UNAVAILABLE) unav_at = c;
    }
    CHECK(degraded_at == 2);
    CHECK(unav_at == 9); /* the 10th late: cycle 9, released at t0 + 90 ms */
    CHECK(REL(unav_at) - T0 == 90000);
}

TEST(sm_degraded_longer_than_300_ms_goes_unavailable) {
    init();
    bv_verdict v;
    run_pattern("LLL", 0, &v); /* DEGRADED at cycle 2 */
    CHECK(G.state == BV_DEGRADED && G.state_enter_cycle == 2);
    char clean[64];
    memset(clean, '.', 30);
    clean[30] = 0;
    run_pattern(clean, 3, &v); /* cycles 3..32: 300 ms in DEGRADED at cycle 32 (not > 300) */
    CHECK(G.state == BV_DEGRADED);
    run_pattern(".", 33, &v); /* 310 ms > 300 ms */
    CHECK(G.state == BV_UNAVAILABLE);
}

TEST(sm_transition_table_rows) {
    /* table rows of plan §4A.2 checked directly, including DEGRADED -> ACTIVE on 0 late in 50 */
    CHECK(bv_sm_transition(&P, BV_ACTIVE, 2, 2, 2, 2, 0) == BV_ACTIVE);
    CHECK(bv_sm_transition(&P, BV_ACTIVE, 3, 3, 3, 3, 0) == BV_DEGRADED);
    CHECK(bv_sm_transition(&P, BV_DEGRADED, 0, 9, 9, 9, 300000) == BV_DEGRADED);
    CHECK(bv_sm_transition(&P, BV_DEGRADED, 0, 10, 10, 10, 0) == BV_UNAVAILABLE);
    CHECK(bv_sm_transition(&P, BV_DEGRADED, 0, 1, 1, 1, 300001) == BV_UNAVAILABLE);
    CHECK(bv_sm_transition(&P, BV_DEGRADED, 0, 0, 0, 5, 100000) == BV_ACTIVE); /* 0 late in the last 50 */
    CHECK(bv_sm_transition(&P, BV_UNAVAILABLE, 0, 0, 0, 1, 0) == BV_UNAVAILABLE);
    CHECK(bv_sm_transition(&P, BV_UNAVAILABLE, 0, 0, 0, 0, 0) == BV_ACTIVE); /* 0 late in the last 200 */
}

TEST(sm_characterisation_degraded_to_active_unreachable_with_plan_thresholds) {
    /* Finding for P-A8 (not a defect of the code): the late cycles that cause DEGRADED stay in the
     * 50-cycle window longer than the 300 ms DEGRADED limit, so under plan §4A.2 thresholds a run never
     * returns DEGRADED -> ACTIVE; it always ends UNAVAILABLE. */
    init();
    run_pattern("LLL", 0, NULL);
    int saw_active = 0;
    for (int i = 0; i < 120; i++) { run_pattern(".", 3 + i, NULL); if (G.state == BV_ACTIVE) saw_active = 1; }
    CHECK(!saw_active);
    CHECK(G.state == BV_UNAVAILABLE);
}

TEST(sm_ramp_out_then_200_clean_cycles_and_ramp_in) {
    init();
    bv_verdict v;
    run_pattern(".", 0, &v);
    CHECK_NEAR(G.applied, 0.02, 0);
    run_pattern("LLLLLLLLLL", 1, &v); /* UNAVAILABLE at the 10th late (cycle 10) */
    CHECK(G.state == BV_UNAVAILABLE);
    int64_t steps = P.ramp_us / P.period_us; /* 20 */
    /* cycle 10 was ramp step 1 */
    CHECK_NEAR(G.applied, 0.02 * (1.0 - 1.0 / (double)steps), 1e-15);
    for (int64_t k = 2; k <= steps; k++) {
        run_pattern(".", 9 + k, &v); /* fresh commands are not applied while UNAVAILABLE */
        CHECK_NEAR(G.applied, 0.02 * (1.0 - (double)k / (double)steps), 1e-15);
    }
    CHECK(G.applied == 0.0);
    int64_t c = 10 + steps; /* clean cycles so far after the last late at cycle 10: steps-1 */
    int64_t clean = steps - 1;
    while (G.state == BV_UNAVAILABLE) { run_pattern(".", c, &v); c++; clean++; }
    CHECK(clean == P.unavail_recover_window); /* back to ACTIVE on the 200th clean cycle */
    CHECK(G.state == BV_ACTIVE);
    CHECK_NEAR(G.applied, 0.02 * 1.0 / (double)steps, 1e-15); /* ramp-in step 1 */
    for (int64_t k = 2; k <= steps; k++) { run_pattern(".", c, &v); c++; CHECK_NEAR(G.applied, 0.02 * (double)k / (double)steps, 1e-15); }
    run_pattern(".", c, &v);
    CHECK_NEAR(G.applied, 0.02, 0); /* normal again */
}

TEST(sm_199_clean_cycles_not_enough) {
    init();
    run_pattern("LLLLLLLLLL", 0, NULL);
    CHECK(G.state == BV_UNAVAILABLE);
    int64_t c = 10;
    for (int i = 0; i < 199; i++) run_pattern(".", c++, NULL);
    CHECK(G.state == BV_UNAVAILABLE);
    run_pattern(".", c++, NULL);
    CHECK(G.state == BV_ACTIVE);
}

int main(int argc, char **argv) {
    P = bvt_load_params(argc, argv);
    RUN(freshness_boundary_inclusive_deadline);
    RUN(warning_boundary);
    RUN(event_path_decides_before_deadline_and_not_earlier_cycles_out_of_order);
    RUN(empty_ring_gives_late_at_deadline_only);
    RUN(timer_handling_with_multiple_queued_commands);
    RUN(a4_fresh_applied_even_when_handled_after_deadline);
    RUN(a4_late_holds_and_late_command_discarded);
    RUN(race_discarded_counts_entries_visible_in_time_but_seen_after_late);
    RUN(duplicate_decreasing_and_duplicate_cycle);
    RUN(sequence_wraps_at_2_pow_32);
    RUN(sm_two_of_ten_stays_active_three_degrades);
    RUN(sm_tenth_late_of_fifty_lands_at_90_ms);
    RUN(sm_degraded_longer_than_300_ms_goes_unavailable);
    RUN(sm_transition_table_rows);
    RUN(sm_characterisation_degraded_to_active_unreachable_with_plan_thresholds);
    RUN(sm_ramp_out_then_200_clean_cycles_and_ramp_in);
    RUN(sm_199_clean_cycles_not_enough);
    DONE();
}
