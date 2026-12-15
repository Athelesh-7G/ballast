/* victim.c: a periodic real-time thread that measures how late it wakes up (Steps 1-3).
 *   victim [-c cpu] [-p prio] [-t period_us] [-d seconds] [-r]
 * Defaults: CPU 2, SCHED_FIFO 20, period 2000 us, run 20 s. Every second it prints the
 * number of periods, how many woke more than LATE_US (5000 us) late and the worst lateness.
 * -r also starts a resource manager that publishes /dev/codelab/status (Step 3; needs root). */
#include "codelab.h" /* first: it defines _QNX_SOURCE */
#include <stdlib.h>

struct vstats V;
pthread_mutex_t VM = PTHREAD_MUTEX_INITIALIZER;

int main(int argc, char **argv)
{
    int cpu = 2, prio = 20, period = 2000, secs = 20, rm = 0, c;
    while ((c = getopt(argc, argv, "c:p:t:d:r")) != -1) {
        switch (c) {
        case 'c': cpu = atoi(optarg); break;
        case 'p': prio = atoi(optarg); break;
        case 't': period = atoi(optarg); break;
        case 'd': secs = atoi(optarg); break;
        case 'r': rm = 1; break;
        default:
            fprintf(stderr, "usage: victim [-c cpu] [-p prio] [-t period_us] [-d seconds] [-r]\n");
            return 2;
        }
    }
    if (period < 100 || period > 1000000 || secs < 1 || prio < 1 || prio > 255) {
        fprintf(stderr, "victim: bad arguments\n");
        return 2;
    }
    setvbuf(stdout, NULL, _IOLBF, 0); /* one line at a time, also through ssh/pipes */
    V.cpu = cpu, V.prio = prio, V.period_us = period;
    /* Start the resource manager BEFORE place(): its thread keeps the default runmask and
     * runs at SCHED_OTHER, so serving a `cat` never competes with the periodic loop. */
    if (rm) {
        int e = rm_start();
        if (e != EOK) {
            fprintf(stderr, "victim: rm_start: %s\n", strerror(e));
            return 1;
        }
        printf("victim: serving /dev/codelab/status\n");
    }
    if (place("victim", cpu, prio) != 0) return 1;

    struct timespec next;
    clock_gettime(CLOCK_MONOTONIC, &next);
    int per_s = 1000000 / period;
    uint64_t total = (uint64_t)secs * (uint64_t)per_s;
    int64_t win_max = 0;
    uint64_t win_late = 0;
    for (uint64_t i = 1; i <= total; i++) {
        /* absolute release times: a late wake-up does not shift the next release */
        next.tv_nsec += (long)period * 1000;
        while (next.tv_nsec >= 1000000000L) {
            next.tv_nsec -= 1000000000L;
            next.tv_sec++;
        }
        int e = clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, NULL);
        if (e != EOK) {
            fprintf(stderr, "victim: clock_nanosleep: %s\n", strerror(e));
            return 1;
        }
        int64_t release = (int64_t)next.tv_sec * 1000000 + next.tv_nsec / 1000;
        int64_t late = now_us() - release;
        if (late > win_max) win_max = late;
        if (late > LATE_US) win_late++;
        if (i % (uint64_t)per_s == 0) { /* end of a 1 s window */
            pthread_mutex_lock(&VM);
            V.cycles = i;
            V.late += win_late;
            if (win_max > V.max_late_us) V.max_late_us = win_max;
            V.win_max_us = win_max;
            pthread_mutex_unlock(&VM);
            printf("t=%3llus cycles=%llu late>%dus: %llu this second, %llu total; worst this second %lld us\n",
                   (unsigned long long)(i / (uint64_t)per_s), (unsigned long long)i, LATE_US,
                   (unsigned long long)win_late, (unsigned long long)V.late, (long long)win_max);
            win_max = 0;
            win_late = 0;
        }
    }
    printf("victim: done, cycles=%llu late=%llu worst=%lld us\n", (unsigned long long)V.cycles,
           (unsigned long long)V.late, (long long)V.max_late_us);
    return 0;
}
