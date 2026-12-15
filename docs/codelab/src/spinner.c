/* spinner.c: a "runaway" process. A worker thread burns the CPU for BUSY ms out of every
 * PERIOD ms at SCHED_FIFO, so anything of lower priority on the same CPU has to wait.
 *   spinner [-c cpu] [-p prio] [-b busy_ms] [-t period_ms]
 * Defaults: CPU 2, SCHED_FIFO 30, busy 20 ms every 50 ms. Runs until killed. Works as a
 * normal user: priorities up to 63 and its own runmask need no special ability. */
#include "codelab.h" /* first: it defines _QNX_SOURCE */
#include <stdlib.h>

static int busy_ms = 20, period_ms = 50;

static void *spin(void *arg)
{
    (void)arg;
    /* created after place(): inherits CPU mask and SCHED_FIFO priority from main */
    struct sched_param sp;
    int pol;
    pthread_getschedparam(pthread_self(), &pol, &sp);
    printf("spinner: worker tid=%d policy=%s prio=%d\n", (int)pthread_self(), pol == SCHED_FIFO ? "FIFO" : "other",
           sp.sched_priority);
    for (;;) {
        int64_t t0 = now_us();
        while (now_us() - t0 < (int64_t)busy_ms * 1000) {
            /* busy: never blocks, so only a higher priority thread can run on this CPU */
        }
        struct timespec rest = {0, (long)(period_ms - busy_ms) * 1000000L};
        nanosleep(&rest, NULL);
    }
    return NULL;
}

int main(int argc, char **argv)
{
    int cpu = 2, prio = 30, c;
    while ((c = getopt(argc, argv, "c:p:b:t:")) != -1) {
        switch (c) {
        case 'c': cpu = atoi(optarg); break;
        case 'p': prio = atoi(optarg); break;
        case 'b': busy_ms = atoi(optarg); break;
        case 't': period_ms = atoi(optarg); break;
        default:
            fprintf(stderr, "usage: spinner [-c cpu] [-p prio] [-b busy_ms] [-t period_ms]\n");
            return 2;
        }
    }
    if (busy_ms < 1 || period_ms <= busy_ms || period_ms > 1000) {
        fprintf(stderr, "spinner: need 1 <= busy_ms < period_ms <= 1000\n");
        return 2;
    }
    setvbuf(stdout, NULL, _IOLBF, 0);
    if (place("spinner", cpu, prio) != 0) return 1;
    pthread_t t;
    int e = pthread_create(&t, NULL, spin, NULL); /* default attr: inherit the scheduling */
    if (e != EOK) {
        fprintf(stderr, "spinner: pthread_create: %s\n", strerror(e));
        return 1;
    }
    printf("spinner: busy %d ms every %d ms\n", busy_ms, period_ms);
    pthread_join(t, NULL); /* never returns: main sleeps here, the worker spins */
    return 0;
}
