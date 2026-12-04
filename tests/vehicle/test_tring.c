/* Host tests of vehicle/common/bv_tring.c (P-A10-1, Prompt 16 amendment 1): init/check, publish/read in order, a
 * cursor lapped once and several times (resync to the oldest safe record, drops counted), an in-progress or
 * overwritten slot skipped and counted (never emitted), the reader working through a PROT_READ mapping (no writes),
 * a concurrent writer/reader stress (no inconsistent record is ever emitted; emitted + dropped accounts for every
 * index), and the --no-tele-ring flag stripping. */
#define _GNU_SOURCE
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include "../../vehicle/common/bv_tring.h"
#include "bvtest.h"

static bv_tring *mk(uint32_t cap) {
    size_t b = bv_tring_bytes(cap);
    void *m = aligned_alloc(64, (b + 63) / 64 * 64);
    CHECK(bv_tring_init(m, b, cap, BV_TSRC_LKA, 1, "0123456789abcdef0123456789abcdef", "run-1") == 0);
    return m;
}
static void pub(bv_tring *r, int64_t v) { bv_tele_fn f = {.ts_us = v, .cycle = v, .release_us = v, .compute_us = v, .response_us = -1, .cmd_seq = (uint32_t)(v + 1), .fn = BV_TSRC_LKA, .late = -1, .warn = -1}; bv_tring_publish(r, &f, sizeof f); }

TEST(init_and_check) {
    CHECK(bv_tring_bytes(8) == sizeof(bv_tring) + 8 * sizeof(bv_tslot));
    CHECK(sizeof(bv_tslot) == 128 && sizeof(bv_tele_fn) <= 8 * BV_TRING_WORDS && sizeof(bv_tele_gw) <= 8 * BV_TRING_WORDS && sizeof(bv_tele_plant) <= 8 * BV_TRING_WORDS);
    char buf[8192];
    CHECK(bv_tring_init(buf, sizeof buf, 6, 1, 1, "b", "r") == -1);        /* not a power of two */
    CHECK(bv_tring_init(buf, 100, 8, 1, 1, "b", "r") == -1);               /* too small */
    bv_tring *r = mk(8);
    CHECK(bv_tring_check(r, bv_tring_bytes(8)) == 0);
    CHECK(bv_tring_check(r, bv_tring_bytes(8) - 1) == -5);
    CHECK(r->capacity == 8 && r->src == BV_TSRC_LKA && r->tele_on == 1 && !strcmp(r->run_id, "run-1") && atomic_load(&r->head) == 0);
    r->magic = 1; CHECK(bv_tring_check(r, bv_tring_bytes(8)) == -1);
    free(r);
}

TEST(read_in_order_and_empty) {
    bv_tring *r = mk(8); bv_tcursor c; bv_tele_fn f; uint64_t ix;
    bv_tcursor_init_oldest(&c, r);
    CHECK(bv_tring_read(r, &c, &f, sizeof f, &ix) == 0);
    for (int i = 0; i < 5; i++) pub(r, i);
    for (int i = 0; i < 5; i++) { CHECK(bv_tring_read(r, &c, &f, sizeof f, &ix) == 1); CHECK(ix == (uint64_t)i && f.cycle == i && f.cmd_seq == (uint32_t)i + 1); }
    CHECK(bv_tring_read(r, &c, &f, sizeof f, &ix) == 0);
    CHECK(c.emitted == 5 && c.dropped == 0 && c.lapped_events == 0 && c.torn == 0);
    free(r);
}

TEST(lapped_once) {
    bv_tring *r = mk(8); bv_tcursor c; bv_tele_fn f; uint64_t ix;
    bv_tcursor_init_oldest(&c, r);
    for (int i = 0; i < 10; i++) pub(r, i);           /* head 10, cap 8: oldest safe = 10 - 8 + 1 = 3 */
    CHECK(bv_tring_read(r, &c, &f, sizeof f, &ix) == 1);
    CHECK(ix == 3 && f.cycle == 3 && c.dropped == 3 && c.lapped_events == 1);
    int n = 1; while (bv_tring_read(r, &c, &f, sizeof f, &ix) == 1) n++;
    CHECK(n == 7 && f.cycle == 9 && c.emitted == 7 && c.emitted + c.dropped == 10);
    free(r);
}

