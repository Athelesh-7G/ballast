#include <errno.h>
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

/* ---- A8c: bounded attach (bv_region_attach_wait) with a scripted fake shm object ---- */
typedef struct {
    int64_t t;                    /* fake monotonic µs; pause() advances 1000 */
    int64_t t_name, t_size, t_ready, t_live; /* when each step of the creator happens (-1: never) */
    int64_t stuck_size;           /* size reported after t_name and before t_size */
    int open_errno;               /* != 0: open fails with this errno (not ENOENT) */
    int map_fail;
    int stale_frozen;             /* region READY, plant alive, generation frozen */
    int stale_dead;               /* region READY, plant alive 0 (orderly exit), generation > 0 */
    uint32_t ring;                /* ring capacity the creator uses */
    int opens, closes, maps, unmaps, inited;
} fakeshm;
static bv_region RA; /* the fake object's memory */
static void fs_creator(fakeshm *f) {
    if (f->stale_frozen || f->stale_dead) return;
    if (f->t_ready >= 0 && f->t >= f->t_ready && !f->inited) { bv_region_init(&RA, sizeof RA, f->ring, 0); f->inited = 1; }
    if (f->inited && f->t_live >= 0 && f->t >= f->t_live) {
        uint64_t w[BV_SEC_WORDS] = {0};
        bv_sec_set_alive(&RA.plant, 1);
        bv_sec_write(&RA.plant, w, sizeof w); /* one plant write per 1 ms pause */
    }
}
static int fs_open(void *c) {
    fakeshm *f = c;
    if (f->open_errno) return -f->open_errno;
    if (f->t_name < 0 || f->t < f->t_name) return -ENOENT;
    f->opens++;
    return 3;
}
static int64_t fs_size(void *c, int h) {
    fakeshm *f = c; (void)h;
    return (f->t_size >= 0 && f->t >= f->t_size) ? (int64_t)sizeof(bv_region) : f->stuck_size;
}
static void *fs_map(void *c, int h) { fakeshm *f = c; (void)h; if (f->map_fail) return NULL; f->maps++; return &RA; }
static void fs_close(void *c, int h) { fakeshm *f = c; (void)h; f->closes++; }
static void fs_unmap(void *c, void *m) { fakeshm *f = c; (void)m; f->unmaps++; }
static int64_t fs_clk(void *c) { return ((fakeshm *)c)->t; }
static void fs_pause(void *c) { fakeshm *f = c; f->t += 1000; fs_creator(f); }
static const bv_attach_ops FS = {fs_open, fs_size, fs_map, fs_close, fs_unmap, fs_clk, fs_pause};
static fakeshm fs_new(int64_t name, int64_t size, int64_t ready, int64_t live) {
    fakeshm f;
    memset(&f, 0, sizeof f);
    memset(&RA, 0, sizeof RA);
    f.t_name = name; f.t_size = size; f.t_ready = ready; f.t_live = live; f.ring = 16;
    return f;
}
static int fs_attach(fakeshm *f, int64_t timeout, bv_region **out, bv_attach_diag *d) {
    fs_creator(f);
    return bv_region_attach_wait(&FS, f, 16, timeout, out, d);
}

TEST(attach_waits_through_every_creator_step) {
    /* attach before create (ENOENT), after create before ftruncate (size 0), after ftruncate before READY, then live */
    fakeshm f = fs_new(5000, 9000, 14000, 20000);
    bv_region *r = NULL;
    bv_attach_diag d;
    CHECK(fs_attach(&f, 2000000, &r, &d) == BV_ATTACH_OK);
    CHECK(r == &RA && f.t >= 21000 && f.t < 30000); /* accepted only after the plant's generation advanced */
    CHECK(d.saw_enoent && d.saw_bad_size && d.saw_not_ready && d.saw_not_live && d.last_size == (int64_t)sizeof(bv_region));
    CHECK(f.opens == f.closes && f.maps == 1 && f.unmaps == 0); /* every handle closed; one mapping kept */
}

TEST(attach_after_ftruncate_before_ready) {
    fakeshm f = fs_new(0, 0, 8000, 8000);
    bv_region *r = NULL;
    bv_attach_diag d;
    CHECK(fs_attach(&f, 2000000, &r, &d) == BV_ATTACH_OK && !d.saw_enoent && !d.saw_bad_size && d.saw_not_ready);
}

TEST(attach_ready_and_live_at_once) {
    fakeshm f = fs_new(0, 0, 0, 0);
    bv_region *r = NULL;
    bv_attach_diag d;
    CHECK(fs_attach(&f, 2000000, &r, &d) == BV_ATTACH_OK && r == &RA && f.t <= 2000);
}

