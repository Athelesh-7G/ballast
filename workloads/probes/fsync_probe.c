/* fsync_probe: journal-like write()+fsync() latency on the target (A6 Task 3(a), plan §7.5).
 *
 *   fsync_probe --file PATH --rate-hz N --duration-s S [--cpu C] [--prio P] [--record BYTES]
 *   fsync_probe --dirty --file PATH --duration-s S [--cpu C] [--prio P]
 *
 * Normal mode: at a fixed absolute period (clock_nanosleep TIMER_ABSTIME), write() exactly one full
 * record (default 256 B: sequence number + timestamp + padding) to PATH, then fsync(PATH) and time the
 * fsync with CLOCK_MONOTONIC (µs). Prints "# setup ..." lines (requested and read-back runmask/policy/
 * priority), a CSV "seq,t_ms,write_us,fsync_us,overrun" and summary lines (n, p50, p95, p99, max, count
 * > 10 ms, overruns). A period whose fsync ran past the next release is counted as an overrun and that
 * release is skipped (no backlog).
 * --dirty: write 4 KiB every 10 ms to PATH and NEVER fsync (a background dirtier for the cache).
 * --cpu sets the calling thread's runmask (ThreadCtl _NTO_TCTL_RUNMASK); --prio sets SCHED_FIFO.
 * Exit 0 on success; non-zero on any setup or I/O error (message on stderr).
 */
#define _POSIX_C_SOURCE 200809L
#define _QNX_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/neutrino.h>
#include <time.h>
#include <unistd.h>

static int64_t now_ns(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000000LL + t.tv_nsec;
}

static int cmp_i64(const void *a, const void *b)
{
    int64_t x = *(const int64_t *)a, y = *(const int64_t *)b;
    return (x > y) - (x < y);
}

static int64_t pct(const int64_t *sorted, size_t n, double p) /* nearest-rank percentile */
{
    if (n == 0) return -1;
    size_t r = (size_t)(p / 100.0 * (double)n + 0.999999);
    if (r < 1) r = 1;
    if (r > n) r = n;
    return sorted[r - 1];
}

static void sleep_until(int64_t t)
{
    struct timespec ts = {(time_t)(t / 1000000000LL), (long)(t % 1000000000LL)};
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) == EINTR) {
    }
}

static int full_write(int fd, const void *buf, size_t len)
{
    const char *p = buf;
    while (len > 0) {
        ssize_t n = write(fd, p, len);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return -1;
        p += n;
        len -= (size_t)n;
    }
    return 0;
}

