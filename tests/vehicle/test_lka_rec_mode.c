#include <string.h>

#include "../../vehicle/common/bv_lka.h"
#include "../../vehicle/common/bv_mode.h"
#include "../../vehicle/common/bv_model.h"
#include "../../vehicle/common/bv_rec.h"
#include "bvparams_load.h"
#include "bvtest.h"

static bv_params P;

static bv_plant_state plant(int64_t ts, int64_t mode) {
    bv_plant_state s;
    memset(&s, 0, sizeof s);
    s.plant_ts_us = ts;
    s.mode = mode;
    s.s = 150.0;
    s.e_y = 0.1;
    s.e_psi = 0.01;
    return s;
}

TEST(lka_stale_boundary_and_hold) {
    bv_lka_out o;
    bv_plant_state s = plant(1000000, BV_MODE_DRIVE);
    bv_lka_decide(&P, BV_READ_OK, &s, 1000000 + P.max_plant_age_us, 0.07, &o); /* exactly 20 ms: fresh */
    CHECK(o.flags == 0 && o.plant_age_us == P.max_plant_age_us);
    CHECK_NEAR(o.delta, bv_ctrl(&P, 150.0, 0.1, 0.01), 0);
    bv_lka_decide(&P, BV_READ_OK, &s, 1000000 + P.max_plant_age_us + 1, 0.07, &o); /* older: stale, hold */
    CHECK(o.flags == BV_CMDF_STALE_PLANT && o.delta == 0.07);
    bv_lka_decide(&P, BV_READ_UNAVAILABLE, &s, 1000000, 0.06, &o);
    CHECK(o.flags == BV_CMDF_STALE_PLANT && o.delta == 0.06 && o.plant_age_us == -1);
    bv_lka_decide(&P, BV_READ_INVALID, &s, 1000000, 0.05, &o);
    CHECK(o.flags == BV_CMDF_STALE_PLANT && o.delta == 0.05);
}

TEST(lka_parked_commands_zero_inactive) {
    bv_lka_out o;
    bv_plant_state s = plant(1000000, BV_MODE_PARKED);
    bv_lka_decide(&P, BV_READ_OK, &s, 1000500, 0.07, &o);
    CHECK(o.delta == 0.0 && o.flags == BV_CMDF_INACTIVE);
    s.mode = BV_MODE_DRIVE;
    bv_lka_decide(&P, BV_READ_OK, &s, 1000500, 0.07, &o);
    CHECK(o.flags == 0 && o.delta != 0.0);
}

TEST(lka_t0_rounding) {
    CHECK(bv_lka_t0(1234567, 200000, 10000) == 1440000);
    CHECK(bv_lka_t0(1240000, 200000, 10000) == 1440000); /* already aligned */
    CHECK(bv_lka_t0(1240001, 200000, 10000) == 1450000);
}

TEST(records_overflow_and_capacity) {
    bv_lka_row rows[4];
    bv_rec r;
    bv_rec_init(&r, rows, sizeof rows[0], 4);
    for (int i = 0; i < 4; i++) CHECK(bv_rec_next(&r) != NULL);
    CHECK(bv_rec_complete(&r));
    CHECK(bv_rec_next(&r) == NULL && bv_rec_next(&r) == NULL);
    CHECK(r.n == 4 && r.drops == 2 && !bv_rec_complete(&r)); /* INCOMPLETE */
    CHECK(bv_rec_rows_needed(60000000, 10000, 0) == 6000);
    CHECK(bv_rec_rows_needed(60000001, 10000, 0) == 6001);
    CHECK(bv_rec_check_capacity(P.lka_rec_cap, bv_rec_rows_needed(P.max_duration_s * 1000000, P.period_us, 0)) == 0);
    CHECK(bv_rec_check_capacity(P.lka_rec_cap, P.lka_rec_cap + 1) == -1); /* refusal */
}