TEST(lapped_several_times) {
    bv_tring *r = mk(8); bv_tcursor c; bv_tele_fn f; uint64_t ix;
    bv_tcursor_init_oldest(&c, r);
    for (int i = 0; i < 4; i++) pub(r, i);
    CHECK(bv_tring_read(r, &c, &f, sizeof f, &ix) == 1 && ix == 0);
    for (int i = 4; i < 40; i++) pub(r, i);           /* head 40: oldest safe 33 */
    CHECK(bv_tring_read(r, &c, &f, sizeof f, &ix) == 1 && ix == 33 && c.dropped == 32 && c.lapped_events == 1);
    for (int i = 40; i < 100; i++) pub(r, i);         /* head 100: oldest safe 93 */
    CHECK(bv_tring_read(r, &c, &f, sizeof f, &ix) == 1 && ix == 93 && c.lapped_events == 2);
    while (bv_tring_read(r, &c, &f, sizeof f, &ix) == 1) {}
    CHECK(c.emitted + c.dropped == 100 && f.cycle == 99);
    free(r);
}

TEST(in_progress_and_overwritten_slot_skipped_and_counted) {
    bv_tring *r = mk(8); bv_tcursor c; bv_tele_fn f; uint64_t ix;
    bv_tcursor_init_oldest(&c, r);
    for (int i = 0; i < 4; i++) pub(r, i);
    atomic_store(&r->slot[1].seq, 2 * (1 + 8) + 1);  /* slot of record 1 now shows record 9 being written (in progress) */
    atomic_store(&r->slot[2].seq, 2 * (2 + 8) + 2);  /* slot of record 2 now holds record 10 (overwritten) */
    CHECK(bv_tring_read(r, &c, &f, sizeof f, &ix) == 1 && ix == 0);
    CHECK(bv_tring_read(r, &c, &f, sizeof f, &ix) == 1 && ix == 3 && f.cycle == 3);   /* 1 and 2 skipped, never emitted */
    CHECK(c.torn == 1 && c.dropped == 2 && c.emitted == 2);
    free(r);
}

