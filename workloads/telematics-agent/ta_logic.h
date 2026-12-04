/* workloads/telematics-agent/ta_logic.h: pure logic of the telematics-agent candidate (A9). No QNX dependency:
 * compiled into the agent (agent.c includes ta_logic.c) and host-tested with plain gcc
 * (tests/candidates/test_ta_logic.c via scripts/test-candidates.sh). */
#ifndef TA_LOGIC_H
#define TA_LOGIC_H
#include <stddef.h>
#include <stdint.h>

#define TA_REQ_MAX 1024 /* longest request (line + headers) the server reads */

typedef struct {
    int has_worker;     /* worker compiled in (rc2, rc3) */
    int worker_on;      /* default on/off */
    int worker_prio;    /* default 60 */
    long period_us;     /* default 10000 */
    long busy_us;       /* default per variant [ASSUMPTION] */
} ta_defaults;

typedef struct {
    int port;
    int worker_on;
    int worker_prio;
    long period_us;
    long busy_us;
    int selftest_prio70;
} ta_cfg;

/* 0 ok; -1 error with a message in err. Options: --port N (1..65535, required), --worker on|off,
 * --worker-prio P (1..255), --worker-period-us U (1000..1000000), --worker-busy-us U (1..period-1),
 * --selftest-prio-70. --worker on is refused when the variant has no worker. */
int ta_parse_args(int argc, char **argv, const ta_defaults *d, ta_cfg *out, char *err, size_t errlen);

/* Worker schedule (µs, monotonic). Period k starts at boundary b_k = t0 + k*period. */
int64_t ta_busy_end(int64_t start_us, long busy_us);
/* After the busy part of the period that started at cur, at time now: the absolute boundary to sleep to and the
 * number of boundaries missed. now <= cur + period: next = cur + period, missed 0. Otherwise next is the first
 * boundary >= now (no burst of catch-up periods) and missed = (next - (cur + period)) / period. */
int64_t ta_next_boundary(int64_t t0, int64_t cur, long period_us, int64_t now, uint64_t *missed);

/* HTTP: route one request held in req[0..len). Writes a full HTTP/1.0 response into out (cap bytes) and returns the
 * status code: 200 for GET /health (body = health_json) and GET /version (body = version), 404 other paths,
 * 405 other methods, 400 malformed or request line longer than TA_REQ_MAX. Never writes beyond cap. */
int ta_http_route(const char *req, size_t len, const char *version, const char *health_json, char *out, size_t cap);

/* Cache handling (POSIX): ensure <base>/telematics/v1/ and <base>/telematics/v1/cache.dat exist. Records what
 * happened; never fails the caller. */
typedef struct {
    int dir_created, dir_existed, file_created, file_existed;
    int err;           /* errno of the first failure, 0 if none */
    char where[64];    /* which step failed */
} ta_cache_result;
/* A11: the cache file content is the deterministic v1 cache (ta_v1_generate); version is no longer written into it. */
void ta_cache_init(const char *base, const char *version, ta_cache_result *r);

/* ---- A11 (Prompt 17 Task 3) ------------------------------------------------------------------------------------
 * v1 cache format (written by 1.4.0 and 1.5.x, identical bytes from every version; docs/CANDIDATES.md):
 *   line 1  "TELEMATICS-CACHE v1"
 *   line 2  "seed 0x5eed0b1a57000001 records 128"
 *   128 records "NNNN XXXXXXXXXXXXXXXX" (index %04d, value %016llx from xorshift64 seeded with the seed above)
 *   last    "end crc32 HHHHHHHH" (CRC-32/IEEE of every byte before this line)
 * v2 cache format (written by 2.0.0 only, from a valid v1):
 *   line 1  "TELEMATICS-CACHE v2"
 *   line 2  "records 128 source v1 crc32 HHHHHHHH" (CRC-32 of the whole v1 file)
 *   128 records "<v1 record> CCCCCCCC" (CRC-32 of the 21-byte v1 record) */
#define TA_V1_RECORDS 128
#define TA_V1_SEED 0x5eed0b1a57000001ull
uint32_t ta_crc32(const void *p, size_t n);
/* Writes the v1 cache into out; returns its length, 0 if cap is too small. */
size_t ta_v1_generate(char *out, size_t cap);
/* Validates v1 (header, seed line, sequential well-formed records, end line and its crc) and writes v2; returns
 * the v2 length, -1 if v1 is malformed or cap is too small. Pure. */
long ta_v1_to_v2(const char *v1, size_t n, char *out, size_t cap);

/* Migration (POSIX, 2.0.0): <base>/telematics/v1/cache.dat is opened O_RDONLY only (never written, never removed).
 *   v2/ exists -> ALREADY_PRESENT (nothing written). v1 cache absent -> NONE (err ENOENT).
 *   otherwise: a leftover v2.tmp/ (cache.dat only) is removed; mkdir v2.tmp (step 1); write + fsync
 *   v2.tmp/cache.dat (step 2); fsync v2.tmp/ (step 3); rename v2.tmp -> v2; fsync telematics/ -> MIGRATED.
 * fault_after_step 1..3 stops right after that step (host test of an interrupted migration; 0 in the agent).
 * A directory fsync that the platform refuses is recorded in dir_fsync_err and does not fail the migration. */
enum { TA_MIG_NONE = 0, TA_MIG_MIGRATED = 1, TA_MIG_ALREADY_PRESENT = 2, TA_MIG_FAILED = 3 };
typedef struct {
    int state;
    int err;           /* errno of the failure (ENOENT for NONE), 0 otherwise */
    char where[64];    /* failed step */
    long v2_bytes;     /* size of v2/cache.dat, -1 if unknown */
    int dir_fsync_err; /* errno of a refused directory fsync, 0 if none */
} ta_migrate_result;
void ta_migrate(const char *base, int fault_after_step, ta_migrate_result *r);
const char *ta_mig_state_name(int state);
/* {"data_version":2,"state":"...","errno":N,"where":"...","v2_bytes":N,"dir_fsync_errno":N}; length, -1 if cap is short */
int ta_migration_json(char *out, size_t cap, const ta_migrate_result *r);

/* rc5: ready == 0 -> GET /health answers 503 with TA_NOT_READY_BODY; everything else as ta_http_route
 * (which is ta_http_route_ready with ready = 1). */
#define TA_NOT_READY_BODY "{\"ready\":false,\"reason\":\"not_ready\"}"
int ta_http_route_ready(const char *req, size_t len, const char *version, const char *health_json, int ready, char *out, size_t cap);

/* Declared test faults (variant files set TA_FAULT). rc4: abort() at startup after one fatal line, before serving. */
enum { TA_FAULT_NONE = 0, TA_FAULT_ABORT_ON_START = 1, TA_FAULT_NEVER_READY = 2 };
enum { TA_START_SERVE = 0, TA_START_ABORT = 1 };
int ta_start_action(int fault);
const char *ta_fatal_line(void);

#endif
