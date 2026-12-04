/* bv_tring: telemetry record ring (P-A10-1). See bv_tring.h. Pure C11; no OS calls, no allocation. */
#include "bv_tring.h"
#include <string.h>

size_t bv_tring_bytes(uint32_t capacity) { return sizeof(bv_tring) + (size_t)capacity * sizeof(bv_tslot); }

static int pow2(uint32_t c) { return c >= 2 && (c & (c - 1)) == 0; }

static void cpy(char *dst, size_t cap, const char *src) {
    size_t k = 0;
    if (src) for (; src[k] && k + 1 < cap; k++) dst[k] = src[k];
    for (; k < cap; k++) dst[k] = '\0';
}

int bv_tring_init(void *mem, size_t bytes, uint32_t capacity, uint32_t src, uint32_t tele_on, const char *boot_id, const char *run_id) {
    if (!pow2(capacity) || bytes < bv_tring_bytes(capacity)) return -1;
    bv_tring *r = mem;
    memset(r, 0, sizeof *r);
    r->version = BV_TRING_VERSION;
    r->slot_size = (uint32_t)sizeof(bv_tslot);
    r->capacity = capacity;
    r->src = src;
    r->tele_on = tele_on;
    cpy(r->boot_id, sizeof r->boot_id, boot_id);
    cpy(r->run_id, sizeof r->run_id, run_id);
    for (uint32_t i = 0; i < capacity; i++) {
        atomic_init(&r->slot[i].seq, 0);
        for (int k = 0; k < BV_TRING_WORDS; k++) atomic_init(&r->slot[i].w[k], 0);
    }
    atomic_store_explicit(&r->head, 0, memory_order_release);
    atomic_thread_fence(memory_order_release);
    r->magic = BV_TRING_MAGIC; /* last (A11): a reader that sees the magic sees a complete header */
    return 0;
}

int bv_tring_check(const bv_tring *r, size_t bytes) {
    if (bytes < sizeof(bv_tring)) return -5;
    if (r->magic != BV_TRING_MAGIC) return -1;
    atomic_thread_fence(memory_order_acquire);
    if (r->version != BV_TRING_VERSION) return -2;
    if (r->slot_size != sizeof(bv_tslot)) return -3;
    if (!pow2(r->capacity)) return -4;
    if (bytes < bv_tring_bytes(r->capacity)) return -5;
    return 0;
}

void bv_tring_publish(bv_tring *r, const void *payload, size_t n) {
    uint64_t i = atomic_load_explicit(&r->head, memory_order_relaxed); /* single writer: its own counter */
    bv_tslot *s = &r->slot[i & (r->capacity - 1)];
    uint64_t w[BV_TRING_WORDS];
    memset(w, 0, sizeof w);
    memcpy(w, payload, n <= sizeof w ? n : sizeof w);
    atomic_store_explicit(&s->seq, 2 * i + 1, memory_order_relaxed);
    atomic_thread_fence(memory_order_release);
    for (int k = 0; k < BV_TRING_WORDS; k++) atomic_store_explicit(&s->w[k], w[k], memory_order_relaxed);
    atomic_store_explicit(&s->seq, 2 * i + 2, memory_order_release);
    atomic_store_explicit(&r->head, i + 1, memory_order_release);
}

void bv_tcursor_init_oldest(bv_tcursor *c, const bv_tring *r) {
    uint64_t h = atomic_load_explicit(&r->head, memory_order_acquire), cap = r->capacity;
    memset(c, 0, sizeof *c);
    c->cap = cap;
    c->next = h > cap ? h - cap + 1 : 0;
}

int bv_tring_read(const bv_tring *r, bv_tcursor *c, void *out, size_t n, uint64_t *index_out) {
    if (c->cap == 0 || r->magic != BV_TRING_MAGIC || r->capacity != c->cap) { c->hdr_errors++; return -1; }
    const uint64_t cap = c->cap; /* validated against the mapping at attach */
    for (;;) {
        uint64_t h = atomic_load_explicit(&r->head, memory_order_acquire);
        if (c->next >= h) return 0;
        /* the writer's next record h reuses the slot of h - cap: the oldest safe index is h - cap + 1 */
        uint64_t oldest = h > cap ? h - cap + 1 : 0;
        if (c->next < oldest) { c->dropped += oldest - c->next; c->lapped_events++; c->next = oldest; }
        uint64_t i = c->next;
        const bv_tslot *s = &r->slot[i & (cap - 1)];
        uint64_t s1 = atomic_load_explicit(&s->seq, memory_order_acquire);
        if (s1 != 2 * i + 2) { /* in progress (odd) or overwritten by a later record: skip, count, never emit */
            if (s1 & 1u) c->torn++;
            c->dropped++; c->next++;
            continue;
        }
        uint64_t w[BV_TRING_WORDS];
        for (int k = 0; k < BV_TRING_WORDS; k++) w[k] = atomic_load_explicit(&s->w[k], memory_order_relaxed);
        atomic_thread_fence(memory_order_acquire);
        uint64_t s2 = atomic_load_explicit(&s->seq, memory_order_relaxed);
        if (s2 != s1) { c->torn++; c->dropped++; c->next++; continue; } /* changed during the copy: torn */
        memcpy(out, w, n <= sizeof w ? n : sizeof w);
        if (index_out) *index_out = i;
        c->next++; c->emitted++;
        return 1;
    }
}

int bv_tele_flag(int *argc, char **argv) {
    int on = 1, j = 1;
    for (int i = 1; i < *argc; i++) {
        if (!strcmp(argv[i], "--no-tele-ring")) { on = 0; continue; }
        argv[j++] = argv[i];
    }
    argv[j] = NULL;
    *argc = j;
    return on;
}
