/* vehicle/telemetry/telemetry.c: ballast-telemetry (A10 Task 5; plan §4A.6; P-A10-1). Native root process.
 *   ballast_telemetry --host A --port P --cpu N --duration-s S [--prio 10] [--txid X] [--candidate-version V]
 *                     [--placement-cpu C] [--poll-us 2000] [--drops-interval-ms 1000] [--backoff-min-ms 100]
 *                     [--backoff-max-ms 5000] [--queue-bytes 1048576]
 * Refuses CPU 0, 1 and 3; SCHED_FIFO --prio and runmask of --cpu read back (bvq_place; exit 3 on mismatch).
 * Opens /ballast_tele_{lka,gw,plant,mirror} O_RDONLY, maps them PROT_READ (retrying until each exists) and reads them
 * with PRIVATE cursors (bv_tring_read: loads only; lapped/torn records skipped and counted per source, never
 * emitted). It never writes to a ring, never signals or blocks a producer. Records go out as newline-delimited JSON
 * over a non-blocking TCP connection through a bounded queue (a line that does not fit is dropped and counted);
 * a lost connection is retried with capped exponential backoff; the reader loop never waits for the network.
 * A "drops" record with every counter is sent every --drops-interval-ms and at the end. txid, candidate_version and
 * placement_cpu come from the arguments (default "none"; the supervisor supplies them from step D).
 * A12 (P-A11-1 (b)): it also maps the harness region BV_SHM_NAME O_RDONLY/PROT_READ (retrying until it exists and is
 * READY), reads the plant section once per poll (tl_mode_read: seqlock loads only) and emits one "vehicle_mode" record
 * (src "mode") on the first consistent read and whenever mode_seq changes (tl_modew_step). Never writes the region. */
#define _QNX_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#include "../common/bv_qnx.h"
#include "../common/bv_tring.h"
#include "tl_logic.h"

static volatile int stop;
enum { NSRC = 4, MAX_READ_PER_POLL = 8192 };
static const char *SRC[NSRC] = {"lka", "gw", "plant", "mirror"};
static const char *SHM[NSRC] = {"/ballast_tele_lka", "/ballast_tele_gw", "/ballast_tele_plant", "/ballast_tele_mirror"};

typedef struct { const bv_tring *r; size_t bytes; bv_tcursor c; tl_srcstat st; char boot_id[41], run_id[49]; int64_t next_attach_us; } src_t;

