/* actuator_gw: the vehicle's own timing protection (plan §4A.2; Amendment 1 A2-A4). Root, CPU 2, FIFO 64,
 * default abilities, no procmgr_ability() call. Wakes on (a) lka's pulse (event path) and (b) its own
 * one-shot absolute timer pulse armed at the deadline D_c of the first undecided cycle. Channel is
 * _NTO_CHF_FIXED_PRIORITY so a received pulse never lowers this thread (PLATFORM_FACTS A8 (c)).
 * docs/VEHICLE_HARNESS.md section 4. */
#define _QNX_SOURCE
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/neutrino.h>
#include <time.h>
#include <unistd.h>

#include "../common/bv_gw.h"
#include "../common/bv_qnx.h"
#include "../common/bv_tring.h"
#include "../common/bv_rec.h"

enum { CODE_CMD = 1, CODE_TIMER = 2 };
static volatile int stop;

static void arm(timer_t tid, int64_t t_us) {
    struct itimerspec its = {.it_value = {.tv_sec = t_us / 1000000, .tv_nsec = (t_us % 1000000) * 1000}, .it_interval = {.tv_sec = 0, .tv_nsec = 0}};
    timer_settime(tid, TIMER_ABSTIME, &its, NULL);
}

int main(int argc, char **argv) {
    int tele_on = bv_tele_flag(&argc, argv); /* P-A10-1: strips --no-tele-ring before the pair parser */
    const char *params_path = NULL, *run_id = NULL;
    int64_t duration_s = -1;
    for (int i = 1; i + 1 < argc; i += 2) {
        if (!strcmp(argv[i], "--params")) params_path = argv[i + 1];
        else if (!strcmp(argv[i], "--run-id")) run_id = argv[i + 1];
        else if (!strcmp(argv[i], "--duration-s")) duration_s = atoll(argv[i + 1]);
        else { fprintf(stderr, "actuator_gw: unknown argument %s\n", argv[i]); return 2; }
    }
    if (argc % 2 == 0 || !params_path || !run_id || duration_s < 1 || bv_run_id_valid(run_id)) {
        fprintf(stderr, "usage: actuator_gw --params FILE --run-id ID --duration-s N [--no-tele-ring]\n");
        return 2;
    }
    bv_params P;
    char sha[80], err[256], place_msg[256];
    if (bvq_load_params(params_path, &P, sha, err, sizeof err)) { fprintf(stderr, "actuator_gw: params: %s\n", err); return 2; }
    if (duration_s > P.max_duration_s) { fprintf(stderr, "actuator_gw: duration > max_duration_s\n"); return 2; }
    int64_t need = bv_rec_rows_needed(duration_s * 1000000 + P.end_grace_us, P.period_us, 0);
    if (bv_rec_check_capacity(P.gw_rec_cap, need)) { fprintf(stderr, "actuator_gw: record capacity %lld < %lld rows needed: refused\n", (long long)P.gw_rec_cap, (long long)need); return 2; }

    if (bvq_place((int)P.gw_cpu, (int)P.gw_prio, place_msg, sizeof place_msg)) { fprintf(stderr, "actuator_gw: placement %s: refused\n", place_msg); return 3; }
    int mlock_rc = bvq_lock_memory();
    char boot_id[40];
    bvq_boot_id(boot_id);
    bv_gw_row *rows = malloc((size_t)P.gw_rec_cap * sizeof *rows);
    bv_gw *G = malloc(sizeof *G);
    if (!rows || !G) { fprintf(stderr, "actuator_gw: no memory\n"); return 3; }
    bvq_pretouch(rows, (size_t)P.gw_rec_cap * sizeof *rows);
    bvq_pretouch(G, sizeof *G);
    bv_rec rec;
    bv_rec_init(&rec, rows, sizeof *rows, (size_t)P.gw_rec_cap);
    /* P-A10-1 telemetry ring: created and mapped at startup only; failure is loud */
    bv_tring *TR = NULL;
    if (tele_on && bvq_tring_create("/ballast_tele_gw", BV_TRING_DEFAULT_CAP, BV_TSRC_GW, 1, boot_id, run_id, &TR, err, sizeof err)) {
        fprintf(stderr, "actuator_gw: telemetry ring: %s\n", err); return 7;
    }

    bv_region *R;
    if (bvq_region_attach(&R, (uint32_t)P.ring_capacity, P.region_attach_timeout_us, err, sizeof err)) { fprintf(stderr, "actuator_gw: %s\n", err); return 4; }
    int chid = ChannelCreate(_NTO_CHF_FIXED_PRIORITY);
    int self = chid < 0 ? -1 : ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0);
    struct sigevent ev;
    SIGEV_PULSE_INIT(&ev, self, (int)P.timer_pulse_prio, CODE_TIMER, 0);
    timer_t tid;
    if (chid < 0 || self < 0 || timer_create(CLOCK_MONOTONIC, &ev, &tid)) { fprintf(stderr, "actuator_gw: channel/timer: %s\n", strerror(errno)); return 4; }
    bvq_install_stop_handler(&stop);

    bv_act_state as;
    memset(&as, 0, sizeof as);
    as.fn_state = BV_ACTIVE;
    as.last_cycle = -1;
    as.gw_pid = getpid();
    as.gw_chid = chid;
    bv_sec_write(&R->act, &as, sizeof as);
    bv_sec_set_alive(&R->act, 1);

    /* startup barrier: wait (bounded) for lka's schedule; nobody waits on a peer after t0 */
    bv_lka_status ls;
    int64_t wend = bvq_now_us() + P.attach_timeout_us;
    while (bv_sec_read(&R->lka, &ls, sizeof ls, BV_SEQ_RETRIES, NULL) != BV_READ_OK) {
        if (bvq_now_us() >= wend || stop) { fprintf(stderr, "actuator_gw: no lka schedule within attach_timeout\n"); bv_sec_set_alive(&R->act, 0); return 4; }
        struct timespec d = {.tv_sec = 0, .tv_nsec = 1000000};
        nanosleep(&d, NULL);
    }
    if (ls.period_us != P.period_us) { fprintf(stderr, "actuator_gw: lka period %lld != configured %lld\n", (long long)ls.period_us, (long long)P.period_us); return 4; }
    bv_gw_init(G, &P, ls.t0_us, ls.period_us);
    int64_t final_cycle = ls.final_cycle; /* published with t0: never decide past the last released cycle */
    int64_t end = ls.t0_us + duration_s * 1000000 + P.end_grace_us;
    arm(tid, bv_gw_next_deadline(G));

    static bv_verdict V[BV_PEND];
    int64_t wakes = 0, wake_cmd = 0, wake_timer = 0, wake_other = 0, recv_err = 0;
    int lka_done = 0;
    uint64_t max_handler = 0;
    for (;;) {
        struct _pulse pl;
        int rc = MsgReceive(chid, &pl, sizeof pl, NULL);
        int64_t handled = bvq_now_us();
        uint64_t c0 = bvq_cycles();
        if (rc != 0) {
            if (rc > 0) MsgError(rc, ENOSYS);
            else recv_err++;
            if (stop) break;
            continue;
        }
        wakes++;
        if (pl.code == CODE_CMD) wake_cmd++;
        else if (pl.code == CODE_TIMER) wake_timer++;
        else wake_other++;
        int64_t depth = (int64_t)bv_ring_depth(&R->ring);
        bv_cmd c;
        while (bv_ring_pop(&R->ring, &c) == 0) bv_gw_ingest(G, &c);
        int64_t room = final_cycle - G->next_cycle + 1;
        int n = room > 0 ? bv_gw_decide(G, handled, V, room < BV_PEND ? (int)room : BV_PEND) : 0;
        size_t first_row = rec.n;
        for (int i = 0; i < n; i++) {
            bv_gw_row *r = bv_rec_next(&rec);
            if (!r) continue;
            r->ts_us = handled;
            r->cycle = V[i].cycle;
            r->cmd_seq = V[i].cmd_seq;
            r->fresh = V[i].fresh;
            r->late = V[i].late;
            r->warn = V[i].warn;
            r->gw_late_handling = V[i].gw_late_handling;
            r->fn_state = V[i].state;
            r->visible_us = V[i].visible_us;
            r->e2e_us = V[i].e2e_us;
            r->rx_delay_us = V[i].rx_delay_us;
            r->discarded = G->discarded;
            r->dup_ignored = G->dup_ignored;
            r->dec_rejected = G->dec_rejected;
            r->race_discarded = G->race_discarded;
            r->malformed = G->malformed;
            r->applied_delta = V[i].applied_delta;
            r->ring_depth = depth;
        }
        if (n > 0) {
            as.applied_delta = G->applied;
            as.fn_state = G->state;
            as.last_cycle = G->next_cycle - 1;
            as.late_total = G->late_total;
            as.fresh_total = G->fresh_total;
            bv_sec_write(&R->act, &as, sizeof as);
        }
        arm(tid, bv_gw_next_deadline(G));
        uint64_t hc = bvq_cycles() - c0;
        if (hc > max_handler) max_handler = hc;
        for (size_t i = first_row; i < rec.n; i++) ((bv_gw_row *)bv_rec_at(&rec, i))->handler_cycles = hc;
        /* P-A10-1: publish AFTER the decisions, the record store, the actuator section write, the timer re-arm and the
         * handler-time measurement (hc above excludes it) */
        if (TR) {
            for (int i = 0; i < n; i++) {
                bv_tele_gw tg = {.ts_us = handled, .cycle = V[i].cycle, .e2e_us = V[i].e2e_us, .cmd_seq = V[i].cmd_seq, .fresh = V[i].fresh,
                                 .late = V[i].late, .warn = V[i].warn, .fn_state = V[i].state, .applied_delta = V[i].applied_delta};
                bv_tring_publish(TR, &tg, sizeof tg);
            }
        }
        /* end: lka finished its last cycle and it is decided, or the time bound */
        if (!lka_done && bv_sec_read(&R->lka, &ls, sizeof ls, BV_SEQ_RETRIES, NULL) == BV_READ_OK && ls.done) lka_done = 1;
        if (G->next_cycle > final_cycle) break;
        if (handled >= end || stop) break;
    }
    timer_delete(tid);
    bv_sec_set_alive(&R->act, 0);

    size_t cap = rec.n * 320 + 512;
    char *csv = malloc(cap), line[512];
    size_t off = strlen(BV_GW_CSV_HEADER);
    memcpy(csv, BV_GW_CSV_HEADER, off);
    int fmt_err = 0;
    for (size_t i = 0; i < rec.n; i++) {
        int k = bv_csv_gw(line, sizeof line, run_id, boot_id, bv_rec_at(&rec, i));
        if (k < 0 || off + (size_t)k >= cap) { fmt_err++; continue; }
        memcpy(csv + off, line, (size_t)k);
        off += (size_t)k;
    }
    char path[256];
    snprintf(path, sizeof path, "%s%s_actuator_gw.csv", BV_CSV_PREFIX, run_id);
    int wrc = bvq_write_excl(path, csv, off);
    char meta[2048];
    int mk = snprintf(meta, sizeof meta,
                      "process=actuator_gw\nrun_id=%s\nboot_id=%s\nconfig_sha256=%s\nplacement=%s\nmlockall=%s\nchannel=ChannelCreate(_NTO_CHF_FIXED_PRIORITY) chid=%d\n"
                      "t0_us=%lld\nrows=%zu\ndrops=%llu\ncomplete=%d\nformat_errors=%d\nwakes=%lld\nwake_cmd=%lld\nwake_timer=%lld\nwake_other=%lld\n"
                      "recv_errors=%lld\nfresh_total=%lld\nlate_total=%lld\ndiscarded=%lld\ndup_ignored=%lld\ndec_rejected=%lld\nrace_discarded=%lld\n"
                      "malformed=%lld\nfinal_state=%s\nlka_done=%d\nfinal_cycle=%lld\nmax_handler_cycles=%llu\ncycles_per_sec=%llu\n"
                      "stopped_by_signal=%d\ncsv_write=%s\ntele_ring=%d\n",
                      run_id, boot_id, sha, place_msg, mlock_rc ? strerror(mlock_rc) : "EOK", chid, (long long)G->t0_us, rec.n,
                      (unsigned long long)rec.drops, bv_rec_complete(&rec) && !fmt_err, fmt_err, (long long)wakes, (long long)wake_cmd,
                      (long long)wake_timer, (long long)wake_other, (long long)recv_err, (long long)G->fresh_total, (long long)G->late_total,
                      (long long)G->discarded, (long long)G->dup_ignored, (long long)G->dec_rejected, (long long)G->race_discarded,
                      (long long)G->malformed, bv_state_name(G->state), lka_done, (long long)final_cycle, (unsigned long long)max_handler,
                      (unsigned long long)bvq_cycles_per_sec(), stop ? 1 : 0, wrc ? strerror(wrc) : "EOK", tele_on);
    snprintf(path, sizeof path, "%s%s_actuator_gw.meta", BV_CSV_PREFIX, run_id);
    int mrc = bvq_write_excl(path, meta, (size_t)mk);
    printf("actuator_gw: rows=%zu fresh=%lld late=%lld state=%s csv=%s meta=%s\n", rec.n, (long long)G->fresh_total, (long long)G->late_total,
           bv_state_name(G->state), wrc ? strerror(wrc) : "ok", mrc ? strerror(mrc) : "ok");
    ConnectDetach(self);
    ChannelDestroy(chid);
    bvq_region_unmap(R);
    return (wrc || mrc) ? 5 : 0;
}
