/* supervisor/ballast_rm.c: /dev/ballast, a read-only QNX resource manager inside the live supervisor (PROMPT 30, E1).
 *   /dev/ballast/status   one JSON object: run, policy, core state, candidate/previous, placement, last decision and
 *                         reason, evidence counts, previous container id (as given to the supervisor)
 *   /dev/ballast/journal  the last journal records as text (the core's canonical trace "AC ... J" lines, the same
 *                         records the supervisor writes to /data with fsync), plus the durable record number
 *   /dev/ballast/events   the supervisor's event-log lines; a read blocks until a new line exists (O_NONBLOCK: EAGAIN)
 * No write path: the core has no operator-abort event (docs/SPEC.md §4), so there is no /dev/ballast/ctl.
 *
 * Safety design (docs/ARCHITECTURE.md): one dispatch thread at SCHED_OTHER, low priority (below actuator_gw 64 and
 * lka_steer 60), on the supervisor's CPU (inherited runmask). The channel is created with _NTO_CHF_FIXED_PRIORITY so a
 * client message never raises this thread's priority. The main thread only appends to a private ring and calls
 * pthread_mutex_trylock once per tick; the dispatch thread holds the (priority-inheriting) mutex only for a memcpy.
 * Blocked event readers are woken by a 100 ms dispatch timeout, not by the main thread. */
#define _QNX_SOURCE
struct _iofunc_ocb;
#define RESMGR_OCB_T struct _iofunc_ocb
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/dispatch.h>
#include <sys/iofunc.h>
#include <sys/neutrino.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "ballast_rm.h"

#define EV_N 512u /* shared event ring (lines) */
#define JR_N 64u  /* shared journal ring (records) */
#define PEND_N 256u
#define MAXW 16   /* blocked event readers */

typedef struct {
    char l[BRM_LINE];
} line_t;

/* shared snapshot (guarded by MX) */
static pthread_mutex_t MX;
static struct {
    brm_status_t st;
    line_t ev[EV_N];
    uint64_t ev_head; /* sequence number of the next line; line s lives at ev[s % EV_N] */
    line_t jr[JR_N];
    uint64_t jr_head;
    uint64_t pend_dropped;
} SH;

/* main-thread-private pending rings */
static line_t PEV[PEND_N], PJR[PEND_N];
static unsigned PEV_N, PJR_N;
static uint64_t PDROP, SKIPPED;

static void pend(line_t *r, unsigned *n, const char *s)
{
    if (*n == PEND_N) {
        PDROP++;
        return;
    }
    size_t k = strcspn(s, "\n");
    if (k >= BRM_LINE) k = BRM_LINE - 1;
    memcpy(r[*n].l, s, k);
    r[*n].l[k] = 0;
    (*n)++;
}
void brm_event(const char *line) { pend(PEV, &PEV_N, line); }
void brm_journal(const char *line) { pend(PJR, &PJR_N, line); }

static int STARTED;
int brm_publish(brm_status_t *s)
{
    if (!STARTED) return 0;
    if (pthread_mutex_trylock(&MX) != 0) {
        SKIPPED++;
        return 0;
    }
    s->rm_publish_skipped = SKIPPED;
    SH.st = *s;
    for (unsigned i = 0; i < PEV_N; i++) SH.ev[SH.ev_head++ % EV_N] = PEV[i];
    for (unsigned i = 0; i < PJR_N; i++) SH.jr[SH.jr_head++ % JR_N] = PJR[i];
    SH.pend_dropped = PDROP;
    pthread_mutex_unlock(&MX);
    PEV_N = PJR_N = 0;
    return 1;
}

/* ---------------------------------------------------------------- resource manager */
typedef struct {
    iofunc_ocb_t o;   /* first member: the library sees an iofunc_ocb_t */
    char *buf;        /* status / journal: the text generated at the first read (offset 0) */
    size_t len;
    uint64_t ev_next; /* events: next sequence number to deliver */
} bocb_t;

typedef struct {
    int rcvid;
    bocb_t *ocb;
    size_t nbytes;
} waiter_t;

