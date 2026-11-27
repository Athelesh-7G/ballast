/* sched_ctr: container-side scheduling and placement probe (A7 P/D/A/O matrix, plan §5.2).
 *
 *   sched_ctr (--set-runmask CPU | --no-set-runmask) --prio-tests P1,P2 --threads T1,T2,T3
 *   (when an option is absent, the environment: SCHED_CTR_RUNMASK=none|<cpu>,
 *    SCHED_CTR_PRIO_TESTS=63,70, SCHED_CTR_THREADS=50,55,60)
 *
 * Every parameter comes from the container configuration (args or envs); there are no defaults.
 * In this order it logs return codes, errno and read-backs for:
 *   (1) uid/gid/pid/ppid;
 *   (2),(3) SchedSet(0, 0, SCHED_FIFO, P) for each --prio-tests value (main thread), read back
 *       with SchedGet(0, 0);
 *   (4) runmask: --no-set-runmask makes NO call that can change a mask; it only reads.
 *       --set-runmask CPU calls ThreadCtl(_NTO_TCTL_RUNMASK_GET_AND_SET, &(1<<CPU)) on the main
 *       thread (runmask only; the inherit mask is left as it was), then reads back;
 *   (5) creates one thread per --threads value with PTHREAD_EXPLICIT_SCHED SCHED_FIFO at that
 *       priority (logs each pthread_create result); each thread logs its tid, SchedGet and its
 *       own runmask/inherit-mask read-back, then sleeps;
 *   (6) sleeps forever, so a native root probe can inspect it.
 * Read method (self only): ThreadCtl(_NTO_TCTL_RUNMASK_GET_AND_SET_INHERIT) with both masks 0,
 * documented as "If you pass zero (0) for the masks, they are left unaltered" (threadctl.html).
 * Each read is done twice and both values are logged ("rb1", "rb2"); a difference is logged as
 * SELF-READ-CHANGED. If the read call fails, it logs "runmask not self-reported" with errno.
 * Lines start with "sched_ctr " and are key=value, for parsing from container logs.
 */
#define _POSIX_C_SOURCE 200809L
#define _QNX_SOURCE

#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/neutrino.h>
#include <sys/syspage.h>
#include <unistd.h>

#define MAXT 8

static const char *pol(int p) { return p == SCHED_FIFO ? "FIFO" : p == SCHED_RR ? "RR" : p == SCHED_OTHER ? "OTHER" : "?"; }

struct masks { int rc, err; unsigned run, inh; };

/* Read the calling thread's runmask and inherit mask without changing them (both 0 = get only). */
static struct masks read_masks(void)
{
    unsigned buf[1 + 2 * 4];
    int rsize = RMSK_SIZE(_syspage_ptr->num_cpu);
    struct masks m = {0, 0, 0, 0};
    if (rsize > 4) { m.rc = -1; m.err = E2BIG; return m; }
    memset(buf, 0, sizeof buf);
    buf[0] = (unsigned)rsize;
    m.rc = ThreadCtl(_NTO_TCTL_RUNMASK_GET_AND_SET_INHERIT, buf);
    m.err = m.rc == -1 ? errno : 0;
    m.run = buf[1];
    m.inh = buf[1 + rsize];
    return m;
}

static void log_masks(const char *who, int tid)
{
    struct masks a = read_masks(), b = read_masks();
    if (a.rc == -1 || b.rc == -1) {
        printf("sched_ctr step=runmask_read who=%s tid=%d rc=%d errno=%d(%s) runmask not self-reported\n", who, tid, a.rc == -1 ? a.rc : b.rc,
               a.rc == -1 ? a.err : b.err, strerror(a.rc == -1 ? a.err : b.err));
    } else {
        printf("sched_ctr step=runmask_read who=%s tid=%d rc=0 rb1_runmask=0x%x rb1_inherit=0x%x rb2_runmask=0x%x rb2_inherit=0x%x%s\n", who, tid,
               a.run, a.inh, b.run, b.inh, (a.run != b.run || a.inh != b.inh) ? " SELF-READ-CHANGED" : "");
    }
    fflush(stdout);
}

static void log_sched(const char *who, int tid)
{
    struct sched_param sp;
    int p = SchedGet(0, 0, &sp);
    int e = errno;
    printf("sched_ctr step=schedget who=%s tid=%d rc=%d policy=%s priority=%d%s%s\n", who, tid, p == -1 ? -1 : 0, p == -1 ? "-" : pol(p),
           p == -1 ? -1 : sp.sched_priority, p == -1 ? " errno=" : "", p == -1 ? strerror(e) : "");
    fflush(stdout);
}

static void *worker(void *arg)
{
    int want = (int)(long)arg;
    int tid = (int)pthread_self();
    printf("sched_ctr step=thread_start tid=%d requested_fifo=%d\n", tid, want);
    log_sched("thread", tid);
    log_masks("thread", tid);
    for (;;) pause();
    return NULL;
}

