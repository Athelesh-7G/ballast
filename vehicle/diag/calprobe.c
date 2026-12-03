/* vehicle/diag/calprobe.c: A8b calibration-repeatability probe (diagnostic; lka_steer is NOT changed).
 *   calprobe --params FILE --run-id ID --set NAME --reps R --exec-n N
 * Loads the same rendered parameter file as lka_steer (build/a8/a8.params: period_us, work_us, lka_cpu, lka_prio),
 * places itself like lka_steer (CPU lka_cpu, FIFO lka_prio, read back), locks memory, then R times:
 *   1. runs lka_steer's calibration code, copied VERBATIM between the BEGIN/END VERBATIM markers below
 *      (tests/scripts/test-calprobe-verbatim.sh proves the copy equals vehicle/lka_steer/lka_steer.c), which
 *      outputs work_iters and the three round medians;
 *   2. executes spin(work_iters) N times under the same pattern as lka_steer's cycle (absolute wake every period,
 *      then spin), timing each execution with the same clock (bvq_now_us, CLOCK_MONOTONIC).
 * So an unstable CALIBRATION (work_iters varies between repetitions) is separated from variable EXECUTION (the
 * duration of a fixed work_iters varies). Nothing is printed during the run. Output at the end (O_CREAT|O_EXCL):
 *   /dev/shmem/ballast_diag_<ID>_calprobe_<NAME>.csv       one row per repetition
 *   /dev/shmem/ballast_diag_<ID>_calprobe_<NAME>_exec.csv  every execution duration (R x N rows) */
#define _QNX_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/neutrino.h>
#include <time.h>
#include <unistd.h>

#include "../common/bv_lka.h"
#include "../common/bv_qnx.h"

static bv_params P;

/* BEGIN VERBATIM spin (vehicle/lka_steer/lka_steer.c) */
static volatile uint64_t sink;
static void spin(uint64_t n) {
    uint64_t a = 0;
    for (uint64_t i = 0; i < n; i++) {
        a += i * i;
        __asm__ volatile("" : "+r"(a)); /* keeps -O2 from folding the loop (A8 smoke run: calibration read 0 us) */
    }
    sink = a;
}
/* END VERBATIM spin */

static int64_t mono_ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000000LL + t.tv_nsec;
}

static int calibrate(uint64_t *iters_out, int64_t med_out[3]) {
/* BEGIN VERBATIM calibration (vehicle/lka_steer/lka_steer.c) */
    /* Calibrate the synthetic work under the run's own pattern (absolute wake every period, then spin):
     * 3 rounds x 10 periods, median duration per round, rescale. A back-to-back calibration predicted the
     * periodic cost badly (A8 first run set: 0.96-1.41 ms instead of 1.0 ms; superseded). */
    uint64_t work_iters = 2000000;
    int64_t calib_med[3] = {0, 0, 0};
    if (P.work_us > 0) {
        for (int round = 0; round < 3; round++) {
            int64_t dur[10], next = bv_lka_t0(bvq_now_us(), P.period_us, P.period_us);
            for (int k = 0; k < 10; k++) {
                bvq_sleep_until_us(next, NULL);
                int64_t a = bvq_now_us();
                spin(work_iters);
                dur[k] = bvq_now_us() - a;
                next += P.period_us;
            }
            for (int i = 1; i < 10; i++) for (int j = i; j > 0 && dur[j - 1] > dur[j]; j--) { int64_t t = dur[j]; dur[j] = dur[j - 1]; dur[j - 1] = t; }
            calib_med[round] = dur[4];
            if (calib_med[round] < 50) { fprintf(stderr, "lka_steer: work calibration invalid (median %lld us): refused\n", (long long)calib_med[round]); return 3; }
            work_iters = (uint64_t)((double)work_iters * (double)P.work_us / (double)calib_med[round]);
        }
    } else work_iters = 0;
    int64_t best = calib_med[2];
/* END VERBATIM calibration */
    (void)best;
    *iters_out = work_iters;
    med_out[0] = calib_med[0]; med_out[1] = calib_med[1]; med_out[2] = calib_med[2];
    return 0;
}

typedef struct { int64_t start_ns, end_ns; uint64_t iters; int64_t med[3]; int rc; } rep_row;

