/* workloads/telematics-agent/ta_logic.c: pure logic of the telematics-agent candidate (A9). See ta_logic.h. */
#include "ta_logic.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int num(const char *s, long lo, long hi, long *v) {
    char *e;
    if (!s || !*s) return -1;
    errno = 0;
    long x = strtol(s, &e, 10);
    if (errno || *e || x < lo || x > hi) return -1;
    *v = x;
    return 0;
}

int ta_parse_args(int argc, char **argv, const ta_defaults *d, ta_cfg *out, char *err, size_t errlen) {
    ta_cfg c = {0, d->has_worker && d->worker_on, d->worker_prio, d->period_us, d->busy_us, 0};
    int busy_set = 0;
    long v;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        int last = (i + 1 >= argc);
        if (!strcmp(a, "--selftest-prio-70")) { c.selftest_prio70 = 1; continue; }
        if (strcmp(a, "--port") && strcmp(a, "--worker") && strcmp(a, "--worker-prio") && strcmp(a, "--worker-period-us") && strcmp(a, "--worker-busy-us")) {
            snprintf(err, errlen, "unknown option %s", a); return -1;
        }
        if (last) { snprintf(err, errlen, "option %s needs a value", a); return -1; }
        const char *val = argv[++i];
        if (!strcmp(a, "--port")) {
            if (num(val, 1, 65535, &v)) { snprintf(err, errlen, "bad --port %s", val); return -1; }
            c.port = (int)v;
        } else if (!strcmp(a, "--worker")) {
            if (!strcmp(val, "on")) {
                if (!d->has_worker) { snprintf(err, errlen, "this variant has no worker (--worker on refused)"); return -1; }
                c.worker_on = 1;
            } else if (!strcmp(val, "off")) c.worker_on = 0;
            else { snprintf(err, errlen, "bad --worker %s (on|off)", val); return -1; }
        } else if (!strcmp(a, "--worker-prio")) {
            if (num(val, 1, 255, &v)) { snprintf(err, errlen, "bad --worker-prio %s", val); return -1; }
            c.worker_prio = (int)v;
        } else if (!strcmp(a, "--worker-period-us")) {
            if (num(val, 1000, 1000000, &v)) { snprintf(err, errlen, "bad --worker-period-us %s", val); return -1; }
            c.period_us = v;
        } else {
            if (num(val, 1, 1000000, &v)) { snprintf(err, errlen, "bad --worker-busy-us %s", val); return -1; }
            c.busy_us = v; busy_set = 1;
        }
    }
    if (!c.port) { snprintf(err, errlen, "--port is required"); return -1; }
    if (c.worker_on && (c.busy_us < 1 || c.busy_us >= c.period_us)) {
        snprintf(err, errlen, "worker busy %ld us must be in [1, period %ld us)", c.busy_us, c.period_us); return -1;
    }
    if (busy_set && (c.busy_us >= c.period_us)) { snprintf(err, errlen, "busy must be below the period"); return -1; }
    *out = c;
    return 0;
}

int64_t ta_busy_end(int64_t start_us, long busy_us) { return start_us + busy_us; }

int64_t ta_next_boundary(int64_t t0, int64_t cur, long period_us, int64_t now, uint64_t *missed) {
    int64_t nominal = cur + period_us;
    if (now <= nominal) { *missed = 0; return nominal; }
    int64_t k = (now - t0 + period_us - 1) / period_us; /* ceil((now - t0) / period) */
    int64_t next = t0 + k * period_us;
    *missed = (uint64_t)((next - nominal) / period_us);
    return next;
}

static int respond(char *out, size_t cap, int code, const char *reason, const char *ctype, const char *body) {
    if (cap) snprintf(out, cap, "HTTP/1.0 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n%s",
                      code, reason, ctype, strlen(body), body);
    return code;
}

int ta_http_route(const char *req, size_t len, const char *version, const char *health_json, char *out, size_t cap) {
    return ta_http_route_ready(req, len, version, health_json, 1, out, cap);
}

