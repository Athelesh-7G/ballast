/* Host tests of vehicle/common/bv_status.c (A11 Task 2.4): the mirror_ctl timing + heartbeat status section of the
 * shared region (plan §5.1, §483; evidence source for F-05b), published with the existing bv_sec seqlock mechanism.
 * Layout (appended after every existing section; layout version 2), the per-cycle update, seqlock write/read
 * consistency (torn read detected, bounded retry), heartbeat monotonicity, the staleness helper (age >= max_age:
 * stale, boundary inclusive, plan §5.3) and a reader that works through a PROT_READ mapping (never writes). */
#include <fcntl.h>
#include <pthread.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include "../../vehicle/common/bv_status.h"
#include "bvtest.h"

TEST(layout_appended_and_versioned) {
    CHECK(BV_LAYOUT_VERSION == 2u);
    CHECK(sizeof(bv_mirror_status) % 8 == 0 && sizeof(bv_mirror_status) <= 8 * BV_SEC_WORDS);
    /* every existing section keeps its place; the mirror section comes after the ring (the last v1 member) */
    CHECK(offsetof(bv_region, lka) < offsetof(bv_region, plant) && offsetof(bv_region, plant) < offsetof(bv_region, act)
          && offsetof(bv_region, act) < offsetof(bv_region, mode) && offsetof(bv_region, mode) < offsetof(bv_region, ring));
    CHECK(offsetof(bv_region, mirror) >= offsetof(bv_region, ring) + sizeof(bv_ring));
}

TEST(update_and_heartbeat) {
    bv_mirror_status s;
    bv_mirror_status_init(&s, 1000, 50000);
    CHECK(s.heartbeat == 0 && s.cycle == -1 && s.release_us == -1 && s.completion_us == -1 && s.response_us == -1
          && s.late_total == 0 && s.warn_total == 0 && s.state == BV_MS_STARTING && s.t0_us == 1000 && s.period_us == 50000);
    bv_mirror_status_update(&s, 0, 1000, 1900, 0, 0);
    CHECK(s.heartbeat == 1 && s.cycle == 0 && s.release_us == 1000 && s.completion_us == 1900 && s.response_us == 900 && s.state == BV_MS_RUNNING);
    bv_mirror_status_update(&s, 1, 51000, 95000, 1, 1);
    CHECK(s.heartbeat == 2 && s.response_us == 44000 && s.late_total == 1 && s.warn_total == 1);
    bv_mirror_status_update(&s, 2, 101000, 133000, 0, 1);
    CHECK(s.heartbeat == 3 && s.late_total == 1 && s.warn_total == 2);
    bv_mirror_status_finish(&s);
    CHECK(s.state == BV_MS_DONE && s.heartbeat == 3 && s.cycle == 2); /* finishing is not a cycle */
}

static bv_region R;

TEST(seqlock_roundtrip_invalid_and_torn) {
    memset(&R, 0, sizeof R);
    bv_mirror_status s, o; uint64_t g = 0;
    CHECK(bv_mirror_status_read(&R, &o, &g) == BV_READ_INVALID);          /* never written */
    bv_mirror_status_init(&s, 0, 50000); bv_mirror_status_update(&s, 0, 0, 700, 0, 0);
    bv_sec_write(&R.mirror, &s, sizeof s);
    CHECK(bv_mirror_status_read(&R, &o, &g) == BV_READ_OK && g == 1 && !memcmp(&o, &s, sizeof s));
    atomic_store(&R.mirror.seq, atomic_load(&R.mirror.seq) + 1);             /* a write in progress (odd) */
    CHECK(bv_mirror_status_read(&R, &o, &g) == BV_READ_UNAVAILABLE);        /* torn: detected, bounded retries */
    atomic_store(&R.mirror.seq, atomic_load(&R.mirror.seq) + 1);             /* write completed */
    CHECK(bv_mirror_status_read(&R, &o, &g) == BV_READ_OK && o.heartbeat == 1);
    /* the lka section is untouched by mirror writes */
    CHECK(R.lka.gen == 0 && atomic_load(&R.lka.seq) == 0);
}