int main(int argc, char **argv) {
    tl_cfg C;
    char err[256], place_msg[256];
    if (tl_parse_args(argc, argv, &C, err, sizeof err)) { fprintf(stderr, "ballast_telemetry: %s\n", err); return 2; }
    if (bvq_place(C.cpu, C.prio, place_msg, sizeof place_msg)) { fprintf(stderr, "ballast_telemetry: placement %s: refused\n", place_msg); return 3; }
    printf("ballast_telemetry: placement %s\n", place_msg);
    int mlock_rc = bvq_lock_memory();
    signal(SIGPIPE, SIG_IGN);
    bvq_install_stop_handler(&stop);
    char *qmem = malloc(C.queue_bytes);
    if (!qmem) { fprintf(stderr, "ballast_telemetry: no memory\n"); return 3; }
    bvq_pretouch(qmem, C.queue_bytes);
    tl_queue Q;
    tl_queue_init(&Q, qmem, C.queue_bytes);
    src_t S[NSRC];
    memset(S, 0, sizeof S);
    for (int i = 0; i < NSRC; i++) S[i].st.src = SRC[i];
    char boot_id[40];
    bvq_boot_id(boot_id);
    tl_ctx self = {"telemetry", boot_id, "none", C.txid, C.candidate_version, C.placement_cpu};
    struct sockaddr_in addr = {.sin_family = AF_INET, .sin_port = htons((uint16_t)C.port)};
    if (inet_pton(AF_INET, C.host, &addr.sin_addr) != 1) { fprintf(stderr, "ballast_telemetry: bad --host %s\n", C.host); return 2; }
    int fd = -1, connecting = 0;
    int64_t backoff = 0, next_connect = 0;
    uint64_t reconnects = 0, connects = 0, bytes_sent = 0;
    char line[1024];
    /* A12: vehicle_mode watcher state (the region is mapped read-only; bvq_tring_map_ro is a generic O_RDONLY map) */
    const void *vreg = NULL; size_t vreg_bytes = 0; int64_t vreg_next_us = 0; uint64_t vmode_index = 0, vreg_maps = 0, vmode_qdrops = 0;
    tl_modew MW;
    tl_modew_init(&MW);
    int64_t now = bvq_now_us(), end = now + C.duration_s * 1000000, next_drops = now + C.drops_interval_ms * 1000;
    printf("ballast_telemetry: started mlockall=%s host=%s port=%d duration_s=%lld queue_bytes=%zu txid=%s candidate_version=%s placement_cpu=%s\n",
           mlock_rc ? strerror(mlock_rc) : "EOK", C.host, C.port, (long long)C.duration_s, C.queue_bytes, C.txid, C.candidate_version, C.placement_cpu);
    fflush(stdout);
    for (int final = 0;; ) {
        now = bvq_now_us();
        if (!final && (now >= end || stop)) final = 1;
        /* 1. read every ring (private cursors, loads only) */
        for (int i = 0; i < NSRC; i++) {
            src_t *s = &S[i];
            if (!s->r) {
                /* A11: map read-only, then validate and attach (tl_attach); a rejected header is counted per source
                 * (header_errors), unmapped, and retried no sooner than drops_interval_ms */
                const void *m; size_t mb;
                if (now < s->next_attach_us || bvq_tring_map_ro(SHM[i], &m, &mb, err, sizeof err)) continue;
                int ar = tl_attach(m, mb, &s->c, &s->st);
                if (ar != 0) {
                    bvq_tring_unmap(m, mb);
                    if (ar < 0) { s->next_attach_us = now + C.drops_interval_ms * 1000; printf("ballast_telemetry: header rejected src=%s rc=%d\n", SRC[i], ar); fflush(stdout); }
                    continue;
                }
                s->r = m; s->bytes = mb;
                memcpy(s->boot_id, s->r->boot_id, 40); memcpy(s->run_id, s->r->run_id, 48);
            }
            tl_ctx x = {SRC[i], s->boot_id, s->run_id, C.txid, C.candidate_version, C.placement_cpu};
            uint64_t ix;
            union { bv_tele_fn f; bv_tele_gw g; bv_tele_plant p; } u;
            int rr = 0;
            for (int k = 0; k < MAX_READ_PER_POLL && (rr = bv_tring_read(s->r, &s->c, &u, sizeof u, &ix)) == 1; k++) {
                int parts = i == 1 ? 2 : 1;
                for (int part = 0; part < parts; part++) {
                    int n = i == 1 ? tl_frame_gw(line, sizeof line, &x, ix, &u.g, part) : i == 2 ? tl_frame_plant(line, sizeof line, &x, ix, &u.p)
                                                                                              : tl_frame_fn(line, sizeof line, &x, ix, &u.f);
                    if (n < 0 || tl_queue_push(&Q, line, (size_t)n)) s->st.queue_drops++;
                }
            }
            s->st.emitted = s->c.emitted; s->st.dropped = s->c.dropped; s->st.lapped_events = s->c.lapped_events; s->st.torn = s->c.torn;
            if (rr < 0) { /* header changed after attach: counted, detached, re-attached later (abnormal path: the cursor counters
                           * restart after a re-attach; header_errors and this log line record that it happened) */
                s->st.header_errors++;
                printf("ballast_telemetry: header changed after attach src=%s: detached\n", SRC[i]); fflush(stdout);
                bvq_tring_unmap(s->r, s->bytes); s->r = NULL; s->next_attach_us = now + C.drops_interval_ms * 1000;
            }
        }
        /* 1b. A12: vehicle mode (plant section, read-only); at most one record per poll */
        if (!vreg && now >= vreg_next_us) {
            if (bvq_tring_map_ro(BV_SHM_NAME, &vreg, &vreg_bytes, err, sizeof err)) { vreg = NULL; vreg_next_us = now + C.drops_interval_ms * 1000; }
            else vreg_maps++;
        }
        if (vreg) {
            bv_plant_state ps;
            int mr = tl_mode_read(vreg, vreg_bytes, &ps, NULL);
            if (tl_modew_step(&MW, mr, &ps)) {
                tl_ctx mx = {"mode", boot_id, S[2].r ? S[2].run_id : "none", C.txid, C.candidate_version, C.placement_cpu};
                int n = tl_frame_mode(line, sizeof line, &mx, vmode_index++, now, &ps);
                if (n < 0 || tl_queue_push(&Q, line, (size_t)n)) vmode_qdrops++; /* counted; the index gap shows it to the receiver */
            }
            if (mr == TL_MODE_ABSENT) { /* mapped but not READY or a bad header: unmap, retry no sooner than drops_interval_ms */
                bvq_tring_unmap(vreg, vreg_bytes); vreg = NULL; vreg_next_us = now + C.drops_interval_ms * 1000;
            }
        }
        /* 2. periodic drops record (and a last one at the end) */
        if (now >= next_drops || final) {
            tl_srcstat st[NSRC];
            for (int i = 0; i < NSRC; i++) st[i] = S[i].st;
            int n = tl_frame_drops(line, sizeof line, &self, now, st, NSRC, reconnects, Q.dropped_lines);
            if (n > 0) tl_queue_push(&Q, line, (size_t)n);
            next_drops = now + C.drops_interval_ms * 1000;
        }
        /* 3. network: non-blocking connect / send; never waits */
        if (fd < 0 && now >= next_connect) {
            fd = socket(AF_INET, SOCK_STREAM, 0);
            if (fd >= 0) {
                fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
                int rc = connect(fd, (struct sockaddr *)&addr, sizeof addr);
                if (rc == 0) { connecting = 0; connects++; backoff = 0; }
                else if (errno == EINPROGRESS) connecting = 1;
                else { close(fd); fd = -1; backoff = tl_backoff_next(backoff, C.backoff_min_ms, C.backoff_max_ms); next_connect = now + backoff * 1000; }
            }
        }
        if (fd >= 0 && connecting) {
            struct pollfd p = {.fd = fd, .events = POLLOUT};
            if (poll(&p, 1, 0) == 1) {
                int e = 0; socklen_t el = sizeof e;
                getsockopt(fd, SOL_SOCKET, SO_ERROR, &e, &el);
                if (e == 0) { connecting = 0; connects++; backoff = 0; }
                else { close(fd); fd = -1; backoff = tl_backoff_next(backoff, C.backoff_min_ms, C.backoff_max_ms); next_connect = now + backoff * 1000; }
            }
        }
        while (fd >= 0 && !connecting && Q.len) {
            size_t n;
            const char *f = tl_queue_front(&Q, &n);
            ssize_t w = send(fd, f, n, 0);
            if (w > 0) { tl_queue_consume(&Q, (size_t)w); bytes_sent += (uint64_t)w; continue; }
            if (w < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) break;
            close(fd); fd = -1; reconnects++;
            backoff = tl_backoff_next(backoff, C.backoff_min_ms, C.backoff_max_ms); next_connect = now + backoff * 1000;
        }
        if (final) {
            /* bounded flush: up to 2 s for the queue to drain */
            if (Q.len == 0 || now >= end + 2000000 || stop) break;
        }
        struct timespec d = {.tv_sec = 0, .tv_nsec = (long)C.poll_us * 1000};
        nanosleep(&d, NULL);
    }
    if (fd >= 0) close(fd);
    printf("ballast_telemetry: done connects=%llu reconnects=%llu bytes_sent=%llu queue_left=%zu queue_dropped_lines=%llu\n", (unsigned long long)connects,
           (unsigned long long)reconnects, (unsigned long long)bytes_sent, Q.len, (unsigned long long)Q.dropped_lines);
    for (int i = 0; i < NSRC; i++)
        printf("ballast_telemetry: src=%s attached=%llu emitted=%llu dropped=%llu lapped_events=%llu torn=%llu queue_drops=%llu head=%llu header_errors=%llu\n", SRC[i],
               (unsigned long long)S[i].st.attached, (unsigned long long)S[i].st.emitted, (unsigned long long)S[i].st.dropped,
               (unsigned long long)S[i].st.lapped_events, (unsigned long long)S[i].st.torn, (unsigned long long)S[i].st.queue_drops,
               S[i].r ? (unsigned long long)atomic_load_explicit(&S[i].r->head, memory_order_acquire) : 0ULL,
               (unsigned long long)S[i].st.header_errors);
    printf("ballast_telemetry: src=mode maps=%llu emitted=%llu unchanged=%llu unavailable=%llu invalid=%llu absent=%llu queue_drops=%llu last_mode_seq=%lld\n",
           (unsigned long long)vreg_maps, (unsigned long long)MW.emitted, (unsigned long long)MW.unchanged, (unsigned long long)MW.unavailable,
           (unsigned long long)MW.invalid, (unsigned long long)MW.absent, (unsigned long long)vmode_qdrops, MW.have ? (long long)MW.last_seq : -1LL);
    if (vreg) bvq_tring_unmap(vreg, vreg_bytes);
    return 0;
}
