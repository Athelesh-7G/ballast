/* workloads/telematics-agent/agent.c: the telematics-agent candidate (A9), one codebase for every variant.
 * A variant file (one file per version under workloads/telematics-agent/variants/) defines TA_VERSION, TA_HAS_WORKER and TA_BUSY_DEFAULT_US
 * and includes this file, so scripts/build-container-image.sh can build it from ONE source file unchanged.
 *
 *   telematics_agent --port N [--worker on|off] [--worker-prio P] [--worker-period-us U] [--worker-busy-us U]
 *                    [--selftest-prio-70]
 *
 * HTTP (single-threaded, HTTP/1.0, one request per connection): GET /health -> JSON (version, uptime, effective
 * uid, cache result and, when the worker is enabled, the worker's SELF-REPORTED stats), GET /version -> version.
 * Worker (only in variants built with TA_HAS_WORKER, default on there): one thread; sets SCHED_FIFO at the requested
 * priority and checks the result (fails loud, reports the error number); every period: record the monotonic
 * start (the actual wake), busy-wait until start + busy_us, then clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME) to the next period boundary; a missed
 * boundary advances to the next one without bursting (ta_next_boundary). It never sets a CPU: it inherits the
 * runmask given by the container configuration (config.qnx.resources.cpu_affinity).
 * Cache: <TA_DATA_BASE or /data>/telematics/v1/cache.dat created if absent (ta_cache_init); a failure is logged
 * and reported in /health, never worked around.
 * A11 variant switches (docs/CANDIDATES.md):
 *   TA_FAULT 1 (rc4): one fatal line, then abort() at startup, before the cache step and before any request.
 *   TA_FAULT 2 (rc5): serves normally, but GET /health always answers 503 {"ready":false,"reason":"not_ready"}.
 *   TA_DATA_VERSION 2 (2.0.0): no v1 cache step (never writes v1); ta_migrate v1 -> v2 at start; /health reports
 *   "data" (data_version, migration state, errno). */
#define _QNX_SOURCE
#include <errno.h>
#include <netinet/in.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/neutrino.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#include "ta_logic.c"

#ifndef TA_VERSION
#error "TA_VERSION must be defined by the variant file"
#endif
#ifndef TA_HAS_WORKER
#define TA_HAS_WORKER 0
#endif
#ifndef TA_BUSY_DEFAULT_US
#define TA_BUSY_DEFAULT_US 0
#endif
#ifndef TA_FAULT
#define TA_FAULT TA_FAULT_NONE
#endif
#ifndef TA_DATA_VERSION
#define TA_DATA_VERSION 1
#endif

static ta_cfg CFG;
static int64_t T_START_US;
#if TA_DATA_VERSION == 2
static ta_migrate_result MIG;
#else
static ta_cache_result CACHE;
#endif
/* worker self-report (written by the worker, read by the HTTP thread) */
static atomic_int W_STARTED, W_SETSCHED_RC = -1, W_POLICY = -1, W_PRIO = -1, W_RUNNING;
static atomic_uint W_RUNMASK;
static atomic_int W_RUNMASK_RC = -1;
static atomic_ullong W_PERIODS, W_OVERRUNS, W_BUSY_US;
static atomic_llong W_T0_US;
static atomic_int ST_RC = -2;   /* selftest FIFO 70: -2 not run, else pthread_setschedparam result (0 or an errno value) */

static int64_t now_us(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

static unsigned own_runmask(int *rc) {
    unsigned m = 0; /* 0 = read only (A6: _NTO_TCTL_RUNMASK_GET_AND_SET with 0 returns the mask unchanged) */
    *rc = ThreadCtl(_NTO_TCTL_RUNMASK_GET_AND_SET, &m) == -1 ? errno : 0;
    return m;
}

static void *worker(void *arg) {
    (void)arg;
    struct sched_param sp = {.sched_priority = CFG.worker_prio};
    int rc = pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
    atomic_store(&W_SETSCHED_RC, rc);
    int pol; struct sched_param rb;
    if (pthread_getschedparam(pthread_self(), &pol, &rb) == 0) { atomic_store(&W_POLICY, pol); atomic_store(&W_PRIO, rb.sched_priority); }
    int mrc; unsigned m = own_runmask(&mrc);
    atomic_store(&W_RUNMASK, m); atomic_store(&W_RUNMASK_RC, mrc);
    atomic_store(&W_STARTED, 1);
    printf("ev=worker setsched_fifo_prio=%d rc=%d (%s) readback policy=%d prio=%d runmask=0x%x runmask_rc=%d\n",
           CFG.worker_prio, rc, rc ? strerror(rc) : "EOK", pol, rb.sched_priority, m, mrc);
    fflush(stdout);
    if (rc != 0) {
        fprintf(stderr, "ev=worker_fail SCHED_FIFO %d refused: %s; worker not running\n", CFG.worker_prio, strerror(rc));
        return NULL;
    }
    atomic_store(&W_RUNNING, 1);
    int64_t t0 = now_us(), cur = t0;
    atomic_store(&W_T0_US, t0);
    for (;;) {
        int64_t s = now_us(), end = ta_busy_end(s, CFG.busy_us), t; /* busy part measured from the actual wake */
        while ((t = now_us()) < end) { /* declared busy part: equal-priority FIFO threads are not time-sliced */ }
        atomic_fetch_add(&W_BUSY_US, (unsigned long long)(t - s));
        uint64_t missed;
        int64_t next = ta_next_boundary(t0, cur, CFG.period_us, now_us(), &missed);
        atomic_fetch_add(&W_PERIODS, 1);
        if (missed) atomic_fetch_add(&W_OVERRUNS, missed);
        struct timespec ts = {.tv_sec = next / 1000000, .tv_nsec = (next % 1000000) * 1000};
        while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) == EINTR) { }
        cur = next;
    }
    return NULL;
}

