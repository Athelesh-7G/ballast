#include <string.h>

#include "bvparams_load.h"
#include "bvtest.h"

static bv_params P;

static int parse_mod(const char *drop_key, const char *extra, char *err) {
    /* rebuild the rendered text without the line starting with drop_key=, then append extra */
    static char buf[20000];
    size_t o = 0;
    const char *s = bvt_params_text, *e = s + bvt_params_len;
    while (s < e) {
        const char *nl = memchr(s, '\n', (size_t)(e - s));
        size_t n = nl ? (size_t)(nl - s + 1) : (size_t)(e - s);
        int drop = drop_key && !strncmp(s, drop_key, strlen(drop_key)) && s[strlen(drop_key)] == '=';
        if (!drop) { memcpy(buf + o, s, n); o += n; }
        s += n;
    }
    if (extra) { memcpy(buf + o, extra, strlen(extra)); o += strlen(extra); }
    bv_params q;
    return bv_params_parse(buf, o, &q, err, 160);
}

TEST(config_values_match_plan) {
    /* plan §4A.1/§4A.3/§4A.2 values as configured */
    CHECK(P.period_us == 10000 && P.deadline_us == 5000 && P.warn_us == 3000);
    CHECK(P.max_plant_age_us == 20000);
    CHECK_NEAR(P.k_y, 0.1, 0);
    CHECK_NEAR(P.k_psi, 0.8, 0);
    CHECK_NEAR(P.v_mps, 20.0, 0);
    CHECK_NEAR(P.wheelbase_m, 2.7, 0);
    CHECK_NEAR(P.bend_start_m, 100.0, 0);
    CHECK_NEAR(P.bend_kappa, 1.0 / 250.0, 1e-15);
    CHECK_NEAR(P.delta_max, 0.10, 0);
    CHECK_NEAR(P.departure_m, 0.85, 0);
    CHECK(P.degrade_window == 10 && P.degrade_late == 3 && P.unavail_window == 50 && P.unavail_late == 10);
    CHECK(P.degraded_max_us == 300000 && P.recover_window == 50 && P.unavail_recover_window == 200 && P.ramp_us == 200000);
    CHECK(P.substep_us == 1000 && P.max_substeps == 20);
    CHECK(P.lka_cpu == 1 && P.lka_prio == 60 && P.gw_cpu == 2 && P.gw_prio == 64 && P.plant_cpu == 2 && P.plant_prio == 20);
    CHECK(bv_params_key_count() == 41); /* 40 in A8; +region_attach_timeout_us (A8c) */
    CHECK(P.attach_timeout_us == 5000000 && P.region_attach_timeout_us == 2000000); /* A8c: separate bounded attach wait */
}

TEST(rejects_missing_duplicate_unknown_bad) {
    char err[160];
    CHECK(parse_mod(NULL, NULL, err) == 0);
    CHECK(parse_mod("warn_us", NULL, err) == -1 && strstr(err, "missing key: warn_us"));
    CHECK(parse_mod(NULL, "warn_us=3000\n", err) == -1 && strstr(err, "duplicate key: warn_us"));
    CHECK(parse_mod(NULL, "bogus=1\n", err) == -1 && strstr(err, "unknown key: bogus"));
    CHECK(parse_mod("warn_us", "warn_us=3ms\n", err) == -1 && strstr(err, "bad value"));
    CHECK(parse_mod("initial_mode", "initial_mode=FLY\n", err) == -1 && strstr(err, "bad value"));
    CHECK(parse_mod(NULL, "no equals sign\n", err) == -1);
}

TEST(rejects_inconsistent_values) {
    char err[160];
    CHECK(parse_mod("warn_us", "warn_us=5000\n", err) == -1 && strstr(err, "warn_us < deadline_us")); /* warn == deadline */
    CHECK(parse_mod("deadline_us", "deadline_us=10001\n", err) == -1);
    CHECK(parse_mod("ring_capacity", "ring_capacity=0\n", err) == -1);
    CHECK(parse_mod("ring_capacity", "ring_capacity=257\n", err) == -1);
    CHECK(parse_mod("ramp_us", "ramp_us=205000\n", err) == -1); /* not a multiple of the period */
    CHECK(parse_mod("unavail_recover_window", "unavail_recover_window=257\n", err) == -1);
    CHECK(parse_mod("degrade_late", "degrade_late=11\n", err) == -1);
    CHECK(parse_mod("region_attach_timeout_us", "region_attach_timeout_us=0\n", err) == -1 && strstr(err, "run values"));
    CHECK(parse_mod("region_attach_timeout_us", NULL, err) == -1 && strstr(err, "missing key: region_attach_timeout_us"));
}

int main(int argc, char **argv) {
    P = bvt_load_params(argc, argv);
    RUN(config_values_match_plan);
    RUN(rejects_missing_duplicate_unknown_bad);
    RUN(rejects_inconsistent_values);
    DONE();
}