TEST(stale_boundary_inclusive) {
    CHECK(bv_status_stale(1000, -1, 150000) == 1);                 /* never published: stale (UNKNOWN) */
    CHECK(bv_status_stale(151000, 1000, 150000) == 1);             /* age == max_age: stale (inclusive) */
    CHECK(bv_status_stale(150999, 1000, 150000) == 0);             /* age == max_age - 1: fresh */
    CHECK(bv_status_stale(2000000, 1000, 150000) == 1);
    CHECK(bv_status_stale(900, 1000, 150000) == 0);                /* reader clock before the stamp: age < 0, not stale */
    CHECK(bv_status_age_us(151000, 1000) == 150000 && bv_status_age_us(5, -1) == -1);
}

/* Concurrent writer (one status per "cycle") and reader: every OK read is internally consistent, and the observed
 * heartbeat never decreases. */
static atomic_int done_w;
static void *writer(void *a) {
    (void)a;
    bv_mirror_status s; bv_mirror_status_init(&s, 0, 50000);
    for (int64_t k = 0; k < 200000; k++) {
        bv_mirror_status_update(&s, k, k * 50000, k * 50000 + (k % 997), (int)(k % 5 == 0), (int)(k % 3 == 0));
        bv_sec_write(&R.mirror, &s, sizeof s);
    }
    atomic_store(&done_w, 1);
    return NULL;
}
TEST(concurrent_reads_consistent_heartbeat_monotonic) {
    memset(&R, 0, sizeof R); atomic_store(&done_w, 0);
    pthread_t t; pthread_create(&t, NULL, writer, NULL);
    int64_t last = 0; long ok = 0, bad = 0, back = 0;
    while (!atomic_load(&done_w)) {
        bv_mirror_status o; uint64_t g;
        if (bv_mirror_status_read(&R, &o, &g) != BV_READ_OK) continue;
        ok++;
        if (o.heartbeat != o.cycle + 1 || o.response_us != o.completion_us - o.release_us || o.release_us != o.cycle * 50000
            || o.late_total > o.heartbeat || o.warn_total > o.heartbeat) bad++;
        if (o.heartbeat < last) back++;
        last = o.heartbeat;
    }
    pthread_join(t, NULL);
    printf("   status stress: ok reads %ld, inconsistent %ld, heartbeat went back %ld\n", ok, bad, back);
    CHECK(ok > 0 && bad == 0 && back == 0);
}

TEST(reader_through_readonly_mapping) {
    char path[] = "/tmp/bvstatusXXXXXX";
    int fd = mkstemp(path); CHECK(fd >= 0);
    CHECK(ftruncate(fd, sizeof(bv_region)) == 0);
    bv_region *w = mmap(NULL, sizeof(bv_region), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    const bv_region *ro = mmap(NULL, sizeof(bv_region), PROT_READ, MAP_SHARED, fd, 0); /* any write through ro faults */
    CHECK(w != MAP_FAILED && ro != MAP_FAILED);
    bv_mirror_status s, o; uint64_t g;
    bv_mirror_status_init(&s, 0, 50000);
    for (int k = 0; k < 3; k++) { bv_mirror_status_update(&s, k, k * 50000, k * 50000 + 800, 0, 0); bv_sec_write(&w->mirror, &s, sizeof s); }
    CHECK(bv_mirror_status_read(ro, &o, &g) == BV_READ_OK && o.heartbeat == 3 && g == 3);
    munmap(w, sizeof(bv_region)); munmap((void *)ro, sizeof(bv_region)); close(fd); unlink(path);
}

int main(void) {
    RUN(layout_appended_and_versioned);
    RUN(update_and_heartbeat);
    RUN(seqlock_roundtrip_invalid_and_torn);
    RUN(stale_boundary_inclusive);
    RUN(concurrent_reads_consistent_heartbeat_monotonic);
    RUN(reader_through_readonly_mapping);
    DONE();
}
