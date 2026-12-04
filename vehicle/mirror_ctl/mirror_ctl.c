/* vehicle/mirror_ctl/mirror_ctl.c: the comfort function (A10; plan §4A.1, §5.2, §5.3). Native root process.
 *   mirror_ctl --cpu N --run-id ID --duration-s S [--prio 50] [--period-us 50000] [--deadline-us 40000]
 *              [--warn-us 30000] [--work-us 1000] [--start-lead-us 200000] [--out PATH] [--no-tele-ring]
 *              [--params a8.params | --status off]
 * Startup (fail loud, non-zero exit): SCHED_FIFO --prio and runmask of --cpu, both read back (bvq_place; exit 3 on any
 * mismatch, the readback line printed); memory locked; record array preallocated; telemetry ring /ballast_tele_mirror
 * created (P-A10-1; exit 7 on failure). The CPU always comes from --cpu (never hard-coded).
 * Loop: absolute periodic releases (clock_nanosleep TIMER_ABSTIME via bvq_sleep_until_us); each cycle runs the work
 * part: one period of the one-axis mirror model (angle follows the commanded rate, 30 deg/s, +-30 deg) integrated in
 * `substeps` steps, substeps set by an in-run self-calibration (lka_steer style: 3 rounds x 10 periods, median,
 * rescale to --work-us [ASSUMPTION ~1 ms]); the work never reads the clock. Per cycle (integer µs, §5.3):
 * compute_us = response_us = finished - release; work_us = finished - woke; late = response > deadline;
 * warn = response > warn; cmd_seq = cycle + 1. The row is stored first, then published to the ring.
 * Status (A11; plan §5.1, §483; F-05b evidence source): unless --status off, mirror_ctl attaches the harness region
 * (bvq_region_attach with --params; exit 4 on failure) and writes section 6 (bv_mirror_status: heartbeat +1 per
 * cycle, last release/completion/response, cumulative late/warn, state) with the bv_sec seqlock, AFTER the completion
 * stamp, the row store and the ring publish; alive 1 while running, DONE + alive 0 at the orderly end.
 * Output at the end: <out or /dev/shmem/ballast_run_<id>_mirror_ctl.csv> and <same>.meta (O_EXCL). */
#define _QNX_SOURCE
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../common/bv_qnx.h"
#include "../common/bv_rec.h"
#include "../common/bv_status.h"
#include "../common/bv_tring.h"
#include "mc_logic.h"

typedef struct {
    int64_t ts_us, cycle, release_us, woke_us, finished_us, compute_us, response_us, work_us;
    uint32_t cmd_seq;
    int32_t late, warn;
    double angle_deg;
} mc_row;

static volatile int stop;

