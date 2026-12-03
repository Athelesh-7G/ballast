/* Host tests of the A8d tick-setting logic (vehicle/diag/ts_logic.c): argument parsing with bounds, and the verdict
 * that compares the requested tick with the values read back before and after (positive and negative). */
#include <stdint.h>
#include <string.h>
#include "../../vehicle/diag/ts_logic.h"
#include "bvtest.h"

TEST(parse_accepts_bounds_and_typical) {
    uint32_t v = 0;
    CHECK(ts_parse_ns("100000", &v) == TS_PARSE_OK && v == 100000);
    CHECK(ts_parse_ns("1000000", &v) == TS_PARSE_OK && v == 1000000);
    CHECK(ts_parse_ns("10000", &v) == TS_PARSE_OK && v == TS_MIN_NS);
    CHECK(ts_parse_ns("10000000", &v) == TS_PARSE_OK && v == TS_MAX_NS);
}

TEST(parse_rejects_bad_input) {
    uint32_t v = 7;
    CHECK(ts_parse_ns("9999", &v) == TS_PARSE_RANGE && v == 7);     /* below the minimum: out unchanged */
    CHECK(ts_parse_ns("10000001", &v) == TS_PARSE_RANGE && v == 7);
    CHECK(ts_parse_ns("-100000", &v) == TS_PARSE_BAD);
    CHECK(ts_parse_ns("100us", &v) == TS_PARSE_BAD);
    CHECK(ts_parse_ns("", &v) == TS_PARSE_BAD);
    CHECK(ts_parse_ns(NULL, &v) == TS_PARSE_BAD);
    CHECK(ts_parse_ns("99999999999999999999", &v) == TS_PARSE_RANGE);
}

TEST(verdict) {
    CHECK(ts_verdict(100000, 1000000, 100000) == TS_EXACT);
    CHECK(ts_verdict(1000000, 1000000, 1000000) == TS_EXACT);       /* restore to the same value is exact */
    CHECK(ts_verdict(100000, 1000000, 1000000) == TS_UNCHANGED);    /* call "succeeded" but nothing changed */
    CHECK(ts_verdict(100000, 1000000, 99987) == TS_OTHER);          /* applied, rounded by the kernel */
    CHECK(ts_verdict(100000, 1000000, 0) == TS_OTHER);
    CHECK(!strcmp(ts_verdict_name(TS_EXACT), "EXACT") && !strcmp(ts_verdict_name(TS_UNCHANGED), "UNCHANGED") &&
          !strcmp(ts_verdict_name(TS_OTHER), "OTHER") && !strcmp(ts_verdict_name(99), "?"));
}

int main(void) {
    RUN(parse_accepts_bounds_and_typical);
    RUN(parse_rejects_bad_input);
    RUN(verdict);
    DONE();
}
