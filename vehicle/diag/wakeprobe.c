/* vehicle/diag/wakeprobe.c: A8c idle-wake probe (diagnostic; not part of the A8 harness).
 *   wakeprobe --run-id ID --cpu N --prio P --duration-s S --period-us T --lead-us L --capacity C
 * Pins itself to guest CPU N (runmask + inherit, read back) at SCHED_FIFO P (read back), locks and pre-touches
 * memory, then sleeps on an ABSOLUTE CLOCK_MONOTONIC schedule (bvq_sleep_until_us = clock_nanosleep TIMER_ABSTIME,
 * the function lka_steer uses) with period T and t0 aligned up to a period multiple after lead L (as lka_steer's
 * bv_lka_t0), doing NO work between wakes. After each return it records lateness_us = bvq_now_us() - target_us,
 * lka_steer's wake-lateness definition (lka_steer.c:119-121; scripts/analyze-harness.py: ts_us - release_us). Nothing
 * is printed during the run. At the end it writes /dev/shmem/ballast_diag_<ID>_wake_cpu<N>.csv (O_CREAT|O_EXCL).
 * Exit 0 = ran; 2 = usage; 3 = placement failed; 4 = output failed. */
#define _QNX_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/neutrino.h>
#include <sys/syspage.h>
#include <time.h>
#include <unistd.h>
#include "../common/bv_qnx.h"
#include "wp_logic.h"

static volatile int stop;

static long arg_l(int argc, char **argv, const char *k, int *ok) {
    for (int i = 1; i + 1 < argc; i++) if (!strcmp(argv[i], k)) { char *e; long v = strtol(argv[i + 1], &e, 10); if (*e) *ok = 0; return v; }
    *ok = 0;
    return 0;
}

int main(int argc, char **argv) {
    int ok = 1;
    const char *run_id = NULL;
    for (int i = 1; i + 1 < argc; i++) if (!strcmp(argv[i], "--run-id")) run_id = argv[i + 1];
    long cpu = arg_l(argc, argv, "--cpu", &ok), prio = arg_l(argc, argv, "--prio", &ok), dur = arg_l(argc, argv, "--duration-s", &ok);
    long period = arg_l(argc, argv, "--period-us", &ok), lead = arg_l(argc, argv, "--lead-us", &ok), cap = arg_l(argc, argv, "--capacity", &ok);
    if (!ok || !run_id || cpu < 0 || cpu > 31 || prio < 1 || prio > 255 || dur < 1 || dur > 3600 || period < 100 || lead < 0 || cap < 1) {
        fprintf(stderr, "usage: wakeprobe --run-id ID --cpu N --prio P --duration-s S --period-us T --lead-us L --capacity C\n");
        return 2;
    }
    for (const char *p = run_id; *p; p++) if (!((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '-' || *p == '_')) { fprintf(stderr, "wakeprobe: bad run id\n"); return 2; }

    char place[256];
    if (bvq_place((int)cpu, (int)prio, place, sizeof place)) { fprintf(stderr, "wakeprobe: placement failed: %s\n", place); return 3; }
    uint64_t cps = SYSPAGE_ENTRY(qtime)->cycles_per_sec;
    uint32_t qflags = SYSPAGE_ENTRY(qtime)->flags, nsec_inc = SYSPAGE_ENTRY(qtime)->nsec_inc;
    struct _clockperiod cp = {0, 0};
    int cprc = ClockPeriod(CLOCK_REALTIME, NULL, &cp, 0);
    struct timespec res = {0, 0};
    int resrc = clock_getres(CLOCK_MONOTONIC, &res);

    int64_t *buf = calloc((size_t)cap, sizeof *buf);
    if (!buf) { fprintf(stderr, "wakeprobe: allocation failed\n"); return 4; }
    int mlrc = bvq_lock_memory();
    bvq_pretouch(buf, (size_t)cap * sizeof *buf);
    bvq_install_stop_handler(&stop);
    wp_rec r;
    wp_rec_init(&r, buf, (size_t)cap);

    int64_t nwakes = (int64_t)dur * 1000000 / period;
    int64_t t0 = wp_t0(bvq_now_us(), lead, period);
    int64_t done = 0;
    int sleep_err = 0;
    for (int64_t c = 0; c < nwakes && !stop; c++) {
        int64_t target = wp_target(t0, period, c);
        int rc = bvq_sleep_until_us(target, &stop);
        if (rc) { sleep_err = rc; break; }
        int64_t woke = bvq_now_us();
        wp_rec_add(&r, wp_lateness(woke, target));
        done++;
    }

    char path[160];
    snprintf(path, sizeof path, "/dev/shmem/ballast_diag_%s_wake_cpu%ld.csv", run_id, cpu);
    int fd = open(path, O_CREAT | O_EXCL | O_WRONLY, 0640);
    if (fd < 0) { fprintf(stderr, "wakeprobe: open %s: %s\n", path, strerror(errno)); return 4; }
    FILE *f = fdopen(fd, "w");
    if (!f) { close(fd); return 4; }
    fprintf(f, "# wakeprobe (A8c); lateness_us = bvq_now_us() after clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME) returns - target_us\n");
    fprintf(f, "# run_id=%s\n# cpu=%ld\n# prio=%ld\n# placement=%s\n# mlockall=%s\n", run_id, cpu, prio, place, mlrc ? strerror(mlrc) : "EOK");
    fprintf(f, "# duration_s=%ld\n# period_us=%ld\n# lead_us=%ld\n# t0_us=%lld\n# wakes_requested=%lld\n# wakes_done=%lld\n", dur, period, lead, (long long)t0, (long long)nwakes, (long long)done);
    fprintf(f, "# recorded=%zu\n# capacity=%ld\n# drops=%" PRIu64 "\n# stopped_by_signal=%d\n# sleep_error=%d\n", r.n, cap, r.drops, stop ? 1 : 0, sleep_err);
    fprintf(f, "# cps_syspage=%" PRIu64 "\n# qtime_flags=0x%x\n# qtime_nsec_inc=%u\n", cps, qflags, nsec_inc);
    fprintf(f, "# clockperiod_rc=%d\n# clockperiod_nsec=%u\n# getres_rc=%d\n# getres_monotonic_ns=%lld\n", cprc, cp.nsec, resrc, (long long)res.tv_sec * 1000000000LL + res.tv_nsec);
    fprintf(f, "c,target_us,woke_us,lateness_us\n");
    for (size_t i = 0; i < r.n; i++) {
        int64_t tg = wp_target(t0, period, (int64_t)i);
        fprintf(f, "%zu,%lld,%lld,%lld\n", i, (long long)tg, (long long)(tg + buf[i]), (long long)buf[i]);
    }
    if (fclose(f)) { fprintf(stderr, "wakeprobe: write %s: %s\n", path, strerror(errno)); return 4; }
    return 0;
}
