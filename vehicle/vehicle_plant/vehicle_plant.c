/* vehicle_plant: the consequence twin (plan §4A.3). Creates and owns the shared region, wakes every
 * wake_us on an absolute timer, integrates the model, publishes state and mode. Illustrative consequence
 * model; simplified kinematics; lane-assist contribution only; no driver model; not validated vehicle
 * dynamics. docs/VEHICLE_HARNESS.md. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../common/bv_mode.h"
#include "../common/bv_model.h"
#include "../common/bv_qnx.h"
#include "../common/bv_tring.h"
#include "../common/bv_rec.h"

static volatile int stop;

int main(int argc, char **argv) {
    int tele_on = bv_tele_flag(&argc, argv); /* P-A10-1: strips --no-tele-ring before the pair parser */
    const char *params_path = NULL, *run_id = NULL;
    int64_t duration_s = -1;
    for (int i = 1; i + 1 < argc; i += 2) {
        if (!strcmp(argv[i], "--params")) params_path = argv[i + 1];
        else if (!strcmp(argv[i], "--run-id")) run_id = argv[i + 1];
        else if (!strcmp(argv[i], "--duration-s")) duration_s = atoll(argv[i + 1]);
        else { fprintf(stderr, "vehicle_plant: unknown argument %s\n", argv[i]); return 2; }
    }
    if (argc % 2 == 0 || !params_path || !run_id || duration_s < 1 || bv_run_id_valid(run_id)) {
        fprintf(stderr, "usage: vehicle_plant --params FILE --run-id ID --duration-s N [--no-tele-ring]\n");
        return 2;
    }
    bv_params P;
    char sha[80], err[256], place_msg[256];
    if (bvq_load_params(params_path, &P, sha, err, sizeof err)) { fprintf(stderr, "vehicle_plant: params: %s\n", err); return 2; }
    if (duration_s > P.max_duration_s) { fprintf(stderr, "vehicle_plant: duration %lld s > max_duration_s %lld\n", (long long)duration_s, (long long)P.max_duration_s); return 2; }
    int64_t run_us = duration_s * 1000000 + P.attach_timeout_us + P.start_lead_us + P.end_grace_us;
    int64_t need = bv_rec_rows_needed(run_us, P.wake_us, 0);
    if (bv_rec_check_capacity(P.plant_rec_cap, need)) { fprintf(stderr, "vehicle_plant: record capacity %lld < %lld rows needed: refused\n", (long long)P.plant_rec_cap, (long long)need); return 2; }

    if (bvq_place((int)P.plant_cpu, (int)P.plant_prio, place_msg, sizeof place_msg)) { fprintf(stderr, "vehicle_plant: placement %s: refused\n", place_msg); return 3; }
    int mlock_rc = bvq_lock_memory();
    char boot_id[40];
    bvq_boot_id(boot_id);
    bv_plant_row *rows = malloc((size_t)P.plant_rec_cap * sizeof *rows);
    if (!rows) { fprintf(stderr, "vehicle_plant: no memory for records\n"); return 3; }
    bvq_pretouch(rows, (size_t)P.plant_rec_cap * sizeof *rows);
    bv_rec rec;
    bv_rec_init(&rec, rows, sizeof *rows, (size_t)P.plant_rec_cap);
    /* P-A10-1 telemetry ring: created and mapped at startup only; failure is loud */
    bv_tring *TR = NULL;
    if (tele_on && bvq_tring_create("/ballast_tele_plant", BV_TRING_DEFAULT_CAP, BV_TSRC_PLANT, 1, boot_id, run_id, &TR, err, sizeof err)) {
        fprintf(stderr, "vehicle_plant: telemetry ring: %s\n", err); return 7;
    }

    bv_region *R;
    if (bvq_region_create(&R, (uint32_t)P.ring_capacity, err, sizeof err)) { fprintf(stderr, "vehicle_plant: %s\n", err); return 4; }
    bvq_install_stop_handler(&stop);

    bv_mode_state ms;
    bv_mode_init(&ms, P.initial_mode);
    int64_t t_start = bvq_now_us();
    bv_plant pl;
    bv_plant_init(&pl, t_start);
    int64_t act_unavail = 0, act_invalid = 0, mode_unavail = 0, lag_events = 0, max_lag_us = 0, skipped_wakes = 0;
    bv_plant_state out;
    memset(&out, 0, sizeof out);
    bv_sec_set_alive(&R->plant, 1);
    int64_t next = t_start, end = t_start + run_us;
    for (;;) {
        int64_t now = bvq_now_us();
        bv_mode_req mr;
        uint64_t mg = 0;
        int mrc = bv_sec_read(&R->mode, &mr, sizeof mr, BV_SEQ_RETRIES, &mg);
        if (mrc == BV_READ_UNAVAILABLE) mode_unavail++;
        bv_mode_apply(&ms, mrc, mg, &mr);
        bv_act_state as;
        int arc = bv_sec_read(&R->act, &as, sizeof as, BV_SEQ_RETRIES, NULL);
        double delta = 0.0; /* [ASSUMPTION] no actuator value yet / unreadable -> 0, counted */
        if (arc == BV_READ_OK) delta = as.applied_delta;
        else if (arc == BV_READ_INVALID) act_invalid++;
        else act_unavail++;
        double v = ms.mode == BV_MODE_DRIVE ? P.v_mps : 0.0;
        bv_plant_advance(&pl, &P, now, v, delta);
        if (pl.lag) { lag_events++; if (pl.lag_us > max_lag_us) max_lag_us = pl.lag_us; }
        out.plant_ts_us = pl.sim_us;
        out.e_y = pl.x.e_y;
        out.e_psi = pl.x.e_psi;
        out.s = pl.x.s;
        out.v = v;
        out.delta_applied = bv_clamp_delta(&P, delta);
        out.plant_lag = pl.lag;
        out.lag_us = pl.lag_us;
        out.mode = ms.mode;
        out.mode_seq = ms.mode_seq;
        out.e_y_dot = v * sin(pl.x.e_psi);
        bv_sec_write(&R->plant, &out, sizeof out);
        bv_plant_row *r = bv_rec_next(&rec);
        if (r) {
            r->ts_us = bvq_now_us();
            r->plant_ts_us = out.plant_ts_us;
            r->e_y = out.e_y;
            r->e_psi = out.e_psi;
            r->s = out.s;
            r->delta_applied = out.delta_applied;
            r->e_y_dot = out.e_y_dot;
            r->v = v;
            r->plant_lag = (int32_t)pl.lag;
            r->mode = (int32_t)ms.mode;
            r->lag_us = pl.lag_us;
            r->substeps = pl.substeps_last;
            r->act_read = arc;
            r->mode_read = mrc;
        }
        next += P.wake_us;
        int64_t after = bvq_now_us();
        while (next <= after) { next += P.wake_us; skipped_wakes++; } /* no catch-up burst: the integrator covers the gap */
        /* P-A10-1: publish AFTER the state write, the record store and this iteration's skip decision (A11: publication
         * cannot influence skipped_wakes); before the end-of-run check so the last iteration still publishes */
        if (TR) {
            bv_tele_plant tp = {.ts_us = r ? r->ts_us : now, .plant_ts_us = out.plant_ts_us, .e_y = out.e_y, .e_psi = out.e_psi, .s = out.s,
                                .delta_applied = out.delta_applied, .tlc_ms = bv_tlc_ms(&P, out.e_y, out.e_y_dot), .plant_lag = (int32_t)pl.lag,
                                .mode = (int32_t)ms.mode};
            bv_tring_publish(TR, &tp, sizeof tp);
        }
        if (next >= end || stop) break;
        if (bvq_sleep_until_us(next, &stop)) break;
    }
    bv_sec_set_alive(&R->plant, 0);

    /* after the run: CSV + meta (allocation and I/O allowed from here on) */
    size_t cap = rec.n * 320 + 512;
    char *csv = malloc(cap), line[512];
    size_t off = 0;
    memcpy(csv, BV_PLANT_CSV_HEADER, strlen(BV_PLANT_CSV_HEADER));
    off = strlen(BV_PLANT_CSV_HEADER);
    int fmt_err = 0;
    for (size_t i = 0; i < rec.n; i++) {
        bv_plant_row *r = bv_rec_at(&rec, i);
        int k = bv_csv_plant(line, sizeof line, run_id, boot_id, bv_tlc_ms(&P, r->e_y, r->e_y_dot), r);
        if (k < 0 || off + (size_t)k >= cap) { fmt_err++; continue; }
        memcpy(csv + off, line, (size_t)k);
        off += (size_t)k;
    }
    char path[256];
    snprintf(path, sizeof path, "%s%s_vehicle_plant.csv", BV_CSV_PREFIX, run_id);
    int wrc = bvq_write_excl(path, csv, off);
    char meta[2048];
    int mk = snprintf(meta, sizeof meta,
                      "process=vehicle_plant\nrun_id=%s\nboot_id=%s\nconfig_sha256=%s\nplacement=%s\nmlockall=%s\nrows=%zu\ndrops=%llu\n"
                      "complete=%d\nformat_errors=%d\nlag_events=%lld\nmax_lag_us=%lld\nact_invalid=%lld\nact_unavailable=%lld\n"
                      "mode_unavailable=%lld\nmode_rejected=%lld\nmode_seq=%lld\nskipped_wakes=%lld\nstopped_by_signal=%d\ncsv_write=%s\ntele_ring=%d\n",
                      run_id, boot_id, sha, place_msg, mlock_rc ? strerror(mlock_rc) : "EOK", rec.n, (unsigned long long)rec.drops,
                      bv_rec_complete(&rec) && !fmt_err, fmt_err, (long long)lag_events, (long long)max_lag_us, (long long)act_invalid,
                      (long long)act_unavail, (long long)mode_unavail, (long long)ms.rejected, (long long)ms.mode_seq, (long long)skipped_wakes, stop ? 1 : 0,
                      wrc ? strerror(wrc) : "EOK", tele_on);
    snprintf(path, sizeof path, "%s%s_vehicle_plant.meta", BV_CSV_PREFIX, run_id);
    int mrc2 = bvq_write_excl(path, meta, (size_t)mk);
    printf("vehicle_plant: rows=%zu drops=%llu lag_events=%lld csv=%s meta=%s\n", rec.n, (unsigned long long)rec.drops, (long long)lag_events,
           wrc ? strerror(wrc) : "ok", mrc2 ? strerror(mrc2) : "ok");
    bvq_region_unmap(R);
    return (wrc || mrc2) ? 5 : 0;
}