static iofunc_attr_t A_STATUS, A_JOURNAL, A_EVENTS;
static iofunc_mount_t MOUNT;
static iofunc_funcs_t OCBF;
static resmgr_connect_funcs_t CF;
static resmgr_io_funcs_t IOF;
static dispatch_t *DPP;
static waiter_t W[MAXW];
static char TXT[EV_N * BRM_LINE + 4096]; /* dispatch thread only */

static iofunc_ocb_t *ocb_calloc(resmgr_context_t *ctp, iofunc_attr_t *attr)
{
    (void)ctp;
    bocb_t *b = calloc(1, sizeof *b);
    if (!b) return NULL;
    if (attr == &A_EVENTS) {
        pthread_mutex_lock(&MX);
        b->ev_next = SH.ev_head > EV_N ? SH.ev_head - EV_N : 0; /* the retained history, then new lines */
        pthread_mutex_unlock(&MX);
    }
    return &b->o;
}
static void ocb_free(iofunc_ocb_t *o)
{
    bocb_t *b = (bocb_t *)o;
    free(b->buf);
    free(b);
}

static size_t status_text(char *t, size_t n)
{
    brm_status_t s;
    uint64_t drop;
    pthread_mutex_lock(&MX);
    s = SH.st;
    drop = SH.pend_dropped;
    pthread_mutex_unlock(&MX);
    int k = snprintf(t, n,
                     "{\"run_id\":\"%s\",\"policy\":\"%s\",\"state\":\"%s\",\"terminal\":%u,\"recovered\":%u,"
                     "\"candidate\":{\"name\":\"%s\",\"version\":\"%s\",\"pid\":%d},"
                     "\"previous\":{\"name\":\"%s\",\"version\":\"%s\",\"container_id\":\"%s\"},"
                     "\"placement\":{\"cpu\":%u,\"runmask\":\"0x%x\"},\"route_backend\":\"%s\",\"route_simulated\":true,"
                     "\"last_decision\":{\"name\":\"%s\",\"reason\":\"%s\"},"
                     "\"counts\":{\"lka_cycles\":%" PRIu64 ",\"lka_late\":%" PRIu64 ",\"lka_warn\":%" PRIu64
                     ",\"late_since_start\":%" PRIu64 ",\"warn_since_start\":%" PRIu64 ",\"late_before_decision\":%" PRIu64
                     ",\"cycles_after_contain\":%" PRIu64 ",\"late_after_contain\":%" PRIu64 ",\"warn_after_contain\":%" PRIu64
                     ",\"core_steps\":%" PRIu64 ",\"tick_overruns\":%" PRIu64 "},"
                     "\"journal\":{\"durable_rec\":%u,\"broken\":%u},"
                     "\"supervisor\":{\"pid\":%d,\"mono_us\":%" PRId64 ",\"t_us\":%" PRId64 ",\"rm_publish_skipped\":%" PRIu64
                     ",\"rm_lines_dropped\":%" PRIu64 "}}\n",
                     s.run_id, s.policy, s.state, s.terminal, s.recovered, s.cand_name, s.cand_version, s.cand_pid, s.prev_name,
                     s.prev_version, s.prev_id, s.placement_cpu, s.placement_mask, s.backend, s.last_decision, s.last_reason,
                     s.gw_cycles, s.gw_late, s.gw_warn, s.late_since_start, s.warn_since_start, s.late_before_decision,
                     s.cycles_after_contain, s.late_after_contain, s.warn_after_contain, s.steps, s.tick_overruns,
                     s.durable_rec, s.journal_broken, s.sup_pid, s.mono_us, s.t_us, s.rm_publish_skipped, drop);
    return k < 0 ? 0 : (size_t)k < n ? (size_t)k : n - 1;
}

