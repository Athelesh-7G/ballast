/* Host tests of the A8c wake-probe logic (vehicle/diag/wp_logic.c): schedule (same alignment as lka_steer's t0),
 * lateness definition (woke - target, integer µs), preallocated recorder with counted overflow, threshold counts. */
#include <stdint.h>
#include <string.h>
#include "../../vehicle/diag/wp_logic.h"
#include "bvtest.h"

TEST(t0_aligned_up_like_lka) {
    CHECK(wp_t0(1000, 0, 10000) == 10000);        /* rounded up to a period multiple */
    CHECK(wp_t0(10000, 0, 10000) == 10000);       /* already aligned */
    CHECK(wp_t0(10001, 5000, 10000) == 20000);    /* lead added first */
    CHECK(wp_t0(0, 0, 10000) == 0);
}

TEST(target_and_lateness) {
    CHECK(wp_target(20000, 10000, 0) == 20000 && wp_target(20000, 10000, 3) == 50000);
    CHECK(wp_lateness(50207, 50000) == 207);
    CHECK(wp_lateness(50000, 50000) == 0);
    CHECK(wp_lateness(49999, 50000) == -1); /* an early return is recorded as negative, never hidden */
}

TEST(recorder_bounded_and_counts) {
    int64_t buf[4];
    wp_rec r;
    wp_rec_init(&r, buf, 4);
    CHECK(r.n == 0 && r.drops == 0);
    CHECK(wp_rec_add(&r, 100) == 0 && wp_rec_add(&r, 1200) == 0 && wp_rec_add(&r, 500) == 0 && wp_rec_add(&r, 2500) == 0);
    CHECK(wp_rec_add(&r, 7) == -1 && r.n == 4 && r.drops == 1); /* overflow: not stored, counted */
    CHECK(wp_rec_add(&r, 8) == -1 && r.drops == 2 && buf[3] == 2500);
    CHECK(wp_count_above(&r, 500) == 2);  /* strictly greater: 500 itself is not counted */
    CHECK(wp_count_above(&r, 1000) == 2 && wp_count_above(&r, 2000) == 1 && wp_count_above(&r, 3000) == 0);
    CHECK(wp_max(&r) == 2500 && wp_min(&r) == 100);
}

TEST(recorder_empty_and_zero_capacity) {
    wp_rec r;
    wp_rec_init(&r, NULL, 0);
    CHECK(wp_rec_add(&r, 1) == -1 && r.drops == 1 && r.n == 0);
    CHECK(wp_count_above(&r, 0) == 0 && wp_max(&r) == INT64_MIN && wp_min(&r) == INT64_MAX);
}

int main(void) {
    RUN(t0_aligned_up_like_lka);
    RUN(target_and_lateness);
    RUN(recorder_bounded_and_counts);
    RUN(recorder_empty_and_zero_capacity);
    DONE();
}
