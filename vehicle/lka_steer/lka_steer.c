/* lka_steer: Lane Keeping Assist steering controller (plan §4A.1-§4A.3), evolved from the gate's crit
 * (vehicle/lka_steer/crit.c, unchanged): absolute 10 ms schedule, calibrated synthetic work of work_us
 * per cycle (crit's ~1 ms load profile), then the controller and one command into the SPSC ring.
 * CPU 1, FIFO 60. Never waits on a peer after t0. docs/VEHICLE_HARNESS.md section 6.
 * Test builds (-DBV_TEST_BUILD) add --inject-dup-at N, --inject-dec-at N, --inject-late-at N. */
#define _QNX_SOURCE
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/neutrino.h>
#include <time.h>
#include <unistd.h>

#include "../common/bv_lka.h"
#include "../common/bv_model.h"
#include "../common/bv_qnx.h"
#include "../common/bv_tring.h"
#include "../common/bv_rec.h"

enum { CODE_CMD = 1 };
static volatile int stop;
static volatile uint64_t sink;
static void spin(uint64_t n) {
    uint64_t a = 0;
    for (uint64_t i = 0; i < n; i++) {
        a += i * i;
        __asm__ volatile("" : "+r"(a)); /* keeps -O2 from folding the loop (A8 smoke run: calibration read 0 us) */
    }
    sink = a;
}
static int64_t clk(void *c) { (void)c; return bvq_now_us(); }