static size_t journal_text(char *t, size_t n)
{
    size_t k = 0;
    pthread_mutex_lock(&MX);
    uint64_t lo = SH.jr_head > JR_N ? SH.jr_head - JR_N : 0;
    k += (size_t)snprintf(t + k, n - k, "# run %s: journal records (core trace AC J lines; written + fsync to /data), "
                          "durable_rec=%u broken=%u, records %" PRIu64 "..%" PRIu64 "\n",
                          SH.st.run_id, SH.st.durable_rec, SH.st.journal_broken, lo + 1, SH.jr_head);
    for (uint64_t s = lo; s < SH.jr_head && k + BRM_LINE + 2 < n; s++)
        k += (size_t)snprintf(t + k, n - k, "%s\n", SH.jr[s % JR_N].l);
    pthread_mutex_unlock(&MX);
    return k;
}

/* events: copy whole lines from b->ev_next; returns bytes (0 = nothing new) */
static size_t events_take(bocb_t *b, char *t, size_t n)
{
    size_t k = 0;
    pthread_mutex_lock(&MX);
    if (SH.ev_head > EV_N && b->ev_next < SH.ev_head - EV_N) b->ev_next = SH.ev_head - EV_N; /* overrun: skip */
    while (b->ev_next < SH.ev_head) {
        const char *l = SH.ev[b->ev_next % EV_N].l;
        size_t m = strlen(l);
        if (k + m + 1 > n) {
            if (k == 0) { /* a reader buffer smaller than one line: truncate that line */
                m = n - 1;
                memcpy(t, l, m);
                t[m] = '\n';
                k = n;
                b->ev_next++;
            }
            break;
        }
        memcpy(t + k, l, m);
        t[k + m] = '\n';
        k += m + 1;
        b->ev_next++;
    }
    pthread_mutex_unlock(&MX);
    return k;
}

static int io_read(resmgr_context_t *ctp, io_read_t *msg, iofunc_ocb_t *o)
{
    bocb_t *b = (bocb_t *)o;
    int nonblock = 0, st;
    size_t nbytes = (size_t)_IO_READ_GET_NBYTES(msg);
    if ((st = iofunc_read_verify(ctp, msg, o, &nonblock)) != EOK) return st;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) return ENOSYS;
    if (o->attr == &A_EVENTS) {
        if (nbytes > sizeof TXT) nbytes = sizeof TXT;
        size_t k = nbytes ? events_take(b, TXT, nbytes) : 0;
        if (k || !nbytes) {
            _IO_SET_READ_NBYTES(ctp, (long)k);
            return _RESMGR_PTR(ctp, TXT, k);
        }
        if (nonblock) return EAGAIN;
        for (int i = 0; i < MAXW; i++)
            if (!W[i].ocb) {
                W[i].rcvid = ctp->rcvid;
                W[i].ocb = b;
                W[i].nbytes = nbytes;
                return _RESMGR_NOREPLY;
            }
        return EBUSY;
    }
    if (o->offset == 0 || !b->buf) { /* a fresh snapshot at the start of each read pass */
        size_t k = o->attr == &A_STATUS ? status_text(TXT, sizeof TXT) : journal_text(TXT, sizeof TXT);
        char *nb = realloc(b->buf, k + 1);
        if (!nb) return ENOMEM;
        b->buf = nb;
        memcpy(b->buf, TXT, k);
        b->len = k;
    }
    size_t off = (size_t)o->offset < b->len ? (size_t)o->offset : b->len;
    size_t k = b->len - off < nbytes ? b->len - off : nbytes;
    o->offset += (off_t)k;
    _IO_SET_READ_NBYTES(ctp, (long)k);
    return _RESMGR_PTR(ctp, b->buf + off, k);
}

static int io_write(resmgr_context_t *ctp, io_write_t *msg, iofunc_ocb_t *o)
{
    (void)ctp, (void)msg, (void)o;
    return EROFS; /* read-only: no operator path into the core */
}

static void waiters_service(void)
{
    for (int i = 0; i < MAXW; i++) {
        if (!W[i].ocb) continue;
        size_t n = W[i].nbytes < sizeof TXT ? W[i].nbytes : sizeof TXT;
        size_t k = events_take(W[i].ocb, TXT, n);
        if (!k) continue;
        MsgReply(W[i].rcvid, (long)k, TXT, k);
        W[i].ocb = NULL;
    }
}