TEST(reader_through_readonly_mapping) {
    char path[] = "/tmp/bv_tring_ro_XXXXXX";
    int fd = mkstemp(path); unlink(path);
    size_t b = bv_tring_bytes(16);
    CHECK(ftruncate(fd, (off_t)b) == 0);
    bv_tring *w = mmap(NULL, b, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    const bv_tring *ro = mmap(NULL, b, PROT_READ, MAP_SHARED, fd, 0);   /* any write through ro would fault */
    CHECK(w != MAP_FAILED && ro != MAP_FAILED);
    CHECK(bv_tring_init(w, b, 16, BV_TSRC_GW, 1, "b", "r") == 0);
    bv_tele_gw g = {.ts_us = 5, .cycle = 7, .e2e_us = 1300, .cmd_seq = 8, .fresh = 1, .applied_delta = 0.25};
    for (int i = 0; i < 20; i++) { g.cycle = i; bv_tring_publish(w, &g, sizeof g); }
    CHECK(bv_tring_check(ro, b) == 0);
    bv_tcursor c; bv_tele_gw o; uint64_t ix; int n = 0;
    bv_tcursor_init_oldest(&c, ro);
    while (bv_tring_read(ro, &c, &o, sizeof o, &ix) == 1) n++;
    CHECK(n == 15 && o.cycle == 19 && o.applied_delta == 0.25 && c.dropped == 0);   /* init_oldest starts at 20-16+1 = 5 */
    munmap(w, b); munmap((void *)ro, b); close(fd);
}

static bv_tring *SR; static volatile int SDONE;
static void *writer(void *a) {
    (void)a;
    for (int64_t i = 0; i < 200000; i++) {
        bv_tele_fn f; int64_t *p = (int64_t *)&f;
        for (size_t k = 0; k < sizeof f / 8; k++) p[k] = i;   /* every word = index: a torn copy would mix values */
        bv_tring_publish(SR, &f, sizeof f);
    }
    SDONE = 1;
    return NULL;
}
TEST(concurrent_writer_reader_never_emits_inconsistent) {
    SR = mk(64); SDONE = 0;
    pthread_t t; pthread_create(&t, NULL, writer, NULL);
    bv_tcursor c; bv_tele_fn f; uint64_t ix; int bad = 0;
    bv_tcursor_init_oldest(&c, SR);
    for (;;) {
        int got = bv_tring_read(SR, &c, &f, sizeof f, &ix);
        if (got) { int64_t *p = (int64_t *)&f; for (size_t k = 0; k < sizeof f / 8; k++) if (p[k] != (int64_t)ix) bad++; }
        else if (SDONE && c.next >= atomic_load(&SR->head)) break;
    }
    pthread_join(t, NULL);
    CHECK(bad == 0);
    CHECK(c.emitted + c.dropped == 200000);
    printf("   stress: emitted %llu dropped %llu lapped %llu torn %llu\n", (unsigned long long)c.emitted, (unsigned long long)c.dropped,
           (unsigned long long)c.lapped_events, (unsigned long long)c.torn);
    free(SR);
}

TEST(tele_flag) {
    char a0[] = "lka_steer", a1[] = "--params", a2[] = "p", a3[] = "--no-tele-ring", a4[] = "--run-id", a5[] = "r";
    char *v[] = {a0, a1, a2, a3, a4, a5, NULL}; int c = 6;
    CHECK(bv_tele_flag(&c, v) == 0 && c == 5 && !strcmp(v[3], "--run-id") && !strcmp(v[4], "r") && v[5] == NULL);
    char *w[] = {a0, a1, a2, NULL}; int d = 3;
    CHECK(bv_tele_flag(&d, w) == 1 && d == 3);
}

/* A11 Task 2.3: header validation. Every field a reader relies on is checked; a rejected header never leads to a slot read. */
TEST(header_rejections) {
    bv_tring *r = mk(8); size_t b = bv_tring_bytes(8);
    CHECK(bv_tring_check(r, b) == 0);
    r->version = BV_TRING_VERSION + 1; CHECK(bv_tring_check(r, b) == -2); r->version = BV_TRING_VERSION;
    r->slot_size = 64; CHECK(bv_tring_check(r, b) == -3); r->slot_size = (uint32_t)sizeof(bv_tslot);
    r->capacity = 6; CHECK(bv_tring_check(r, b) == -4);
    r->capacity = 0; CHECK(bv_tring_check(r, b) == -4);
    r->capacity = 1; CHECK(bv_tring_check(r, b) == -4);
    r->capacity = 1u << 31; CHECK(bv_tring_check(r, b) == -5);   /* claims more slots than the mapping holds */
    r->capacity = 16; CHECK(bv_tring_check(r, b) == -5);
    r->capacity = 8; CHECK(bv_tring_check(r, b) == 0);
    CHECK(bv_tring_check(r, sizeof(bv_tring) - 1) == -5);       /* mapping smaller than the header */
    CHECK(bv_tring_check(r, 0) == -5);
    free(r);
}

/* A ring that ends exactly at a PROT_NONE guard page: reading every slot never faults, and a header whose capacity
 * changes after attach makes the reader fail (counted) instead of indexing past the mapping. */
TEST(reader_never_reads_past_mapping) {
    long pg = sysconf(_SC_PAGESIZE);
    size_t b = bv_tring_bytes(8), span = ((b + (size_t)pg - 1) / (size_t)pg + 1) * (size_t)pg;
    char *base = mmap(NULL, span + (size_t)pg, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    CHECK(base != MAP_FAILED);
    CHECK(mprotect(base + span, (size_t)pg, PROT_NONE) == 0);
    bv_tring *r = (bv_tring *)(base + span - b);                 /* last slot ends at the guard page */
    CHECK(((uintptr_t)r & 7u) == 0);
    CHECK(bv_tring_init(r, b, 8, BV_TSRC_LKA, 1, "b", "r") == 0 && bv_tring_check(r, b) == 0);
    for (int v = 0; v < 20; v++) pub(r, v);
    bv_tcursor c; bv_tele_fn f; uint64_t ix; int n = 0;
    bv_tcursor_init_oldest(&c, r);
    CHECK(c.cap == 8);
    while (bv_tring_read(r, &c, &f, sizeof f, &ix) == 1) n++;
    CHECK(n == 7 && c.hdr_errors == 0);                         /* head 20, cap 8: indices 13..19 */
    pub(r, 20);
    r->capacity = 1024;                                           /* header changed after attach */
    atomic_store(&r->head, 1000);
    CHECK(bv_tring_read(r, &c, &f, sizeof f, &ix) == -1 && c.hdr_errors == 1 && c.emitted == 7);
    r->capacity = 8; r->magic = 0;
    CHECK(bv_tring_read(r, &c, &f, sizeof f, &ix) == -1 && c.hdr_errors == 2);
    bv_tcursor z; memset(&z, 0, sizeof z);                        /* never initialised: refused, nothing read */
    r->magic = BV_TRING_MAGIC;
    CHECK(bv_tring_read(r, &z, &f, sizeof f, &ix) == -1 && z.hdr_errors == 1);
    munmap(base, span + (size_t)pg);
}

int main(void) {
    RUN(init_and_check);
    RUN(read_in_order_and_empty);
    RUN(lapped_once);
    RUN(lapped_several_times);
    RUN(in_progress_and_overwritten_slot_skipped_and_counted);
    RUN(reader_through_readonly_mapping);
    RUN(concurrent_writer_reader_never_emits_inconsistent);
    RUN(tele_flag);
    RUN(header_rejections);
    RUN(reader_never_reads_past_mapping);
    DONE();
}
