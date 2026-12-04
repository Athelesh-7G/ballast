/* bv_shm: layout of the one shared region, the seqlock sections and the SPSC command ring (pure C11;
 * operates on memory it is given, no OS calls). docs/VEHICLE_HARNESS.md section 3. */
#ifndef BV_SHM_H
#define BV_SHM_H
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include "bv_limits.h"

/* ---- seqlock section: one writer; generation 0 = INVALID (never written) ---- */
typedef struct {
    _Atomic uint32_t seq;   /* odd while a write is in progress */
    _Atomic uint32_t alive; /* writer sets 1 when it starts publishing, 0 on orderly exit */
    uint64_t gen;           /* incremented by every write; accessed with relaxed atomics */
    uint64_t w[BV_SEC_WORDS];
} bv_sec;

enum { BV_READ_OK = 0, BV_READ_INVALID = 1, BV_READ_UNAVAILABLE = 2 };

void bv_sec_write(bv_sec *s, const void *payload, size_t n);
/* Copies a consistent payload (n <= 8*BV_SEC_WORDS). Returns BV_READ_OK, BV_READ_INVALID (generation 0)
 * or BV_READ_UNAVAILABLE (no consistent copy within `retries` attempts; the caller must not reuse an old
 * value as if it were current). *gen_out receives the generation on OK. */
int bv_sec_read(const bv_sec *s, void *payload, size_t n, int retries, uint64_t *gen_out);
void bv_sec_set_alive(bv_sec *s, uint32_t alive);
uint32_t bv_sec_alive(const bv_sec *s);

/* ---- section payloads (each a multiple of 8 bytes, <= 8*BV_SEC_WORDS) ---- */
typedef struct { /* section 1, writer lka_steer */
    int64_t t0_us, period_us;
    int64_t cycle;     /* last released cycle, -1 before the first */
    int64_t heartbeat; /* +1 per cycle */
    int64_t cmd_lost;  /* commands not written because the ring was full */
    int64_t final_cycle; /* last cycle lka will release (known at start) */
    int64_t done;      /* 1 after the last cycle was published (orderly end) */
} bv_lka_status;

typedef struct { /* section 3, writer vehicle_plant */
    int64_t plant_ts_us;
    double e_y, e_psi, s, v, delta_applied;
    int64_t plant_lag, lag_us, mode, mode_seq;
    double e_y_dot;
} bv_plant_state;

typedef struct { /* section 4, writer actuator_gw */
    double applied_delta;
    int64_t fn_state;
    int64_t last_cycle;  /* last decided cycle, -1 before the first */
    int64_t gw_pid, gw_chid;
    int64_t late_total, fresh_total;
} bv_act_state;

typedef struct { /* section 5, writer vmode */
    int64_t mode;
    int64_t req_seq;
} bv_mode_req;

typedef struct { /* section 6, writer mirror_ctl (A11; plan §5.1, §483: timing + heartbeat; helpers in bv_status.h) */
    int64_t t0_us, period_us;
    int64_t cycle;          /* last completed cycle, -1 before the first */
    int64_t heartbeat;      /* +1 per cycle */
    int64_t release_us, completion_us, response_us; /* of the last cycle; -1 before the first */
    int64_t late_total, warn_total;
    int64_t state;          /* BV_MS_STARTING / RUNNING / DONE */
} bv_mirror_status;

/* ---- section 2: SPSC command ring (lka owns head, gw owns tail) ---- */
enum { BV_CMDF_INACTIVE = 1u, BV_CMDF_STALE_PLANT = 2u, BV_CMDF_INJECTED = 4u };
typedef struct {
    uint32_t cmd_seq; /* serial-number arithmetic (RFC 1982 style, 32 bit) */
    uint32_t flags;
    int64_t cycle;
    int64_t release_us;
    int64_t visible_us;      /* stamped as the LAST step before the head release store */
    int64_t post_publish_us; /* stamped right after the head store (relaxed atomic; may read 0) */
    double delta_lka;
    int64_t plant_age_seen_us;
    int64_t pad;
} bv_cmd;

typedef struct {
    _Atomic uint64_t head;
    char pad0[56];
    _Atomic uint64_t tail;
    char pad1[56];
    _Atomic uint32_t alive;
    uint32_t capacity;
    char pad2[56];
    bv_cmd e[BV_RING_MAX];
} bv_ring;