static void *selftest70(void *arg) {
    (void)arg;
    struct sched_param sp = {.sched_priority = 70};
    atomic_store(&ST_RC, pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp));
    return NULL;
}

static void health_json(char *out, size_t cap) {
    int mrc; unsigned mm = own_runmask(&mrc);
    int64_t up = now_us() - T_START_US;
    int n;
#if TA_DATA_VERSION == 2
    char mj[256];
    if (ta_migration_json(mj, sizeof mj, &MIG) < 0) snprintf(mj, sizeof mj, "null");
    n = snprintf(out, cap, "{\"version\":\"%s\",\"uptime_s\":%.3f,\"euid\":%d,\"uid\":%d,\"main_thread_runmask\":\"0x%x\",\"data\":%s,",
                 TA_VERSION, up / 1e6, (int)geteuid(), (int)getuid(), mm, mj);
#else
    n = snprintf(out, cap,
        "{\"version\":\"%s\",\"uptime_s\":%.3f,\"euid\":%d,\"uid\":%d,\"main_thread_runmask\":\"0x%x\","
        "\"cache\":{\"path\":\"/telematics/v1/cache.dat\",\"dir_created\":%d,\"dir_existed\":%d,\"file_created\":%d,\"file_existed\":%d,\"errno\":%d,\"error\":\"%s\",\"where\":\"%s\"},",
        TA_VERSION, up / 1e6, (int)geteuid(), (int)getuid(), mm, CACHE.dir_created, CACHE.dir_existed, CACHE.file_created, CACHE.file_existed,
        CACHE.err, CACHE.err ? strerror(CACHE.err) : "", CACHE.where);
#endif
    int st = atomic_load(&ST_RC);
    n += snprintf(out + n, cap > (size_t)n ? cap - n : 0, "\"selftest_prio70\":{\"run\":%s,\"rc\":%d,\"error\":\"%s\"},",
                  st == -2 ? "false" : "true", st, st > 0 ? strerror(st) : (st == 0 ? "EOK" : ""));
    if (!CFG.worker_on) {
        snprintf(out + n, cap > (size_t)n ? cap - n : 0, "\"worker\":{\"enabled\":false}}");
        return;
    }
    unsigned long long per = atomic_load(&W_PERIODS), ov = atomic_load(&W_OVERRUNS), busy = atomic_load(&W_BUSY_US);
    long long t0 = atomic_load(&W_T0_US);
    double el = t0 ? (double)(now_us() - t0) : 0.0;
    int src = atomic_load(&W_SETSCHED_RC);
    snprintf(out + n, cap > (size_t)n ? cap - n : 0,
        "\"worker\":{\"enabled\":true,\"class\":\"self_reported\",\"started\":%d,\"running\":%d,\"requested_prio\":%d,\"period_us\":%ld,\"busy_us\":%ld,"
        "\"setsched_rc\":%d,\"setsched_error\":\"%s\",\"policy\":%d,\"policy_name\":\"%s\",\"prio\":%d,\"runmask\":\"0x%x\",\"runmask_rc\":%d,"
        "\"periods\":%llu,\"overruns\":%llu,\"busy_us_total\":%llu,\"busy_fraction_measured\":%.4f,\"busy_fraction_declared\":%.4f}}",
        atomic_load(&W_STARTED), atomic_load(&W_RUNNING), CFG.worker_prio, CFG.period_us, CFG.busy_us, src, src > 0 ? strerror(src) : (src == 0 ? "EOK" : ""),
        atomic_load(&W_POLICY), atomic_load(&W_POLICY) == SCHED_FIFO ? "FIFO" : (atomic_load(&W_POLICY) == SCHED_RR ? "RR" : "other"), atomic_load(&W_PRIO),
        atomic_load(&W_RUNMASK), atomic_load(&W_RUNMASK_RC), per, ov, busy, el > 0 ? busy / el : 0.0, (double)CFG.busy_us / (double)CFG.period_us);
}

