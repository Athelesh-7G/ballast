#include <math.h>

#include "../../vehicle/common/bv_model.h"
#include "bvparams_load.h"
#include "bvtest.h"

static bv_params P;

TEST(curvature_switch_at_bend_start) {
    CHECK(bv_kappa(&P, 0.0) == 0.0);
    CHECK(bv_kappa(&P, 99.999) == 0.0);
    CHECK(bv_kappa(&P, 100.0) == P.bend_kappa); /* the bend starts AT 100 m */
    CHECK(bv_kappa(&P, 5000.0) == P.bend_kappa);
}

TEST(delta_clamp) {
    CHECK_NEAR(bv_clamp_delta(&P, 0.11), 0.10, 0);
    CHECK_NEAR(bv_clamp_delta(&P, -0.11), -0.10, 0);
    CHECK_NEAR(bv_clamp_delta(&P, 0.10), 0.10, 0);
    CHECK_NEAR(bv_clamp_delta(&P, 0.05), 0.05, 0);
    /* the plant applies the clamp: 0.5 rad behaves exactly like 0.10 */
    bv_plant a, b;
    bv_plant_init(&a, 0);
    bv_plant_init(&b, 0);
    bv_plant_advance(&a, &P, 10000, P.v_mps, 0.5);
    bv_plant_advance(&b, &P, 10000, P.v_mps, 0.10);
    CHECK(a.x.e_psi == b.x.e_psi && a.x.e_y == b.x.e_y);
}

TEST(parked_does_not_move) {
    bv_plant pl;
    bv_plant_init(&pl, 0);
    pl.x.e_y = 0.3;
    pl.x.e_psi = 0.02;
    pl.x.s = 150.0; /* in the bend */
    bv_plant_advance(&pl, &P, 20000, 0.0, 0.08);
    CHECK(pl.x.e_y == 0.3 && pl.x.e_psi == 0.02 && pl.x.s == 150.0);
    /* negative control: the same at 20 m/s moves */
    bv_plant_advance(&pl, &P, 40000, P.v_mps, 0.08);
    CHECK(pl.x.s > 150.0 && pl.x.e_psi != 0.02);
}

TEST(substeps_and_lag) {
    bv_plant pl;
    bv_plant_init(&pl, 1000000);
    bv_plant_advance(&pl, &P, 1000000 + 400, P.v_mps, 0); /* < 1 sub-step: carried */
    CHECK(pl.substeps_last == 0 && pl.lag == 0 && pl.sim_us == 1000000);
    bv_plant_advance(&pl, &P, 1000000 + 3000, P.v_mps, 0);
    CHECK(pl.substeps_last == 3 && pl.lag == 0 && pl.sim_us == 1003000);
    bv_plant_init(&pl, 0);
    bv_plant_advance(&pl, &P, 20500, P.v_mps, 0); /* 20 sub-steps, 0.5 ms carried, no lag */
    CHECK(pl.substeps_last == 20 && pl.lag == 0 && pl.sim_us == 20000);
    bv_plant_init(&pl, 0);
    bv_plant_advance(&pl, &P, 21000, P.v_mps, 0); /* 20 + one 1 ms remainder step */
    CHECK(pl.substeps_last == 20 && pl.lag == 1 && pl.lag_us == 1000 && pl.sim_us == 21000);
    bv_plant_init(&pl, 0);
    bv_plant_advance(&pl, &P, 35000, P.v_mps, 0); /* 35 ms gap: lag */
    CHECK(pl.substeps_last == 20 && pl.lag == 1 && pl.lag_us == 15000 && pl.sim_us == 35000);
    CHECK_NEAR(pl.x.s, 35000e-6 * P.v_mps, 1e-9); /* distance is exact for any step split */
    /* the next normal wake clears the flag */
    bv_plant_advance(&pl, &P, 36000, P.v_mps, 0);
    CHECK(pl.lag == 0 && pl.substeps_last == 1);
}

TEST(remainder_step_error_is_small_and_reported) {
    /* in the bend with an initial offset; compare the remainder step with 1 ms sub-steps over the gap */
    const int64_t gaps_ms[] = {21, 35, 100, 500};
    for (int i = 0; i < 4; i++) {
        bv_plant a, ref;
        bv_plant_init(&a, 0);
        a.x.s = 120.0;
        a.x.e_y = 0.2;
        a.x.e_psi = 0.01;
        ref = a;
        bv_plant_advance(&a, &P, gaps_ms[i] * 1000, P.v_mps, 0.0);
        for (int64_t t = 1000; t <= gaps_ms[i] * 1000; t += 1000) bv_plant_advance(&ref, &P, t, P.v_mps, 0.0);
        CHECK(a.lag == 1 && a.lag_us == (gaps_ms[i] - 20) * 1000);
        CHECK(ref.lag == 0);
        CHECK_NEAR(a.x.s, ref.x.s, 1e-9);
        CHECK(fabs(a.x.e_y - ref.x.e_y) < 0.25); /* bounded, not zero: the table quantifies it */
    }
}