static void waiters_drop(int rcvid, bocb_t *b, int err)
{
    for (int i = 0; i < MAXW; i++)
        if (W[i].ocb && (W[i].rcvid == rcvid || (b && W[i].ocb == b))) {
            MsgError(W[i].rcvid, err);
            W[i].ocb = NULL;
        }
}

static int io_unblock(resmgr_context_t *ctp, io_pulse_t *msg, iofunc_ocb_t *o)
{
    (void)o;
    waiters_drop(ctp->rcvid, NULL, EINTR);
    waiters_drop(msg->value.sival_int, NULL, EINTR);
    return _RESMGR_NOREPLY;
}

static int io_close_ocb(resmgr_context_t *ctp, void *reserved, iofunc_ocb_t *o)
{
    waiters_drop(-1, (bocb_t *)o, EBADF);
    return iofunc_close_ocb_default(ctp, reserved, o);
}

static void *rm_thread(void *arg)
{
    dispatch_context_t *ctp = arg;
    struct timespec to = {0, 100000000};
    dispatch_timeout(DPP, &to);
    for (;;) {
        dispatch_context_t *r = dispatch_block(ctp);
        if (r) {
            ctp = r;
            dispatch_handler(ctp);
        }
        waiters_service();
    }
    return NULL;
}

int brm_start(int prio)
{
    pthread_mutexattr_t ma;
    resmgr_attr_t ra;
    int chid;
    pthread_mutexattr_init(&ma);
    pthread_mutexattr_setprotocol(&ma, PTHREAD_PRIO_INHERIT);
    if (pthread_mutex_init(&MX, &ma) != 0) return EINVAL;
    chid = ChannelCreate(_NTO_CHF_FIXED_PRIORITY | _NTO_CHF_UNBLOCK | _NTO_CHF_DISCONNECT);
    if (chid == -1) return errno;
    DPP = dispatch_create_channel(chid, 0);
    if (!DPP) return errno ? errno : EINVAL;
    memset(&ra, 0, sizeof ra);
    ra.nparts_max = 1;
    ra.msg_max_size = 2048;
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &CF, _RESMGR_IO_NFUNCS, &IOF);
    IOF.read = io_read;
    IOF.write = io_write;
    IOF.unblock = io_unblock;
    IOF.close_ocb = io_close_ocb;
    memset(&OCBF, 0, sizeof OCBF);
    OCBF.nfuncs = _IOFUNC_NFUNCS;
    OCBF.ocb_calloc = ocb_calloc;
    OCBF.ocb_free = ocb_free;
    memset(&MOUNT, 0, sizeof MOUNT);
    MOUNT.funcs = &OCBF;
    struct {
        iofunc_attr_t *a;
        const char *p;
    } P[] = {{&A_STATUS, "/dev/ballast/status"}, {&A_JOURNAL, "/dev/ballast/journal"}, {&A_EVENTS, "/dev/ballast/events"}};
    for (unsigned i = 0; i < 3; i++) {
        iofunc_attr_init(P[i].a, S_IFREG | 0444, NULL, NULL);
        P[i].a->mount = &MOUNT;
        if (resmgr_attach(DPP, &ra, P[i].p, _FTYPE_ANY, 0, &CF, &IOF, P[i].a) == -1) return errno;
    }
    dispatch_context_t *ctp = dispatch_context_alloc(DPP);
    if (!ctp) return ENOMEM;
    pthread_attr_t pa;
    struct sched_param sp = {0};
    pthread_t t;
    pthread_attr_init(&pa);
    pthread_attr_setinheritsched(&pa, PTHREAD_EXPLICIT_SCHED);
    pthread_attr_setschedpolicy(&pa, SCHED_OTHER);
    sp.sched_priority = prio;
    pthread_attr_setschedparam(&pa, &sp);
    pthread_attr_setdetachstate(&pa, PTHREAD_CREATE_DETACHED);
    STARTED = 1;
    int rc = pthread_create(&t, &pa, rm_thread, ctp);
    if (rc) STARTED = 0;
    return rc;
}
