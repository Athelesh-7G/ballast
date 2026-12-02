/* wlat_probe: write() latency of a periodic writer while another thread fsyncs (A7 Part 2, plan §7.2).
 *
 *   wlat_probe --cond W-idle|W-fsync|W-fsync-dirty|W-shm --dur-s S --out PREFIX
 *              [--data-dir D] [--shm-dir D] [--b-period-us N] [--a-period-ms N]
 *              [--ctl-cpu C] [--ab-cpu C] [--dirty-cpu C] [--a-prio P] [--b-prio P] [--dirty-prio P]
 *              [--hs-timeout-s N]
 * Defaults: data-dir /data/var/ballast_probe, shm-dir /dev/shmem, B period 2000 us, A period 100 ms,
 * controller and A/B on CPU 2, dirtier on CPU 3, A FIFO 65, B FIFO 70, dirtier FIFO 10, handshake
 * timeout 30 s. Must run as root (FIFO 70 needs PROCMGR_AID_PRIORITY; A6 P1).
 *
 * Threads (one process):
 *   A (W-fsync, W-fsync-dirty, W-shm): every A period, write() one 256 B record to D/wlat_a.dat, then
 *     fsync() it; records t_wstart, t_fstart (= after the write), t_fend for every fsync.
 *   B (all conditions): absolute releases every B period (clock_nanosleep TIMER_ABSTIME); per period
 *     exactly one 256 B append write() to D/wlat_b.dat (or SHM/wlat_b.dat for W-shm); records release,
 *     t_before, t_after. Release lateness = t_before - release (kept separate from the write duration).
 *   dirtier (W-fsync-dirty): every 10 ms write() 4 KiB to D/wlat_dirty.dat, never fsync.
 *   Hot path: only clock_nanosleep, clock_gettime, write, fsync, and stores into pre-touched arrays.
 *
 * Placement and privilege (logged, never assumed): the main thread sets its own runmask AND inherit
 * mask to the controller CPU (ThreadCtl _NTO_TCTL_RUNMASK_GET_AND_SET_INHERIT) before creating any
 * worker. Each worker at start: (1) reads its initial runmask/inherit mask twice with the get-only form
 * (both masks 0), (2) sets its own runmask to its intended CPU (_NTO_TCTL_RUNMASK_GET_AND_SET),
 * (3) SchedSet(0, 0, SCHED_FIFO, prio), (4) reads masks twice and SchedGet. After its loop it reads
 * them again (final). Every return code and errno is logged. Any failure or mismatch marks the trial
 * INVALID in the meta output (the host analysis enforces it).
 *
 * Controller (A7 amendment A2): workers run until an absolute end time fixed before they start. At the
 * end of its loop each worker takes its final readback, records its end timestamp and decrements an
 * atomic counter; the worker that brings it to zero posts ONE completion semaphore. The controller is
 * blocked in sem_wait on it from the moment it releases the workers (start semaphore) until that post;
 * it loops on EINTR counting every spurious wake and records its own wake timestamp. The trial is
 * INVALID if the controller's wake time is earlier than the latest worker end time or if any spurious
 * wake was counted. Workers then block on an exit semaphore so the host can snapshot them.
 *
 * Host handshake (outside the measurement window): PREFIX.ready is created when every worker has
 * finished its setup and blocks; the host takes its pidin snapshot and creates PREFIX.go; the
 * controller then fixes T0 = now + 200 ms and T_end = T0 + dur, and posts the start semaphore.
 * After the loops PREFIX.done is created; the host snapshots and creates PREFIX.release; the
 * controller posts the exit semaphores, joins, and writes PREFIX.meta.txt, PREFIX.a.csv, PREFIX.b.csv.
 * Exit 0 when the run completed (validity is in the meta), 2 bad usage, 3 setup error.
 */
#define _POSIX_C_SOURCE 200809L
#define _QNX_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <semaphore.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/neutrino.h>
#include <sys/syspage.h>
#include <time.h>
#include <unistd.h>