int ta_http_route_ready(const char *req, size_t len, const char *version, const char *health_json, int ready, char *out, size_t cap) {
    size_t n = len < TA_REQ_MAX ? len : TA_REQ_MAX;
    size_t eol = 0;
    while (eol + 1 < n && !(req[eol] == '\r' && req[eol + 1] == '\n')) {
        if (req[eol] == '\0') return respond(out, cap, 400, "Bad Request", "text/plain", "bad request\n");
        eol++;
    }
    if (eol + 1 >= n) return respond(out, cap, 400, "Bad Request", "text/plain", "bad request\n");
    char line[TA_REQ_MAX + 1];
    memcpy(line, req, eol);
    line[eol] = '\0';
    char *sp1 = strchr(line, ' ');
    if (!sp1) return respond(out, cap, 400, "Bad Request", "text/plain", "bad request\n");
    *sp1 = '\0';
    char *path = sp1 + 1;
    char *sp2 = strchr(path, ' ');
    if (!sp2 || strncmp(sp2 + 1, "HTTP/1.", 7) != 0 || path[0] != '/') return respond(out, cap, 400, "Bad Request", "text/plain", "bad request\n");
    *sp2 = '\0';
    if (strcmp(line, "GET") != 0) return respond(out, cap, 405, "Method Not Allowed", "text/plain", "method not allowed\n");
    if (!strcmp(path, "/health")) {
        if (!ready) return respond(out, cap, 503, "Service Unavailable", "application/json", TA_NOT_READY_BODY);
        return respond(out, cap, 200, "OK", "application/json", health_json);
    }
    if (!strcmp(path, "/version")) return respond(out, cap, 200, "OK", "text/plain", version);
    return respond(out, cap, 404, "Not Found", "text/plain", "not found\n");
}

#define TA_CACHE_MAX 16384 /* > v1 (2.9 KiB) and v2 (4.0 KiB) */

static int write_all(int fd, const char *p, size_t n) {
    while (n) {
        ssize_t w = write(fd, p, n);
        if (w < 0) { if (errno == EINTR) continue; return -1; }
        if (w == 0) { errno = EIO; return -1; }
        p += w; n -= (size_t)w;
    }
    return 0;
}

void ta_cache_init(const char *base, const char *version, ta_cache_result *r) {
    memset(r, 0, sizeof *r);
    char d1[512], d2[512], f[600];
    snprintf(d1, sizeof d1, "%s/telematics", base);
    snprintf(d2, sizeof d2, "%s/telematics/v1", base);
    snprintf(f, sizeof f, "%s/cache.dat", d2);
    struct stat sb;
    if (stat(d2, &sb) == 0 && S_ISDIR(sb.st_mode)) r->dir_existed = 1;
    else {
        if (mkdir(d1, 0755) != 0 && errno != EEXIST) { r->err = errno; snprintf(r->where, sizeof r->where, "mkdir telematics"); return; }
        if (mkdir(d2, 0755) != 0 && errno != EEXIST) { r->err = errno; snprintf(r->where, sizeof r->where, "mkdir telematics/v1"); return; }
        r->dir_created = 1;
    }
    if (stat(f, &sb) == 0) { r->file_existed = 1; return; }
    int fd = open(f, O_WRONLY | O_CREAT | O_EXCL, 0644);
    if (fd < 0) { r->err = errno; snprintf(r->where, sizeof r->where, "create cache.dat"); return; }
    (void)version; /* A11: the content no longer depends on the writer's version */
    static char buf[TA_CACHE_MAX];
    size_t k = ta_v1_generate(buf, sizeof buf);
    errno = 0;
    if (k == 0 || write_all(fd, buf, k) != 0) { r->err = errno ? errno : EIO; snprintf(r->where, sizeof r->where, "write cache.dat"); }
    else if (fsync(fd) != 0) { r->err = errno; snprintf(r->where, sizeof r->where, "fsync cache.dat"); }
    close(fd);
    if (!r->err) r->file_created = 1;
}

/* ---- A11 -------------------------------------------------------------------------------------------------------- */
uint32_t ta_crc32(const void *p, size_t n) { /* CRC-32/IEEE (reflected 0xEDB88320), bitwise */
    const unsigned char *b = p;
    uint32_t c = 0xffffffffu;
    for (size_t i = 0; i < n; i++) {
        c ^= b[i];
        for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1u)));
    }
    return ~c;
}

#define V1_HDR "TELEMATICS-CACHE v1\n"
#define V2_HDR "TELEMATICS-CACHE v2\n"
#define REC_LEN 21 /* "NNNN " + 16 hex */

