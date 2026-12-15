/* contain.c: contain a runaway process by lowering every one of its threads with SchedSet().
 *   contain PID [PRIO] [--drop]       (PRIO default 1; run as root)
 * 1. procmgr_ability(): keep PROCMGR_AID_SCHEDULE (the ability that lets a process change the
 *    scheduling of a process with a different user ID) and LOCK it, so nothing can take it
 *    away later. --drop instead DENIES it for root and non-root, to show what then fails.
 * 2. Open /proc/PID/as and walk the threads with devctl(DCMD_PROC_TIDSTATUS).
 * 3. SchedSet(pid, tid, SCHED_NOCHANGE, prio) on each thread; read it back with SchedGet().
 * Exit status: 0 all threads lowered, 1 something failed (the error is printed), 2 usage. */
#define _QNX_SOURCE
#include <devctl.h>
#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/neutrino.h>
#include <sys/procfs.h>
#include <sys/procmgr.h>
#include <unistd.h>

static const char *pol(int p)
{
    return p == SCHED_FIFO ? "FIFO" : p == SCHED_RR ? "RR" : p == SCHED_OTHER ? "OTHER" : "?";
}

int main(int argc, char **argv)
{
    int drop = argc > 1 && strcmp(argv[argc - 1], "--drop") == 0;
    int nargs = argc - drop;
    if (nargs < 2 || nargs > 3) {
        fprintf(stderr, "usage: contain PID [PRIO] [--drop]\n");
        return 2;
    }
    pid_t pid = (pid_t)atoi(argv[1]);
    int prio = nargs == 3 ? atoi(argv[2]) : 1;
    if (pid < 2 || prio < 1 || prio > 63) {
        fprintf(stderr, "contain: bad PID or PRIO (1..63)\n");
        return 2;
    }

    /* Step 1: abilities. One call, checked. */
    unsigned keep = PROCMGR_ADN_ROOT | PROCMGR_AOP_ALLOW | PROCMGR_AOP_LOCK;
    unsigned deny = PROCMGR_ADN_ROOT | PROCMGR_ADN_NONROOT | PROCMGR_AOP_DENY | PROCMGR_AOP_LOCK;
    int rc = procmgr_ability(0, (drop ? deny : keep) | PROCMGR_AID_SCHEDULE, PROCMGR_AID_EOL);
    printf("contain: euid=%d procmgr_ability(SCHEDULE %s) -> %s\n", (int)geteuid(),
           drop ? "DENY|LOCK" : "ALLOW|LOCK", rc == EOK ? "EOK" : strerror(rc));
    if (rc != EOK) return 1;

    /* Step 2: open the target's address-space entry in /proc. */
    char path[32];
    snprintf(path, sizeof path, "/proc/%d/as", (int)pid);
    int fd = open(path, O_RDONLY);
    if (fd == -1) {
        printf("contain: open %s: %s\n", path, strerror(errno));
        return 1;
    }

    /* Step 3: walk the threads. TIDSTATUS returns the first thread with tid >= st.tid. */
    int failed = 0, n = 0;
    procfs_status st;
    for (int tid = 1;; tid = (int)st.tid + 1) {
        memset(&st, 0, sizeof st);
        st.tid = tid;
        if (devctl(fd, DCMD_PROC_TIDSTATUS, &st, sizeof st, NULL) != EOK) break; /* no more threads */
        n++;
        struct sched_param sp = {.sched_priority = prio};
        int set = SchedSet(pid, (int)st.tid, SCHED_NOCHANGE, &sp) == -1 ? errno : EOK;
        struct sched_param rb;
        int got = SchedGet(pid, (int)st.tid, &rb);
        int gerr = got == -1 ? errno : EOK;
        printf("contain: pid=%d tid=%d before=%s %d  SchedSet(prio %d) -> %s  after=", (int)pid, (int)st.tid,
               pol(st.policy), st.priority, prio, set == EOK ? "EOK" : strerror(set));
        if (gerr == EOK)
            printf("%s %d\n", pol(got), rb.sched_priority);
        else
            printf("SchedGet failed: %s\n", strerror(gerr));
        if (set != EOK || gerr != EOK || rb.sched_priority != prio) failed = 1;
    }
    close(fd);
    if (n == 0) {
        printf("contain: no threads found in pid %d\n", (int)pid);
        return 1;
    }
    printf("contain: %d thread(s), result %s\n", n, failed ? "FAILED" : "CONTAINED");
    return failed;
}
