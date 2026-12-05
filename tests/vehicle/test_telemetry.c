/* Host tests of vehicle/telemetry/tl_logic.c (A10 Task 5): arguments (CPU 0/1/3 refused), JSON framing with every
 * contract field, the bounded queue (whole lines, drops counted, wrap), the backoff schedule and the drops record. */
#include <stdlib.h>
#include <string.h>
#include "../../vehicle/telemetry/tl_logic.h"
#include "../../vehicle/common/bv_params.h"
#include "bvtest.h"

static int P(tl_cfg *c, int n, char **a) { char e[160]; return tl_parse_args(n, a, c, e, sizeof e); }

TEST(args) {
    tl_cfg c;
    char *a[] = {"t", "--host", "172.31.1.1", "--port", "18300", "--cpu", "2", "--duration-s", "30"};
    CHECK(P(&c, 9, a) == 0 && c.cpu == 2 && c.prio == 10 && c.port == 18300 && !strcmp(c.txid, "none") && !strcmp(c.candidate_version, "none")
          && !strcmp(c.placement_cpu, "none") && c.poll_us == 2000 && c.queue_bytes == 1048576 && c.backoff_min_ms == 100 && c.backoff_max_ms == 5000);
    char *b[] = {"t", "--host", "h", "--port", "1", "--cpu", "2", "--duration-s", "5", "--txid", "tx-1", "--candidate-version", "1.5.0-rc2", "--placement-cpu", "3"};
    CHECK(P(&c, 15, b) == 0 && !strcmp(c.txid, "tx-1") && !strcmp(c.candidate_version, "1.5.0-rc2") && !strcmp(c.placement_cpu, "3"));
    for (int cpu = 0; cpu < 4; cpu++) CHECK(tl_cpu_allowed(cpu) == (cpu == 2));
    char *n1[] = {"t", "--host", "h", "--port", "1", "--cpu", "1", "--duration-s", "5"}; CHECK(P(&c, 9, n1) == -1);   /* protected CPU */
    char *n2[] = {"t", "--host", "h", "--port", "1", "--cpu", "0", "--duration-s", "5"}; CHECK(P(&c, 9, n2) == -1);
    char *n3[] = {"t", "--host", "h", "--port", "1", "--cpu", "3", "--duration-s", "5"}; CHECK(P(&c, 9, n3) == -1);
    char *n4[] = {"t", "--port", "1", "--cpu", "2", "--duration-s", "5"};              CHECK(P(&c, 7, n4) == -1);   /* no host */
    char *n5[] = {"t", "--host", "h", "--port", "70000", "--cpu", "2", "--duration-s", "5"}; CHECK(P(&c, 9, n5) == -1);
    char *n6[] = {"t", "--host", "h", "--port", "1", "--cpu", "2", "--duration-s", "5", "--txid", "a\"b"}; CHECK(P(&c, 11, n6) == -1); /* unsafe */
    char *n7[] = {"t", "--host", "h", "--port", "1", "--cpu", "2"};                    CHECK(P(&c, 7, n7) == -1);   /* no duration */
    char *n8[] = {"t", "--host", "h", "--port", "1", "--cpu", "2", "--duration-s", "5", "--queue-bytes", "10"}; CHECK(P(&c, 11, n8) == -1);
}
TEST(framing) {
    tl_ctx x = {"lka", "0123456789abcdef0123456789abcdef", "run-1", "none", "1.4.0", "none"};
    bv_tele_fn f = {.ts_us = 1000, .cycle = 7, .release_us = 900, .compute_us = 1250, .response_us = -1, .cmd_seq = 8, .fn = BV_TSRC_LKA, .late = -1, .warn = -1};
    char b[1024];
    int n = tl_frame_fn(b, sizeof b, &x, 42, &f);
    CHECK(n > 0 && b[n - 1] == '\n' && (size_t)n == strlen(b));
    const char *need[] = {"\"src\":\"lka\"", "\"kind\":\"function_cycle\"", "\"boot_id\":\"0123456789abcdef0123456789abcdef\"", "\"ts_monotonic_us\":1000",
                          "\"txid\":\"none\"", "\"candidate_version\":\"1.4.0\"", "\"placement_cpu\":\"none\"", "\"run_id\":\"run-1\"", "\"index\":42",
                          "\"fn\":\"lka_steer\"", "\"cycle\":7", "\"release_us\":900", "\"compute_us\":1250", "\"cmd_seq\":8"};
    for (size_t i = 0; i < sizeof need / sizeof *need; i++) CHECK(strstr(b, need[i]) != NULL);
    CHECK(tl_frame_fn(b, 40, &x, 42, &f) == -1);   /* does not fit */
    bv_tele_gw g = {.ts_us = 2000, .cycle = 7, .e2e_us = 1300, .cmd_seq = 8, .fresh = 1, .late = 0, .warn = 0, .fn_state = 0, .applied_delta = 0.125};
    x.src = "gw";
    n = tl_frame_gw(b, sizeof b, &x, 3, &g, 0);
    CHECK(n > 0 && strstr(b, "\"kind\":\"gateway_verdict\"") && strstr(b, "\"e2e_us\":1300") && strstr(b, "\"fresh\":1") && strstr(b, "\"late\":0") && strstr(b, "\"warn\":0"));
    n = tl_frame_gw(b, sizeof b, &x, 3, &g, 1);
    CHECK(n > 0 && strstr(b, "\"kind\":\"actuator\"") && strstr(b, "\"applied_delta\":0.125") && strstr(b, "\"fn_state\":0") && strstr(b, "\"cmd_seq\":8"));
    bv_tele_plant p = {.ts_us = 5000, .plant_ts_us = 4000, .e_y = 0.5, .e_psi = -0.01, .s = 120.0, .delta_applied = 0.02, .tlc_ms = 1500.0, .plant_lag = 0, .mode = 1};
    x.src = "plant";
    n = tl_frame_plant(b, sizeof b, &x, 9, &p);
    CHECK(n > 0 && strstr(b, "\"kind\":\"plant\"") && strstr(b, "\"plant_ts_us\":4000") && strstr(b, "\"plant_age_ms\":1.000") && strstr(b, "\"tlc_ms\":1500.000")
          && strstr(b, "\"e_y\":0.500000") && strstr(b, "\"plant_lag\":0"));
    bv_tele_fn m = {.ts_us = 1, .cycle = 0, .release_us = 0, .compute_us = 900, .response_us = 900, .cmd_seq = 1, .fn = BV_TSRC_MIRROR, .late = 0, .warn = 1};
    x.src = "mirror";
    n = tl_frame_fn(b, sizeof b, &x, 0, &m);
    CHECK(n > 0 && strstr(b, "\"fn\":\"mirror_ctl\"") && strstr(b, "\"response_us\":900") && strstr(b, "\"warn\":1"));
}
TEST(queue) {
    char mem[32]; tl_queue q; size_t n;
    tl_queue_init(&q, mem, sizeof mem);
    CHECK(tl_queue_push(&q, "aaaaaaaaaa\n", 11) == 0 && tl_queue_push(&q, "bbbbbbbbbb\n", 11) == 0);
    CHECK(tl_queue_push(&q, "cccccccccc\n", 11) == -1 && q.dropped_lines == 1 && q.dropped_bytes == 11 && q.len == 22);   /* full: dropped, counted */
    const char *f = tl_queue_front(&q, &n);
    CHECK(n == 22 && !memcmp(f, "aaaaaaaaaa\nbbbbbbbbbb\n", 22));
    tl_queue_consume(&q, 15);
    CHECK(tl_queue_push(&q, "dddddddddddddddddddd\n", 21) == 0);         /* wraps around */
    f = tl_queue_front(&q, &n); CHECK(n == 17);                          /* up to the end of the buffer */
    tl_queue_consume(&q, n);
    f = tl_queue_front(&q, &n); CHECK(n == 11 && !memcmp(f, "dddddddddd\n", 11));
    char out[64]; size_t k = 0;
    tl_queue_init(&q, mem, sizeof mem);
    tl_queue_push(&q, "0123456789\n", 11); tl_queue_consume(&q, 11); tl_queue_push(&q, "abcdefghijklmnopqrstu\n", 22);
    while (q.len) { f = tl_queue_front(&q, &n); memcpy(out + k, f, n); k += n; tl_queue_consume(&q, n); }
    CHECK(k == 22 && !memcmp(out, "abcdefghijklmnopqrstu\n", 22));        /* bytes come out in order across the wrap */
    CHECK(tl_queue_push(&q, "x", 40) == -1);                             /* larger than the queue: dropped */
}
TEST(backoff) {
    CHECK(tl_backoff_next(0, 100, 5000) == 100);
    CHECK(tl_backoff_next(100, 100, 5000) == 200 && tl_backoff_next(3000, 100, 5000) == 5000 && tl_backoff_next(5000, 100, 5000) == 5000);
}
TEST(drops_record) {
    tl_ctx x = {"telemetry", "b", "r", "none", "none", "none"};
    tl_srcstat s[2] = {{"lka", 10, 3, 1, 1, 2, 1, 0}, {"gw", 20, 0, 0, 0, 0, 1, 0}};
    char b[1024];
    int n = tl_frame_drops(b, sizeof b, &x, 99, s, 2, 4, 2);
    CHECK(n > 0 && strstr(b, "\"kind\":\"drops\"") && strstr(b, "\"ts_monotonic_us\":99") && strstr(b, "\"lka\":{\"emitted\":10,\"dropped\":3,\"lapped_events\":1,\"torn\":1,\"queue_drops\":2,\"attached\":1,\"header_errors\":0}")
          && strstr(b, "\"reconnects\":4") && strstr(b, "\"queue_drops_total\":2") && strstr(b, "\"run_id\":\"r\""));
}
/* A11 Task 2.3: attaching to a ring validates the header; a rejection is counted for that source and no cursor is set. */
TEST(attach_counts_header_rejections) {
    size_t b = bv_tring_bytes(8);
    bv_tring *r = calloc(1, b); tl_srcstat st = {"lka", 0, 0, 0, 0, 0, 0, 0}; bv_tcursor c;
    CHECK(tl_attach(r, b, &c, &st) == 1 && st.header_errors == 0 && st.attached == 0);   /* all zero: not ready, not counted */
    CHECK(bv_tring_init(r, b, 8, BV_TSRC_LKA, 1, "boot", "run") == 0);
    r->version = 99;
    CHECK(tl_attach(r, b, &c, &st) == -2 && st.header_errors == 1 && st.attached == 0);
    r->version = BV_TRING_VERSION; r->slot_size = 1;
    CHECK(tl_attach(r, b, &c, &st) == -3 && st.header_errors == 2 && st.attached == 0);
    r->slot_size = (uint32_t)sizeof(bv_tslot);
    CHECK(tl_attach(r, b - 1, &c, &st) == -5 && st.header_errors == 3);
    CHECK(tl_attach(r, b, &c, &st) == 0 && st.attached == 1 && st.header_errors == 3 && c.cap == 8);
    tl_ctx x = {"telemetry", "b", "r", "none", "none", "none"}; char buf[1024];
    CHECK(tl_frame_drops(buf, sizeof buf, &x, 1, &st, 1, 0, 0) > 0 && strstr(buf, "\"attached\":1,\"header_errors\":3}"));
    free(r);
}
/* ---- vehicle_mode record (A12 Task 2; P-A11-1 (b)) ---- */
static bv_region MR;
static void mode_region(void) { CHECK(bv_region_init(&MR, sizeof MR, 64, 0) == BV_REGION_OK); }
static void plant_pub(int64_t ts, int64_t mode, int64_t seq) {
    bv_plant_state p;
    memset(&p, 0, sizeof p);
    p.plant_ts_us = ts; p.mode = mode; p.mode_seq = seq; p.v = 20.0;
    bv_sec_write(&MR.plant, &p, sizeof p);
}
TEST(mode_read_states) {
    bv_plant_state st; uint64_t g = 0;
    CHECK(tl_mode_read(NULL, sizeof MR, &st, &g) == TL_MODE_ABSENT);                 /* plant section absent: no region */
    memset(&MR, 0, sizeof MR);
    CHECK(tl_mode_read(&MR, sizeof MR, &st, &g) == TL_MODE_ABSENT);                  /* mapped but not READY */
    mode_region();
    CHECK(tl_mode_read(&MR, sizeof MR - 8, &st, &g) == TL_MODE_ABSENT);              /* wrong size */
    CHECK(tl_mode_read(&MR, sizeof MR, &st, &g) == BV_READ_INVALID);                 /* plant never published */
    plant_pub(5000, BV_MODE_DRIVE, 0);
    CHECK(tl_mode_read(&MR, sizeof MR, &st, &g) == BV_READ_OK && st.mode == BV_MODE_DRIVE && st.mode_seq == 0 && st.plant_ts_us == 5000 && g == 1);
    MR.magic ^= 1u;
    CHECK(tl_mode_read(&MR, sizeof MR, &st, &g) == TL_MODE_ABSENT);                  /* bad header */
    MR.magic ^= 1u;
    MR.ring.capacity = 32;                                                           /* header/ring disagree */
    CHECK(tl_mode_read(&MR, sizeof MR, &st, &g) == TL_MODE_ABSENT);
    MR.ring.capacity = 64;
    CHECK(tl_mode_read(&MR, sizeof MR, &st, &g) == BV_READ_OK);
}
TEST(mode_read_is_read_only) {
    static bv_region before;
    bv_plant_state st; uint64_t g;
    mode_region();
    plant_pub(7000, BV_MODE_PARKED, 3);
    memcpy(&before, &MR, sizeof MR);
    for (int i = 0; i < 100; i++) CHECK(tl_mode_read(&MR, sizeof MR, &st, &g) == BV_READ_OK);
    CHECK(memcmp(&before, &MR, sizeof MR) == 0);                                     /* not one byte changed */
    atomic_store(&MR.plant.seq, atomic_load(&MR.plant.seq) + 1u);                    /* writer mid-write */
    memcpy(&before, &MR, sizeof MR);
    CHECK(tl_mode_read(&MR, sizeof MR, &st, &g) == BV_READ_UNAVAILABLE);
    CHECK(memcmp(&before, &MR, sizeof MR) == 0);
}
TEST(mode_watch_emits_once_per_change) {
    tl_modew w; bv_plant_state st; uint64_t g;
    tl_modew_init(&w);
    mode_region();
    CHECK(tl_modew_step(&w, tl_mode_read(NULL, 0, &st, &g), &st) == 0 && w.absent == 1);      /* absent: no emit */
    CHECK(tl_modew_step(&w, tl_mode_read(&MR, sizeof MR, &st, &g), &st) == 0 && w.invalid == 1); /* gen 0: no emit */
    plant_pub(1000, BV_MODE_DRIVE, 0);
    CHECK(tl_modew_step(&w, tl_mode_read(&MR, sizeof MR, &st, &g), &st) == 1 && w.emitted == 1); /* first OK read */
    for (int i = 0; i < 50; i++) {                                                   /* plant keeps publishing, same mode */
        plant_pub(1000 + 1000 * (i + 1), BV_MODE_DRIVE, 0);
        CHECK(tl_modew_step(&w, tl_mode_read(&MR, sizeof MR, &st, &g), &st) == 0);
    }
    CHECK(w.emitted == 1 && w.unchanged == 50);
    plant_pub(60000, BV_MODE_PARKED, 1);
    CHECK(tl_modew_step(&w, tl_mode_read(&MR, sizeof MR, &st, &g), &st) == 1 && st.mode_seq == 1 && st.mode == BV_MODE_PARKED);
    CHECK(tl_modew_step(&w, tl_mode_read(&MR, sizeof MR, &st, &g), &st) == 0);       /* same seq again: no emit */
    atomic_store(&MR.plant.seq, atomic_load(&MR.plant.seq) + 1u);                    /* mid-write: no emit, counted */
    CHECK(tl_modew_step(&w, tl_mode_read(&MR, sizeof MR, &st, &g), &st) == 0 && w.unavailable == 1);
    atomic_store(&MR.plant.seq, atomic_load(&MR.plant.seq) + 1u);
    CHECK(tl_modew_step(&w, BV_READ_INVALID, NULL) == 0 && w.invalid == 2);          /* st not touched unless OK */
    CHECK(w.emitted == 2);
}
TEST(mode_watch_volume_bound) {
    /* emits == number of distinct mode_seq values observed; at most one per poll; a missed intermediate seq is
     * reported as the newest one (the record carries mode_seq, so a gap is visible to the receiver). */
    tl_modew w; bv_plant_state st; uint64_t g; uint64_t polls = 0, ones = 0;
    tl_modew_init(&w);
    mode_region();
    int64_t seq = 0;
    for (int k = 0; k < 1000; k++) {
        if (k % 10 == 0) seq++;
        if (k % 100 == 0) seq += 2;                                                  /* two changes between polls */
        plant_pub(k, (seq & 1) ? BV_MODE_PARKED : BV_MODE_DRIVE, seq);
        int e = tl_modew_step(&w, tl_mode_read(&MR, sizeof MR, &st, &g), &st);
        CHECK(e == 0 || e == 1);
        polls++; ones += (uint64_t)e;
    }
    CHECK(ones == w.emitted && w.emitted == 100 && w.emitted + w.unchanged == polls);
}
TEST(mode_framing) {
    tl_ctx x = {"mode", "0123456789abcdef0123456789abcdef", "run-9", "none", "none", "none"};
    bv_plant_state p; memset(&p, 0, sizeof p);
    p.plant_ts_us = 123456; p.mode = BV_MODE_PARKED; p.mode_seq = 4;
    char b[1024];
    int n = tl_frame_mode(b, sizeof b, &x, 2, 123999, &p);
    CHECK(n > 0 && b[n - 1] == '\n' && (size_t)n == strlen(b));
    const char *need[] = {"\"src\":\"mode\"", "\"kind\":\"vehicle_mode\"", "\"boot_id\":\"0123456789abcdef0123456789abcdef\"",
                          "\"ts_monotonic_us\":123456", "\"txid\":\"none\"", "\"candidate_version\":\"none\"", "\"placement_cpu\":\"none\"",
                          "\"run_id\":\"run-9\"", "\"index\":2", "\"mode\":\"PARKED\"", "\"mode_seq\":4", "\"plant_ts_us\":123456", "\"observed_us\":123999"};
    for (size_t i = 0; i < sizeof need / sizeof *need; i++) CHECK(strstr(b, need[i]) != NULL);
    CHECK(tl_frame_mode(b, 60, &x, 2, 123999, &p) == -1);                           /* does not fit */
    p.mode = BV_MODE_DRIVE;
    CHECK(tl_frame_mode(b, sizeof b, &x, 3, 1, &p) > 0 && strstr(b, "\"mode\":\"DRIVE\"") != NULL);
    p.mode = 7;
    CHECK(tl_frame_mode(b, sizeof b, &x, 4, 1, &p) > 0 && strstr(b, "\"mode\":\"?\"") != NULL);  /* unknown mode */
}

int main(void) { RUN(args); RUN(framing); RUN(queue); RUN(backoff); RUN(drops_record); RUN(attach_counts_header_rejections); RUN(mode_read_states); RUN(mode_read_is_read_only);
    RUN(mode_watch_emits_once_per_change); RUN(mode_watch_volume_bound); RUN(mode_framing); DONE(); }
