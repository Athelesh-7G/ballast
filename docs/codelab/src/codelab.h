/* codelab.h: helpers shared by the codelab programs (QNX 8.0). */
#ifndef CODELAB_H
#define CODELAB_H
#define _QNX_SOURCE
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/neutrino.h>
#include <sys/syspage.h>
#include <time.h>
#include <unistd.h>

/* Pin the calling thread (and every thread it creates later) to one CPU, then switch it to
 * SCHED_FIFO at prio. Reads both back and prints them, so the output proves the placement.
 * Returns 0 on success, -1 on any error or mismatch. */
static inline int place(const char *who, int cpu, int prio)
{
    unsigned buf[1 + 2 * 8] = {0};
    int rs = RMSK_SIZE(_syspage_ptr->num_cpu); /* number of unsigned words in one CPU mask */
    if (rs > 8 || cpu < 0 || cpu >= _syspage_ptr->num_cpu) {
        fprintf(stderr, "%s: bad cpu %d (num_cpu=%d)\n", who, cpu, _syspage_ptr->num_cpu);
        return -1;
    }
    buf[0] = (unsigned)rs;
    buf[1] = 1u << cpu;      /* runmask: where this thread may run */
    buf[1 + rs] = 1u << cpu; /* inherit mask: what threads created from now on get */
    if (ThreadCtl(_NTO_TCTL_RUNMASK_GET_AND_SET_INHERIT, buf) == -1) {
        fprintf(stderr, "%s: runmask: %s\n", who, strerror(errno));
        return -1;
    }
    memset(buf, 0, sizeof buf); /* all-zero masks = read only */
    buf[0] = (unsigned)rs;
    ThreadCtl(_NTO_TCTL_RUNMASK_GET_AND_SET_INHERIT, buf);
    struct sched_param sp = {.sched_priority = prio};
    int rc = pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
    if (rc != EOK) {
        fprintf(stderr, "%s: SCHED_FIFO %d: %s\n", who, prio, strerror(rc));
        return -1;
    }
    int pol;
    pthread_getschedparam(pthread_self(), &pol, &sp);
    printf("%s: pid=%d runmask=0x%x inherit=0x%x policy=%s prio=%d\n", who, (int)getpid(), buf[1], buf[1 + rs],
           pol == SCHED_FIFO ? "FIFO" : "other", sp.sched_priority);
    return (buf[1] == 1u << cpu && pol == SCHED_FIFO && sp.sched_priority == prio) ? 0 : -1;
}

static inline int64_t now_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

/* Victim counters, shared between the periodic thread and the resource manager (Step 3). */
struct vstats {
    int cpu, prio, period_us;
    uint64_t cycles;       /* periods completed */
    uint64_t late;         /* periods that woke more than LATE_US after their release time */
    int64_t max_late_us;   /* worst lateness since start */
    int64_t win_max_us;    /* worst lateness in the last completed 1 s window */
};
#define LATE_US 5000
extern struct vstats V;
extern pthread_mutex_t VM;
int rm_start(void); /* status_rm.c: publish /dev/codelab/status; 0 or an errno */

#endif