int main(int argc, char **argv) {
    int tele_on = bv_tele_flag(&argc, argv); /* P-A10-1 */
    mc_cfg C;
    char err[256], place_msg[256];
    if (mc_parse_args(argc, argv, &C, err, sizeof err)) {
        fprintf(stderr, "mirror_ctl: %s\nusage: mirror_ctl --cpu N --run-id ID --duration-s S [--prio P] [--period-us U] [--deadline-us U] [--warn-us U] [--work-us U] [--start-lead-us U] [--out PATH] [--no-tele-ring] [--params a8.params | --status off]\n", err);
        return 2;
    }
    if (bvq_place(C.cpu, C.prio, place_msg, sizeof place_msg)) { fprintf(stderr, "mirror_ctl: placement %s: refused\n", place_msg); return 3; }
    printf("mirror_ctl: placement %s\n", place_msg);
    int mlock_rc = bvq_lock_memory();
    char boot_id[40];
    bvq_boot_id(boot_id);
    int64_t ncycles = C.duration_s * 1000000 / C.period_us;
    mc_row *rows = malloc((size_t)(ncycles + 8) * sizeof *rows);
    if (!rows) { fprintf(stderr, "mirror_ctl: no memory\n"); return 3; }
    bvq_pretouch(rows, (size_t)(ncycles + 8) * sizeof *rows);
    bv_rec rec;
    bv_rec_init(&rec, rows, sizeof *rows, (size_t)(ncycles + 8));
    bv_tring *TR = NULL;
    if (tele_on && bvq_tring_create("/ballast_tele_mirror", BV_TRING_DEFAULT_CAP, BV_TSRC_MIRROR, 1, boot_id, C.run_id, &TR, err, sizeof err)) {
        fprintf(stderr, "mirror_ctl: telemetry ring: %s\n", err); return 7;
    }
    bv_region *R = NULL; /* A11: status section 6 */
    if (C.status) {
        bv_params P;
        char sha[80];
        if (bvq_load_params(C.params, &P, sha, err, sizeof err)) { fprintf(stderr, "mirror_ctl: params: %s\n", err); return 2; }
        if (bvq_region_attach(&R, (uint32_t)P.ring_capacity, P.region_attach_timeout_us, err, sizeof err)) { fprintf(stderr, "mirror_ctl: %s\n", err); return 4; }
    }
    bvq_install_stop_handler(&stop);

    /* in-run self-calibration of the work part (lka_steer style) */
    uint64_t substeps = 20000;
    int64_t med[3] = {0, 0, 0};
    double angle = 0.0;
    for (int round = 0; round < 3 && !stop; round++) {
        int64_t dur[10], next = mc_t0(bvq_now_us(), C.period_us, C.period_us);
        for (int k = 0; k < 10; k++) {
            bvq_sleep_until_us(next, NULL);
            int64_t a = bvq_now_us();
            angle = mc_mirror_period(angle, 30.0, C.period_us, 30.0, substeps);
            dur[k] = bvq_now_us() - a;
            next += C.period_us;
        }
        med[round] = mc_median10(dur);
        if (med[round] < 20) { fprintf(stderr, "mirror_ctl: work calibration invalid (median %lld us): refused\n", (long long)med[round]); return 3; }
        substeps = mc_rescale(substeps, C.work_us, med[round]);
    }

    mc_counters M;
    mc_counters_init(&M, 20, 2);
    angle = 0.0;
    int64_t t0 = mc_t0(bvq_now_us(), C.start_lead_us, C.period_us);
    bv_mirror_status MS;
    bv_mirror_status_init(&MS, t0, C.period_us);
    if (R) { bv_sec_set_alive(&R->mirror, 1); bv_sec_write(&R->mirror, &MS, sizeof MS); }
    for (int64_t k = 0; k < ncycles && !stop; k++) {
        int64_t release = mc_release(t0, C.period_us, k);
        if (bvq_sleep_until_us(release, &stop)) break;
        int64_t woke = bvq_now_us();
        angle = mc_mirror_period(angle, mc_command_rate(k, 30.0), C.period_us, 30.0, substeps);
        int64_t finished = bvq_now_us();
        int64_t response = finished - release;
        int late, warn;
        mc_classify(response, C.deadline_us, C.warn_us, &late, &warn);
        mc_counters_add(&M, late, warn);
        mc_row *r = bv_rec_next(&rec);
        if (r) {
            r->ts_us = woke; r->cycle = k; r->release_us = release; r->woke_us = woke; r->finished_us = finished;
            r->compute_us = response; r->response_us = response; r->work_us = finished - woke;
            r->cmd_seq = (uint32_t)(k + 1); r->late = late; r->warn = warn; r->angle_deg = angle;
        }
        /* P-A10-1: publish AFTER the completion timestamp and the record store */
        if (TR) {
            bv_tele_fn tf = {.ts_us = woke, .cycle = k, .release_us = release, .compute_us = response, .response_us = response,
                             .cmd_seq = (uint32_t)(k + 1), .fn = BV_TSRC_MIRROR, .late = late, .warn = warn};
            bv_tring_publish(TR, &tf, sizeof tf);
        }
        /* A11: status section AFTER the completion stamp, the row store and the ring publish */
        if (R) {
            bv_mirror_status_update(&MS, k, release, finished, late, warn);
            bv_sec_write(&R->mirror, &MS, sizeof MS);
        }
    }
    if (R) { bv_mirror_status_finish(&MS); bv_sec_write(&R->mirror, &MS, sizeof MS); bv_sec_set_alive(&R->mirror, 0); bvq_region_unmap(R); }

    /* after the run: CSV + meta (allocation and I/O allowed from here on) */
    size_t cap = rec.n * 256 + 512, off = 0;
    char *csv = malloc(cap);
    static const char H[] = "run_id,boot_id,ts_us,cycle,release_us,woke_us,finished_us,compute_us,response_us,work_us,cmd_seq,late,warn,angle_deg\n";
    off = (size_t)snprintf(csv, cap, "%s", H);
    for (size_t i = 0; i < rec.n; i++) {
        const mc_row *r = bv_rec_at(&rec, i);
        off += (size_t)snprintf(csv + off, cap - off, "%s,%s,%lld,%lld,%lld,%lld,%lld,%lld,%lld,%lld,%u,%d,%d,%.6f\n", C.run_id, boot_id,
                                (long long)r->ts_us, (long long)r->cycle, (long long)r->release_us, (long long)r->woke_us, (long long)r->finished_us,
                                (long long)r->compute_us, (long long)r->response_us, (long long)r->work_us, r->cmd_seq, r->late, r->warn, r->angle_deg);
    }
    char path[300], mpath[310];
    if (C.out) snprintf(path, sizeof path, "%s", C.out);
    else snprintf(path, sizeof path, "%s%s_mirror_ctl.csv", BV_CSV_PREFIX, C.run_id);
    int wrc = bvq_write_excl(path, csv, off);
    snprintf(mpath, sizeof mpath, "%s.meta", path);
    char meta[2048];
    int mk = snprintf(meta, sizeof meta,
                      "process=mirror_ctl\nrun_id=%s\nboot_id=%s\nplacement=%s\nmlockall=%s\nt0_us=%lld\ncycles_planned=%lld\nrows=%zu\ndrops=%llu\n"
                      "complete=%d\nperiod_us=%lld\ndeadline_us=%lld\nwarn_us=%lld\nwork_us_target=%lld\nsubsteps=%llu\ncalib_round_medians_us=%lld,%lld,%lld\n"
                      "late=%lld\nwarn=%lld\nwindows=%lld\nmax_late_per_window=%lld\nwindows_over_budget=%lld\nstopped_by_signal=%d\ncsv_write=%s\ntele_ring=%d\nstatus_section=%d\nstatus_heartbeat=%lld\n",
                      C.run_id, boot_id, place_msg, mlock_rc ? strerror(mlock_rc) : "EOK", (long long)t0, (long long)ncycles, rec.n,
                      (unsigned long long)rec.drops, bv_rec_complete(&rec) && (int64_t)rec.n == ncycles, (long long)C.period_us, (long long)C.deadline_us,
                      (long long)C.warn_us, (long long)C.work_us, (unsigned long long)substeps, (long long)med[0], (long long)med[1], (long long)med[2],
                      (long long)M.late, (long long)M.warn, (long long)M.windows, (long long)M.max_win_late, (long long)M.windows_over_budget, stop ? 1 : 0,
                      wrc ? strerror(wrc) : "EOK", tele_on, C.status, (long long)MS.heartbeat);
    int mrc = bvq_write_excl(mpath, meta, (size_t)mk);
    printf("mirror_ctl: rows=%zu late=%lld warn=%lld csv=%s meta=%s\n", rec.n, (long long)M.late, (long long)M.warn, wrc ? strerror(wrc) : "ok", mrc ? strerror(mrc) : "ok");
    return (wrc || mrc) ? 5 : 0;
}