typedef long long i64;

static i64 now_ns(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (i64)t.tv_sec * 1000000000LL + t.tv_nsec;
}

static void sleep_until(i64 t)
{
    struct timespec ts = {(time_t)(t / 1000000000LL), (long)(t % 1000000000LL)};
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) == EINTR) {
    }
}

struct masks { int rc, err; unsigned run, inh; };

static struct masks get_masks(void) /* get-only: both masks 0 are "left unaltered" (threadctl.html) */
{
    unsigned buf[1 + 2 * 4];
    struct masks m = {-1, E2BIG, 0, 0};
    int rs = RMSK_SIZE(_syspage_ptr->num_cpu);
    if (rs > 4) return m;
    memset(buf, 0, sizeof buf);
    buf[0] = (unsigned)rs;
    m.rc = ThreadCtl(_NTO_TCTL_RUNMASK_GET_AND_SET_INHERIT, buf);
    m.err = m.rc == -1 ? errno : 0;
    m.run = buf[1];
    m.inh = buf[1 + rs];
    return m;
}

struct topo {                       /* everything a thread logs about its own placement/privilege */
    char name[12];
    int tid, want_cpu, want_prio;
    struct masks init1, init2;      /* initial (inherited) masks, read twice */
    int set_rc, set_err; unsigned set_prev;
    int ss_rc, ss_err;              /* SchedSet */
    struct masks est1, est2;        /* after establishing, read twice */
    int pol_est, prio_est;          /* SchedGet after establishing */
    struct masks fin1, fin2;        /* after the loop, read twice */
    int pol_fin, prio_fin;
    i64 loop_start, loop_end, end_ts;
    long iters;
};

static void establish(struct topo *t, int set_runmask)
{
    t->tid = (int)pthread_self();
    t->init1 = get_masks();
    t->init2 = get_masks();
    if (set_runmask) {
        unsigned m = 1u << t->want_cpu;
        t->set_rc = ThreadCtl(_NTO_TCTL_RUNMASK_GET_AND_SET, &m);
        t->set_err = t->set_rc == -1 ? errno : 0;
        t->set_prev = m;
    }
    if (t->want_prio > 0) {
        struct sched_param sp;
        memset(&sp, 0, sizeof sp);
        sp.sched_priority = t->want_prio;
        t->ss_rc = SchedSet(0, 0, SCHED_FIFO, &sp);
        t->ss_err = t->ss_rc == -1 ? errno : 0;
    }
    t->est1 = get_masks();
    t->est2 = get_masks();
    struct sched_param g;
    t->pol_est = SchedGet(0, 0, &g);
    t->prio_est = t->pol_est == -1 ? -1 : g.sched_priority;
}

static void final_readback(struct topo *t)
{
    t->fin1 = get_masks();
    t->fin2 = get_masks();
    struct sched_param g;
    t->pol_fin = SchedGet(0, 0, &g);
    t->prio_fin = t->pol_fin == -1 ? -1 : g.sched_priority;
}

/* shared state */
static sem_t s_start, s_done, s_exit;
static atomic_int g_running;
static i64 g_t0, g_tend;
static int g_nworkers;

static void worker_done(struct topo *t)
{
    final_readback(t);
    t->end_ts = now_ns();
    if (atomic_fetch_sub(&g_running, 1) == 1) sem_post(&s_done); /* the last one wakes the controller */
    while (sem_wait(&s_exit) == -1 && errno == EINTR) {
    }
}

static void worker_ready(void)
{
    while (sem_wait(&s_start) == -1 && errno == EINTR) {
    }
}

