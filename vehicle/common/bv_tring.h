/* bv_tring: the telemetry record ring of one producer (P-A10-1; pure C11, operates on memory it is given, no OS calls).
 * One shared-memory object per producer (/ballast_tele_lka, _gw, _plant, _mirror). Single writer, fixed-size slots,
 * power-of-two capacity, overwrite-oldest, never blocks, no syscall and no allocation on the publish path.
 *
 * Writer (publish record index i): slot = i & (cap-1); seq <- 2i+1 (odd: writing); payload words (relaxed atomics);
 * seq <- 2i+2 (release: complete); head <- i+1 (release). The slot sequence encodes the record index, so a reader
 * that finds any other value knows the slot was overwritten (lapped) or is being written.
 * Reader: a PRIVATE cursor (bv_tcursor, the reader's own memory); every read is a load: the reader never writes to the
 * ring (it may be mapped PROT_READ). Lapped -> resynchronise to the oldest safe index (head - cap + 1) and count the
 * skipped records as dropped; a slot whose sequence is not 2i+2, or changes during the copy, is skipped and counted
 * (torn / in-progress), never emitted. docs/VEHICLE_HARNESS.md section 17. */
#ifndef BV_TRING_H
#define BV_TRING_H
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>

#define BV_TRING_MAGIC 0x544c5242u   /* "BRLT" */
#define BV_TRING_VERSION 1u
#define BV_TRING_WORDS 15            /* payload words of 8 bytes per slot */
#define BV_TRING_DEFAULT_CAP 4096u   /* slots (power of two) */

enum { BV_TSRC_LKA = 1, BV_TSRC_GW = 2, BV_TSRC_PLANT = 3, BV_TSRC_MIRROR = 4 };

typedef struct {
    _Atomic uint64_t seq; /* 0 never written; 2i+1 writing record i; 2i+2 record i complete */
    _Atomic uint64_t w[BV_TRING_WORDS];
} bv_tslot; /* 128 bytes */

typedef struct bv_tring_s {
    uint32_t magic, version, slot_size, capacity;
    uint32_t src, tele_on;
    char boot_id[40];
    char run_id[48];
    char pad0[24];
    _Atomic uint64_t head; /* records published (producer-owned, monotonic, release-ordered) */
    char pad1[120];
    bv_tslot slot[];
} bv_tring;

/* ---- record payloads (plan §4A.6; boot_id and run_id come from the header) ---- */
typedef struct {            /* lka_steer and mirror_ctl: function-cycle record */
    int64_t ts_us;          /* the row's ts_us (the CSV value) */
    int64_t cycle, release_us, compute_us;
    int64_t response_us;    /* mirror: completion - release; lka: -1 (judged by the gateway) */
    uint32_t cmd_seq, fn;   /* fn: BV_TSRC_LKA or BV_TSRC_MIRROR */
    int32_t late, warn;     /* mirror self-judgement; lka: -1 */
} bv_tele_fn;
typedef struct {            /* actuator_gw: gateway verdict + actuator state */
    int64_t ts_us, cycle, e2e_us;
    uint32_t cmd_seq;
    int32_t fresh, late, warn, fn_state;
    int32_t pad;
    double applied_delta;
} bv_tele_gw;
typedef struct {            /* vehicle_plant */
    int64_t ts_us, plant_ts_us;
    double e_y, e_psi, s, delta_applied, tlc_ms;
    int32_t plant_lag, mode;
} bv_tele_plant;

size_t bv_tring_bytes(uint32_t capacity);
/* 0 ok; -1 if capacity is not a power of two >= 2 or bytes < bv_tring_bytes(capacity). Header set, every slot seq 0,
 * head 0. boot_id/run_id are copied truncated. */
int bv_tring_init(void *mem, size_t bytes, uint32_t capacity, uint32_t src, uint32_t tele_on, const char *boot_id, const char *run_id);
/* Header validation for a reader: 0 ok, else a negative code (-1 magic, -2 version, -3 slot size, -4 capacity, -5 size:
 * the mapping is smaller than the header or than the slots the header claims). No field is read if bytes < header. */
int bv_tring_check(const bv_tring *r, size_t bytes);
/* Producer only. n <= 8*BV_TRING_WORDS bytes; never blocks. */
void bv_tring_publish(bv_tring *r, const void *payload, size_t n);

typedef struct {
    uint64_t next;     /* next record index to read (private) */
    uint64_t emitted, dropped, lapped_events, torn;
    uint64_t cap;        /* capacity validated at attach; every slot index uses this, never the live header (A11) */
    uint64_t hdr_errors; /* reads refused because the header changed after attach or the cursor was never initialised */
} bv_tcursor;
/* Start at the oldest record that is still safely readable (0 if nothing was ever overwritten). */
void bv_tcursor_init_oldest(bv_tcursor *c, const bv_tring *r);
/* 1: one record copied into out (n bytes) and *index_out set; 0: nothing new; -1: refused (cursor not initialised,
 * or the header's magic/capacity differs from the attach-time values), counted in hdr_errors, nothing read past the
 * header. Counts drops/torn in *c. Loads only. */
int bv_tring_read(const bv_tring *r, bv_tcursor *c, void *out, size_t n, uint64_t *index_out);

/* Strips "--no-tele-ring" from argv (in place, argc updated); returns 1 (publication ON) or 0 (OFF). */
int bv_tele_flag(int *argc, char **argv);

/* QNX adapter (vehicle/common/bv_tring_qnx.c; not built on the host). */
/* P-A10-1 telemetry ring: producer creates /ballast_tele_<name> (O_CREAT|O_EXCL 0644, sized, mapped RW, initialised,
 * pre-touched); EEXIST -> refused (stale; the run script removes the objects). Startup only, never on the hot path. */
int bvq_tring_create(const char *shm_name, uint32_t capacity, uint32_t src, uint32_t tele_on, const char *boot_id, const char *run_id,
                     struct bv_tring_s **out, char *err, size_t errn);
/* Telemetry reader: opens O_RDONLY and maps PROT_READ (no header check here: the caller validates and counts with
 * tl_attach); *bytes receives the mapped size. -1 (not counted) if the object is absent or smaller than a header. */
int bvq_tring_map_ro(const char *shm_name, const void **out, size_t *bytes, char *err, size_t errn);
void bvq_tring_unmap(const void *map, size_t bytes);

#endif