/* parse "a,b,c" into ints in [1,255]; returns count or -1 */
static int parse_list(const char *s, int *out, int max)
{
    if (!s || !*s) return -1;
    int n = 0;
    const char *p = s;
    while (*p) {
        char *end;
        long v = strtol(p, &end, 10);
        if (end == p || v < 1 || v > 255 || n >= max) return -1;
        out[n++] = (int)v;
        if (*end == ',') p = end + 1;
        else if (*end == '\0') p = end;
        else return -1;
    }
    return n;
}

int main(int argc, char **argv)
{
    int mode_set = -1, cpu = -1;
    const char *prio_s = NULL, *thr_s = NULL;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--no-set-runmask") == 0) mode_set = 0;
        else if (strcmp(argv[i], "--set-runmask") == 0 && i + 1 < argc) { mode_set = 1; cpu = atoi(argv[++i]); }
        else if (strcmp(argv[i], "--prio-tests") == 0 && i + 1 < argc) prio_s = argv[++i];
        else if (strcmp(argv[i], "--threads") == 0 && i + 1 < argc) thr_s = argv[++i];
        else goto usage;
    }
    const char *e;
    if (mode_set < 0 && (e = getenv("SCHED_CTR_RUNMASK")) != NULL) {
        if (strcmp(e, "none") == 0) mode_set = 0;
        else { mode_set = 1; cpu = atoi(e); }
    }
    if (!prio_s) prio_s = getenv("SCHED_CTR_PRIO_TESTS");
    if (!thr_s) thr_s = getenv("SCHED_CTR_THREADS");
    int prios[MAXT], thr[MAXT];
    int np = parse_list(prio_s, prios, MAXT), nt = parse_list(thr_s, thr, MAXT);
    if (mode_set < 0 || np < 1 || nt < 1 || (mode_set == 1 && (cpu < 0 || cpu >= (int)_syspage_ptr->num_cpu))) goto usage;

    /* (1) identity */
    printf("sched_ctr step=identity pid=%d ppid=%d uid=%d euid=%d gid=%d egid=%d num_cpu=%d mode=%s cpu=%d\n", (int)getpid(), (int)getppid(),
           (int)getuid(), (int)geteuid(), (int)getgid(), (int)getegid(), (int)_syspage_ptr->num_cpu, mode_set ? "set-runmask" : "no-set-runmask", cpu);
    log_sched("main_initial", 1);
    log_masks("main_initial", 1);

    /* (2),(3) priority attempts on the main thread */
    for (int i = 0; i < np; i++) {
        struct sched_param sp;
        memset(&sp, 0, sizeof sp);
        sp.sched_priority = prios[i];
        int rc = SchedSet(0, 0, SCHED_FIFO, &sp);
        int er = errno;
        printf("sched_ctr step=schedset who=main fifo=%d rc=%d errno=%d(%s)\n", prios[i], rc, rc == -1 ? er : 0, rc == -1 ? strerror(er) : "EOK");
        log_sched("main_after_schedset", 1);
    }

    /* (4) runmask handling */
    if (mode_set) {
        unsigned m = 1u << cpu;
        int rc = ThreadCtl(_NTO_TCTL_RUNMASK_GET_AND_SET, &m);
        int er = errno;
        printf("sched_ctr step=set_runmask who=main requested=0x%x rc=%d errno=%d(%s) previous_runmask=0x%x\n", 1u << cpu, rc, rc == -1 ? er : 0,
               rc == -1 ? strerror(er) : "EOK", rc == -1 ? 0 : m);
    } else {
        printf("sched_ctr step=set_runmask who=main skipped (no-set-runmask: no mask-changing call made)\n");
    }
    log_masks("main_after_runmask_step", 1);

    /* (5) threads */
    for (int i = 0; i < nt; i++) {
        pthread_attr_t at;
        pthread_attr_init(&at);
        pthread_attr_setinheritsched(&at, PTHREAD_EXPLICIT_SCHED);
        pthread_attr_setschedpolicy(&at, SCHED_FIFO);
        struct sched_param sp;
        memset(&sp, 0, sizeof sp);
        sp.sched_priority = thr[i];
        pthread_attr_setschedparam(&at, &sp);
        pthread_t t;
        int rc = pthread_create(&t, &at, worker, (void *)(long)thr[i]);
        printf("sched_ctr step=pthread_create fifo=%d rc=%d(%s) tid=%d\n", thr[i], rc, rc ? strerror(rc) : "EOK", rc ? -1 : (int)t);
        fflush(stdout);
        pthread_attr_destroy(&at);
    }
    struct timespec ts = {0, 300000000L};
    nanosleep(&ts, NULL);
    printf("sched_ctr step=ready sleeping\n");
    fflush(stdout);
    /* (6) */
    for (;;) pause();

usage:
    fprintf(stderr, "usage: sched_ctr (--set-runmask CPU | --no-set-runmask) --prio-tests P1,P2 --threads T1,T2,T3\n"
                    "       (or env SCHED_CTR_RUNMASK=none|<cpu>, SCHED_CTR_PRIO_TESTS, SCHED_CTR_THREADS)\n");
    return 2;
}