int main(int argc, char **argv) {
    int tele_on = bv_tele_flag(&argc, argv); /* P-A10-1: strips --no-tele-ring before the pair parser */
    const char *params_path = NULL, *run_id = NULL;
    int64_t duration_s = -1, inj_dup = -1, inj_dec = -1, inj_late = -1;
    for (int i = 1; i + 1 < argc; i += 2) {
        if (!strcmp(argv[i], "--params")) params_path = argv[i + 1];
        else if (!strcmp(argv[i], "--run-id")) run_id = argv[i + 1];
        else if (!strcmp(argv[i], "--duration-s")) duration_s = atoll(argv[i + 1]);
#ifdef BV_TEST_BUILD
        else if (!strcmp(argv[i], "--inject-dup-at")) inj_dup = atoll(argv[i + 1]);
        else if (!strcmp(argv[i], "--inject-dec-at")) inj_dec = atoll(argv[i + 1]);
        else if (!strcmp(argv[i], "--inject-late-at")) inj_late = atoll(argv[i + 1]);
#endif
        else { fprintf(stderr, "lka_steer: unknown argument %s\n", argv[i]); return 2; }
    }
    if (argc % 2 == 0 || !params_path || !run_id || duration_s < 1 || bv_run_id_valid(run_id)) {
        fprintf(stderr, "usage: lka_steer --params FILE --run-id ID --duration-s N [--no-tele-ring]\n");
        return 2;
    }
    bv_params P;
    char sha[80], err[256], place_msg[256];
    if (bvq_load_params(params_path, &P, sha, err, sizeof err)) { fprintf(stderr, "lka_steer: params: %s\n", err); return 2; }
    if (duration_s > P.max_duration_s) { fprintf(stderr, "lka_steer: duration > max_duration_s\n"); return 2; }
    int64_t ncycles = bv_rec_rows_needed(duration_s * 1000000, P.period_us, 0);
    if (bv_rec_check_capacity(P.lka_rec_cap, ncycles)) { fprintf(stderr, "lka_steer: record capacity %lld < %lld rows needed: refused\n", (long long)P.lka_rec_cap, (long long)ncycles); return 2; }

    if (bvq_place((int)P.lka_cpu, (int)P.lka_prio, place_msg, sizeof place_msg)) { fprintf(stderr, "lka_steer: placement %s: refused\n", place_msg); return 3; }
    int mlock_rc = bvq_lock_memory();
    char boot_id[40];
    bvq_boot_id(boot_id);
    bv_lka_row *rows = malloc((size_t)P.lka_rec_cap * sizeof *rows);
    if (!rows) { fprintf(stderr, "lka_steer: no memory\n"); return 3; }
    bvq_pretouch(rows, (size_t)P.lka_rec_cap * sizeof *rows);
    bv_rec rec;
    bv_rec_init(&rec, rows, sizeof *rows, (size_t)P.lka_rec_cap);
    /* P-A10-1 telemetry ring: created and mapped at startup only; failure is loud */
    bv_tring *TR = NULL;
    if (tele_on && bvq_tring_create("/ballast_tele_lka", BV_TRING_DEFAULT_CAP, BV_TSRC_LKA, 1, boot_id, run_id, &TR, err, sizeof err)) {
        fprintf(stderr, "lka_steer: telemetry ring: %s\n", err); return 7;
    }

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

    bv_region *R;
    if (bvq_region_attach(&R, (uint32_t)P.ring_capacity, P.region_attach_timeout_us, err, sizeof err)) { fprintf(stderr, "lka_steer: %s\n", err); return 4; }
    bvq_install_stop_handler(&stop);
    /* startup barrier: plant state present and gw alive with its channel (bounded) */
    bv_act_state as;
    bv_plant_state ps;
    int64_t wend = bvq_now_us() + P.attach_timeout_us;
    while (!(bv_sec_alive(&R->act) && bv_sec_read(&R->act, &as, sizeof as, BV_SEQ_RETRIES, NULL) == BV_READ_OK &&
             bv_sec_read(&R->plant, &ps, sizeof ps, BV_SEQ_RETRIES, NULL) == BV_READ_OK)) {
        if (bvq_now_us() >= wend || stop) { fprintf(stderr, "lka_steer: gw/plant not ready within attach_timeout\n"); return 4; }
        struct timespec d = {.tv_sec = 0, .tv_nsec = 1000000};
        nanosleep(&d, NULL);
    }
    int coid = ConnectAttach(0, (pid_t)as.gw_pid, (int)as.gw_chid, _NTO_SIDE_CHANNEL, 0);
    if (coid < 0) { fprintf(stderr, "lka_steer: ConnectAttach to gw pid %lld chid %lld: %s\n", (long long)as.gw_pid, (long long)as.gw_chid, strerror(errno)); return 4; }

    bv_lka_status st;
    memset(&st, 0, sizeof st);
    st.t0_us = bv_lka_t0(bvq_now_us(), P.start_lead_us, P.period_us);
    st.period_us = P.period_us;
    st.cycle = -1;
    st.final_cycle = ncycles - 1;
    bv_sec_write(&R->lka, &st, sizeof st);
    bv_sec_set_alive(&R->lka, 1);
    atomic_store_explicit(&R->ring.alive, 1, memory_order_release);

    double last_delta = 0.0;
    int64_t pulse_err = 0, stale = 0, inactive = 0;
    for (int64_t c = 0; c < ncycles && !stop; c++) {
        int64_t release = st.t0_us + c * P.period_us;
        if (bvq_sleep_until_us(release, &stop)) break;
        int64_t woke = bvq_now_us();
        uint64_t pg = 0;
        int prc = bv_sec_read(&R->plant, &ps, sizeof ps, BV_SEQ_RETRIES, &pg);
        bv_lka_out o;
        bv_lka_decide(&P, prc, &ps, woke, last_delta, &o);
        spin(work_iters);
        last_delta = o.delta;
        if (o.flags & BV_CMDF_STALE_PLANT) stale++;
        if (o.flags & BV_CMDF_INACTIVE) inactive++;
        int injected = 0;
#ifdef BV_TEST_BUILD
        if (c == inj_late) { injected = 1; while (bvq_now_us() <= release + P.deadline_us + 1000) {} }
#endif
        int64_t finished = bvq_now_us();
        bv_cmd cmd;
        memset(&cmd, 0, sizeof cmd);
        cmd.cmd_seq = (uint32_t)(c + 1);
        cmd.flags = o.flags | (injected ? BV_CMDF_INJECTED : 0);
        cmd.cycle = c;
        cmd.release_us = release;
        cmd.delta_lka = o.delta;
        cmd.plant_age_seen_us = o.plant_age_us;
        int64_t visible = -1, post = -1;
        uint64_t slot = 0;
        int full = bv_ring_push(&R->ring, &cmd, clk, NULL, &visible, &slot) == BV_RING_FULL;
        if (!full) {
            post = bvq_now_us();
            bv_ring_set_post(&R->ring, slot, post);
            if (MsgSendPulse(coid, -1, CODE_CMD, (int)(c & 0x7fffffff)) == -1) pulse_err++;
        } else st.cmd_lost++;
#ifdef BV_TEST_BUILD
        if (c == inj_dup && !full) { /* the same entry again (same cmd_seq) */
            injected = 1;
            if (bv_ring_push(&R->ring, &cmd, clk, NULL, NULL, NULL) == BV_RING_OK) MsgSendPulse(coid, -1, CODE_CMD, 0);
        }
        if (c == inj_dec && !full && c >= 1) { /* an entry with a decreasing cmd_seq (that of cycle c-1) */
            injected = 1;
            bv_cmd d = cmd;
            d.cmd_seq = (uint32_t)c;
            d.cycle = c - 1;
            d.release_us = release - P.period_us;
            d.flags |= BV_CMDF_INJECTED;
            if (bv_ring_push(&R->ring, &d, clk, NULL, NULL, NULL) == BV_RING_OK) MsgSendPulse(coid, -1, CODE_CMD, 0);
        }
#endif
        st.cycle = c;
        st.heartbeat++;
        bv_sec_write(&R->lka, &st, sizeof st);
        bv_lka_row *r = bv_rec_next(&rec);
        if (r) {
            r->ts_us = woke;
            r->cycle = c;
            r->release_us = release;
            r->compute_us = finished - release;
            r->cmd_seq = cmd.cmd_seq;
            r->flags = o.flags;
            r->visible_us = visible;
            r->post_publish_us = post;
            r->cmd_lost = st.cmd_lost;
            r->plant_age_us = o.plant_age_us;
            r->delta = o.delta;
            r->ring_full = full;
            r->injected = injected;
        }
        /* P-A10-1: publish AFTER the completion timestamp (finished), the command push and pulse, and the record store */
        if (TR) {
            bv_tele_fn tf = {.ts_us = woke, .cycle = c, .release_us = release, .compute_us = finished - release, .response_us = -1,
                             .cmd_seq = cmd.cmd_seq, .fn = BV_TSRC_LKA, .late = -1, .warn = -1};
            bv_tring_publish(TR, &tf, sizeof tf);
        }
    }
    st.done = 1;
    bv_sec_write(&R->lka, &st, sizeof st);
    bv_sec_set_alive(&R->lka, 0);
    ConnectDetach(coid);

    size_t cap = rec.n * 256 + 512;
    char *csv = malloc(cap), line[512];
    size_t off = strlen(BV_LKA_CSV_HEADER);
    memcpy(csv, BV_LKA_CSV_HEADER, off);
    int fmt_err = 0;
    for (size_t i = 0; i < rec.n; i++) {
        int k = bv_csv_lka(line, sizeof line, run_id, boot_id, bv_rec_at(&rec, i));
        if (k < 0 || off + (size_t)k >= cap) { fmt_err++; continue; }
        memcpy(csv + off, line, (size_t)k);
        off += (size_t)k;
    }
    char path[256];
    snprintf(path, sizeof path, "%s%s_lka_steer.csv", BV_CSV_PREFIX, run_id);
    int wrc = bvq_write_excl(path, csv, off);
    char meta[2048];
    int mk = snprintf(meta, sizeof meta,
                      "process=lka_steer\nrun_id=%s\nboot_id=%s\nconfig_sha256=%s\nplacement=%s\nmlockall=%s\nt0_us=%lld\ncycles_planned=%lld\n"
                      "rows=%zu\ndrops=%llu\ncomplete=%d\nformat_errors=%d\nwork_us=%lld\nwork_iters=%llu\ncalib_round_medians_us=%lld,%lld,%lld\ncmd_lost=%lld\n"
                      "pulse_errors=%lld\nstale_cycles=%lld\ninactive_cycles=%lld\ninject_dup_at=%lld\ninject_dec_at=%lld\ninject_late_at=%lld\n"
                      "test_build=%d\nstopped_by_signal=%d\ncsv_write=%s\ntele_ring=%d\n",
                      run_id, boot_id, sha, place_msg, mlock_rc ? strerror(mlock_rc) : "EOK", (long long)st.t0_us, (long long)ncycles, rec.n,
                      (unsigned long long)rec.drops, bv_rec_complete(&rec) && !fmt_err && (int64_t)rec.n == ncycles, fmt_err, (long long)P.work_us,
                      (unsigned long long)work_iters, (long long)calib_med[0], (long long)calib_med[1], (long long)best, (long long)st.cmd_lost, (long long)pulse_err, (long long)stale,
                      (long long)inactive, (long long)inj_dup, (long long)inj_dec, (long long)inj_late,
#ifdef BV_TEST_BUILD
                      1,
#else
                      0,
#endif
                      stop ? 1 : 0, wrc ? strerror(wrc) : "EOK", tele_on);
    snprintf(path, sizeof path, "%s%s_lka_steer.meta", BV_CSV_PREFIX, run_id);
    int mrc = bvq_write_excl(path, meta, (size_t)mk);
    printf("lka_steer: rows=%zu cmd_lost=%lld stale=%lld pulse_errors=%lld csv=%s meta=%s\n", rec.n, (long long)st.cmd_lost, (long long)stale,
           (long long)pulse_err, wrc ? strerror(wrc) : "ok", mrc ? strerror(mrc) : "ok");
    bvq_region_unmap(R);
    return (wrc || mrc) ? 5 : 0;
}