int main(int argc, char **argv)
{
    const char *file = NULL;
    double rate = 0;
    long dur = 0, rec = 256;
    int cpu = -1, prio = -1, dirty = 0;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i], *v = (i + 1 < argc) ? argv[i + 1] : NULL;
        if (strcmp(a, "--dirty") == 0) { dirty = 1; continue; }
        if (!v) goto usage;
        if (strcmp(a, "--file") == 0) file = v;
        else if (strcmp(a, "--rate-hz") == 0) rate = atof(v);
        else if (strcmp(a, "--duration-s") == 0) dur = atol(v);
        else if (strcmp(a, "--cpu") == 0) cpu = atoi(v);
        else if (strcmp(a, "--prio") == 0) prio = atoi(v);
        else if (strcmp(a, "--record") == 0) rec = atol(v);
        else goto usage;
        i++;
    }
    if (!file || dur <= 0 || (!dirty && (rate <= 0 || rate > 1000)) || rec < 16 || rec > 65536 || cpu > 31) goto usage;

    if (cpu >= 0) {
        if (ThreadCtl(_NTO_TCTL_RUNMASK, (void *)(uintptr_t)(1u << cpu)) == -1) {
            fprintf(stderr, "fsync_probe: runmask CPU %d: %s\n", cpu, strerror(errno));
            return 2;
        }
    }
    if (prio >= 0) {
        struct sched_param sp = {.sched_priority = prio};
        int rc = pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
        if (rc != 0) {
            fprintf(stderr, "fsync_probe: SCHED_FIFO %d: %s\n", prio, strerror(rc));
            return 2;
        }
    }
    unsigned rm = 0; /* read back: 0 = don't change, previous mask returned */
    ThreadCtl(_NTO_TCTL_RUNMASK_GET_AND_SET, &rm);
    int pol = -1;
    struct sched_param gp;
    pthread_getschedparam(pthread_self(), &pol, &gp);
    printf("# setup mode=%s file=%s rate_hz=%g duration_s=%ld record=%ld cpu=%d prio=%d | readback runmask=0x%x policy=%s priority=%d pid=%d\n",
           dirty ? "dirty" : "fsync", file, rate, dur, rec, cpu, prio, rm,
           pol == SCHED_FIFO ? "FIFO" : pol == SCHED_RR ? "RR" : "OTHER", gp.sched_priority, (int)getpid());

    int fd = open(file, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
        fprintf(stderr, "fsync_probe: open %s: %s\n", file, strerror(errno));
        return 3;
    }
    int64_t start = now_ns(), end = start + (int64_t)dur * 1000000000LL;

    if (dirty) {
        static char buf[4096];
        memset(buf, 'd', sizeof buf);
        long n = 0;
        for (int64_t next = start; next < end; next += 10000000LL) {
            sleep_until(next);
            if (full_write(fd, buf, sizeof buf) != 0) {
                fprintf(stderr, "fsync_probe: dirty write: %s\n", strerror(errno));
                return 4;
            }
            n++;
        }
        close(fd);
        printf("# dirty done: %ld writes of 4096 B, never fsync'd\n", n);
        return 0;
    }

    int64_t period = (int64_t)(1e9 / rate);
    size_t cap = (size_t)(rate * (double)dur) + 16;
    int64_t *lat = calloc(cap, sizeof *lat);
    char *recbuf = calloc(1, (size_t)rec);
    if (!lat || !recbuf) return 5;
    size_t n = 0;
    long over = 0;
    printf("seq,t_ms,write_us,fsync_us,overrun\n");
    for (int64_t next = start + period; next < end && n < cap; next += period) {
        sleep_until(next);
        int64_t t0 = now_ns();
        snprintf(recbuf, (size_t)rec, "seq=%zu ts=%lld ", n, (long long)t0);
        if (full_write(fd, recbuf, (size_t)rec) != 0) {
            fprintf(stderr, "fsync_probe: write: %s\n", strerror(errno));
            return 4;
        }
        int64_t t1 = now_ns();
        if (fsync(fd) != 0) {
            fprintf(stderr, "fsync_probe: fsync: %s\n", strerror(errno));
            return 4;
        }
        int64_t t2 = now_ns();
        int ov = 0;
        if (t2 > next + period) { /* skip releases we already missed: no backlog */
            ov = 1;
            over++;
            while (next + period < t2) next += period;
        }
        lat[n] = (t2 - t1) / 1000;
        printf("%zu,%.3f,%lld,%lld,%d\n", n, (double)(t0 - start) / 1e6, (long long)((t1 - t0) / 1000), (long long)lat[n], ov);
        n++;
    }
    close(fd);
    qsort(lat, n, sizeof *lat, cmp_i64);
    size_t gt10 = 0;
    for (size_t i = 0; i < n; i++) gt10 += (lat[i] > 10000);
    printf("# summary fsync_us n=%zu p50=%lld p95=%lld p99=%lld max=%lld gt10ms=%zu overruns=%ld\n", n,
           (long long)pct(lat, n, 50), (long long)pct(lat, n, 95), (long long)pct(lat, n, 99),
           (long long)(n ? lat[n - 1] : -1), gt10, over);
    free(lat);
    free(recbuf);
    return 0;
usage:
    fprintf(stderr, "usage: fsync_probe --file PATH --rate-hz N --duration-s S [--cpu C] [--prio P] [--record B]\n"
                    "       fsync_probe --dirty --file PATH --duration-s S [--cpu C] [--prio P]\n");
    return 2;
}