size_t ta_v1_generate(char *out, size_t cap) {
    size_t n = 0;
    int k = snprintf(out, cap, V1_HDR "seed 0x%016llx records %d\n", (unsigned long long)TA_V1_SEED, TA_V1_RECORDS);
    if (k < 0 || (size_t)k >= cap) return 0;
    n = (size_t)k;
    uint64_t x = TA_V1_SEED;
    for (int i = 0; i < TA_V1_RECORDS; i++) {
        x ^= x << 13; x ^= x >> 7; x ^= x << 17; /* xorshift64 */
        k = snprintf(out + n, cap - n, "%04d %016llx\n", i, (unsigned long long)x);
        if (k < 0 || (size_t)k >= cap - n) return 0;
        n += (size_t)k;
    }
    k = snprintf(out + n, cap - n, "end crc32 %08x\n", (unsigned)ta_crc32(out, n));
    if (k < 0 || (size_t)k >= cap - n) return 0;
    return n + (size_t)k;
}

static int is_hex(const char *p, size_t n) {
    for (size_t i = 0; i < n; i++) if (!((p[i] >= '0' && p[i] <= '9') || (p[i] >= 'a' && p[i] <= 'f'))) return 0;
    return 1;
}

long ta_v1_to_v2(const char *v1, size_t n, char *out, size_t cap) {
    char seedline[64];
    int sl = snprintf(seedline, sizeof seedline, "seed 0x%016llx records %d\n", (unsigned long long)TA_V1_SEED, TA_V1_RECORDS);
    size_t h = strlen(V1_HDR) + (size_t)sl, endlen = strlen("end crc32 HHHHHHHH\n");
    if (n != h + (size_t)TA_V1_RECORDS * (REC_LEN + 1) + endlen) return -1;
    if (memcmp(v1, V1_HDR, strlen(V1_HDR)) || memcmp(v1 + strlen(V1_HDR), seedline, (size_t)sl)) return -1;
    for (int i = 0; i < TA_V1_RECORDS; i++) {
        const char *r = v1 + h + (size_t)i * (REC_LEN + 1);
        char idx[6];
        snprintf(idx, sizeof idx, "%04d ", i);
        if (memcmp(r, idx, 5) || !is_hex(r + 5, 16) || r[REC_LEN] != '\n') return -1;
    }
    const char *e = v1 + n - endlen;
    char want[32];
    snprintf(want, sizeof want, "end crc32 %08x\n", (unsigned)ta_crc32(v1, (size_t)(e - v1)));
    if (memcmp(e, want, endlen)) return -1;
    size_t m = 0;
    int k = snprintf(out, cap, V2_HDR "records %d source v1 crc32 %08x\n", TA_V1_RECORDS, (unsigned)ta_crc32(v1, n));
    if (k < 0 || (size_t)k >= cap) return -1;
    m = (size_t)k;
    for (int i = 0; i < TA_V1_RECORDS; i++) {
        const char *r = v1 + h + (size_t)i * (REC_LEN + 1);
        if (cap - m < REC_LEN + 11) return -1;
        memcpy(out + m, r, REC_LEN);
        k = snprintf(out + m + REC_LEN, cap - m - REC_LEN, " %08x\n", (unsigned)ta_crc32(r, REC_LEN));
        if (k != 10) return -1;
        m += REC_LEN + 10;
    }
    return (long)m;
}

static void fail(ta_migrate_result *r, int e, const char *where) {
    r->state = TA_MIG_FAILED; r->err = e ? e : EIO;
    snprintf(r->where, sizeof r->where, "%s", where);
}

static int fsync_dir(const char *d) { /* 0 or errno */
    int fd = open(d, O_RDONLY);
    if (fd < 0) return errno;
    int rc = fsync(fd) == 0 ? 0 : errno;
    close(fd);
    return rc;
}

