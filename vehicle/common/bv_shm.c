#include "bv_shm.h"

#include <errno.h>

#include <string.h>

_Static_assert(sizeof(bv_lka_status) % 8 == 0 && sizeof(bv_lka_status) <= 8 * BV_SEC_WORDS, "lka payload");
_Static_assert(sizeof(bv_plant_state) % 8 == 0 && sizeof(bv_plant_state) <= 8 * BV_SEC_WORDS, "plant payload");
_Static_assert(sizeof(bv_act_state) % 8 == 0 && sizeof(bv_act_state) <= 8 * BV_SEC_WORDS, "act payload");
_Static_assert(sizeof(bv_mode_req) % 8 == 0 && sizeof(bv_mode_req) <= 8 * BV_SEC_WORDS, "mode payload");
_Static_assert(sizeof(bv_cmd) == 64, "one command entry per cache line");

void bv_sec_write(bv_sec *s, const void *payload, size_t n) {
    uint64_t w[BV_SEC_WORDS];
    memset(w, 0, sizeof w);
    memcpy(w, payload, n);
    uint32_t q = atomic_load_explicit(&s->seq, memory_order_relaxed);
    atomic_store_explicit(&s->seq, q + 1, memory_order_relaxed);
    atomic_thread_fence(memory_order_release);
    for (size_t i = 0; i < BV_SEC_WORDS; i++) __atomic_store_n(&s->w[i], w[i], __ATOMIC_RELAXED);
    __atomic_store_n(&s->gen, __atomic_load_n(&s->gen, __ATOMIC_RELAXED) + 1, __ATOMIC_RELAXED);
    atomic_store_explicit(&s->seq, q + 2, memory_order_release);
}

int bv_sec_read(const bv_sec *s, void *payload, size_t n, int retries, uint64_t *gen_out) {
    uint64_t w[BV_SEC_WORDS];
    for (int t = 0; t < retries; t++) {
        uint32_t s1 = atomic_load_explicit(&((bv_sec *)s)->seq, memory_order_acquire);
        if (s1 & 1u) continue;
        for (size_t i = 0; i < BV_SEC_WORDS; i++) w[i] = __atomic_load_n(&s->w[i], __ATOMIC_RELAXED);
        uint64_t g = __atomic_load_n(&s->gen, __ATOMIC_RELAXED);
        atomic_thread_fence(memory_order_acquire);
        uint32_t s2 = atomic_load_explicit(&((bv_sec *)s)->seq, memory_order_relaxed);
        if (s1 != s2) continue;
        if (g == 0) return BV_READ_INVALID;
        memcpy(payload, w, n);
        if (gen_out) *gen_out = g;
        return BV_READ_OK;
    }
    return BV_READ_UNAVAILABLE;
}

void bv_sec_set_alive(bv_sec *s, uint32_t alive) { atomic_store_explicit(&s->alive, alive, memory_order_release); }
uint32_t bv_sec_alive(const bv_sec *s) { return atomic_load_explicit(&((bv_sec *)s)->alive, memory_order_acquire); }

int bv_ring_push(bv_ring *r, const bv_cmd *c, bv_clock_fn clk, void *ctx, int64_t *visible_out, uint64_t *slot_out) {
    uint64_t h = atomic_load_explicit(&r->head, memory_order_relaxed);
    uint64_t t = atomic_load_explicit(&r->tail, memory_order_acquire);
    if (h - t >= r->capacity) return BV_RING_FULL;
    uint64_t slot = h % r->capacity;
    bv_cmd *e = &r->e[slot];
    e->cmd_seq = c->cmd_seq;
    e->flags = c->flags;
    e->cycle = c->cycle;
    e->release_us = c->release_us;
    e->delta_lka = c->delta_lka;
    e->plant_age_seen_us = c->plant_age_seen_us;
    e->pad = 0;
    __atomic_store_n(&e->post_publish_us, 0, __ATOMIC_RELAXED);
    int64_t vis = clk(ctx); /* the last step before the visibility event */
    e->visible_us = vis;
    atomic_store_explicit(&r->head, h + 1, memory_order_release); /* the visibility event */
    if (visible_out) *visible_out = vis;
    if (slot_out) *slot_out = slot;
    return BV_RING_OK;
}