static int count(const char *s, char ch) { int n = 0; for (; *s; s++) n += *s == ch; return n; }
TEST(csv_rows_match_headers) {
    char buf[512];
    bv_lka_row l;
    memset(&l, 0, sizeof l);
    l.flags = BV_CMDF_INACTIVE;
    CHECK(bv_csv_lka(buf, sizeof buf, "r1", "NONE", &l) > 0 && count(buf, ',') == count(BV_LKA_CSV_HEADER, ','));
    CHECK(strstr(buf, ",1,0,") != NULL); /* inactive=1, stale_plant=0 */
    bv_gw_row g;
    memset(&g, 0, sizeof g);
    CHECK(bv_csv_gw(buf, sizeof buf, "r1", "NONE", &g) > 0 && count(buf, ',') == count(BV_GW_CSV_HEADER, ','));
    CHECK(strstr(buf, ",ACTIVE,") != NULL);
    bv_plant_row p;
    memset(&p, 0, sizeof p);
    p.mode = BV_MODE_PARKED;
    CHECK(bv_csv_plant(buf, sizeof buf, "r1", "NONE", -1.0, &p) > 0 && count(buf, ',') == count(BV_PLANT_CSV_HEADER, ','));
    CHECK(strstr(buf, ",PARKED,") != NULL);
    CHECK(bv_csv_lka(buf, 10, "r1", "NONE", &l) == -1); /* does not fit */
}

TEST(run_id_and_boot_id) {
    CHECK(bv_run_id_valid("a8-RA-1_2026") == 0);
    CHECK(bv_run_id_valid("") == -1);
    CHECK(bv_run_id_valid("a/b") == -1);
    CHECK(bv_run_id_valid("x x") == -1);
    CHECK(bv_run_id_valid("12345678901234567890123456789012345678901") == -1); /* 41 */
    char out[40];
    bv_boot_id_from("2188701ce30fd532a4737f6a8516bfdf\n", 33, out);
    CHECK(!strcmp(out, "2188701ce30fd532a4737f6a8516bfdf"));
    bv_boot_id_from("2188701CE30FD532A4737F6A8516BFDF\n", 33, out); /* uppercase rejected */
    CHECK(!strcmp(out, "NONE"));
    bv_boot_id_from("", 0, out);
    CHECK(!strcmp(out, "NONE"));
}

TEST(mode_requests) {
    CHECK(bv_mode_parse("PARKED") == BV_MODE_PARKED && bv_mode_parse("DRIVE") == BV_MODE_DRIVE && bv_mode_parse("drive") == -1);
    bv_mode_state m;
    bv_mode_init(&m, BV_MODE_DRIVE);
    bv_mode_req r = {BV_MODE_PARKED, 1};
    CHECK(bv_mode_apply(&m, BV_READ_INVALID, 0, &r) == 0 && m.mode == BV_MODE_DRIVE); /* no request yet */
    CHECK(bv_mode_apply(&m, BV_READ_OK, 1, &r) == 1 && m.mode == BV_MODE_PARKED && m.mode_seq == 1);
    CHECK(bv_mode_apply(&m, BV_READ_OK, 1, &r) == 0 && m.mode_seq == 1); /* same generation: applied once */
    CHECK(bv_mode_apply(&m, BV_READ_OK, 2, &r) == 0 && m.mode_seq == 1); /* same mode again: no change */
    bv_mode_req bad = {7, 2};
    CHECK(bv_mode_apply(&m, BV_READ_OK, 3, &bad) == 0 && m.rejected == 1 && m.mode == BV_MODE_PARKED);
    bv_mode_req d = {BV_MODE_DRIVE, 3};
    CHECK(bv_mode_apply(&m, BV_READ_UNAVAILABLE, 4, &d) == 0 && m.mode == BV_MODE_PARKED); /* unreadable: no change */
    CHECK(bv_mode_apply(&m, BV_READ_OK, 4, &d) == 1 && m.mode == BV_MODE_DRIVE && m.mode_seq == 2);
}

int main(int argc, char **argv) {
    P = bvt_load_params(argc, argv);
    RUN(lka_stale_boundary_and_hold);
    RUN(lka_parked_commands_zero_inactive);
    RUN(lka_t0_rounding);
    RUN(records_overflow_and_capacity);
    RUN(csv_rows_match_headers);
    RUN(run_id_and_boot_id);
    RUN(mode_requests);
    DONE();
}