/* ---- B ---- */
struct bctx { struct topo t; int fd; i64 period; size_t cap, n; i64 *rel, *bef, *aft; };
static void *thread_b(void *arg)
{
    struct bctx *c = arg;
    establish(&c->t, 1);
    static char rec[256];
    memset(rec, 'b', sizeof rec);
    worker_ready();
    sleep_until(g_t0);
    c->t.loop_start = now_ns();
    size_t n = 0;
    for (i64 rel = g_t0; rel < g_tend && n < c->cap; rel += c->period) {
        sleep_until(rel);
        i64 b = now_ns();
        ssize_t w = write(c->fd, rec, sizeof rec);
        i64 a = now_ns();
        c->rel[n] = rel;
        c->bef[n] = b;
        c->aft[n] = (w == (ssize_t)sizeof rec) ? a : -a; /* negative marks a short/failed write */
        n++;
    }
    c->t.loop_end = now_ns();
    c->n = n;
    c->t.iters = (long)n;
    worker_done(&c->t);
    return NULL;
}

/* ---- A ---- */
struct actx { struct topo t; int fd; i64 period; size_t cap, n; i64 *ws, *fs, *fe; int fsync_err; };
static void *thread_a(void *arg)
{
    struct actx *c = arg;
    establish(&c->t, 1);
    static char rec[256];
    memset(rec, 'a', sizeof rec);
    worker_ready();
    sleep_until(g_t0);
    c->t.loop_start = now_ns();
    size_t n = 0;
    for (i64 rel = g_t0; rel < g_tend && n < c->cap; rel += c->period) {
        sleep_until(rel);
        i64 w0 = now_ns();
        ssize_t w = write(c->fd, rec, sizeof rec);
        i64 f0 = now_ns();
        int r = fsync(c->fd);
        i64 f1 = now_ns();
        if (w != (ssize_t)sizeof rec || r != 0) c->fsync_err++;
        c->ws[n] = w0;
        c->fs[n] = f0;
        c->fe[n] = f1;
        n++;
    }
    c->t.loop_end = now_ns();
    c->n = n;
    c->t.iters = (long)n;
    worker_done(&c->t);
    return NULL;
}

/* ---- dirtier ---- */
struct dctx { struct topo t; int fd; long writes, errs; };
static void *thread_d(void *arg)
{
    struct dctx *c = arg;
    establish(&c->t, 1);
    static char buf[4096];
    memset(buf, 'd', sizeof buf);
    worker_ready();
    sleep_until(g_t0);
    c->t.loop_start = now_ns();
    for (i64 rel = g_t0; rel < g_tend; rel += 10000000LL) {
        sleep_until(rel);
        if (write(c->fd, buf, sizeof buf) != (ssize_t)sizeof buf) c->errs++;
        c->writes++;
    }
    c->t.loop_end = now_ns();
    c->t.iters = c->writes;
    worker_done(&c->t);
    return NULL;
}

static void pm(FILE *f, const char *k, struct masks m)
{
    fprintf(f, " %s_rc=%d %s_errno=%d %s_run=0x%x %s_inh=0x%x", k, m.rc, k, m.err, k, m.run, k, m.inh);
}

static void dump_topo(FILE *f, const struct topo *t, int ran)
{
    if (!ran) {
        fprintf(f, "thread name=%s ran=0 NOT_RUN\n", t->name);
        return;
    }
    fprintf(f, "thread name=%s ran=1 tid=%d want_cpu=%d want_mask=0x%x want_prio=%d", t->name, t->tid, t->want_cpu, 1u << t->want_cpu, t->want_prio);
    pm(f, "init1", t->init1);
    pm(f, "init2", t->init2);
    fprintf(f, " setrm_rc=%d setrm_errno=%d setrm_prev=0x%x schedset_rc=%d schedset_errno=%d", t->set_rc, t->set_err, t->set_prev, t->ss_rc, t->ss_err);
    pm(f, "est1", t->est1);
    pm(f, "est2", t->est2);
    fprintf(f, " est_policy=%d est_prio=%d", t->pol_est, t->prio_est);
    pm(f, "fin1", t->fin1);
    pm(f, "fin2", t->fin2);
    fprintf(f, " fin_policy=%d fin_prio=%d loop_start=%lld loop_end=%lld end_ts=%lld iters=%ld\n", t->pol_fin, t->prio_fin, t->loop_start,
            t->loop_end, t->end_ts, t->iters);
}

