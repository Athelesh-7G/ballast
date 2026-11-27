/* inspect_probe: thread inspection and runmask readback facts for plan §5.2 (A6 Task 3(c),(d)).
 *
 *   inspect_probe helper                      start 3 threads at SCHED_FIFO 11, 22, 33 (<= 63, so any
 *                                             user may do it), print pid/tids, then sleep forever.
 *                                             Start it under `on -C 3` to give it a known runmask.
 *   inspect_probe inspect <pid> [--keep-schedule-setuid UID]
 *       enumerates every thread of <pid> with devctl(DCMD_PROC_TIDSTATUS) on /proc/<pid>/as and prints
 *       tid, policy, priority, real_priority, state, last_cpu (debug_thread_t has no runmask field).
 *       Per thread it also tries SchedGet(pid, tid) and the only runmask-read call in the headers,
 *       ThreadCtlExt(pid, tid, _NTO_TCTL_RUNMASK_GET_AND_SET, &0), and prints each return code/errno.
 *       --keep-schedule-setuid UID: first ALLOW PROCMGR_AID_SCHEDULE in the NONROOT domain, then
 *       setgid/setuid(UID) (the P3 mechanism), then inspect.
 *       --keep a,b,c --setuid UID: ALLOW the named abilities (schedule, xprocess_mem_read,
 *       xprocess_debug, xprocess_query) in the NONROOT domain, then setgid/setuid(UID), then inspect.
 *       --no-procfs N: skip /proc/<pid>/as; call SchedGet and ThreadCtlExt for tids 1..N directly.
 * Every case is a separate, freshly started process. Read-only: nothing is changed in <pid>
 * (a runmask of 0 means "get only", threadctl.html).
 */
#define _POSIX_C_SOURCE 200809L
#define _QNX_SOURCE

#include <devctl.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/neutrino.h>
#include <sys/procfs.h>
#include <sys/procmgr.h>
#include <unistd.h>

static const char *pol(int p) { return p == SCHED_FIFO ? "FIFO" : p == SCHED_RR ? "RR" : p == SCHED_OTHER ? "OTHER" : p == SCHED_SPORADIC ? "SPORADIC" : "?"; }

static void *spin(void *arg)
{
    int prio = (int)(long)arg;
    struct sched_param sp = {.sched_priority = prio};
    int rc = pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
    printf("helper thread tid=%d set FIFO %d -> %d (%s)\n", (int)pthread_self(), prio, rc, rc ? strerror(rc) : "EOK");
    fflush(stdout);
    for (;;) pause();
    return NULL;
}

static int helper(void)
{
    signal(SIGHUP, SIG_IGN);
    printf("helper pid=%d\n", (int)getpid());
    fflush(stdout);
    static const int prios[3] = {11, 22, 33};
    for (int i = 0; i < 3; i++) {
        pthread_t t;
        int rc = pthread_create(&t, NULL, spin, (void *)(long)prios[i]);
        if (rc != 0) {
            fprintf(stderr, "pthread_create: %s\n", strerror(rc));
            return 1;
        }
    }
    for (;;) pause();
}

static unsigned aid_of(const char *n)
{
    if (strcmp(n, "schedule") == 0) return PROCMGR_AID_SCHEDULE;
    if (strcmp(n, "xprocess_mem_read") == 0) return PROCMGR_AID_XPROCESS_MEM_READ;
    if (strcmp(n, "xprocess_debug") == 0) return PROCMGR_AID_XPROCESS_DEBUG;
    if (strcmp(n, "xprocess_query") == 0) return PROCMGR_AID_XPROCESS_QUERY;
    return PROCMGR_AID_EOL;
}

/* keep: comma-separated ability names ALLOWed in the NONROOT domain one by one (each op printed) */
static int keep_abilities(char *keep)
{
    for (char *n = strtok(keep, ","); n; n = strtok(NULL, ",")) {
        unsigned aid = aid_of(n);
        if (aid == PROCMGR_AID_EOL) {
            printf("  unknown ability name %s\n", n);
            return -1;
        }
        int rc = procmgr_ability(0, PROCMGR_ADN_NONROOT | PROCMGR_AOP_ALLOW | aid, PROCMGR_AID_EOL);
        printf("  ability op: procmgr_ability(0, ADN_NONROOT|AOP_ALLOW|AID_%s, EOL) -> %d (%s)\n", n, rc, rc ? strerror(rc) : "EOK");
    }
    return 0;
}

