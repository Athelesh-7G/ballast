#include <pthread.h>
#include <stdatomic.h>
#include <string.h>

#include "../../vehicle/common/bv_shm.h"
#include "bvparams_load.h"
#include "bvtest.h"

static bv_params P;
static bv_region R; /* static: zero-filled like a fresh shm object */

typedef struct {
    int64_t t;
    int64_t step;
    int calls;
} fakeclk;
static int64_t fclk(void *c) { fakeclk *f = c; f->calls++; return f->t; }
static void fpause(void *c) { fakeclk *f = c; f->t += f->step; }

TEST(region_init_and_validate) {
    memset(&R, 0xA5, sizeof R); /* garbage first: init must clear every section */
    CHECK(bv_region_init(&R, sizeof R, (uint32_t)P.ring_capacity, 0) == BV_REGION_OK);
    CHECK(bv_region_validate(&R, sizeof R, (uint32_t)P.ring_capacity) == BV_REGION_OK);
    bv_lka_status ls;
    CHECK(bv_sec_read(&R.lka, &ls, sizeof ls, BV_SEQ_RETRIES, NULL) == BV_READ_INVALID);
    bv_plant_state ps;
    CHECK(bv_sec_read(&R.plant, &ps, sizeof ps, BV_SEQ_RETRIES, NULL) == BV_READ_INVALID);
    CHECK(bv_sec_alive(&R.act) == 0 && bv_ring_depth(&R.ring) == 0);
}

TEST(region_rejections) {
    bv_region_init(&R, sizeof R, (uint32_t)P.ring_capacity, 0);
    CHECK(bv_region_validate(&R, sizeof R, (uint32_t)P.ring_capacity + 1) == BV_REGION_BAD_RING);
    CHECK(bv_region_validate(&R, sizeof R - 8, (uint32_t)P.ring_capacity) == BV_REGION_BAD_SIZE);
    R.magic ^= 1;
    CHECK(bv_region_validate(&R, sizeof R, (uint32_t)P.ring_capacity) == BV_REGION_BAD_MAGIC);
    R.magic ^= 1;
    R.layout_version++;
    CHECK(bv_region_validate(&R, sizeof R, (uint32_t)P.ring_capacity) == BV_REGION_BAD_VERSION);
    R.layout_version--;
    atomic_store(&R.init_state, 0);
    CHECK(bv_region_validate(&R, sizeof R, (uint32_t)P.ring_capacity) == BV_REGION_NOT_READY);
    CHECK(bv_region_init(&R, sizeof R - 8, 16, 0) == BV_REGION_BAD_SIZE);
    CHECK(bv_region_init(&R, sizeof R, 0, 0) == BV_REGION_BAD_RING);
    CHECK(bv_region_init(&R, sizeof R, BV_RING_MAX + 1, 0) == BV_REGION_BAD_RING);
}

TEST(attach_wait_bounded) {
    memset(&R, 0, sizeof R); /* never initialised */
    fakeclk f = {1000, 1000, 0};
    CHECK(bv_region_wait_ready(&R, sizeof R, 16, 5000, fclk, fpause, &f) == BV_REGION_TIMEOUT);
    CHECK(f.t >= 6000 && f.t <= 7000); /* stopped at the bound */
    bv_region_init(&R, sizeof R, 16, 0);
    f.t = 0;
    CHECK(bv_region_wait_ready(&R, sizeof R, 16, 5000, fclk, fpause, &f) == BV_REGION_OK);
    R.magic = 0; /* READY but wrong magic: rejected at once, no waiting */
    f.t = 0;
    f.calls = 0;
    CHECK(bv_region_wait_ready(&R, sizeof R, 16, 5000, fclk, fpause, &f) == BV_REGION_BAD_MAGIC && f.t == 0);
}

TEST(seqlock_states) {
    bv_region_init(&R, sizeof R, 16, 0);
    bv_mode_req m = {1, 7}, o;
    uint64_t g = 0;
    bv_sec_write(&R.mode, &m, sizeof m);
    CHECK(bv_sec_read(&R.mode, &o, sizeof o, BV_SEQ_RETRIES, &g) == BV_READ_OK && g == 1 && o.mode == 1 && o.req_seq == 7);
    bv_sec_write(&R.mode, &m, sizeof m);
    CHECK(bv_sec_read(&R.mode, &o, sizeof o, BV_SEQ_RETRIES, &g) == BV_READ_OK && g == 2);
    /* writer stuck mid-write (odd seq): bounded read -> UNAVAILABLE, output untouched */
    atomic_fetch_add(&R.mode.seq, 1);
    o.mode = 99;
    CHECK(bv_sec_read(&R.mode, &o, sizeof o, BV_SEQ_RETRIES, &g) == BV_READ_UNAVAILABLE && o.mode == 99);
    atomic_fetch_add(&R.mode.seq, 1);
    CHECK(bv_sec_read(&R.mode, &o, sizeof o, BV_SEQ_RETRIES, &g) == BV_READ_OK);
    bv_sec_set_alive(&R.mode, 1);
    CHECK(bv_sec_alive(&R.mode) == 1);
}