static int wait_file(const char *p, int timeout_s)
{
    for (int i = 0; i < timeout_s * 50; i++) {
        if (access(p, F_OK) == 0) return 0;
        struct timespec ts = {0, 20000000L};
        nanosleep(&ts, NULL);
    }
    return -1;
}

static int touch(const char *p)
{
    int fd = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return -1;
    close(fd);
    return 0;
}

int main(int argc, char **argv)
{
    const char *cond = NULL, *out = NULL, *ddir = "/data/var/ballast_probe", *sdir = "/dev/shmem";
    long dur = 0, bper_us = 2000, aper_ms = 100;
    int ctl_cpu = 2, ab_cpu = 2, d_cpu = 3, a_prio = 65, b_prio = 70, d_prio = 10, hs = 30;
    for (int i = 1; i + 1 < argc; i += 2) {
        const char *k = argv[i], *v = argv[i + 1];
        if (!strcmp(k, "--cond")) cond = v;
        else if (!strcmp(k, "--dur-s")) dur = atol(v);
        else if (!strcmp(k, "--out")) out = v;
        else if (!strcmp(k, "--data-dir")) ddir = v;
        else if (!strcmp(k, "--shm-dir")) sdir = v;
        else if (!strcmp(k, "--b-period-us")) bper_us = atol(v);
        else if (!strcmp(k, "--a-period-ms")) aper_ms = atol(v);
        else if (!strcmp(k, "--ctl-cpu")) ctl_cpu = atoi(v);
        else if (!strcmp(k, "--ab-cpu")) ab_cpu = atoi(v);
        else if (!strcmp(k, "--dirty-cpu")) d_cpu = atoi(v);
        else if (!strcmp(k, "--a-prio")) a_prio = atoi(v);
        else if (!strcmp(k, "--b-prio")) b_prio = atoi(v);
        else if (!strcmp(k, "--dirty-prio")) d_prio = atoi(v);
        else if (!strcmp(k, "--hs-timeout-s")) hs = atoi(v);
        else goto usage;
    }
    if (argc % 2 == 0 || !cond || !out || dur < 1 || dur > 600 || bper_us < 100 || aper_ms < 1) goto usage;
    int use_a = strcmp(cond, "W-idle") != 0, use_d = strcmp(cond, "W-fsync-dirty") == 0, b_shm = strcmp(cond, "W-shm") == 0;
    if (strcmp(cond, "W-idle") && strcmp(cond, "W-fsync") && strcmp(cond, "W-fsync-dirty") && strcmp(cond, "W-shm")) goto usage;
    int ncpu = (int)_syspage_ptr->num_cpu;
    if (ctl_cpu < 0 || ctl_cpu >= ncpu || ab_cpu < 0 || ab_cpu >= ncpu || d_cpu < 0 || d_cpu >= ncpu) goto usage;

    char p[512];
    /* controller placement: runmask AND inherit mask to the controller CPU, before any worker exists */
    struct topo ctl;
    memset(&ctl, 0, sizeof ctl);
    strcpy(ctl.name, "controller");
    ctl.want_cpu = ctl_cpu;
    ctl.tid = (int)pthread_self();
    ctl.init1 = get_masks();
    ctl.init2 = get_masks();
    {
        unsigned buf[1 + 2 * 4];
        int rs = RMSK_SIZE(ncpu);
        memset(buf, 0, sizeof buf);
        buf[0] = (unsigned)rs;
        buf[1] = 1u << ctl_cpu;
        buf[1 + rs] = 1u << ctl_cpu;
        ctl.set_rc = ThreadCtl(_NTO_TCTL_RUNMASK_GET_AND_SET_INHERIT, buf);
        ctl.set_err = ctl.set_rc == -1 ? errno : 0;
        ctl.set_prev = buf[1];
    }
    ctl.est1 = get_masks();
    ctl.est2 = get_masks();
    {
        struct sched_param g;
        ctl.pol_est = SchedGet(0, 0, &g);
        ctl.prio_est = ctl.pol_est == -1 ? -1 : g.sched_priority;
    }

    /* files and buffers (all before the measurement window) */
    snprintf(p, sizeof p, "%s/wlat_b.dat", b_shm ? sdir : ddir);
    int bfd = open(p, O_WRONLY | O_CREAT | O_TRUNC | O_APPEND, 0644);
    snprintf(p, sizeof p, "%s/wlat_a.dat", ddir);
    int afd = use_a ? open(p, O_WRONLY | O_CREAT | O_TRUNC, 0644) : -2;
    snprintf(p, sizeof p, "%s/wlat_dirty.dat", ddir);
    int dfd = use_d ? open(p, O_WRONLY | O_CREAT | O_TRUNC, 0644) : -2;
    if (bfd < 0 || afd == -1 || dfd == -1) { fprintf(stderr, "wlat_probe: open: %s\n", strerror(errno)); return 3; }

    static struct bctx B;
    static struct actx A;
    static struct dctx DD;
    memset(&B, 0, sizeof B);
    memset(&A, 0, sizeof A);
    memset(&DD, 0, sizeof DD);
    strcpy(B.t.name, "B");
    B.t.want_cpu = ab_cpu;
    B.t.want_prio = b_prio;
    B.fd = bfd;
    B.period = bper_us * 1000LL;
    B.cap = (size_t)(dur * 1000000LL / bper_us) + 16;
    B.rel = calloc(B.cap, sizeof(i64));
    B.bef = calloc(B.cap, sizeof(i64));
    B.aft = calloc(B.cap, sizeof(i64));
    strcpy(A.t.name, "A");
    A.t.want_cpu = ab_cpu;
    A.t.want_prio = a_prio;
    A.fd = afd;
    A.period = aper_ms * 1000000LL;
    A.cap = (size_t)(dur * 1000LL / aper_ms) + 16;
    A.ws = calloc(A.cap, sizeof(i64));
    A.fs = calloc(A.cap, sizeof(i64));
    A.fe = calloc(A.cap, sizeof(i64));
    strcpy(DD.t.name, "dirtier");
    DD.t.want_cpu = d_cpu;
    DD.t.want_prio = d_prio;
    DD.fd = dfd;
    if (!B.rel || !B.bef || !B.aft || !A.ws || !A.fs || !A.fe) return 3;
    for (size_t i = 0; i < B.cap; i++) B.rel[i] = B.bef[i] = B.aft[i] = 0; /* pre-touch */
    for (size_t i = 0; i < A.cap; i++) A.ws[i] = A.fs[i] = A.fe[i] = 0;

    sem_init(&s_start, 0, 0);
    sem_init(&s_done, 0, 0);
    sem_init(&s_exit, 0, 0);
    g_nworkers = 1 + use_a + use_d;
    atomic_store(&g_running, g_nworkers);
    pthread_t tb, ta, td;
    int crb = pthread_create(&tb, NULL, thread_b, &B), cra = 0, crd = 0;
    if (use_a) cra = pthread_create(&ta, NULL, thread_a, &A);
    if (use_d) crd = pthread_create(&td, NULL, thread_d, &DD);
    if (crb || cra || crd) { fprintf(stderr, "wlat_probe: pthread_create %d %d %d\n", crb, cra, crd); return 3; }

    /* give the workers time to finish their setup (they block on s_start), then hand over to the host */
    struct timespec half = {0, 500000000L};
    nanosleep(&half, NULL);
    snprintf(p, sizeof p, "%s.ready", out);
    touch(p);
    snprintf(p, sizeof p, "%s.go", out);
    int go_rc = wait_file(p, hs);

    g_t0 = now_ns() + 200000000LL;
    g_tend = g_t0 + dur * 1000000000LL;
    for (int i = 0; i < g_nworkers; i++) sem_post(&s_start);
    /* controller: blocked until the LAST worker posts; nothing else runs here */
    long spurious = 0;
    int sw;
    while ((sw = sem_wait(&s_done)) == -1 && errno == EINTR) spurious++;
    int sw_err = sw == -1 ? errno : 0;
    i64 ctl_wake = now_ns();

    snprintf(p, sizeof p, "%s.done", out);
    touch(p);
    snprintf(p, sizeof p, "%s.release", out);
    int rel_rc = wait_file(p, hs);
    for (int i = 0; i < g_nworkers; i++) sem_post(&s_exit);
    pthread_join(tb, NULL);
    if (use_a) pthread_join(ta, NULL);
    if (use_d) pthread_join(td, NULL);
    close(bfd);
    if (use_a) close(afd);
    if (use_d) close(dfd);

    /* dump (after the run) */
    snprintf(p, sizeof p, "%s.meta.txt", out);
    FILE *mf = fopen(p, "w");
    if (!mf) return 3;
    fprintf(mf, "cond=%s dur_s=%ld b_period_us=%ld a_period_ms=%ld uid=%d gid=%d euid=%d pid=%d num_cpu=%d b_file=%s/wlat_b.dat\n", cond, dur, bper_us,
            aper_ms, (int)getuid(), (int)getgid(), (int)geteuid(), (int)getpid(), ncpu, b_shm ? sdir : ddir);
    fprintf(mf, "t0=%lld tend=%lld go_rc=%d release_rc=%d\n", g_t0, g_tend, go_rc, rel_rc);
    fprintf(mf, "controller tid=%d want_cpu=%d want_mask=0x%x", ctl.tid, ctl_cpu, 1u << ctl_cpu);
    pm(mf, "init1", ctl.init1);
    pm(mf, "init2", ctl.init2);
    fprintf(mf, " set_rc=%d set_errno=%d set_prev=0x%x", ctl.set_rc, ctl.set_err, ctl.set_prev);
    pm(mf, "est1", ctl.est1);
    pm(mf, "est2", ctl.est2);
    fprintf(mf, " est_policy=%d est_prio=%d sync=last-worker-posts-one-semaphore sem_wait_rc=%d sem_wait_errno=%d spurious_wakes=%ld wake_ts=%lld\n",
            ctl.pol_est, ctl.prio_est, sw, sw_err, spurious, ctl_wake);
    dump_topo(mf, &B.t, 1);
    dump_topo(mf, &A.t, use_a);
    dump_topo(mf, &DD.t, use_d);
    fprintf(mf, "counts b_writes=%zu a_fsyncs=%zu a_errors=%d dirty_writes=%ld dirty_errors=%ld\n", B.n, A.n, A.fsync_err, DD.writes, DD.errs);
    fclose(mf);
    snprintf(p, sizeof p, "%s.b.csv", out);
    FILE *bf = fopen(p, "w");
    if (!bf) return 3;
    fprintf(bf, "seq,release_ns,before_ns,after_ns\n");
    for (size_t i = 0; i < B.n; i++) fprintf(bf, "%zu,%lld,%lld,%lld\n", i, B.rel[i], B.bef[i], B.aft[i]);
    fclose(bf);
    snprintf(p, sizeof p, "%s.a.csv", out);
    FILE *af = fopen(p, "w");
    if (!af) return 3;
    fprintf(af, "seq,write_start_ns,fsync_start_ns,fsync_end_ns\n");
    for (size_t i = 0; i < A.n; i++) fprintf(af, "%zu,%lld,%lld,%lld\n", i, A.ws[i], A.fs[i], A.fe[i]);
    fclose(af);
    printf("wlat_probe done cond=%s b_writes=%zu a_fsyncs=%zu spurious_wakes=%ld go_rc=%d release_rc=%d\n", cond, B.n, A.n, spurious, go_rc, rel_rc);
    return 0;
usage:
    fprintf(stderr, "usage: wlat_probe --cond W-idle|W-fsync|W-fsync-dirty|W-shm --dur-s S --out PREFIX [options; see source header]\n");
    return 2;
}