static void schedget_only(pid_t pid, int ntids)
{
    for (int tid = 1; tid <= ntids; tid++) {
        struct sched_param sp;
        int sg = SchedGet(pid, tid, &sp);
        int e = errno;
        unsigned rm = 0;
        int tc = ThreadCtlExt(pid, tid, _NTO_TCTL_RUNMASK_GET_AND_SET, &rm);
        int te = errno;
        printf("  [no procfs] tid=%d SchedGet -> %s prio=%d | ThreadCtlExt(RUNMASK_GET_AND_SET,0) -> %d %s runmask=0x%x\n", tid,
               sg == -1 ? strerror(e) : pol(sg), sg == -1 ? -1 : sp.sched_priority, tc, tc == -1 ? strerror(te) : "EOK", rm);
    }
}

static int inspect(pid_t pid, int keep_uid, char *keep, int no_procfs)
{
    printf("inspector pid=%d ruid=%d euid=%d target=%d\n", (int)getpid(), (int)getuid(), (int)geteuid(), (int)pid);
    if (keep_uid >= 0) {
        int rc = 0;
        if (keep) {
            if (keep_abilities(keep) != 0) return 2;
        } else {
            rc = procmgr_ability(0, PROCMGR_ADN_NONROOT | PROCMGR_AOP_ALLOW | PROCMGR_AID_SCHEDULE, PROCMGR_AID_EOL);
            printf("  ability op: procmgr_ability(0, ADN_NONROOT|AOP_ALLOW|AID_SCHEDULE, EOL) -> %d (%s)\n", rc, rc ? strerror(rc) : "EOK");
        }
        int g = setgid((gid_t)keep_uid);
        int u = setuid((uid_t)keep_uid);
        printf("  setgid(%d) -> %d, setuid(%d) -> %d (%s); now ruid=%d euid=%d\n", keep_uid, g, keep_uid, u, u ? strerror(errno) : "EOK",
               (int)getuid(), (int)geteuid());
    }
    if (no_procfs > 0) {
        schedget_only(pid, no_procfs);
        return 0;
    }
    char path[64];
    snprintf(path, sizeof path, "/proc/%d/as", (int)pid);
    int fd = open(path, O_RDONLY);
    printf("  open(%s, O_RDONLY) -> %d (%s)\n", path, fd, fd < 0 ? strerror(errno) : "EOK");
    int nthreads = 0;
    if (fd >= 0) {
        procfs_status st;
        for (int tid = 1;; tid = st.tid + 1) {
            memset(&st, 0, sizeof st);
            st.tid = tid;
            int rc = devctl(fd, DCMD_PROC_TIDSTATUS, &st, sizeof st, NULL);
            if (rc != EOK) {
                printf("  DCMD_PROC_TIDSTATUS(tid>=%d) -> %d (%s)%s\n", tid, rc, strerror(rc), nthreads ? " [end of thread list]" : "");
                break;
            }
            nthreads++;
            struct sched_param sp;
            int sg = SchedGet(pid, (int)st.tid, &sp);
            int sge = errno;
            unsigned rm = 0;
            int tc = ThreadCtlExt(pid, (int)st.tid, _NTO_TCTL_RUNMASK_GET_AND_SET, &rm);
            int tce = errno;
            printf("  tid=%d policy=%s priority=%u real_priority=%u state=%u last_cpu=%u | SchedGet -> %s prio=%d | "
                   "ThreadCtlExt(RUNMASK_GET_AND_SET,0) -> %d%s%s runmask=0x%x\n",
                   (int)st.tid, pol(st.policy), st.priority, st.real_priority, st.state, st.last_cpu,
                   sg == -1 ? strerror(sge) : pol(sg), sg == -1 ? -1 : sp.sched_priority, tc, tc == -1 ? " " : "",
                   tc == -1 ? strerror(tce) : "", rm);
        }
        close(fd);
    }
    printf("  threads enumerated: %d\n", nthreads);
    return nthreads > 0 ? 0 : 1;
}

int main(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "helper") == 0) return helper();
    if (argc >= 3 && strcmp(argv[1], "inspect") == 0) {
        int uid = -1, no_procfs = 0;
        char *keep = NULL;
        for (int i = 3; i < argc; i++) {
            if (i + 1 >= argc) goto usage;
            if (strcmp(argv[i], "--keep-schedule-setuid") == 0) uid = atoi(argv[++i]);
            else if (strcmp(argv[i], "--setuid") == 0) uid = atoi(argv[++i]);
            else if (strcmp(argv[i], "--keep") == 0) keep = argv[++i];
            else if (strcmp(argv[i], "--no-procfs") == 0) no_procfs = atoi(argv[++i]);
            else goto usage;
        }
        if (keep && uid < 0) goto usage;
        return inspect((pid_t)atoi(argv[2]), uid, keep, no_procfs);
    }
usage:
    fprintf(stderr, "usage: inspect_probe helper | inspect <pid> [--keep-schedule-setuid UID | --keep a,b --setuid UID] [--no-procfs NTIDS]\n");
    return 2;
}
