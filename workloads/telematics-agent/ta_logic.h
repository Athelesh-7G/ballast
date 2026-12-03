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
void ta_cache_init(const char *base, const char *version, ta_cache_result *r);

#endif
