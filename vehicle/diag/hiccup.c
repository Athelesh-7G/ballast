/* vehicle/diag/hiccup.c: A8b guest hiccup detector (diagnostic; not part of the A8 harness).
 *   hiccup --run-id ID --cpu N --prio P --duration-s S --threshold-us T --capacity C --hist-bins B --tolerance X
 * Pins itself to guest CPU N (runmask + inherit, read back) at SCHED_FIFO P (read back), locks and pre-touches
 * memory, then spins reading ClockCycles() for S seconds. Every delta between consecutive reads that is larger
 * than T us (converted with the syspage cycles_per_sec) is recorded as a gap [c_(i-1), c_i] in a preallocated
 * array of C entries (overflow stops recording and counts drops); smaller deltas go into a 1-cycle histogram
 * (iteration cost). Nothing is printed during the run. At the end it writes
 *   /dev/shmem/ballast_diag_<ID>_hiccup_cpu<N>.csv   (O_CREAT|O_EXCL)
 * with a "# key=value" header (anchors, timebase check, tick facts, placement) and one row per gap, the gap placed
 * on the common CLOCK_MONOTONIC axis by this process's START anchor (hc_logic.h). Exit 0 = ran; 3 = placement
 * failed; 2 = usage; 4 = output failed. Timebase validity is reported in the file, never hidden. */
#define _QNX_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/neutrino.h>
#include <sys/syspage.h>
#include <time.h>
#include <unistd.h>
#include "../common/bv_qnx.h"
#include "hc_logic.h"

static volatile int stop;

static int64_t mono_ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000000LL + t.tv_nsec;
}

