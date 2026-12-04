/* Host tests of vehicle/mirror_ctl/mc_logic.c (A10 Task 4): argument parsing (positive and negative), period/phase
 * arithmetic, late/warn classification at the boundaries, per-window counters, the mirror model and the calibration
 * arithmetic. */
#include <string.h>
#include "../../vehicle/mirror_ctl/mc_logic.h"
#include "bvtest.h"

static int P(mc_cfg *c, int n, char **a) { char e[160]; return mc_parse_args(n, a, c, e, sizeof e); }

TEST(args_defaults_and_options) {
    mc_cfg c;
    char *a[] = {"mirror_ctl", "--cpu", "3", "--run-id", "r1", "--duration-s", "30", "--params", "a8.params"};
    CHECK(P(&c, 9, a) == 0);
    CHECK(c.status == 1 && !strcmp(c.params, "a8.params"));   /* A11: status section ON by default */
    CHECK(c.cpu == 3 && c.prio == 50 && c.period_us == 50000 && c.deadline_us == 40000 && c.warn_us == 30000 && c.work_us == 1000 && c.duration_s == 30);
    CHECK(c.out == NULL && !strcmp(c.run_id, "r1") && c.start_lead_us == 200000);
    char *b[] = {"mirror_ctl", "--cpu", "1", "--prio", "45", "--period-us", "20000", "--deadline-us", "15000", "--warn-us", "10000", "--work-us", "500",
                 "--run-id", "x_y-2", "--duration-s", "5", "--out", "/tmp/m.csv", "--start-lead-us", "100000", "--status", "off"};
    CHECK(P(&c, 23, b) == 0 && c.status == 0 && c.params == NULL && c.cpu == 1 && c.prio == 45 && c.period_us == 20000 && c.deadline_us == 15000 && c.warn_us == 10000 && c.work_us == 500
          && !strcmp(c.out, "/tmp/m.csv") && c.start_lead_us == 100000);
}
TEST(args_refused) {
    mc_cfg c;
    char *n1[] = {"m", "--run-id", "r", "--duration-s", "5"};                      CHECK(P(&c, 5, n1) == -1); /* no --cpu */
    char *n2[] = {"m", "--cpu", "3", "--duration-s", "5"};                         CHECK(P(&c, 5, n2) == -1); /* no run id */
    char *n3[] = {"m", "--cpu", "3", "--run-id", "r"};                             CHECK(P(&c, 5, n3) == -1); /* no duration */
    char *n4[] = {"m", "--cpu", "32", "--run-id", "r", "--duration-s", "5"};       CHECK(P(&c, 7, n4) == -1);
    char *n5[] = {"m", "--cpu", "3x", "--run-id", "r", "--duration-s", "5"};       CHECK(P(&c, 7, n5) == -1);
    char *n6[] = {"m", "--cpu", "3", "--run-id", "bad id", "--duration-s", "5"};   CHECK(P(&c, 7, n6) == -1);
    char *n7[] = {"m", "--cpu", "3", "--run-id", "r", "--duration-s", "5", "--warn-us", "45000"}; CHECK(P(&c, 9, n7) == -1); /* warn > deadline */
    char *n8[] = {"m", "--cpu", "3", "--run-id", "r", "--duration-s", "5", "--deadline-us", "60000"}; CHECK(P(&c, 9, n8) == -1); /* deadline > period */
    char *n9[] = {"m", "--cpu", "3", "--run-id", "r", "--duration-s", "5", "--bogus", "1"}; CHECK(P(&c, 9, n9) == -1);
    char *n10[] = {"m", "--cpu", "3", "--run-id", "r", "--duration-s"};            CHECK(P(&c, 6, n10) == -1); /* missing value */
    char *n11[] = {"m", "--cpu", "3", "--run-id", "r", "--duration-s", "5", "--work-us", "50000"}; CHECK(P(&c, 9, n11) == -1);
    char *n12[] = {"m", "--cpu", "3", "--run-id", "r", "--duration-s", "5", "--prio", "0"}; CHECK(P(&c, 9, n12) == -1);
    /* A11 Task 2.4: the status section needs the region parameters unless it is switched off explicitly */
    char *n13[] = {"m", "--cpu", "3", "--run-id", "r", "--duration-s", "5"};       CHECK(P(&c, 7, n13) == -1); /* status on, no --params */
    char *n14[] = {"m", "--cpu", "3", "--run-id", "r", "--duration-s", "5", "--status", "maybe"}; CHECK(P(&c, 9, n14) == -1);
    char *n15[] = {"m", "--cpu", "3", "--run-id", "r", "--duration-s", "5", "--status", "on"}; CHECK(P(&c, 9, n15) == -1);
    char *n16[] = {"m", "--cpu", "3", "--run-id", "r", "--duration-s", "5", "--params", ""}; CHECK(P(&c, 9, n16) == -1);
}
TEST(period_arithmetic) {
    CHECK(mc_t0(1000, 200000, 50000) == 250000);
    CHECK(mc_t0(50000, 0, 50000) == 50000);      /* already on a boundary */
    CHECK(mc_t0(50001, 0, 50000) == 100000);
    CHECK(mc_release(250000, 50000, 0) == 250000 && mc_release(250000, 50000, 3) == 400000);
}
TEST(classification_boundaries) {
    int l, w;
    mc_classify(30000, 40000, 30000, &l, &w); CHECK(l == 0 && w == 0);   /* exactly warn: not a warning */
    mc_classify(30001, 40000, 30000, &l, &w); CHECK(l == 0 && w == 1);
    mc_classify(40000, 40000, 30000, &l, &w); CHECK(l == 0 && w == 1);   /* exactly deadline: not late */
    mc_classify(40001, 40000, 30000, &l, &w); CHECK(l == 1 && w == 1);
    mc_classify(900, 40000, 30000, &l, &w);   CHECK(l == 0 && w == 0);
}
TEST(window_counters) {
    mc_counters m; mc_counters_init(&m, 20, 2);
    for (int i = 0; i < 20; i++) mc_counters_add(&m, i < 2, i < 5);       /* window 1: 2 late (at budget), 5 warn */
    CHECK(m.windows == 1 && m.windows_over_budget == 0 && m.max_win_late == 2);
    for (int i = 0; i < 20; i++) mc_counters_add(&m, i < 3, 0);           /* window 2: 3 late > budget */
    CHECK(m.windows == 2 && m.windows_over_budget == 1 && m.max_win_late == 3);
    for (int i = 0; i < 7; i++) mc_counters_add(&m, 1, 1);                /* partial window: not closed */
    CHECK(m.windows == 2 && m.cycles == 47 && m.late == 12 && m.warn == 12);
}
TEST(mirror_model) {
    CHECK_NEAR(mc_mirror_period(0.0, 30.0, 50000, 30.0, 100), 1.5, 1e-9);           /* 30 deg/s for 50 ms */
    CHECK_NEAR(mc_mirror_period(29.5, 30.0, 50000, 30.0, 100), 30.0, 1e-12);        /* clamped at +limit */
    CHECK_NEAR(mc_mirror_period(-29.9, -30.0, 50000, 30.0, 7), -30.0, 1e-12);       /* clamped at -limit */
    CHECK_NEAR(mc_mirror_period(1.0, 30.0, 50000, 30.0, 1), mc_mirror_period(1.0, 30.0, 50000, 30.0, 1000), 1e-9); /* substeps do not change the result */
    CHECK(mc_command_rate(0, 30.0) == 30.0 && mc_command_rate(39, 30.0) == 30.0 && mc_command_rate(40, 30.0) == -30.0 && mc_command_rate(80, 30.0) == 30.0);
}
TEST(calibration_arithmetic) {
    int64_t v[10] = {9, 1, 8, 2, 7, 3, 6, 4, 5, 10};
    CHECK(mc_median10(v) == 5);                       /* lka_steer convention: element [4] of the sorted 10 */
    CHECK(v[0] == 9);                                 /* input not modified */
    CHECK(mc_rescale(2000000, 1000, 500) == 4000000 && mc_rescale(2000000, 1000, 2000) == 1000000);
    CHECK(mc_rescale(10, 1000, 0) == 10);             /* invalid median: unchanged */
}
int main(void) {
    RUN(args_defaults_and_options); RUN(args_refused); RUN(period_arithmetic); RUN(classification_boundaries);
    RUN(window_counters); RUN(mirror_model); RUN(calibration_arithmetic);
    DONE();
}