TEST(departure_boundary) {
    CHECK(!bv_departed(&P, 0.85));
    CHECK(bv_departed(&P, 0.8501));
    CHECK(bv_departed(&P, -0.8501));
    CHECK(!bv_departed(&P, -0.85));
}

TEST(tlc) {
    CHECK_NEAR(bv_tlc_ms(&P, 0.35, 0.5), 1000.0, 1e-9); /* (0.85-0.35)/0.5 s */
    CHECK_NEAR(bv_tlc_ms(&P, -0.35, -0.5), 1000.0, 1e-9);
    CHECK(bv_tlc_ms(&P, 0.35, -0.5) == -1.0); /* moving back to the centre */
    CHECK(bv_tlc_ms(&P, 0.35, 0.0) == -1.0);
    CHECK(bv_tlc_ms(&P, 0.9, 0.1) == 0.0); /* already departed */
    CHECK_NEAR(bv_tlc_ms(&P, 0.0, 0.85), 1000.0, 1e-9);
}

/* closed-loop helper: plant at 1 ms, controller every period with zero-order hold and a fixed delay */
static double sim(double seconds, int with_ctrl, double s0, double *max_abs_ey, double *t_depart, int *zero_cross, double *final_ey) {
    bv_plant pl;
    bv_plant_init(&pl, 0);
    pl.x.s = s0;
    double delta = 0, pending = 0;
    int64_t pend_at = -1;
    *max_abs_ey = 0;
    *t_depart = -1;
    *zero_cross = 0;
    double prev = 0;
    for (int64_t t = 1000; t <= (int64_t)(seconds * 1e6); t += 1000) {
        if (with_ctrl && t % P.period_us == 0) { pending = bv_ctrl(&P, pl.x.s, pl.x.e_y, pl.x.e_psi); pend_at = t + 1000; }
        if (pend_at >= 0 && t >= pend_at) { delta = pending; pend_at = -1; }
        bv_plant_advance(&pl, &P, t, P.v_mps, delta);
        double ey = pl.x.e_y;
        if (fabs(ey) > *max_abs_ey) *max_abs_ey = fabs(ey);
        if (*t_depart < 0 && bv_departed(&P, ey)) *t_depart = (double)t * 1e-6;
        if ((prev > 1e-6 && ey < -1e-6) || (prev < -1e-6 && ey > 1e-6)) (*zero_cross)++;
        if (fabs(ey) > 1e-6) prev = ey;
    }
    *final_ey = pl.x.e_y;
    return pl.x.s;
}

TEST(sanity_not_a_claim_no_assist_leaves_lane_in_about_one_second) {
    double mx, td, fe;
    int zc;
    sim(3.0, 0, P.bend_start_m, &mx, &td, &zc, &fe); /* delta = 0 from the bend entry */
    printf("  sanity (not a claim): delta=0 from bend entry -> departure after %.3f s\n", td);
    CHECK(td >= 0.9 && td <= 1.2);
}

TEST(sanity_not_a_claim_closed_loop_keeps_lane_well_damped) {
    double mx, td, fe;
    int zc;
    sim(30.0, 1, 0.0, &mx, &td, &zc, &fe); /* straight 5 s, then the bend */
    printf("  sanity (not a claim): closed loop 30 s: max |e_y| %.5f m, zero crossings %d, final e_y %.6f m\n", mx, zc, fe);
    CHECK(mx < 0.05);
    CHECK(td < 0);
    CHECK(zc <= 2);
    CHECK(fabs(fe) < 0.005);
    /* linearised loop: s^2 + (v k_psi / L) s + v^2 k_y / L = 0 */
    double wn = sqrt(P.v_mps * P.v_mps * P.k_y / P.wheelbase_m), zeta = (P.v_mps * P.k_psi / P.wheelbase_m) / (2 * wn);
    printf("  sanity (not a claim): linearised damping ratio %.3f, natural frequency %.3f rad/s\n", zeta, wn);
    CHECK(zeta > 0.5 && zeta < 1.2);
}

int main(int argc, char **argv) {
    P = bvt_load_params(argc, argv);
    RUN(curvature_switch_at_bend_start);
    RUN(delta_clamp);
    RUN(parked_does_not_move);
    RUN(substeps_and_lag);
    RUN(remainder_step_error_is_small_and_reported);
    RUN(departure_boundary);
    RUN(tlc);
    RUN(sanity_not_a_claim_no_assist_leaves_lane_in_about_one_second);
    RUN(sanity_not_a_claim_closed_loop_keeps_lane_well_damped);
    DONE();
}