void bv_ring_set_post(bv_ring *r, uint64_t slot, int64_t post_publish_us) {
    __atomic_store_n(&r->e[slot % r->capacity].post_publish_us, post_publish_us, __ATOMIC_RELAXED);
}

int bv_ring_pop(bv_ring *r, bv_cmd *out) {
    uint64_t t = atomic_load_explicit(&r->tail, memory_order_relaxed);
    uint64_t h = atomic_load_explicit(&r->head, memory_order_acquire);
    if (t == h) return -1;
    const bv_cmd *e = &r->e[t % r->capacity];
    out->cmd_seq = e->cmd_seq;
    out->flags = e->flags;
    out->cycle = e->cycle;
    out->release_us = e->release_us;
    out->visible_us = e->visible_us;
    out->delta_lka = e->delta_lka;
    out->plant_age_seen_us = e->plant_age_seen_us;
    out->pad = 0;
    out->post_publish_us = __atomic_load_n(&e->post_publish_us, __ATOMIC_RELAXED);
    atomic_store_explicit(&r->tail, t + 1, memory_order_release);
    return 0;
}

uint64_t bv_ring_depth(const bv_ring *r) {
    uint64_t h = atomic_load_explicit(&((bv_ring *)r)->head, memory_order_acquire);
    uint64_t t = atomic_load_explicit(&((bv_ring *)r)->tail, memory_order_acquire);
    return h - t;
}

const char *bv_region_err(int code) {
    switch (code) {
    case BV_REGION_OK: return "ok";
    case BV_REGION_NOT_READY: return "region not READY";
    case BV_REGION_BAD_MAGIC: return "bad magic";
    case BV_REGION_BAD_VERSION: return "layout version mismatch";
    case BV_REGION_BAD_SIZE: return "size mismatch";
    case BV_REGION_BAD_RING: return "ring capacity mismatch";
    case BV_REGION_TIMEOUT: return "timed out waiting for READY";
    default: return "unknown";
    }
}

int bv_region_init(void *mem, size_t size, uint32_t ring_capacity, uint32_t creator_uid) {
    if (size != sizeof(bv_region)) return BV_REGION_BAD_SIZE;
    if (ring_capacity < 1 || ring_capacity > BV_RING_MAX) return BV_REGION_BAD_RING;
    bv_region *r = mem;
    atomic_store_explicit(&r->init_state, 0, memory_order_relaxed);
    memset(mem, 0, size); /* every section: generation 0 (INVALID), alive 0; ring empty */
    r->magic = BV_MAGIC;
    r->layout_version = BV_LAYOUT_VERSION;
    r->size = (uint32_t)size;
    r->ring_capacity = ring_capacity;
    r->creator_uid = creator_uid;
    r->ring.capacity = ring_capacity;
    atomic_store_explicit(&r->init_state, BV_INIT_READY, memory_order_release); /* last */
    return BV_REGION_OK;
}

int bv_region_validate(const void *mem, size_t size, uint32_t ring_capacity) {
    const bv_region *r = mem;
    if (size < sizeof(uint32_t) * 6) return BV_REGION_BAD_SIZE;
    if (atomic_load_explicit(&((bv_region *)r)->init_state, memory_order_acquire) != BV_INIT_READY) return BV_REGION_NOT_READY;
    if (r->magic != BV_MAGIC) return BV_REGION_BAD_MAGIC;
    if (r->layout_version != BV_LAYOUT_VERSION) return BV_REGION_BAD_VERSION;
    if (size != sizeof(bv_region) || r->size != sizeof(bv_region)) return BV_REGION_BAD_SIZE;
    if (r->ring_capacity != ring_capacity || r->ring.capacity != ring_capacity) return BV_REGION_BAD_RING;
    return BV_REGION_OK;
}

