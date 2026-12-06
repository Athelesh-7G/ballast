/* vehicle/diag/p0stub.c: P0 reaction-probe stub (PROMPT 24 E2; plan §5.2 "a minimal native thread at the planned
 * supervisor priority that wakes every 1 ms and records its own wake-up latency"; §13 A). Diagnostic, not the
 * supervisor.
 *   p0stub --run-id ID --cpu N --prio P --duration-s S --period-us T --lead-us L
 * Sets its own runmask and inherit mask to CPU N and SCHED_FIFO P, both read back (bvq_place; no procmgr_ability()
 * call: it keeps the abilities it was started with; root holds PROCMGR_AID_PRIORITY by default and priority > 63
 * needs it, A6). Locks memory, preallocates and pre-touches two arrays (release, wake) for every release of the run,
 * then sleeps on an ABSOLUTE CLOCK_MONOTONIC grid release(k) = t0 + k * T (bvq_sleep_until_us = clock_nanosleep
 * TIMER_ABSTIME) and records release and wake time (bvq_now_us) per handled release. No I/O inside the loop. A
 * release that has already passed when the stub is ready for it is skipped and counted (p0_next; the grid continues).
 * After the run it writes /dev/shmem/ballast_p0_<ID>.csv (O_CREAT|O_EXCL) with a header and one row per handled
 * release, and prints one summary line. Exit 0 = ran; 2 = usage; 3 = placement failed; 4 = memory or output failed. */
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
#include "p0_logic.h"

static volatile int stop;

static long arg_l(int argc, char **argv, const char *k, int *ok) {
    for (int i = 1; i + 1 < argc; i++)
        if (!strcmp(argv[i], k)) {
            char *e;
            long v = strtol(argv[i + 1], &e, 10);
            if (*e) *ok = 0;
            return v;
        }
    *ok = 0;
    return 0;
}

int main(int argc, char **argv) {
    int ok = 1;
    const char *run_id = NULL;
    for (int i = 1; i + 1 < argc; i++) if (!strcmp(argv[i], "--run-id")) run_id = argv[i + 1];
    long cpu = arg_l(argc, argv, "--cpu", &ok), prio = arg_l(argc, argv, "--prio", &ok);
    long dur = arg_l(argc, argv, "--duration-s", &ok), period = arg_l(argc, argv, "--period-us", &ok);
    long lead = arg_l(argc, argv, "--lead-us", &ok);
    if (!ok || !run_id || cpu < 0 || cpu > 31 || prio < 1 || prio > 255 || dur < 1 || dur > 3600 || period < 100 ||
        period > 1000000 || lead < 0 || lead > 1000000) {
        fprintf(stderr, "usage: p0stub --run-id ID --cpu N --prio P --duration-s S --period-us T --lead-us L\n");
        return 2;
    }
    for (const char *p = run_id; *p; p++)
        if (!((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '-' || *p == '_')) {
            fprintf(stderr, "p0stub: bad run id\n");
            return 2;
        }
    char place[256];
    int prc = bvq_place((int)cpu, (int)prio, place, sizeof place);
    if (prc) {
        fprintf(stderr, "p0stub: placement failed: %s\n", place);
        printf("p0stub placement FAILED euid=%d: %s\n", (int)geteuid(), place);
        return 3;
    }
    int64_t nrel = (int64_t)dur * 1000000 / period;
    int64_t *rel = calloc((size_t)nrel, sizeof *rel), *wake = calloc((size_t)nrel, sizeof *wake);
    if (!rel || !wake) {
        fprintf(stderr, "p0stub: allocation failed\n");
        return 4;
    }
    int mlrc = bvq_lock_memory();
    bvq_pretouch(rel, (size_t)nrel * sizeof *rel);
    bvq_pretouch(wake, (size_t)nrel * sizeof *wake);
    bvq_install_stop_handler(&stop);
    p0_rec r;
    p0_rec_init(&r, rel, wake, (size_t)nrel);
    char boot[40];
    bvq_boot_id(boot);
    struct _clockperiod cp = {0, 0};
    int cprc = ClockPeriod(CLOCK_REALTIME, NULL, &cp, 0);

    int64_t t0 = p0_t0(bvq_now_us(), lead, period);
    int sleep_err = 0;
    int64_t k = 0;
    while (k < nrel && !stop) {
        int64_t target = p0_release(t0, period, k);
        int rc = bvq_sleep_until_us(target, &stop);
        if (rc) {
            sleep_err = rc;
            break;
        }
        int64_t woke = bvq_now_us();
        p0_rec_add(&r, target, woke);
        k = p0_next(&r, t0, period, k, bvq_now_us(), nrel);
    }

    char path[160];
    snprintf(path, sizeof path, "/dev/shmem/ballast_p0_%s.csv", run_id);
    int fd = open(path, O_CREAT | O_EXCL | O_WRONLY, 0640);
    if (fd < 0) {
        fprintf(stderr, "p0stub: open %s: %s\n", path, strerror(errno));
        return 4;
    }
    FILE *f = fdopen(fd, "w");
    if (!f) {
        close(fd);
        return 4;
    }
    fprintf(f, "# p0stub (PROMPT 24 E2); latency_us = wake_us - release_us; release_us = t0 + k * period (CLOCK_MONOTONIC)\n");
    fprintf(f, "# run_id=%s\n# boot_id=%s\n# euid=%d\n# cpu=%ld\n# prio=%ld\n# placement=%s\n# mlockall=%s\n", run_id, boot,
            (int)geteuid(), cpu, prio, place, mlrc ? strerror(mlrc) : "EOK");
    fprintf(f, "# abilities=no procmgr_ability() call; started as euid %d with its default abilities (FIFO > 63 needs PROCMGR_AID_PRIORITY, A6)\n",
            (int)geteuid());
    fprintf(f, "# duration_s=%ld\n# period_us=%ld\n# lead_us=%ld\n# t0_us=%lld\n# releases=%lld\n# handled=%zu\n# skipped=%" PRIu64
               "\n# drops=%" PRIu64 "\n# stopped_by_signal=%d\n# sleep_error=%d\n",
            dur, period, lead, (long long)t0, (long long)nrel, r.n, r.skipped, r.drops, stop ? 1 : 0, sleep_err);
    fprintf(f, "# cps_syspage=%" PRIu64 "\n# clockperiod_rc=%d\n# clockperiod_nsec=%u\n", SYSPAGE_ENTRY(qtime)->cycles_per_sec, cprc,
            cp.nsec);
    fprintf(f, "k,release_us,wake_us,latency_us\n");
    for (size_t i = 0; i < r.n; i++)
        fprintf(f, "%lld,%lld,%lld,%lld\n", (long long)((rel[i] - t0) / period), (long long)rel[i], (long long)wake[i],
                (long long)(wake[i] - rel[i]));
    if (fclose(f)) {
        fprintf(stderr, "p0stub: write %s: %s\n", path, strerror(errno));
        return 4;
    }
    printf("p0stub done run=%s boot_id=%s euid=%d placement=%s releases=%lld handled=%zu skipped=%" PRIu64 " drops=%" PRIu64
           " sleep_error=%d output=%s\n",
           run_id, boot, (int)geteuid(), place, (long long)nrel, r.n, r.skipped, r.drops, sleep_err, path);
    return 0;
}
