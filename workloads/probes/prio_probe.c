/* prio_probe: priority-privilege facts for plan §5.2 "Priority privilege" (A6 Task 3(b)).
 *
 *   prio_probe P1|P2|P3|P3c|P4
 *
 * Isolation: every case is a SEPARATE invocation (a fresh process started by its own ssh session); it
 * changes only its OWN abilities/UID and exits, so no case can see another's state. There is no parent
 * that changes itself.
 *   P1  root, default abilities                            -> FIFO 70, FIFO 63
 *   P2  root, denies PROCMGR_AID_PRIORITY for itself       -> FIFO 70, FIFO 63
 *   P3  root, ALLOWs PRIORITY + SCHEDULE in the NONROOT domain, then setgid/setuid(1000) -> FIFO 70, 63
 *   P3c control for P3: root, setgid/setuid(1000) WITHOUT any ability change -> FIFO 70, 63
 *   P4  must be started as qnxuser (target.sh ssh qnxuser), no ability changes -> FIFO 70, FIFO 63
 * For each case it prints: pid/ppid, initial real/effective UID, each ability operation with its return
 * value, each pthread_setschedparam() attempt with its return code (error name) and the policy/priority
 * read back by pthread_getschedparam() and SchedGet(0,0), and the final real/effective UID.
 * The "expect" texts are hypotheses; only the printed results count.
 */
#define _POSIX_C_SOURCE 200809L
#define _QNX_SOURCE

#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <string.h>
#include <sys/neutrino.h>
#include <sys/procmgr.h>
#include <unistd.h>

static const char *pol(int p) { return p == SCHED_FIFO ? "FIFO" : p == SCHED_RR ? "RR" : p == SCHED_OTHER ? "OTHER" : "?"; }

static void ids(const char *when)
{
    printf("  %s: ruid=%d euid=%d rgid=%d egid=%d\n", when, (int)getuid(), (int)geteuid(), (int)getgid(), (int)getegid());
}

static void readback(void)
{
    int p = -1;
    struct sched_param sp;
    int rc = pthread_getschedparam(pthread_self(), &p, &sp);
    struct sched_param sg;
    int sgp = SchedGet(0, 0, &sg);
    printf("    readback: pthread_getschedparam rc=%d policy=%s prio=%d | SchedGet(0,0) -> %d (%s) prio=%d\n", rc, pol(p),
           sp.sched_priority, sgp, sgp == -1 ? strerror(errno) : pol(sgp), sgp == -1 ? -1 : sg.sched_priority);
}

static void attempt(int prio, const char *expect)
{
    struct sched_param sp = {.sched_priority = prio};
    int rc = pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
    printf("  set SCHED_FIFO %d (hypothesis: %s): rc=%d (%s)\n", prio, expect, rc, rc ? strerror(rc) : "EOK");
    readback();
}

static void ability(const char *what, int rc)
{
    printf("  ability op: %s -> rc=%d (%s)\n", what, rc, rc ? strerror(rc) : "EOK");
}

int main(int argc, char **argv)
{
    if (argc != 2) {
        fprintf(stderr, "usage: prio_probe P1|P2|P3|P3c|P4\n");
        return 2;
    }
    const char *c = argv[1];
    printf("CASE %s pid=%d ppid=%d\n", c, (int)getpid(), (int)getppid());
    ids("initial");
    readback();
    if (strcmp(c, "P1") == 0) {
        attempt(70, "OK (root has PRIORITY by default)");
        attempt(63, "OK");
    } else if (strcmp(c, "P2") == 0) {
        ability("procmgr_ability(0, ADN_ROOT|AOP_DENY|AID_PRIORITY, EOL)",
                procmgr_ability(0, PROCMGR_ADN_ROOT | PROCMGR_AOP_DENY | PROCMGR_AID_PRIORITY, PROCMGR_AID_EOL));
        attempt(70, "refused");
        attempt(63, "OK");
    } else if (strcmp(c, "P3") == 0) {
        ability("procmgr_ability(0, ADN_NONROOT|AOP_ALLOW|AID_PRIORITY, ADN_NONROOT|AOP_ALLOW|AID_SCHEDULE, EOL)",
                procmgr_ability(0, PROCMGR_ADN_NONROOT | PROCMGR_AOP_ALLOW | PROCMGR_AID_PRIORITY,
                                PROCMGR_ADN_NONROOT | PROCMGR_AOP_ALLOW | PROCMGR_AID_SCHEDULE, PROCMGR_AID_EOL));
        int g = setgid(1000);
        printf("  setgid(1000) -> %d (%s)\n", g, g ? strerror(errno) : "EOK");
        int u = setuid(1000);
        printf("  setuid(1000) -> %d (%s)\n", u, u ? strerror(errno) : "EOK");
        ids("after setuid");
        attempt(70, "does PRIORITY survive the UID drop? (unknown)");
        attempt(63, "OK");
    } else if (strcmp(c, "P3c") == 0) { /* control for P3: same UID drop, NO ability operation */
        int g = setgid(1000);
        printf("  setgid(1000) -> %d (%s)\n", g, g ? strerror(errno) : "EOK");
        int u = setuid(1000);
        printf("  setuid(1000) -> %d (%s)\n", u, u ? strerror(errno) : "EOK");
        ids("after setuid");
        attempt(70, "refused if P3's NONROOT ALLOW is what made the difference");
        attempt(63, "OK");
    } else if (strcmp(c, "P4") == 0) {
        if (geteuid() == 0) {
            printf("  ERROR: P4 must be started as a non-root user (fresh login), not as root\n");
            return 3;
        }
        attempt(70, "refused (no PRIORITY for non-root)");
        attempt(63, "OK (unprivileged range)");
    } else {
        fprintf(stderr, "unknown case %s\n", c);
        return 2;
    }
    ids("final");
    return 0;
}