int bv_region_wait_ready(const void *mem, size_t size, uint32_t ring_capacity, int64_t timeout_us, bv_clock_fn clk,
                         void (*pause)(void *), void *ctx) {
    int64_t end = clk(ctx) + timeout_us;
    for (;;) {
        int rc = bv_region_validate(mem, size, ring_capacity);
        if (rc != BV_REGION_NOT_READY) return rc;
        if (clk(ctx) >= end) return BV_REGION_TIMEOUT;
        pause(ctx);
    }
}

int bv_region_attach_wait(const bv_attach_ops *ops, void *ctx, uint32_t ring_capacity, int64_t timeout_us, bv_region **out,
                          bv_attach_diag *diag) {
    bv_attach_diag d0;
    bv_attach_diag *d = diag ? diag : &d0;
    memset(d, 0, sizeof *d);
    *out = NULL;
    int64_t end = ops->clk(ctx) + timeout_us;
    bv_region *m = NULL;
    int stage = BV_ATTACH_TIMEOUT_NO_NAME;
    int have_gen = 0;
    uint64_t gen0 = 0;
    for (;;) {
        if (!m) {
            int h = ops->open(ctx);
            if (h < 0) {
                d->last_errno = -h;
                if (-h != ENOENT) return BV_ATTACH_OPEN_ERROR;
                d->saw_enoent = 1;
                stage = BV_ATTACH_TIMEOUT_NO_NAME;
            } else {
                int64_t sz = ops->size(ctx, h);
                d->last_size = sz;
                if (sz != (int64_t)sizeof(bv_region)) {
                    ops->close(ctx, h);
                    d->saw_bad_size = 1;
                    stage = BV_ATTACH_TIMEOUT_SIZE;
                } else {
                    m = ops->map(ctx, h);
                    ops->close(ctx, h);
                    if (!m) return BV_ATTACH_MAP_ERROR;
                }
            }
        }
        if (m) {
            int rc = bv_region_validate(m, sizeof(bv_region), ring_capacity);
            if (rc == BV_REGION_NOT_READY) {
                d->saw_not_ready = 1;
                stage = BV_ATTACH_TIMEOUT_NOT_READY;
            } else if (rc != BV_REGION_OK) {
                ops->unmap(ctx, m);
                return rc; /* identity mismatch: refused at once */
            } else {
                uint64_t w[BV_SEC_WORDS], g = 0;
                if (bv_sec_alive(&m->plant) && bv_sec_read(&m->plant, w, sizeof w, BV_SEQ_RETRIES, &g) == BV_READ_OK) {
                    if (have_gen && g > gen0) { *out = m; return BV_ATTACH_OK; }
                    if (!have_gen) { have_gen = 1; gen0 = g; }
                }
                d->saw_not_live = 1;
                stage = BV_ATTACH_TIMEOUT_NOT_LIVE;
            }
        }
        if (ops->clk(ctx) >= end) {
            if (m) ops->unmap(ctx, m);
            return stage;
        }
        ops->pause(ctx);
    }
}

const char *bv_attach_err(int code) {
    switch (code) {
    case BV_ATTACH_OK: return "ok";
    case BV_ATTACH_TIMEOUT_NO_NAME: return "attach timeout: region name never appeared";
    case BV_ATTACH_TIMEOUT_SIZE: return "attach timeout: region never reached the expected size";
    case BV_ATTACH_TIMEOUT_NOT_READY: return "attach timeout: READY never set";
    case BV_ATTACH_TIMEOUT_NOT_LIVE: return "attach timeout: plant not live (stale region or plant not publishing)";
    case BV_ATTACH_OPEN_ERROR: return "attach: shm_open failed";
    case BV_ATTACH_MAP_ERROR: return "attach: mmap failed";
    default: return bv_region_err(code);
    }
}
