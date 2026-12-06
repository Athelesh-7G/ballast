/* Host tests of the P0 stub logic (vehicle/diag/p0_logic.c; PROMPT 24 E2): grid alignment, release times, the
 * bounded recorder, and the skip rule (a release that has passed is skipped and counted; the grid never shifts).
 * Written before p0_logic.c. */
#include <stdint.h>
#include "../../vehicle/diag/p0_logic.h"
#include "bvtest.h"

TEST(t0_aligned_up) {
    CHECK(p0_t0(1500, 0, 1000) == 2000);
    CHECK(p0_t0(2000, 0, 1000) == 2000);
    CHECK(p0_t0(2001, 5000, 1000) == 8000);
    CHECK(p0_t0(0, 0, 1000) == 0);
}

TEST(release_grid) {
    CHECK(p0_release(8000, 1000, 0) == 8000);
    CHECK(p0_release(8000, 1000, 59999) == 8000 + 59999LL * 1000);
}

TEST(recorder_bounded) {
    int64_t rel[3], wake[3];
    p0_rec r;
    p0_rec_init(&r, rel, wake, 3);
    CHECK(r.n == 0 && r.drops == 0 && r.skipped == 0);
    CHECK(p0_rec_add(&r, 1000, 1007) == 0 && p0_rec_add(&r, 2000, 2010) == 0 && p0_rec_add(&r, 3000, 3001) == 0);
    CHECK(p0_rec_add(&r, 4000, 4002) == -1 && r.n == 3 && r.drops == 1);
    CHECK(rel[1] == 2000 && wake[1] == 2010 && wake[2] == 3001);
}

TEST(next_on_time_no_skip) {
    int64_t rel[1], wake[1];
    p0_rec r;
    p0_rec_init(&r, rel, wake, 1);
    /* release 0 at 1000 handled, clock 1050: release 1 (2000) still ahead */
    CHECK(p0_next(&r, 1000, 1000, 0, 1050, 100) == 1 && r.skipped == 0);
    /* boundary: clock exactly at release 1 is not "passed" (sleep returns at once, lateness 0) */
    CHECK(p0_next(&r, 1000, 1000, 0, 2000, 100) == 1 && r.skipped == 0);
}

TEST(next_behind_skips_and_counts) {
    int64_t rel[1], wake[1];
    p0_rec r;
    p0_rec_init(&r, rel, wake, 1);
    /* clock 1 us after release 1: release 1 skipped, next is 2 */
    CHECK(p0_next(&r, 1000, 1000, 0, 2001, 100) == 2 && r.skipped == 1);
    /* 3.5 periods late: releases 3, 4, 5 passed (k = 2 handled; release 5 = 6000 < 6500), next 6 */
    CHECK(p0_next(&r, 1000, 1000, 2, 6500, 100) == 6 && r.skipped == 4);
}

TEST(next_capped_at_limit) {
    int64_t rel[1], wake[1];
    p0_rec r;
    p0_rec_init(&r, rel, wake, 1);
    /* run of 5 releases (0..4): k = 3 handled at clock far beyond the end: release 4 skipped, returns the limit */
    CHECK(p0_next(&r, 1000, 1000, 3, 99000, 5) == 5 && r.skipped == 1);
    CHECK(p0_next(&r, 1000, 1000, 4, 99000, 5) == 5 && r.skipped == 1); /* the last release: nothing more to skip */
}

int main(void) {
    RUN(t0_aligned_up);
    RUN(release_grid);
    RUN(recorder_bounded);
    RUN(next_on_time_no_skip);
    RUN(next_behind_skips_and_counts);
    RUN(next_capped_at_limit);
    DONE();
}