TEST(attach_timeouts_are_bounded_and_distinct) {
    bv_region *r = NULL;
    bv_attach_diag d;
    fakeshm f = fs_new(-1, -1, -1, -1); /* never created */
    CHECK(fs_attach(&f, 2000000, &r, &d) == BV_ATTACH_TIMEOUT_NO_NAME && f.t >= 2000000 && f.t <= 2001000 && r == NULL);
    f = fs_new(0, -1, -1, -1); /* created, never sized */
    CHECK(fs_attach(&f, 2000000, &r, &d) == BV_ATTACH_TIMEOUT_SIZE && d.last_size == 0 && f.opens == f.closes && r == NULL);
    f = fs_new(0, 0, -1, -1); /* sized, READY never stored */
    CHECK(fs_attach(&f, 2000000, &r, &d) == BV_ATTACH_TIMEOUT_NOT_READY && f.unmaps == f.maps && r == NULL);
    f = fs_new(0, 0, 0, -1); /* READY, plant never publishes */
    CHECK(fs_attach(&f, 2000000, &r, &d) == BV_ATTACH_TIMEOUT_NOT_LIVE && f.unmaps == f.maps && r == NULL);
    f = fs_new(0, 4096, -1, -1); /* wrong non-zero size stays: never mapped */
    f.t_size = -1; f.stuck_size = 4096;
    CHECK(fs_attach(&f, 50000, &r, &d) == BV_ATTACH_TIMEOUT_SIZE && d.last_size == 4096 && f.maps == 0);
    CHECK(strcmp(bv_attach_err(BV_ATTACH_TIMEOUT_NO_NAME), bv_attach_err(BV_ATTACH_TIMEOUT_NOT_LIVE)) != 0);
}

TEST(attach_rejects_stale_region) {
    bv_region *r = NULL;
    bv_attach_diag d;
    uint64_t w[BV_SEC_WORDS] = {0};
    /* crashed earlier run: READY, valid header, plant alive 1, generation frozen */
    fakeshm f = fs_new(0, 0, -1, -1);
    f.stale_frozen = 1;
    bv_region_init(&RA, sizeof RA, 16, 0);
    bv_sec_set_alive(&RA.plant, 1);
    bv_sec_write(&RA.plant, w, sizeof w);
    CHECK(fs_attach(&f, 2000000, &r, &d) == BV_ATTACH_TIMEOUT_NOT_LIVE && r == NULL);
    /* orderly exit of an earlier run: alive 0, generation > 0 */
    f = fs_new(0, 0, -1, -1);
    f.stale_dead = 1;
    bv_region_init(&RA, sizeof RA, 16, 0);
    bv_sec_write(&RA.plant, w, sizeof w);
    bv_sec_set_alive(&RA.plant, 0);
    CHECK(fs_attach(&f, 2000000, &r, &d) == BV_ATTACH_TIMEOUT_NOT_LIVE && r == NULL);
}

TEST(attach_identity_mismatch_fails_at_once) {
    bv_region *r = NULL;
    bv_attach_diag d;
    fakeshm f = fs_new(0, 0, 0, 0);
    f.ring = 8; /* creator's ring capacity differs */
    CHECK(fs_attach(&f, 2000000, &r, &d) == BV_REGION_BAD_RING && f.t == 0 && r == NULL && f.unmaps == f.maps);
    f = fs_new(0, 0, 0, 0);
    fs_creator(&f);
    RA.magic = 0;
    CHECK(bv_region_attach_wait(&FS, &f, 16, 2000000, &r, &d) == BV_REGION_BAD_MAGIC && f.t == 0 && r == NULL);
    f = fs_new(0, 0, 0, 0);
    fs_creator(&f);
    RA.layout_version++;
    CHECK(bv_region_attach_wait(&FS, &f, 16, 2000000, &r, &d) == BV_REGION_BAD_VERSION && r == NULL);
}

TEST(attach_partially_initialised_never_accepted) {
    /* header written but READY not yet stored (creator between memset/header and the release store) */
    bv_region *r = NULL;
    bv_attach_diag d;
    fakeshm f = fs_new(0, 0, -1, -1);
    RA.magic = BV_MAGIC; RA.layout_version = BV_LAYOUT_VERSION; RA.size = sizeof RA; RA.ring_capacity = 16; RA.ring.capacity = 16;
    CHECK(fs_attach(&f, 100000, &r, &d) == BV_ATTACH_TIMEOUT_NOT_READY && r == NULL);
}

TEST(attach_open_and_map_errors) {
    bv_region *r = NULL;
    bv_attach_diag d;
    fakeshm f = fs_new(0, 0, 0, 0);
    f.open_errno = EACCES;
    CHECK(fs_attach(&f, 2000000, &r, &d) == BV_ATTACH_OPEN_ERROR && d.last_errno == EACCES && f.t == 0 && r == NULL);
    f = fs_new(0, 0, 0, 0);
    f.map_fail = 1;
    CHECK(fs_attach(&f, 2000000, &r, &d) == BV_ATTACH_MAP_ERROR && f.opens == f.closes && r == NULL);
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
    RUN(attach_waits_through_every_creator_step);
    RUN(attach_after_ftruncate_before_ready);
    RUN(attach_ready_and_live_at_once);
    RUN(attach_timeouts_are_bounded_and_distinct);
    RUN(attach_rejects_stale_region);
    RUN(attach_identity_mismatch_fails_at_once);
    RUN(attach_partially_initialised_never_accepted);
    RUN(attach_open_and_map_errors);
    RUN(seqlock_states);
    RUN(seqlock_no_torn_reads_under_concurrency);
    RUN(ring_visible_is_last_step_before_head_store);
    RUN(ring_backlog_and_overflow_never_overwrites);
    RUN(ring_spsc_concurrent_in_order_intact);
    DONE();
}
