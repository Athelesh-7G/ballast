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
    if (!strcmp(path, "/health")) return respond(out, cap, 200, "OK", "application/json", health_json);
    if (!strcmp(path, "/version")) return respond(out, cap, 200, "OK", "text/plain", version);
    return respond(out, cap, 404, "Not Found", "text/plain", "not found\n");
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
    char buf[128];
    int k = snprintf(buf, sizeof buf, "telematics cache v1 written by %s\n", version);
    if (write(fd, buf, (size_t)k) != k) { r->err = errno ? errno : EIO; snprintf(r->where, sizeof r->where, "write cache.dat"); }
    close(fd);
    if (!r->err) r->file_created = 1;
}
