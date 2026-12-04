/* tl_logic: pure logic of ballast-telemetry (A10). See tl_logic.h. */
#include "tl_logic.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int num(const char *s, long long lo, long long hi, long long *v) {
    char *e;
    if (!s || !*s) return -1;
    errno = 0;
    long long x = strtoll(s, &e, 10);
    if (errno || *e || x < lo || x > hi) return -1;
    *v = x;
    return 0;
}

static int safe(const char *s) {
    size_t n = strlen(s);
    if (n < 1 || n > 40) return 0;
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-')) return 0;
    }
    return 1;
}

int tl_cpu_allowed(int cpu) { return cpu >= 0 && cpu != 0 && cpu != 1 && cpu != 3; }

int tl_parse_args(int argc, char **argv, tl_cfg *c, char *err, size_t errlen) {
    tl_cfg d = {NULL, 0, -1, 10, "none", "none", "none", -1, 2000, 1000, 100, 5000, 1048576};
    long long v;
    for (int i = 1; i < argc; i += 2) {
        const char *k = argv[i];
        if (i + 1 >= argc) { snprintf(err, errlen, "option %s needs a value", k); return -1; }
        const char *s = argv[i + 1];
        if (!strcmp(k, "--host")) d.host = s;
        else if (!strcmp(k, "--port")) { if (num(s, 1, 65535, &v)) goto bad; d.port = (int)v; }
        else if (!strcmp(k, "--cpu")) { if (num(s, 0, 31, &v)) goto bad; d.cpu = (int)v; }
        else if (!strcmp(k, "--prio")) { if (num(s, 1, 255, &v)) goto bad; d.prio = (int)v; }
        else if (!strcmp(k, "--txid")) { if (!safe(s)) goto bad; d.txid = s; }
        else if (!strcmp(k, "--candidate-version")) { if (!safe(s)) goto bad; d.candidate_version = s; }
        else if (!strcmp(k, "--placement-cpu")) { if (!safe(s)) goto bad; d.placement_cpu = s; }
        else if (!strcmp(k, "--duration-s")) { if (num(s, 1, 86400, &v)) goto bad; d.duration_s = v; }
        else if (!strcmp(k, "--poll-us")) { if (num(s, 100, 1000000, &v)) goto bad; d.poll_us = v; }
        else if (!strcmp(k, "--drops-interval-ms")) { if (num(s, 10, 600000, &v)) goto bad; d.drops_interval_ms = v; }
        else if (!strcmp(k, "--backoff-min-ms")) { if (num(s, 1, 60000, &v)) goto bad; d.backoff_min_ms = v; }
        else if (!strcmp(k, "--backoff-max-ms")) { if (num(s, 1, 600000, &v)) goto bad; d.backoff_max_ms = v; }
        else if (!strcmp(k, "--queue-bytes")) { if (num(s, 4096, 64LL * 1024 * 1024, &v)) goto bad; d.queue_bytes = (size_t)v; }
        else { snprintf(err, errlen, "unknown option %s", k); return -1; }
        continue;
    bad:
        snprintf(err, errlen, "bad value for %s: %s", k, s);
        return -1;
    }
    if (!d.host || !*d.host) { snprintf(err, errlen, "--host is required"); return -1; }
    if (!d.port) { snprintf(err, errlen, "--port is required"); return -1; }
    if (d.cpu < 0) { snprintf(err, errlen, "--cpu is required"); return -1; }
    if (!tl_cpu_allowed(d.cpu)) { snprintf(err, errlen, "telemetry never runs on CPU 0, 1 or 3 (got %d)", d.cpu); return -1; }
    if (d.duration_s < 1) { snprintf(err, errlen, "--duration-s is required"); return -1; }
    if (d.backoff_min_ms > d.backoff_max_ms) { snprintf(err, errlen, "backoff min > max"); return -1; }
    *c = d;
    return 0;
}

static int head(char *b, size_t n, const tl_ctx *x, const char *kind, int64_t ts, uint64_t index) {
    return snprintf(b, n, "{\"src\":\"%s\",\"kind\":\"%s\",\"boot_id\":\"%s\",\"ts_monotonic_us\":%lld,\"txid\":\"%s\",\"candidate_version\":\"%s\","
                          "\"placement_cpu\":\"%s\",\"run_id\":\"%s\",\"index\":%llu",
                    x->src, kind, x->boot_id, (long long)ts, x->txid, x->candidate_version, x->placement_cpu, x->run_id, (unsigned long long)index);
}

static int finish(char *b, size_t n, int k, int m) {
    (void)b;
    if (k < 0 || m < 0 || (size_t)(k + m) >= n) return -1;
    return k + m;
}

int tl_frame_fn(char *b, size_t n, const tl_ctx *x, uint64_t index, const bv_tele_fn *r) {
    int k = head(b, n, x, "function_cycle", r->ts_us, index);
    if (k < 0 || (size_t)k >= n) return -1;
    int m = snprintf(b + k, n - (size_t)k, ",\"fn\":\"%s\",\"cycle\":%lld,\"release_us\":%lld,\"compute_us\":%lld,\"cmd_seq\":%u,\"response_us\":%lld,\"late\":%d,\"warn\":%d}\n",
                     r->fn == BV_TSRC_MIRROR ? "mirror_ctl" : "lka_steer", (long long)r->cycle, (long long)r->release_us, (long long)r->compute_us,
                     r->cmd_seq, (long long)r->response_us, r->late, r->warn);
    return finish(b, n, k, m);
}