void ta_migrate(const char *base, int fault, ta_migrate_result *r) {
    memset(r, 0, sizeof *r);
    r->v2_bytes = -1;
    char top[512], v1f[600], v2[600], v2f[700], tmp[600], tmpf[700];
    snprintf(top, sizeof top, "%s/telematics", base);
    snprintf(v1f, sizeof v1f, "%s/v1/cache.dat", top);
    snprintf(v2, sizeof v2, "%s/v2", top);
    snprintf(v2f, sizeof v2f, "%s/cache.dat", v2);
    snprintf(tmp, sizeof tmp, "%s/v2.tmp", top);
    snprintf(tmpf, sizeof tmpf, "%s/cache.dat", tmp);
    struct stat sb;
    if (stat(v2, &sb) == 0) {
        r->state = TA_MIG_ALREADY_PRESENT;
        if (stat(v2f, &sb) == 0) r->v2_bytes = (long)sb.st_size;
        return;
    }
    static char in[TA_CACHE_MAX], out[TA_CACHE_MAX];
    int fd = open(v1f, O_RDONLY); /* the only access to v1 */
    if (fd < 0) {
        if (errno == ENOENT) { r->state = TA_MIG_NONE; r->err = ENOENT; snprintf(r->where, sizeof r->where, "open v1"); }
        else fail(r, errno, "open v1");
        return;
    }
    size_t n = 0;
    for (;;) {
        ssize_t g = read(fd, in + n, sizeof in - n);
        if (g < 0) { if (errno == EINTR) continue; int e = errno; close(fd); fail(r, e, "read v1"); return; }
        if (g == 0) break;
        n += (size_t)g;
        if (n == sizeof in) { close(fd); fail(r, EFBIG, "read v1"); return; }
    }
    close(fd);
    long m = ta_v1_to_v2(in, n, out, sizeof out);
    if (m < 0) { fail(r, EINVAL, "parse v1"); return; }
    if (unlink(tmpf) != 0 && errno != ENOENT) { fail(r, errno, "remove leftover v2.tmp/cache.dat"); return; }
    if (rmdir(tmp) != 0 && errno != ENOENT) { fail(r, errno, "remove leftover v2.tmp"); return; }
    if (mkdir(tmp, 0755) != 0) { fail(r, errno, "mkdir v2.tmp"); return; }
    if (fault == 1) { fail(r, EINTR, "injected stop after step 1"); return; }
    fd = open(tmpf, O_WRONLY | O_CREAT | O_EXCL, 0644);
    if (fd < 0) { fail(r, errno, "create v2.tmp/cache.dat"); return; }
    errno = 0;
    if (write_all(fd, out, (size_t)m) != 0) { int e = errno; close(fd); fail(r, e, "write v2.tmp/cache.dat"); return; }
    if (fsync(fd) != 0) { int e = errno; close(fd); fail(r, e, "fsync v2.tmp/cache.dat"); return; }
    if (close(fd) != 0) { fail(r, errno, "close v2.tmp/cache.dat"); return; }
    if (fault == 2) { fail(r, EINTR, "injected stop after step 2"); return; }
    int de = fsync_dir(tmp);
    if (de) r->dir_fsync_err = de;
    if (fault == 3) { fail(r, EINTR, "injected stop after step 3"); return; }
    if (rename(tmp, v2) != 0) { fail(r, errno, "rename v2.tmp v2"); return; }
    de = fsync_dir(top);
    if (de && !r->dir_fsync_err) r->dir_fsync_err = de;
    r->state = TA_MIG_MIGRATED;
    r->v2_bytes = m;
}

const char *ta_mig_state_name(int s) {
    switch (s) {
    case TA_MIG_NONE: return "none";
    case TA_MIG_MIGRATED: return "migrated";
    case TA_MIG_ALREADY_PRESENT: return "already_present";
    case TA_MIG_FAILED: return "failed";
    default: return "unknown";
    }
}

int ta_migration_json(char *out, size_t cap, const ta_migrate_result *r) {
    int k = snprintf(out, cap, "{\"data_version\":2,\"state\":\"%s\",\"errno\":%d,\"where\":\"%s\",\"v2_bytes\":%ld,\"dir_fsync_errno\":%d}",
                     ta_mig_state_name(r->state), r->err, r->where, r->v2_bytes, r->dir_fsync_err);
    return (k < 0 || (size_t)k >= cap) ? -1 : k;
}

int ta_start_action(int fault) { return fault == TA_FAULT_ABORT_ON_START ? TA_START_ABORT : TA_START_SERVE; }

const char *ta_fatal_line(void) { return "ev=fatal reason=declared_test_fault_rc4 action=abort"; }