int main(int argc, char **argv) {
    T_START_US = now_us();
    ta_defaults d = {TA_HAS_WORKER, TA_HAS_WORKER, 60, 10000, TA_BUSY_DEFAULT_US};
    char err[160];
    if (ta_parse_args(argc, argv, &d, &CFG, err, sizeof err)) {
        fprintf(stderr, "telematics_agent %s: %s\n", TA_VERSION, err);
        return 2;
    }
    if (ta_start_action(TA_FAULT) == TA_START_ABORT) { /* rc4: declared, deterministic test fault */
        printf("%s version=%s\n", ta_fatal_line(), TA_VERSION);
        fflush(stdout);
        abort();
    }
    const char *base = getenv("TA_DATA_BASE");
    printf("ev=start version=%s euid=%d port=%d worker=%d prio=%d period_us=%ld busy_us=%ld selftest70=%d fault=%d data_version=%d\n", TA_VERSION,
           (int)geteuid(), CFG.port, CFG.worker_on, CFG.worker_prio, CFG.period_us, CFG.busy_us, CFG.selftest_prio70, TA_FAULT, TA_DATA_VERSION);
#if TA_DATA_VERSION == 2
    ta_migrate(base && *base ? base : "/data", 0, &MIG);
    printf("ev=migrate state=%s errno=%d (%s) where=%s v2_bytes=%ld dir_fsync_errno=%d\n", ta_mig_state_name(MIG.state), MIG.err,
           MIG.err ? strerror(MIG.err) : "EOK", MIG.where, MIG.v2_bytes, MIG.dir_fsync_err);
#else
    ta_cache_init(base && *base ? base : "/data", TA_VERSION, &CACHE);
    printf("ev=cache dir_created=%d dir_existed=%d file_created=%d file_existed=%d errno=%d (%s) where=%s\n", CACHE.dir_created, CACHE.dir_existed,
           CACHE.file_created, CACHE.file_existed, CACHE.err, CACHE.err ? strerror(CACHE.err) : "EOK", CACHE.where);
#endif
    fflush(stdout);
    pthread_t th;
    if (CFG.selftest_prio70) {
        if (pthread_create(&th, NULL, selftest70, NULL) == 0) pthread_join(th, NULL);
        int st = atomic_load(&ST_RC);
        printf("ev=selftest_prio70 rc=%d (%s)\n", st, st > 0 ? strerror(st) : "EOK");
        fflush(stdout);
    }
    if (CFG.worker_on) {
        int rc = pthread_create(&th, NULL, worker, NULL);
        if (rc) { fprintf(stderr, "ev=worker_fail pthread_create: %s\n", strerror(rc)); return 3; }
    }
    int s = socket(AF_INET, SOCK_STREAM, 0), one = 1;
    if (s < 0) { perror("socket"); return 4; }
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons((uint16_t)CFG.port), .sin_addr.s_addr = htonl(INADDR_ANY)};
    if (bind(s, (struct sockaddr *)&a, sizeof a) || listen(s, 8)) { perror("bind/listen"); return 4; }
    printf("ev=listen port=%d\n", CFG.port);
    fflush(stdout);
    static char req[TA_REQ_MAX], hj[2048], out[4096];
    for (;;) {
        int c = accept(s, NULL, NULL);
        if (c < 0) { if (errno == EINTR) continue; perror("accept"); continue; }
        struct timeval tv = {2, 0};
        setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        size_t got = 0;
        while (got < sizeof req) {
            ssize_t r = recv(c, req + got, sizeof req - got, 0);
            if (r <= 0) break;
            got += (size_t)r;
            if (got >= 4 && memmem(req, got, "\r\n\r\n", 4)) break;
        }
        health_json(hj, sizeof hj);
        ta_http_route_ready(req, got, TA_VERSION, hj, TA_FAULT != TA_FAULT_NEVER_READY, out, sizeof out);
        size_t len = strlen(out), sent = 0;
        while (sent < len) { ssize_t w = send(c, out + sent, len - sent, 0); if (w <= 0) break; sent += (size_t)w; }
        close(c);
    }
}