enum { BV_RING_OK = 0, BV_RING_FULL = 1 };
typedef int64_t (*bv_clock_fn)(void *ctx);

/* Producer: fills the free slot, then visible_us = clk(ctx) as the last step, then ONE release store of
 * head. Never overwrites an unconsumed entry; never waits. Returns BV_RING_FULL without writing. *slot_out
 * receives the slot index for bv_ring_set_post. */
int bv_ring_push(bv_ring *r, const bv_cmd *c, bv_clock_fn clk, void *ctx, int64_t *visible_out, uint64_t *slot_out);
void bv_ring_set_post(bv_ring *r, uint64_t slot, int64_t post_publish_us);
/* Consumer: copies the oldest entry and releases its slot. Returns 0, or -1 when empty. */
int bv_ring_pop(bv_ring *r, bv_cmd *out);
uint64_t bv_ring_depth(const bv_ring *r);

/* ---- the region ---- */
typedef struct {
    uint32_t magic, layout_version, size, ring_capacity;
    _Atomic uint32_t init_state;
    uint32_t creator_uid;
    char pad[40];
    bv_sec lka;   /* section 1 */
    bv_sec plant; /* section 3 */
    bv_sec act;   /* section 4 */
    bv_sec mode;  /* section 5 */
    bv_ring ring; /* section 2 */
    bv_sec mirror; /* section 6 (A11): appended after every v1 member, so no existing offset moves */
} bv_region;

enum {
    BV_REGION_OK = 0,
    BV_REGION_NOT_READY = 1,
    BV_REGION_BAD_MAGIC = 2,
    BV_REGION_BAD_VERSION = 3,
    BV_REGION_BAD_SIZE = 4,
    BV_REGION_BAD_RING = 5,
    BV_REGION_TIMEOUT = 6,
};
const char *bv_region_err(int code);

/* Plant only: every section INVALID (generation 0, alive 0), ring empty, header written, READY stored
 * last with a release store. size must equal sizeof(bv_region). */
int bv_region_init(void *mem, size_t size, uint32_t ring_capacity, uint32_t creator_uid);
/* Attachers: READY (acquire), magic, version, size and ring capacity checks. */
int bv_region_validate(const void *mem, size_t size, uint32_t ring_capacity);
/* Bounded wait for READY then validate. pause() is called between polls; clk gives monotonic µs. */
int bv_region_wait_ready(const void *mem, size_t size, uint32_t ring_capacity, int64_t timeout_us, bv_clock_fn clk,
                         void (*pause)(void *), void *ctx);

/* ---- A8c: bounded attach (pure logic; the effects are injected) ----
 * Waits, bounded by timeout_us, until the named region exists, has size sizeof(bv_region), has READY (acquire),
 * passes the identity checks (magic, version, size, ring) and its plant section is alive with a generation that
 * advances during the wait (a stale region of an earlier run is never accepted). Identity mismatches fail at once. */
typedef struct {
    int (*open)(void *ctx);               /* >= 0: handle; < 0: -errno */
    int64_t (*size)(void *ctx, int h);    /* object size in bytes; < 0 on error */
    void *(*map)(void *ctx, int h);       /* NULL on failure */
    void (*close)(void *ctx, int h);
    void (*unmap)(void *ctx, void *mem);
    int64_t (*clk)(void *ctx);            /* monotonic µs */
    void (*pause)(void *ctx);             /* short sleep between polls */
} bv_attach_ops;
typedef struct {
    int saw_enoent, saw_bad_size, saw_not_ready, saw_not_live;
    int64_t last_size;
    int last_errno;
} bv_attach_diag;
enum {
    BV_ATTACH_OK = 0,
    BV_ATTACH_TIMEOUT_NO_NAME = 10,
    BV_ATTACH_TIMEOUT_SIZE = 11,
    BV_ATTACH_TIMEOUT_NOT_READY = 12,
    BV_ATTACH_TIMEOUT_NOT_LIVE = 13,
    BV_ATTACH_OPEN_ERROR = 14,
    BV_ATTACH_MAP_ERROR = 15,
};
/* Returns BV_ATTACH_OK (*out set), a BV_ATTACH_* code, or a BV_REGION_BAD_* identity code. */
int bv_region_attach_wait(const bv_attach_ops *ops, void *ctx, uint32_t ring_capacity, int64_t timeout_us, bv_region **out,
                          bv_attach_diag *diag);
const char *bv_attach_err(int code);

#endif
