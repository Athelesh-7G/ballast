/* tools/ballastctl.c: a small client of /dev/ballast, the supervisor's read-only resource manager (PROMPT 30, E1).
 *   ballastctl status                 print /dev/ballast/status (JSON)
 *   ballastctl journal                print /dev/ballast/journal (the last journal records as text)
 *   ballastctl events                 follow /dev/ballast/events (blocking reads; Ctrl-C to stop)
 *   ballastctl wait [TIMEOUT_S]       block until the rollout is terminal; exit 0 COMMITTED, 1 ROLLED_BACK,
 *                                     2 REJECTED, 3 error (ATTENTION, timeout, or /dev/ballast absent for > 5 s)
 *   ballastctl poll HZ SECONDS        read /dev/ballast/status HZ times per second; one line per read:
 *                                     mono_us read_us state last_decision (the E1 reader check)
 * Read-only: there is no write path (the core has no operator-abort event). */
#define _QNX_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static int64_t mono_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

static int slurp(const char *path, char *buf, size_t n)
{
    int fd = open(path, O_RDONLY);
    size_t k = 0;
    ssize_t r;
    if (fd < 0) return -1;
    while (k < n - 1 && (r = read(fd, buf + k, n - 1 - k)) > 0) k += (size_t)r;
    close(fd);
    buf[k] = 0;
    return (int)k;
}

static void field(const char *json, const char *key, char *out, size_t n)
{
    char pat[64];
    const char *p;
    snprintf(pat, sizeof pat, "\"%s\":\"", key);
    out[0] = 0;
    if (!(p = strstr(json, pat))) return;
    p += strlen(pat);
    size_t k = strcspn(p, "\"");
    if (k >= n) k = n - 1;
    memcpy(out, p, k);
    out[k] = 0;
}

static void sleep_us(int64_t us)
{
    struct timespec ts = {(time_t)(us / 1000000), (long)(us % 1000000) * 1000};
    nanosleep(&ts, NULL);
}

int main(int argc, char **argv)
{
    static char buf[65536];
    const char *cmd = argc > 1 ? argv[1] : "";
    if (!strcmp(cmd, "status") || !strcmp(cmd, "journal")) {
        char path[64];
        snprintf(path, sizeof path, "/dev/ballast/%s", cmd);
        if (slurp(path, buf, sizeof buf) < 0) {
            fprintf(stderr, "ballastctl: %s: %s\n", path, strerror(errno));
            return 3;
        }
        fputs(buf, stdout);
        return 0;
    }
    if (!strcmp(cmd, "events")) {
        int fd = open("/dev/ballast/events", O_RDONLY);
        ssize_t r;
        if (fd < 0) {
            fprintf(stderr, "ballastctl: /dev/ballast/events: %s\n", strerror(errno));
            return 3;
        }
        while ((r = read(fd, buf, sizeof buf)) > 0) fwrite(buf, 1, (size_t)r, stdout), fflush(stdout);
        close(fd);
        return r < 0 ? 3 : 0;
    }
    if (!strcmp(cmd, "wait")) {
        int64_t limit = argc > 2 ? (int64_t)atol(argv[2]) * 1000000 : 0, t0 = mono_us(), absent_since = -1;
        char st[32];
        for (;;) {
            int64_t now = mono_us();
            if (slurp("/dev/ballast/status", buf, sizeof buf) < 0) {
                if (absent_since < 0) absent_since = now;
                if (now - absent_since > 5000000) {
                    fprintf(stderr, "ballastctl: /dev/ballast absent for > 5 s\n");
                    return 3;
                }
            } else {
                absent_since = -1;
                field(buf, "state", st, sizeof st);
                if (!strcmp(st, "COMMITTED") || !strcmp(st, "ROLLED_BACK") || !strcmp(st, "REJECTED") || !strcmp(st, "ATTENTION")) {
                    fputs(buf, stdout);
                    return !strcmp(st, "COMMITTED") ? 0 : !strcmp(st, "ROLLED_BACK") ? 1 : !strcmp(st, "REJECTED") ? 2 : 3;
                }
            }
            if (limit && now - t0 > limit) {
                fprintf(stderr, "ballastctl: timeout\n");
                return 3;
            }
            sleep_us(100000);
        }
    }
    if (!strcmp(cmd, "poll") && argc > 3) {
        long hz = atol(argv[2]), secs = atol(argv[3]);
        if (hz < 1 || hz > 1000 || secs < 1) return 2;
        int64_t period = 1000000 / hz, next = mono_us(), end = next + (int64_t)secs * 1000000;
        char st[32], dec[32];
        printf("# ballastctl poll hz=%ld seconds=%ld: mono_us read_us bytes state last_decision\n", hz, secs);
        while (next < end) {
            int64_t a = mono_us();
            int n = slurp("/dev/ballast/status", buf, sizeof buf);
            int64_t b = mono_us();
            if (n < 0)
                printf("%" PRId64 " %" PRId64 " -1 absent %s\n", a, b - a, strerror(errno));
            else {
                field(buf, "state", st, sizeof st);
                const char *d = strstr(buf, "\"last_decision\":");
                dec[0] = 0;
                if (d) field(d, "name", dec, sizeof dec);
                printf("%" PRId64 " %" PRId64 " %d %s %s\n", a, b - a, n, st, dec[0] ? dec : "-");
            }
            fflush(stdout);
            next += period;
            int64_t now = mono_us();
            if (next > now) sleep_us(next - now);
        }
        return 0;
    }
    fprintf(stderr, "usage: ballastctl status | journal | events | wait [TIMEOUT_S] | poll HZ SECONDS\n");
    return 3;
}