/* concurrent writer/reader: a payload of (x, ~x, x+1, ...) must never be read torn */
static atomic_int stop_flag;
static void *writer(void *a) {
    (void)a;
    bv_plant_state s;
    memset(&s, 0, sizeof s);
    for (int64_t i = 1; !atomic_load(&stop_flag); i++) {
        s.plant_ts_us = i;
        s.lag_us = ~i;
        s.mode = i + 1;
        s.mode_seq = i * 3;
        bv_sec_write(&R.plant, &s, sizeof s);
    }
    return NULL;
}
TEST(seqlock_no_torn_reads_under_concurrency) {
    bv_region_init(&R, sizeof R, 16, 0);
    atomic_store(&stop_flag, 0);
    pthread_t th;
    pthread_create(&th, NULL, writer, NULL);
    long ok = 0, torn = 0, unav = 0;
    for (int k = 0; k < 2000000; k++) {
        bv_plant_state s;
        int rc = bv_sec_read(&R.plant, &s, sizeof s, BV_SEQ_RETRIES, NULL);
        if (rc == BV_READ_OK) {
            ok++;
            if (s.lag_us != ~s.plant_ts_us || s.mode != s.plant_ts_us + 1 || s.mode_seq != s.plant_ts_us * 3) torn++;
        } else if (rc == BV_READ_UNAVAILABLE) unav++;
    }
    atomic_store(&stop_flag, 1);
    pthread_join(th, NULL);
    printf("  concurrent seqlock: ok=%ld torn=%ld unavailable=%ld\n", ok, torn, unav);
    CHECK(torn == 0);
    CHECK(ok > 0);
}

/* ---- ring ---- */
static bv_ring *RG;
static uint64_t head_at_stamp;
static int64_t delta_at_stamp_ok;
static int64_t ctr;
static int64_t ring_clk(void *c) {
    (void)c;
    head_at_stamp = atomic_load(&RG->head);
    const bv_cmd *e = &RG->e[head_at_stamp % RG->capacity];
    delta_at_stamp_ok = (e->delta_lka == 0.25 && e->cmd_seq == 77); /* fields already written */
    return ++ctr;
}
TEST(ring_visible_is_last_step_before_head_store) {
    bv_region_init(&R, sizeof R, 16, 0);
    RG = &R.ring;
    bv_cmd c = {0};
    c.cmd_seq = 77;
    c.cycle = 5;
    c.delta_lka = 0.25;
    int64_t vis;
    uint64_t slot;
    CHECK(bv_ring_push(RG, &c, ring_clk, NULL, &vis, &slot) == BV_RING_OK);
    CHECK(head_at_stamp == 0);     /* stamp taken before the head was published */
    CHECK(delta_at_stamp_ok == 1); /* and after every other field was written */
    CHECK(atomic_load(&RG->head) == 1);
    bv_ring_set_post(RG, slot, 1234);
    bv_cmd o;
    CHECK(bv_ring_pop(RG, &o) == 0 && o.visible_us == vis && o.post_publish_us == 1234 && o.cmd_seq == 77 && o.cycle == 5);
    CHECK(bv_ring_pop(RG, &o) == -1); /* empty */
}

TEST(ring_backlog_and_overflow_never_overwrites) {
    bv_region_init(&R, sizeof R, (uint32_t)P.ring_capacity, 0);
    RG = &R.ring;
    bv_cmd c = {0};
    int full = 0;
    for (int i = 0; i < (int)P.ring_capacity + 3; i++) {
        c.cmd_seq = (uint32_t)(i + 1);
        c.cycle = i;
        c.delta_lka = 0.0;
        if (bv_ring_push(RG, &c, ring_clk, NULL, NULL, NULL) == BV_RING_FULL) full++;
    }
    CHECK(full == 3);
    CHECK(bv_ring_depth(RG) == (uint64_t)P.ring_capacity);
    bv_cmd o;
    for (int i = 0; i < (int)P.ring_capacity; i++) CHECK(bv_ring_pop(RG, &o) == 0 && o.cycle == i); /* oldest first, none lost */
    CHECK(bv_ring_pop(RG, &o) == -1);
    c.cycle = 99; /* space again after draining */
    CHECK(bv_ring_push(RG, &c, ring_clk, NULL, NULL, NULL) == BV_RING_OK);
}

static void *producer(void *a) {
    (void)a;
    bv_cmd c = {0};
    for (int64_t i = 0; i < 300000;) {
        c.cmd_seq = (uint32_t)i;
        c.cycle = i;
        c.release_us = i * 7;
        c.delta_lka = (double)i;
        if (bv_ring_push(RG, &c, ring_clk, NULL, NULL, NULL) == BV_RING_OK) i++;
    }
    return NULL;
}
TEST(ring_spsc_concurrent_in_order_intact) {
    bv_region_init(&R, sizeof R, 16, 0);
    RG = &R.ring;
    pthread_t th;
    pthread_create(&th, NULL, producer, NULL);
    int64_t next = 0, bad = 0;
    while (next < 300000) {
        bv_cmd o;
        if (bv_ring_pop(RG, &o)) continue;
        if (o.cycle != next || o.release_us != next * 7 || o.delta_lka != (double)next || o.cmd_seq != (uint32_t)next) bad++;
        next++;
    }
    pthread_join(th, NULL);
    CHECK(bad == 0);
}

int main(int argc, char **argv) {
    P = bvt_load_params(argc, argv);
    RUN(region_init_and_validate);
    RUN(region_rejections);
    RUN(attach_wait_bounded);
    RUN(seqlock_states);
    RUN(seqlock_no_torn_reads_under_concurrency);
    RUN(ring_visible_is_last_step_before_head_store);
    RUN(ring_backlog_and_overflow_never_overwrites);
    RUN(ring_spsc_concurrent_in_order_intact);
    DONE();
}