static void take_anchor(hc_anchor *a) {
    int64_t ta = mono_ns();
    uint64_t c = ClockCycles();
    int64_t tb = mono_ns();
    hc_anchor_from(ta, c, tb, a);
}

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
    long thr_us = arg_l(argc, argv, "--threshold-us", &ok), cap = arg_l(argc, argv, "--capacity", &ok), hbins = arg_l(argc, argv, "--hist-bins", &ok);
    double tol = -1;
    for (int i = 1; i + 1 < argc; i++) if (!strcmp(argv[i], "--tolerance")) tol = strtod(argv[i + 1], NULL);
    if (!ok || !run_id || cpu < 0 || cpu > 31 || prio < 1 || prio > 255 || dur < 1 || dur > 3600 || thr_us < 1 || cap < 1 || hbins < 1 || tol <= 0) {
        fprintf(stderr, "usage: hiccup --run-id ID --cpu N --prio P --duration-s S --threshold-us T --capacity C --hist-bins B --tolerance X\n");
        return 2;
    }
    for (const char *p = run_id; *p; p++) if (!((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '-' || *p == '_')) { fprintf(stderr, "hiccup: bad run id\n"); return 2; }

    char place[256];
    int prc = bvq_place((int)cpu, (int)prio, place, sizeof place);
    if (prc) { fprintf(stderr, "hiccup: placement failed: %s\n", place); return 3; }

    uint64_t cps = SYSPAGE_ENTRY(qtime)->cycles_per_sec;
    uint32_t qflags = SYSPAGE_ENTRY(qtime)->flags;
    uint32_t nsec_inc = SYSPAGE_ENTRY(qtime)->nsec_inc;
    struct _clockperiod cp = {0, 0};
    int cprc = ClockPeriod(CLOCK_REALTIME, NULL, &cp, 0);
    struct timespec res = {0, 0};
    int resrc = clock_getres(CLOCK_MONOTONIC, &res);

    hc_gap *g = calloc((size_t)cap, sizeof *g);
    uint64_t *hist = calloc((size_t)hbins, sizeof *hist);
    if (!g || !hist) { fprintf(stderr, "hiccup: allocation failed\n"); return 4; }
    int mlrc = bvq_lock_memory();
    bvq_pretouch(g, (size_t)cap * sizeof *g);
    bvq_pretouch(hist, (size_t)hbins * sizeof *hist);
    bvq_install_stop_handler(&stop);

    hc_rec r;
    uint64_t thr = hc_us_to_cycles((uint32_t)thr_us, cps);
    hc_rec_init(&r, g, (size_t)cap, hist, (size_t)hbins, thr);

    hc_anchor a0, a1;
    take_anchor(&a0);
    uint64_t c_end = a0.cycles + (uint64_t)dur * cps;
    uint64_t prev = ClockCycles();
    uint64_t first = prev;
    for (;;) {
        uint64_t c = ClockCycles();
        hc_rec_step(&r, prev, c);
        prev = c;
        if ((int64_t)(c - c_end) >= 0 || stop) break;
    }
    uint64_t last = prev;
    take_anchor(&a1);

    double rel = 0;
    int tb_valid = hc_timebase_check(&a0, &a1, cps, tol, &rel);
    double cps_meas = (a1.mono_ns > a0.mono_ns) ? (double)(a1.cycles - a0.cycles) * 1e9 / (double)(a1.mono_ns - a0.mono_ns) : 0;
    uint64_t imin = hc_rec_iter_min(&r), imed = hc_rec_iter_median(&r);

    char path[160];
    snprintf(path, sizeof path, "/dev/shmem/ballast_diag_%s_hiccup_cpu%ld.csv", run_id, cpu);
    int fd = open(path, O_CREAT | O_EXCL | O_WRONLY, 0640);
    if (fd < 0) { fprintf(stderr, "hiccup: open %s: %s\n", path, strerror(errno)); return 4; }
    FILE *f = fdopen(fd, "w");
    if (!f) { close(fd); return 4; }
    fprintf(f, "# hiccup detector (A8b); timebase: gap_ns = anchor_start_mono_ns + (cycles - anchor_start_cycles) * 1e9 / cps_syspage\n");
    fprintf(f, "# run_id=%s\n# cpu=%ld\n# prio=%ld\n# placement=%s\n# mlockall=%s\n", run_id, cpu, prio, place, mlrc ? strerror(mlrc) : "EOK");
    fprintf(f, "# duration_s=%ld\n# stopped_by_signal=%d\n# threshold_us=%ld\n# threshold_cycles=%" PRIu64 "\n# capacity=%ld\n# hist_bins=%ld\n", dur, stop ? 1 : 0, thr_us, thr, cap, hbins);
    fprintf(f, "# cps_syspage=%" PRIu64 "\n# qtime_flags=0x%x\n# qtime_global_clockcycles=%d\n# qtime_nsec_inc=%u\n", cps, qflags, (qflags & QTIME_FLAG_GLOBAL_CLOCKCYCLES) ? 1 : 0, nsec_inc);
    fprintf(f, "# clockperiod_rc=%d\n# clockperiod_nsec=%u\n# clockperiod_fract=%d\n# getres_rc=%d\n# getres_monotonic_ns=%lld\n", cprc, cp.nsec, cp.fract, resrc, (long long)res.tv_sec * 1000000000LL + res.tv_nsec);
    fprintf(f, "# anchor_start_mono_ns=%lld\n# anchor_start_cycles=%" PRIu64 "\n# anchor_start_err_ns=%lld\n", (long long)a0.mono_ns, a0.cycles, (long long)a0.err_ns);
    fprintf(f, "# anchor_end_mono_ns=%lld\n# anchor_end_cycles=%" PRIu64 "\n# anchor_end_err_ns=%lld\n", (long long)a1.mono_ns, a1.cycles, (long long)a1.err_ns);
    fprintf(f, "# loop_first_cycles=%" PRIu64 "\n# loop_last_cycles=%" PRIu64 "\n", first, last);
    fprintf(f, "# cps_measured=%.3f\n# timebase_rel_err=%.3e\n# timebase_tolerance=%.3e\n# timebase_valid=%d\n", cps_meas, rel, tol, tb_valid);
    fprintf(f, "# iterations=%" PRIu64 "\n# iter_min_cycles=%" PRIu64 "\n# iter_median_cycles=%" PRIu64 "\n# iter_hist_overflow=%" PRIu64 "\n", r.iters, imin, imed, r.hist_over);
    fprintf(f, "# iter_min_ns=%" PRIu64 "\n# iter_median_ns=%" PRIu64 "\n", imin == UINT64_MAX ? 0 : hc_cyc_to_ns(imin, cps), imed == UINT64_MAX ? 0 : hc_cyc_to_ns(imed, cps));
    fprintf(f, "# gaps=%zu\n# drops=%" PRIu64 "\n", r.n, r.drops);
    fprintf(f, "idx,c0,c1,len_cycles,gap_start_ns,gap_end_ns,len_ns\n");
    for (size_t i = 0; i < r.n; i++) {
        int64_t s = hc_conv(g[i].c0, &a0, cps), e = hc_conv(g[i].c1, &a0, cps);
        fprintf(f, "%zu,%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%lld,%lld,%lld\n", i, g[i].c0, g[i].c1, g[i].c1 - g[i].c0, (long long)s, (long long)e, (long long)(e - s));
    }
    if (fclose(f)) { fprintf(stderr, "hiccup: write %s: %s\n", path, strerror(errno)); return 4; }
    return 0;
}