int main(int argc, char **argv) {
    const char *params = NULL, *run_id = NULL, *set = NULL;
    long reps = -1, exec_n = -1;
    for (int i = 1; i + 1 < argc; i += 2) {
        if (!strcmp(argv[i], "--params")) params = argv[i + 1];
        else if (!strcmp(argv[i], "--run-id")) run_id = argv[i + 1];
        else if (!strcmp(argv[i], "--set")) set = argv[i + 1];
        else if (!strcmp(argv[i], "--reps")) reps = atol(argv[i + 1]);
        else if (!strcmp(argv[i], "--exec-n")) exec_n = atol(argv[i + 1]);
        else { fprintf(stderr, "calprobe: unknown argument %s\n", argv[i]); return 2; }
    }
    if (argc % 2 == 0 || !params || !run_id || !set || reps < 1 || reps > 1000 || exec_n < 1 || exec_n > 100000) {
        fprintf(stderr, "usage: calprobe --params FILE --run-id ID --set NAME --reps R --exec-n N\n");
        return 2;
    }
    for (const char *s = run_id; *s; s++) if (!((*s >= 'A' && *s <= 'Z') || (*s >= 'a' && *s <= 'z') || (*s >= '0' && *s <= '9') || *s == '-' || *s == '_')) return 2;
    for (const char *s = set; *s; s++) if (!((*s >= 'A' && *s <= 'Z') || (*s >= 'a' && *s <= 'z') || (*s >= '0' && *s <= '9') || *s == '-' || *s == '_')) return 2;
    char sha[80], err[256], place[256];
    if (bvq_load_params(params, &P, sha, err, sizeof err)) { fprintf(stderr, "calprobe: params: %s\n", err); return 2; }
    if (bvq_place((int)P.lka_cpu, (int)P.lka_prio, place, sizeof place)) { fprintf(stderr, "calprobe: placement %s: refused\n", place); return 3; }
    int mlrc = bvq_lock_memory();
    rep_row *rr = calloc((size_t)reps, sizeof *rr);
    int64_t *ex = calloc((size_t)(reps * exec_n), sizeof *ex);
    if (!rr || !ex) { fprintf(stderr, "calprobe: no memory\n"); return 3; }
    bvq_pretouch(rr, (size_t)reps * sizeof *rr);
    bvq_pretouch(ex, (size_t)(reps * exec_n) * sizeof *ex);

    for (long k = 0; k < reps; k++) {
        rr[k].start_ns = mono_ns();
        rr[k].rc = calibrate(&rr[k].iters, rr[k].med);
        if (rr[k].rc == 0) {
            int64_t next = bv_lka_t0(bvq_now_us(), P.period_us, P.period_us);
            for (long j = 0; j < exec_n; j++) {
                bvq_sleep_until_us(next, NULL);
                int64_t a = bvq_now_us();
                spin(rr[k].iters);
                ex[k * exec_n + j] = bvq_now_us() - a;
                next += P.period_us;
            }
        }
        rr[k].end_ns = mono_ns();
    }

    char path[200];
    snprintf(path, sizeof path, "/dev/shmem/ballast_diag_%s_calprobe_%s.csv", run_id, set);
    int fd = open(path, O_CREAT | O_EXCL | O_WRONLY, 0640);
    FILE *f = fd >= 0 ? fdopen(fd, "w") : NULL;
    if (!f) { fprintf(stderr, "calprobe: open %s: %s\n", path, strerror(errno)); return 4; }
    fprintf(f, "# calprobe (A8b): calibration = lka_steer.c verbatim; execution = spin(work_iters) after an absolute wake each period\n");
    fprintf(f, "# run_id=%s\n# set=%s\n# placement=%s\n# mlockall=%s\n# config_sha256=%s\n# period_us=%lld\n# work_us=%lld\n# reps=%ld\n# exec_n=%ld\n",
            run_id, set, place, mlrc ? strerror(mlrc) : "EOK", sha, (long long)P.period_us, (long long)P.work_us, reps, exec_n);
    fprintf(f, "rep,start_ns,end_ns,calib_rc,work_iters,calib_med0_us,calib_med1_us,calib_med2_us\n");
    for (long k = 0; k < reps; k++)
        fprintf(f, "%ld,%lld,%lld,%d,%" PRIu64 ",%lld,%lld,%lld\n", k, (long long)rr[k].start_ns, (long long)rr[k].end_ns, rr[k].rc, rr[k].iters,
                (long long)rr[k].med[0], (long long)rr[k].med[1], (long long)rr[k].med[2]);
    if (fclose(f)) return 4;
    snprintf(path, sizeof path, "/dev/shmem/ballast_diag_%s_calprobe_%s_exec.csv", run_id, set);
    fd = open(path, O_CREAT | O_EXCL | O_WRONLY, 0640);
    f = fd >= 0 ? fdopen(fd, "w") : NULL;
    if (!f) { fprintf(stderr, "calprobe: open %s: %s\n", path, strerror(errno)); return 4; }
    fprintf(f, "rep,j,exec_us\n");
    for (long k = 0; k < reps; k++) if (rr[k].rc == 0) for (long j = 0; j < exec_n; j++) fprintf(f, "%ld,%ld,%lld\n", k, j, (long long)ex[k * exec_n + j]);
    if (fclose(f)) return 4;
    return 0;
}