int tl_frame_gw(char *b, size_t n, const tl_ctx *x, uint64_t index, const bv_tele_gw *r, int part) {
    int k = head(b, n, x, part ? "actuator" : "gateway_verdict", r->ts_us, index);
    if (k < 0 || (size_t)k >= n) return -1;
    int m = part ? snprintf(b + k, n - (size_t)k, ",\"cycle\":%lld,\"cmd_seq\":%u,\"fresh\":%d,\"applied_delta\":%.9g,\"fn_state\":%d}\n",
                            (long long)r->cycle, r->cmd_seq, r->fresh, r->applied_delta, r->fn_state)
                 : snprintf(b + k, n - (size_t)k, ",\"fn\":\"lka_steer\",\"cycle\":%lld,\"e2e_us\":%lld,\"fresh\":%d,\"late\":%d,\"warn\":%d}\n",
                            (long long)r->cycle, (long long)r->e2e_us, r->fresh, r->late, r->warn);
    return finish(b, n, k, m);
}

int tl_frame_plant(char *b, size_t n, const tl_ctx *x, uint64_t index, const bv_tele_plant *r) {
    int k = head(b, n, x, "plant", r->ts_us, index);
    if (k < 0 || (size_t)k >= n) return -1;
    int m = snprintf(b + k, n - (size_t)k, ",\"plant_ts_us\":%lld,\"plant_age_ms\":%.3f,\"plant_lag\":%d,\"e_y\":%.6f,\"e_psi\":%.6f,\"s\":%.6f,"
                                           "\"delta_applied\":%.6f,\"tlc_ms\":%.3f}\n",
                     (long long)r->plant_ts_us, (double)(r->ts_us - r->plant_ts_us) / 1000.0, r->plant_lag, r->e_y, r->e_psi, r->s, r->delta_applied, r->tlc_ms);
    return finish(b, n, k, m);
}

int tl_frame_drops(char *b, size_t n, const tl_ctx *x, int64_t ts_us, const tl_srcstat *s, int ns, uint64_t reconnects, uint64_t queue_drops_total) {
    int k = head(b, n, x, "drops", ts_us, 0);
    if (k < 0 || (size_t)k >= n) return -1;
    int m = snprintf(b + k, n - (size_t)k, ",\"sources\":{");
    if (m < 0 || (size_t)(k + m) >= n) return -1;
    k += m;
    for (int i = 0; i < ns; i++) {
        m = snprintf(b + k, n - (size_t)k, "%s\"%s\":{\"emitted\":%llu,\"dropped\":%llu,\"lapped_events\":%llu,\"torn\":%llu,\"queue_drops\":%llu,\"attached\":%llu,\"header_errors\":%llu}",
                     i ? "," : "", s[i].src, (unsigned long long)s[i].emitted, (unsigned long long)s[i].dropped, (unsigned long long)s[i].lapped_events,
                     (unsigned long long)s[i].torn, (unsigned long long)s[i].queue_drops, (unsigned long long)s[i].attached,
                     (unsigned long long)s[i].header_errors);
        if (m < 0 || (size_t)(k + m) >= n) return -1;
        k += m;
    }
    m = snprintf(b + k, n - (size_t)k, "},\"reconnects\":%llu,\"queue_drops_total\":%llu}\n", (unsigned long long)reconnects, (unsigned long long)queue_drops_total);
    return finish(b, n, k, m);
}

int tl_attach(const void *map, size_t bytes, bv_tcursor *c, tl_srcstat *st) {
    const bv_tring *r = map;
    if (bytes >= sizeof(bv_tring) && r->magic == 0) return 1;
    int rc = bv_tring_check(r, bytes);
    if (rc) { st->header_errors++; return rc; }
    bv_tcursor_init_oldest(c, r);
    st->attached = 1;
    return 0;
}

void tl_queue_init(tl_queue *q, char *buf, size_t cap) {
    memset(q, 0, sizeof *q);
    q->buf = buf;
    q->cap = cap;
}

int tl_queue_push(tl_queue *q, const char *line, size_t n) {
    if (n > q->cap - q->len) { q->dropped_lines++; q->dropped_bytes += n; return -1; }
    size_t tail = (q->head + q->len) % q->cap, first = q->cap - tail < n ? q->cap - tail : n;
    memcpy(q->buf + tail, line, first);
    memcpy(q->buf, line + first, n - first);
    q->len += n;
    return 0;
}

const char *tl_queue_front(const tl_queue *q, size_t *n) {
    size_t contig = q->cap - q->head;
    *n = q->len < contig ? q->len : contig;
    return q->buf + q->head;
}

void tl_queue_consume(tl_queue *q, size_t n) {
    if (n > q->len) n = q->len;
    q->head = (q->head + n) % q->cap;
    q->len -= n;
}

int64_t tl_backoff_next(int64_t cur_ms, int64_t min_ms, int64_t max_ms) {
    if (cur_ms <= 0) return min_ms;
    return cur_ms * 2 > max_ms ? max_ms : cur_ms * 2;
}
