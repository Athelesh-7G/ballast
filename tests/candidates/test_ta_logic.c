/* tests/candidates/test_ta_logic.c: host tests of workloads/telematics-agent/ta_logic.c (A9 Task 7), plain gcc.
 * Positive and negative: argument parsing, worker schedule arithmetic (missed periods advance without bursting),
 * HTTP routing (200/404/405/400, long request line, no overflow), cache handling (created, existing, unwritable). */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../../workloads/telematics-agent/ta_logic.h"

static int checks, fails;
#define CHECK(name, cond) do { checks++; if (cond) printf("ok   %s\n", name); else { fails++; printf("FAIL %s\n", name); } } while (0)

int main(void) {
    ta_defaults rc2 = {1, 1, 60, 10000, 6000}, v140 = {0, 0, 60, 10000, 0};
    ta_cfg c; char err[128];
    { char *a[] = {"agent", "--port", "8080"}; CHECK("defaults_rc2", ta_parse_args(3, a, &rc2, &c, err, sizeof err) == 0 && c.port == 8080 && c.worker_on == 1 && c.worker_prio == 60 && c.period_us == 10000 && c.busy_us == 6000 && c.selftest_prio70 == 0); }
    { char *a[] = {"agent", "--port", "8080"}; CHECK("defaults_140_no_worker", ta_parse_args(3, a, &v140, &c, err, sizeof err) == 0 && c.worker_on == 0); }
    { char *a[] = {"agent", "--port", "18080", "--worker", "on", "--worker-prio", "55", "--worker-period-us", "20000", "--worker-busy-us", "3500", "--selftest-prio-70"};
      CHECK("all_options", ta_parse_args(12, a, &rc2, &c, err, sizeof err) == 0 && c.port == 18080 && c.worker_prio == 55 && c.period_us == 20000 && c.busy_us == 3500 && c.selftest_prio70 == 1); }
    { char *a[] = {"agent", "--port", "8080", "--worker", "off"}; CHECK("worker_off", ta_parse_args(5, a, &rc2, &c, err, sizeof err) == 0 && c.worker_on == 0); }
    { char *a[] = {"agent"}; CHECK("port_required", ta_parse_args(1, a, &rc2, &c, err, sizeof err) == -1); }
    { char *a[] = {"agent", "--port", "0"}; CHECK("port_zero_refused", ta_parse_args(3, a, &rc2, &c, err, sizeof err) == -1); }
    { char *a[] = {"agent", "--port", "70000"}; CHECK("port_too_big_refused", ta_parse_args(3, a, &rc2, &c, err, sizeof err) == -1); }
    { char *a[] = {"agent", "--port", "80x"}; CHECK("port_not_number_refused", ta_parse_args(3, a, &rc2, &c, err, sizeof err) == -1); }
    { char *a[] = {"agent", "--port"}; CHECK("missing_value_refused", ta_parse_args(2, a, &rc2, &c, err, sizeof err) == -1); }
    { char *a[] = {"agent", "--port", "1", "--bogus"}; CHECK("unknown_option_refused", ta_parse_args(4, a, &rc2, &c, err, sizeof err) == -1); }
    { char *a[] = {"agent", "--port", "1", "--worker", "maybe"}; CHECK("bad_worker_value_refused", ta_parse_args(5, a, &rc2, &c, err, sizeof err) == -1); }
    { char *a[] = {"agent", "--port", "1", "--worker", "on"}; CHECK("worker_on_refused_without_worker", ta_parse_args(5, a, &v140, &c, err, sizeof err) == -1 && strstr(err, "worker")); }
    { char *a[] = {"agent", "--port", "1", "--worker-busy-us", "10000"}; CHECK("busy_ge_period_refused", ta_parse_args(5, a, &rc2, &c, err, sizeof err) == -1); }
    { char *a[] = {"agent", "--port", "1", "--worker-busy-us", "0"}; CHECK("busy_zero_refused", ta_parse_args(5, a, &rc2, &c, err, sizeof err) == -1); }
    { char *a[] = {"agent", "--port", "1", "--worker-prio", "256"}; CHECK("prio_out_of_range_refused", ta_parse_args(5, a, &rc2, &c, err, sizeof err) == -1); }
    { char *a[] = {"agent", "--port", "1", "--worker-period-us", "999"}; CHECK("period_too_small_refused", ta_parse_args(5, a, &rc2, &c, err, sizeof err) == -1); }
    /* schedule */
    uint64_t m = 99;
    CHECK("busy_end", ta_busy_end(1000, 6000) == 7000);
    CHECK("on_time_next_is_nominal", ta_next_boundary(0, 0, 10000, 6100, &m) == 10000 && m == 0);
    CHECK("exactly_at_nominal_not_missed", ta_next_boundary(0, 0, 10000, 10000, &m) == 10000 && m == 0);
    CHECK("one_missed_advances_without_burst", ta_next_boundary(0, 0, 10000, 12000, &m) == 20000 && m == 1);
    CHECK("two_missed", ta_next_boundary(0, 0, 10000, 25000, &m) == 30000 && m == 2);
    CHECK("landing_on_a_boundary", ta_next_boundary(0, 0, 10000, 20000, &m) == 20000 && m == 1);
    CHECK("nonzero_t0_and_cur", ta_next_boundary(500, 30500, 10000, 41000, &m) == 50500 && m == 1);
    /* HTTP */
    char out[2048]; const char *hj = "{\"ok\":true}";
    const char *r1 = "GET /health HTTP/1.1\r\nHost: x\r\n\r\n";
    int s = ta_http_route(r1, strlen(r1), "1.5.0-rc2", hj, out, sizeof out);
    CHECK("health_200_json", s == 200 && strstr(out, "HTTP/1.0 200") && strstr(out, "application/json") && strstr(out, hj));
    const char *r2 = "GET /version HTTP/1.0\r\n\r\n";
    s = ta_http_route(r2, strlen(r2), "1.5.0-rc2", hj, out, sizeof out);
    CHECK("version_200_text", s == 200 && strstr(out, "\r\n\r\n1.5.0-rc2"));
    const char *r3 = "GET /nope HTTP/1.1\r\n\r\n";
    CHECK("other_path_404", ta_http_route(r3, strlen(r3), "v", hj, out, sizeof out) == 404 && strstr(out, "404"));
    const char *r3b = "GET /healthz HTTP/1.1\r\n\r\n";
    CHECK("prefix_is_not_a_match_404", ta_http_route(r3b, strlen(r3b), "v", hj, out, sizeof out) == 404);
    const char *r4 = "POST /health HTTP/1.1\r\n\r\n";
    CHECK("other_method_405", ta_http_route(r4, strlen(r4), "v", hj, out, sizeof out) == 405);
    const char *r5 = "garbage\r\n\r\n";
    CHECK("malformed_400", ta_http_route(r5, strlen(r5), "v", hj, out, sizeof out) == 400);
    const char *r6 = "GET /health\r\n\r\n";
    CHECK("missing_version_400", ta_http_route(r6, strlen(r6), "v", hj, out, sizeof out) == 400);
    CHECK("no_line_end_400", ta_http_route("GET /health HTTP/1.1", 20, "v", hj, out, sizeof out) == 400);
    CHECK("empty_400", ta_http_route("", 0, "v", hj, out, sizeof out) == 400);
    char *big = malloc(TA_REQ_MAX * 4); memset(big, 'A', TA_REQ_MAX * 4); memcpy(big, "GET /", 5);
    CHECK("long_line_400_no_overflow", ta_http_route(big, TA_REQ_MAX * 4, "v", hj, out, sizeof out) == 400);
    free(big);
    char tiny[40]; memset(tiny, 'Z', sizeof tiny);
    s = ta_http_route(r1, strlen(r1), "v", hj, tiny, 32);
    CHECK("small_out_buffer_truncates_safely", tiny[31] == '\0' && tiny[32] == 'Z' && tiny[39] == 'Z');
    CHECK("embedded_nul_400", ta_http_route("GET /hea\0lth HTTP/1.1\r\n\r\n", 26, "v", hj, out, sizeof out) == 400);
    /* cache */
    char tmpl[] = "/tmp/ta_test_XXXXXX"; char *base = mkdtemp(tmpl); ta_cache_result cr;
    ta_cache_init(base, "1.4.0", &cr);
    char p[256]; snprintf(p, sizeof p, "%s/telematics/v1/cache.dat", base); struct stat sb;
    CHECK("cache_created", cr.dir_created == 1 && cr.file_created == 1 && cr.err == 0 && stat(p, &sb) == 0 && sb.st_size > 0);
    ta_cache_init(base, "1.5.0", &cr);
    CHECK("cache_existing_untouched", cr.dir_existed == 1 && cr.file_existed == 1 && cr.file_created == 0 && cr.err == 0);
    char ro[256]; snprintf(ro, sizeof ro, "%s/ro", base); mkdir(ro, 0555);
    ta_cache_init(ro, "1.4.0", &cr);
    if (geteuid() == 0) { CHECK("cache_unwritable_records_errno (skipped as root)", 1); }
    else { CHECK("cache_unwritable_records_errno", cr.err == EACCES && cr.where[0] != '\0' && cr.dir_created == 0); }
    /* A11: explicit cleanup of the known temp layout (no recursive delete) */
    chmod(ro, 0755); rmdir(ro);
    snprintf(p, sizeof p, "%s/telematics/v1/cache.dat", base); unlink(p);
    snprintf(p, sizeof p, "%s/telematics/v1", base); rmdir(p);
    snprintf(p, sizeof p, "%s/telematics", base); rmdir(p);
    rmdir(base);
    printf("tests/candidates/test_ta_logic.c: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
