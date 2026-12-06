/* sim/tests/test_sim.c: tests of the simulator's own machinery (docs/SIM_SPEC.md S-1 … S-36), written from the
 * specification before the simulator: event ordering (S-5, S-6), the world models (S-8, S-9), fault hooks (S-27,
 * S-28), the journal model and its read-back check (S-17 … S-19), crash points (S-20, S-31), the trace format
 * (S-22 … S-25), determinism (S-1) and the three-valued invariant count (S-33). Scenario outcomes are in
 * test_sim_scenarios.c. Run from the repository root (the manifests are read from sim/manifests/). */
#include <limits.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sim.h"
#include "th.h"

static sim_t SIM;
static char TR[1 << 23], TR2[1 << 23];
static core_manifest_t MAN[SIM_MF_COUNT];
static int man_loaded;
static sim_result_t R, R2;

static int load_file(const char *path, uint8_t *buf, size_t cap, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return 0;
    *len = fread(buf, 1, cap, f);
    fclose(f);
    return *len > 0 && *len < cap;
}

static int load_manifests(void)
{
    static uint8_t buf[8192];
    char path[256];
    size_t len;
    uint32_t i;
    if (man_loaded)
        return 1;
    for (i = 0; i < SIM_MF_COUNT; i++) {
        snprintf(path, sizeof path, "sim/manifests/%s", sim_manifest_file[i]);
        if (!load_file(path, buf, sizeof buf, &len) || sim_load_manifest(buf, len, &MAN[i]) != MF_OK)
            return 0;
    }
    man_loaded = 1;
    return 1;
}

/* run a named scenario; 1 if the run ended with SIM_OK */
static int run(const char *id, uint64_t seed, uint32_t policy, char *tr, sim_result_t *r)
{
    sim_setup_t su;
    if (!load_manifests() || !sim_scenario(id, &su))
        return 0;
    return sim_run(&SIM, id, &su, MAN, seed, policy, tr, sizeof TR, r) == SIM_OK;
}

static int run_setup(const char *id, const sim_setup_t *su, uint64_t seed, char *tr, sim_result_t *r)
{
    if (!load_manifests())
        return 0;
    return sim_run(&SIM, id, su, MAN, seed, CORE_POLICY_FULL, tr, sizeof TR, r) == SIM_OK;
}

/* the n-th line (0-based) of text into buf; 1 if it exists */
static int line_at(const char *text, int n, char *buf, size_t cap)
{
    const char *p = text, *e;
    size_t k;
    while (n-- > 0) {
        p = strchr(p, '\n');
        if (!p)
            return 0;
        p++;
    }
    if (!*p)
        return 0;
    e = strchr(p, '\n');
    k = e ? (size_t)(e - p) : strlen(p);
    if (k >= cap)
        k = cap - 1;
    memcpy(buf, p, k);
    buf[k] = '\0';
    return 1;
}

static int has(const char *text, const char *needle) { return strstr(text, needle) != NULL; }

/* the time of step n (from its EV line), or -1 */
static int64_t step_time(const char *text, uint64_t n)
{
    char key[64];
    const char *p;
    long long t;
    snprintf(key, sizeof key, "\nEV %" PRIu64 " ", n);
    p = strstr(text, key);
    if (!p || sscanf(p + strlen(key), "%lld", &t) != 1)
        return -1;
    return (int64_t)t;
}

/* ---------------------------------------------------------------- S-5, S-6: event queue and clock */
static sim_item_t item(int64_t t, uint32_t type, uint32_t internal)
{
    sim_item_t it;
    memset(&it, 0, sizeof it);
    it.t = t;
    it.internal = internal;
    it.ev.type = type;
    return it;
}

static void S5_pos_time_then_internal_then_canonical_then_insertion(void)
{
    sim_queue_t q;
    sim_item_t it, o;
    uint32_t got[8], i = 0;
    sim_q_init(&q);
    it = item(2000, CORE_EV_TICK, 0);
    CK(sim_q_push(&q, &it) == SIM_OK);
    it = item(1000, CORE_EV_TICK, 0);
    CK(sim_q_push(&q, &it) == SIM_OK);
    it = item(1000, CORE_EV_START, 0);
    CK(sim_q_push(&q, &it) == SIM_OK);
    it = item(1000, CORE_EV_JD, 0);
    it.ev.rec = 5;
    CK(sim_q_push(&q, &it) == SIM_OK);
    it = item(1000, CORE_EV_CMP, 0);
    it.ev.aid = 3;
    CK(sim_q_push(&q, &it) == SIM_OK);
    it = item(1000, 0, 1); /* an internal item at the same time comes first */
    it.ik = 77;
    CK(sim_q_push(&q, &it) == SIM_OK);
    it = item(1000, CORE_EV_CMP, 0);
    it.ev.aid = 2;
    CK(sim_q_push(&q, &it) == SIM_OK);
    while (i < 8 && sim_q_pop(&q, &o))
        got[i++] = o.internal ? 100u + o.ik : o.ev.type * 10u + (o.ev.type == CORE_EV_CMP ? o.ev.aid : 0u);
    /* internal; JD; CMP aid 2; CMP aid 3; TICK; START (SPEC §7.5); then the later TICK */
    CK(i == 7);
    CK(got[0] == 177u);
    CK(got[1] == CORE_EV_JD * 10u);
    CK(got[2] == CORE_EV_CMP * 10u + 2u && got[3] == CORE_EV_CMP * 10u + 3u);
    CK(got[4] == CORE_EV_TICK * 10u && got[5] == CORE_EV_START * 10u);
    CK(got[6] == CORE_EV_TICK * 10u);
    CK(!sim_q_pop(&q, &o));
}

static void S5_pos_equal_items_keep_insertion_order(void)
{
    sim_queue_t q;
    sim_item_t it, o;
    uint32_t k;
    sim_q_init(&q);
    for (k = 0; k < 5; k++) {
        it = item(500, 0, 1);
        it.ia = k;
        CK(sim_q_push(&q, &it) == SIM_OK);
    }
    for (k = 0; k < 5; k++)
        CK(sim_q_pop(&q, &o) && o.ia == k);
}

static void S5_neg_overflow_is_an_error(void)
{
    sim_queue_t q;
    sim_item_t it = item(1, CORE_EV_TICK, 0), o;
    uint32_t k;
    sim_q_init(&q);
    for (k = 0; k < SIM_Q_MAX; k++)
        CK(sim_q_push(&q, &it) == SIM_OK);
    CK(sim_q_push(&q, &it) == SIM_E_QUEUE);
    CK(q.n == SIM_Q_MAX);
    for (k = 0; k < SIM_Q_MAX; k++)
        CK(sim_q_pop(&q, &o));
    CK(!sim_q_pop(&q, &o));
}

static void S6_pos_tick_every_5ms(void)
{
    const char *p = TR;
    long long n, t, prev = -1;
    int ticks = 0, ok = 1;
    CK(run("1", 1, CORE_POLICY_FULL, TR, &R));
    while ((p = strstr(p, "\nEV ")) != NULL) {
        char kind[16];
        p++;
        if (sscanf(p, "EV %lld %lld %15s", &n, &t, kind) == 3 && strcmp(kind, "TICK") == 0) {
            ok = ok && t % SIM_TICK_US == 0 && (prev < 0 || t - prev == SIM_TICK_US);
            prev = t;
            ticks++;
        }
    }
    CK(ticks > 100);
    CK(ok);
}

static void S6_neg_no_tick_off_the_grid(void)
{
    CK(run("1", 2, CORE_POLICY_FULL, TR, &R));
    CK(!has(TR, "001 TICK\n") && !has(TR, "999 TICK\n"));
}

/* ---------------------------------------------------------------- S-8, S-9: runtime and proxy */
static void S8_pos_completion_latency_inside_the_table(void)
{
    /* for every EFF import / stage / start, the CMP with the same aid arrives lo … hi µs later */
    static const struct {
        const char *kind;
        int64_t lo, hi;
    } T8[] = {{"import", 50000, 200000}, {"stage", 20000, 100000}, {"start", 20000, 100000}};
    uint32_t k, seed;
    for (seed = 1; seed <= 3; seed++) {
        CK(run("1", seed, CORE_POLICY_FULL, TR, &R));
        for (k = 0; k < 3; k++) {
            char key[64], cmp[96];
            const char *e, *c;
            long long n, cn, aid, t;
            snprintf(key, sizeof key, " EFF kind=%s ", T8[k].kind);
            e = strstr(TR, key);
            CK(e != NULL);
            if (!e)
                continue;
            while (e > TR && e[-1] != '\n')
                e--;
            CK(sscanf(e, "AC %lld", &n) == 1);
            CK(sscanf(strstr(e, "aid=") + 4, "%lld", &aid) == 1);
            snprintf(cmp, sizeof cmp, " CMP tx=7 aid=%lld kind=%s ", aid, T8[k].kind);
            c = strstr(TR, cmp);
            CK(c != NULL);
            if (!c)
                continue;
            while (c > TR && c[-1] != '\n')
                c--;
            CK(sscanf(c, "EV %lld %lld", &cn, &t) == 2);
            CK(t - step_time(TR, (uint64_t)n) >= T8[k].lo && t - step_time(TR, (uint64_t)n) <= T8[k].hi);
        }
    }
}

static void S9_pos_proxy_applies_a_higher_aid(void)
{
    sim_proxy_t p = {SIM_BE_PREV, 0};
    CK(sim_proxy_apply(&p, 4, SIM_BE_CAND) == 1 && p.backend == SIM_BE_CAND && p.last_aid == 4);
    CK(sim_proxy_apply(&p, 6, SIM_BE_PREV) == 1 && p.backend == SIM_BE_PREV && p.last_aid == 6);
}

static void S9_neg_proxy_rejects_a_lower_or_equal_aid(void)
{
    sim_proxy_t p = {SIM_BE_PREV, 6};
    CK(sim_proxy_apply(&p, 4, SIM_BE_CAND) == 0 && p.backend == SIM_BE_PREV && p.last_aid == 6);
    CK(sim_proxy_apply(&p, 6, SIM_BE_CAND) == 0 && p.backend == SIM_BE_PREV && p.last_aid == 6);
}

/* ---------------------------------------------------------------- S-27, S-28: fault hooks */
static void S27_pos_import_fail_injected_and_reported(void)
{
    CK(run("F-01", 1, CORE_POLICY_FULL, TR, &R));
    CK(has(TR, "\nF ") && has(TR, " import_fail\n"));
    CK(has(TR, " kind=import out=2 "));
    CK(R.state == CORE_ROLLED_BACK);
}

static void S27_neg_no_fault_no_f_line(void)
{
    CK(run("1", 1, CORE_POLICY_FULL, TR, &R));
    CK(!has(TR, "\nF "));
    CK(!has(TR, " out=2 "));
}

static void S28_pos_hang_never_completes(void)
{
    CK(run("F-18", 1, CORE_POLICY_FULL, TR, &R));
    CK(has(TR, " hang:import\n"));
    CK(has(TR, " EFF kind=import "));
    CK(!has(TR, " CMP tx=7 aid=1 kind=import "));
    CK(has(TR, "name=import aid=1 result=timeout"));
    CK(has(TR, "reason=action_timeout"));
}

static void S28_neg_hang_of_another_kind_leaves_import_alone(void)
{
    sim_setup_t su;
    CK(sim_scenario("F-18", &su));
    su.fault[0].arg = CORE_K_REMOVE_PREVIOUS; /* hang only remove_previous */
    CK(run_setup("F-18", &su, 1, TR, &R));
    CK(has(TR, " CMP tx=7 aid=1 kind=import out=1 "));
    CK(R.state == CORE_COMMITTED);
}

/* ---------------------------------------------------------------- S-17 … S-19: journal */
static void S19_pos_journal_reads_back_as_the_run(void)
{
    uint32_t st, n;
    CK(run("1", 1, CORE_POLICY_FULL, TR, &R));
    CK(R.jstatus == J_ST_CLEAN);
    CK(R.jrecords == SIM.nj && SIM.nj > 10u);
    CK(sim_journal_check(SIM.jbuf, SIM.jlen, SIM.jrec, SIM.jstate, SIM.nj, SIM.nfn, 0, &st, &n) == 1);
    CK(st == J_ST_CLEAN && n == SIM.nj);
}

static void S19_neg_a_changed_byte_or_record_is_detected(void)
{
    uint32_t st, n;
    static core_jrec_t alt[SIM_JREC_MAX];
    CK(run("1", 1, CORE_POLICY_FULL, TR, &R));
    memcpy(alt, SIM.jrec, sizeof alt);
    alt[3].aid += 1u; /* the journal no longer matches the action list */
    CK(sim_journal_check(SIM.jbuf, SIM.jlen, alt, SIM.jstate, SIM.nj, SIM.nfn, 0, &st, &n) == 0);
    SIM.jbuf[SIM.jlen - 10u] ^= 0x01u; /* a flipped byte in the last record: CORRUPT, one entry fewer */
    CK(sim_journal_check(SIM.jbuf, SIM.jlen, SIM.jrec, SIM.jstate, SIM.nj, SIM.nfn, 0, &st, &n) == 0);
    CK(st == J_ST_CORRUPT && n == SIM.nj - 1u);
}

static void S18_pos_jd_only_after_a_finished_sync(void)
{
    /* every JD arrives 1 … 9 ms after the step that appended its record or later (one sync at a time) */
    const char *p = TR;
    long long n, t, rec;
    int ok = 1, seen = 0;
    CK(run("1", 4, CORE_POLICY_FULL, TR, &R));
    while ((p = strstr(p, "\nEV ")) != NULL) {
        p++;
        if (sscanf(p, "EV %lld %lld JD rec=%lld", &n, &t, &rec) == 3) {
            char key[48];
            const char *a;
            snprintf(key, sizeof key, " J rec=%lld ", rec);
            a = strstr(TR, key);
            if (a) {
                long long an;
                while (a > TR && a[-1] != '\n')
                    a--;
                ok = ok && sscanf(a, "AC %lld", &an) == 1 && t - step_time(TR, (uint64_t)an) >= 1000;
            }
            seen++;
        }
    }
    CK(seen > 5 && ok);
}

static void S18_neg_jfail_gives_one_jf_and_no_later_jd(void)
{
    const char *jf;
    CK(run("jfail", 1, CORE_POLICY_FULL, TR, &R));
    jf = strstr(TR, " JF rec=");
    CK(jf != NULL);
    CK(jf && !strstr(jf + 1, " JF rec="));
    CK(jf && !strstr(jf, " JD rec="));
    CK(has(TR, "reason=journal_failed"));
}

/* ---------------------------------------------------------------- S-20, S-21, S-31: crash and restart */
static void S20_pos_kill_keeps_every_record_and_recovers(void)
{
    sim_setup_t su;
    CK(sim_scenario("8", &su));
    CK(sim_crash_parse("CP-7", "kill", &su.crash));
    CK(run_setup("8", &su, 1, TR, &R));
    CK(R.crashed == 1);
    CK(R.jstatus == J_ST_CLEAN && R.jrecords == SIM.nj);
    CK(has(TR, "\nRC crash=CP-7 kind=kill "));
    CK(has(TR, "\nRC q39_default "));
    CK(R.q39_act == 1 && R.q39_restore == 1 && R.q39_stop == 1);
    CK(R.end_backend == SIM_BE_PREV && R.end_running == 0);
}

static void S20_pos_power_loses_unsynced_records_with_a_torn_tail(void)
{
    sim_setup_t su;
    CK(sim_scenario("8", &su));
    CK(sim_crash_parse("CP-5", "power", &su.crash));
    CK(run_setup("8", &su, 1, TR, &R));
    CK(R.crashed == 1);
    CK(R.jstatus == J_ST_TORN);
    CK(R.jrecords < SIM.nj);
    CK(has(TR, "cross_boot=1"));
    CK(R.end_backend == SIM_BE_PREV && R.end_running == 0);
}

static void S31_neg_unknown_crash_point_refused(void)
{
    sim_crash_t c;
    CK(sim_crash_parse("CP-6", "kill", &c) == 1 && c.point == SIM_CP_6 && c.power == 0);
    CK(sim_crash_parse("step:12", "power", &c) == 1 && c.point == SIM_CP_STEP && c.step == 12u && c.power == 1);
    CK(sim_crash_parse("CP-9", "kill", &c) == 0);
    CK(sim_crash_parse("CP-6", "reboot", &c) == 0);
    CK(sim_crash_parse("step:", "kill", &c) == 0);
    CK(sim_crash_parse("step:0", "kill", &c) == 0);
}

static void S31_pos_step_crash_before_the_named_step(void)
{
    sim_setup_t su;
    CK(sim_scenario("1", &su));
    CK(sim_crash_parse("step:20", "kill", &su.crash));
    CK(run_setup("1", &su, 1, TR, &R));
    CK(R.crashed == 1 && R.steps == 19u);
    CK(!has(TR, "\nEV 20 "));
}

/* ---------------------------------------------------------------- S-22 … S-25: trace format */
static void S22_pos_header_lines_exact(void)
{
    char l[256], want[128];
    CK(run("1", 1, CORE_POLICY_FULL, TR, &R));
    CK(line_at(TR, 0, l, sizeof l) && strcmp(l, "# ballast-sim trace 1") == 0);
    CK(line_at(TR, 1, l, sizeof l) && strcmp(l, "# spec=SPEC-B2-D10") == 0);
    CK(line_at(TR, 2, l, sizeof l) && strcmp(l, "# scenario=1 seed=1 policy=full") == 0);
    CK(line_at(TR, 3, l, sizeof l) && strncmp(l, "# config_digest=", 16) == 0 && strlen(l) == 32);
    snprintf(want, sizeof want, "# manifest=%s profiles=lka_steer,mirror_ctl", sim_manifest_file[SIM_MF_150]);
    CK(line_at(TR, 4, l, sizeof l) && strcmp(l, want) == 0);
    CK(line_at(TR, 5, l, sizeof l) && strcmp(l, "EV 0 0 INIT tx=7 nfn=2") == 0);
}

static void S22_neg_policy_always_named(void)
{
    char l[256];
    CK(run("1", 1, CORE_POLICY_READINESS_ONLY, TR, &R));
    CK(line_at(TR, 2, l, sizeof l) && strcmp(l, "# scenario=1 seed=1 policy=readiness_only") == 0);
    CK(line_at(TR, 5, l, sizeof l) && strcmp(l, "EV 0 0 INIT tx=7 nfn=2 policy=readiness_only") == 0);
}

static void S24_pos_footer(void)
{
    char want[128];
    uint32_t k;
    CK(run("1", 1, CORE_POLICY_FULL, TR, &R));
    snprintf(want, sizeof want, "\n# end steps=%" PRIu64 " now=%" PRId64 " state=COMMITTED reported=1\n", R.steps,
             R.now_us);
    CK(has(TR, want));
    for (k = 1; k <= 13; k++) {
        snprintf(want, sizeof want, "\n# inv BI-%u pass=%u fail=%u ne=%u", k, R.inv[k][0], R.inv[k][1], R.inv[k][2]);
        CK(has(TR, want));
    }
    snprintf(want, sizeof want, "\n# inv total pass=%u fail=%u ne=%u\n", R.inv_pass, R.inv_fail, R.inv_ne);
    CK(has(TR, want));
    CK(R.inv_pwu == 0u && !has(TR, " pwu=")); /* pwu is printed only when not 0 (B1 traces unchanged) */
    CK(TR[strlen(TR) - 1] == '\n');
}
/* S-24, Q-44: a run with a BI-11 PASS_WITH_UNKNOWN prints pwu=<n> on the BI-11 line and the total line, never as pass
 * (F-14: the route restore fails, so the route item is UNCONFIRMED) */
static void S24_pos_footer_counts_pass_with_unknown(void)
{
    char want[160];
    uint32_t k;
    CK(run("F-14", 1, CORE_POLICY_FULL, TR, &R));
    CK(R.state == CORE_ATTENTION && R.inv_fail == 0u && R.inv_pwu > 0u && R.inv[11][3] == R.inv_pwu);
    snprintf(want, sizeof want, "\n# inv BI-11 pass=%u fail=%u ne=%u pwu=%u ", R.inv[11][0], R.inv[11][1], R.inv[11][2],
             R.inv[11][3]);
    CK(has(TR, want));
    CK(R.inv_reason[11][CORE_IR_UNCONFIRMED_ITEM] == R.inv[11][3] && has(TR, " UNCONFIRMED_ITEM="));
    for (k = 1; k <= 13; k++)
        if (k != 11)
            CK(R.inv[k][3] == 0u);
    snprintf(want, sizeof want, "\n# inv total pass=%u fail=%u ne=%u pwu=%u\n", R.inv_pass, R.inv_fail, R.inv_ne,
             R.inv_pwu);
    CK(has(TR, want));
}

static void S23_pos_every_line_has_a_known_prefix(void)
{
    static const char *const P[] = {"# ", "EV ", "ST ", "AC ", "W ", "F ", "I ", "M ", "RC "};
    const char *p = TR;
    int ok = 1, lines = 0;
    sim_setup_t su;
    CK(sim_scenario("F-14", &su)); /* faults, rollback, ATTENTION: most line kinds */
    CK(run_setup("F-14", &su, 1, TR, &R));
    while (*p) {
        size_t k;
        int known = 0;
        for (k = 0; k < sizeof P / sizeof P[0]; k++)
            known = known || strncmp(p, P[k], strlen(P[k])) == 0;
        ok = ok && known;
        p = strchr(p, '\n');
        if (!p)
            break;
        p++;
        lines++;
    }
    CK(ok && lines > 100);
    CK(has(TR, "\nW ") && has(TR, "\nF "));
}

static void S25_neg_no_negative_number_no_path_no_hex_in_the_body(void)
{
    const char *body;
    CK(run("F-14", 1, CORE_POLICY_FULL, TR, &R));
    body = strstr(TR, "\nEV 0 0 INIT");
    CK(body != NULL);
    if (!body)
        return;
    CK(!strstr(body, "=-1") && !strstr(body, " -1") && !strstr(body, "0x"));
    CK(!strstr(body, "sim/") && !strstr(body, ".json") && !strstr(body, "/home"));
}

/* ---------------------------------------------------------------- S-1: determinism */
static void S1_pos_same_seed_same_trace(void)
{
    CK(run("12-cpu3", 5, CORE_POLICY_FULL, TR, &R));
    CK(run("12-cpu3", 5, CORE_POLICY_FULL, TR2, &R2));
    CK(strcmp(TR, TR2) == 0);
    CK(R.digest == R2.digest);
}

static void S1_neg_another_seed_another_trace(void)
{
    CK(run("12-cpu3", 5, CORE_POLICY_FULL, TR, &R));
    CK(run("12-cpu3", 6, CORE_POLICY_FULL, TR2, &R2));
    CK(strcmp(TR, TR2) != 0);
    CK(R.digest != R2.digest);
}

/* ---------------------------------------------------------------- S-33: invariants every step */
static void S33_pos_three_valued_count_every_step(void)
{
    uint32_t k, sum = 0;
    CK(run("1", 1, CORE_POLICY_FULL, TR, &R));
    for (k = 1; k <= 13; k++) {
        CK(R.inv[k][0] + R.inv[k][1] + R.inv[k][2] + R.inv[k][3] == (uint32_t)R.steps);
        sum += R.inv[k][0] + R.inv[k][1] + R.inv[k][2] + R.inv[k][3];
    }
    CK(sum == R.inv_pass + R.inv_fail + R.inv_ne + R.inv_pwu);
    CK(R.inv_fail == 0);
    CK(R.inv[7][2] == (uint32_t)R.steps && R.inv_reason[7][CORE_IR_NO_RECOVERY] == (uint32_t)R.steps); /* C-11 */
    CK(R.inv[1][2] == 0 && R.inv[11][2] == 0); /* the world makes BI-1 and BI-11 evaluable */
    CK(R.inv[1][0] == (uint32_t)R.steps && R.inv[11][0] == (uint32_t)R.steps);
    CK(has(TR, "\n# inv BI-7 pass=0 fail=0 ne="));
    CK(has(TR, " NO_RECOVERY="));
}

static void S33_neg_readiness_only_never_counts_bi2_bi8_as_pass(void)
{
    CK(run("10", 1, CORE_POLICY_READINESS_ONLY, TR, &R));
    CK(R.inv[2][0] == 0 && R.inv[8][0] == 0);
    CK(R.inv[2][2] == (uint32_t)R.steps && R.inv_reason[2][CORE_IR_POLICY_READINESS_ONLY] == (uint32_t)R.steps);
    CK(R.inv_fail == 0);
}

/* ---------------------------------------------------------------- S-29: manifests, scenarios */
static void S29_pos_every_manifest_parses(void)
{
    CK(load_manifests());
    CK(MAN[SIM_MF_150].hold_down_s == 1 && MAN[SIM_MF_150].rollback_window_s == 1);
    CK(MAN[SIM_MF_RC2_STEERING].cpu_affinity == 1 && MAN[SIM_MF_RC2_COMFORT].cpu_affinity == 3);
    CK(MAN[SIM_MF_200_PARKED].allowed_modes == 2u);
    CK(MAN[SIM_MF_150].version_from == MAN[SIM_MF_150].running_version);
}

static void S29_neg_a_bad_manifest_is_refused(void)
{
    static const uint8_t bad[] = "{\"update_id\": 1}";
    core_manifest_t m;
    CK(sim_load_manifest(bad, sizeof bad - 1u, &m) != MF_OK);
    CK(sim_load_manifest(NULL, 5, &m) != MF_OK);
}

static void S29_pos_scenario_ids_known(void)
{
    sim_setup_t su;
    uint32_t i, n = 0;
    for (i = 0; sim_scenario_id(i); i++)
        n += (uint32_t)sim_scenario(sim_scenario_id(i), &su);
    CK(n == i && n >= 30u);
    CK(sim_scenario("10", &su) && su.model == SIM_M_RC2 && su.mf == SIM_MF_RC2_STEERING);
}

static void S29_neg_unknown_scenario_id(void)
{
    sim_setup_t su;
    CK(sim_scenario("99", &su) == 0);
    CK(sim_scenario("", &su) == 0);
    CK(sim_scenario("F-0", &su) == 0);
    CK(sim_scenario(NULL, &su) == 0);
}

/* ---------------------------------------------------------------- Task 9 coverage (docs/COVERAGE_CLASSIFICATION.md) */
/* sim_run refuses a NULL or invalid argument with SIM_E_ARG and an empty trace (sim.h SIM_E_ARG) */
/* PROMPT 23 C2: the name helpers. Every defined value has a non-NULL, non-empty, distinct name; an out-of-range value
 * gives the fixed string "?" (never NULL, never a read outside the table). */
static void API_pos_err_and_model_names_defined_and_distinct(void)
{
    for (int i = 0; i < SIM_E_COUNT; i++) {
        const char *a = sim_err_name(i);
        CK(a != NULL && a[0] != '\0' && strcmp(a, "?") != 0);
        for (int j = 0; a && j < i; j++)
            CK(strcmp(a, sim_err_name(j)) != 0);
    }
    for (uint32_t i = 0; i < SIM_M_COUNT; i++) {
        const char *a = sim_model_name(i);
        CK(a != NULL && a[0] != '\0' && strcmp(a, "?") != 0);
        for (uint32_t j = 0; a && j < i; j++)
            CK(strcmp(a, sim_model_name(j)) != 0);
    }
    CK_STR(sim_err_name(SIM_OK), "SIM_OK");
    CK_STR(sim_err_name(SIM_E_LIMIT), "SIM_E_LIMIT");
    CK_STR(sim_model_name(SIM_M_GOOD), "good");
    CK_STR(sim_model_name(SIM_M_HOT), "hot");
}

static void API_neg_out_of_range_names_are_a_fixed_string(void)
{
    const int bad_err[] = {-1, SIM_E_COUNT, SIM_E_COUNT + 1, INT_MIN, INT_MAX};
    const uint32_t bad_model[] = {SIM_M_COUNT, SIM_M_COUNT + 1u, UINT32_MAX};
    for (size_t i = 0; i < sizeof bad_err / sizeof bad_err[0]; i++)
        CK_STR(sim_err_name(bad_err[i]), "?");
    for (size_t i = 0; i < sizeof bad_model / sizeof bad_model[0]; i++)
        CK_STR(sim_model_name(bad_model[i]), "?");
}

static void API_neg_null_or_invalid_run_arguments_refused(void)
{
    sim_setup_t su, bad;
    CK(load_manifests() && sim_scenario("1", &su));
    TR[0] = 'x';
    R.err = SIM_OK;
    CK(sim_run(NULL, "1", &su, MAN, 1, CORE_POLICY_FULL, TR, sizeof TR, &R) == SIM_E_ARG);
    CK(R.err == SIM_E_ARG && TR[0] == '\0');
    CK(sim_run(&SIM, NULL, &su, MAN, 1, CORE_POLICY_FULL, TR, sizeof TR, &R) == SIM_E_ARG);
    CK(sim_run(&SIM, "1", NULL, MAN, 1, CORE_POLICY_FULL, TR, sizeof TR, &R) == SIM_E_ARG);
    CK(sim_run(&SIM, "1", &su, NULL, 1, CORE_POLICY_FULL, TR, sizeof TR, &R) == SIM_E_ARG);
    CK(sim_run(&SIM, "1", &su, MAN, 1, CORE_POLICY_FULL, NULL, sizeof TR, &R) == SIM_E_ARG);
    CK(sim_run(&SIM, "1", &su, MAN, 1, CORE_POLICY_FULL, TR, 1, &R) == SIM_E_ARG);
    CK(sim_run(&SIM, "1", &su, MAN, 1, CORE_POLICY_FULL, TR, sizeof TR, NULL) == SIM_E_ARG);
    CK(sim_run(&SIM, "1", &su, MAN, 1, CORE_POLICY_READINESS_ONLY + 1u, TR, sizeof TR, &R) == SIM_E_ARG);
    bad = su;
    bad.pset = SIM_PS_COUNT;
    CK(sim_run(&SIM, "1", &bad, MAN, 1, CORE_POLICY_FULL, TR, sizeof TR, &R) == SIM_E_ARG);
    bad = su;
    bad.nfault = SIM_FAULT_MAX + 1u;
    CK(sim_run(&SIM, "1", &bad, MAN, 1, CORE_POLICY_FULL, TR, sizeof TR, &R) == SIM_E_ARG);
    bad = su;
    bad.adv = SIM_ADV_ALL + 1u;
    CK(sim_run(&SIM, "1", &bad, MAN, 1, CORE_POLICY_FULL, TR, sizeof TR, &R) == SIM_E_ARG);
    CK(sim_load_manifest((const uint8_t *)"{}", 2, NULL) == MF_E_ARG);
    CK(sim_crash_parse(NULL, "kill", &su.crash) == 0 && sim_crash_parse("CP-6", NULL, &su.crash) == 0 &&
       sim_crash_parse("CP-6", "kill", NULL) == 0);
    sim_campaign_setup(1, 0, NULL); /* no setup: nothing written, no fault */
    {
        uint32_t st = 99, nrec = 99;
        static const core_jrec_t jr0;
        static const uint32_t js0;
        CK(sim_journal_check(NULL, 0, &jr0, &js0, 0, 1, 0, &st, &nrec) == 0 && st == J_ST_WALKING && nrec == 0);
        CK(sim_journal_check((const uint8_t *)"x", 1, NULL, &js0, 0, 1, 0, &st, &nrec) == 0);
        CK(sim_journal_check((const uint8_t *)"x", 1, &jr0, NULL, 0, 1, 0, &st, &nrec) == 0);
    }
}
static void API_pos_valid_run_arguments_accepted(void)
{
    CK(run("1", 1, CORE_POLICY_FULL, TR, &R) && R.err == SIM_OK && TR[0] == '#');
}
/* S-30: reaching the time or step limit is an error unless the setup expects it */
static void S30_neg_limit_is_an_error_unless_expected(void)
{
    sim_setup_t su;
    CK(sim_scenario("1", &su));
    su.limit_us = 100000; /* 100 ms: before any terminal state */
    CK(load_manifests() && sim_run(&SIM, "1", &su, MAN, 1, CORE_POLICY_FULL, TR, sizeof TR, &R) == SIM_E_LIMIT);
    CK(R.err == SIM_E_LIMIT);
    CK(sim_scenario("1", &su));
    su.max_steps = 5;
    CK(sim_run(&SIM, "1", &su, MAN, 1, CORE_POLICY_FULL, TR, sizeof TR, &R) == SIM_E_LIMIT && R.steps == 5u);
}
static void S30_pos_expected_limit_ends_the_run_ok(void)
{
    sim_setup_t su;
    CK(sim_scenario("1", &su));
    su.limit_us = 100000;
    su.expect_limit = 1;
    CK(run_setup("1", &su, 1, TR, &R) && R.err == SIM_OK && R.now_us <= 100000);
    CK(R.state != CORE_COMMITTED && R.state != CORE_ROLLED_BACK && R.state != CORE_ATTENTION);
}
/* sim.h SIM_E_TRACE: a trace buffer that is too small stops the run with an error, the buffer NUL-terminated */
static void API_neg_trace_buffer_too_small_is_an_error(void)
{
    sim_setup_t su;
    size_t full;
    CK(run("1", 1, CORE_POLICY_FULL, TR, &R));
    full = strlen(TR);
    CK(sim_scenario("1", &su));
    CK(sim_run(&SIM, "1", &su, MAN, 1, CORE_POLICY_FULL, TR2, 256, &R2) == SIM_E_TRACE && R2.err == SIM_E_TRACE);
    CK(strlen(TR2) < 256u);
    /* one byte short of the full trace and its NUL: only the last footer line is lost */
    CK(sim_run(&SIM, "1", &su, MAN, 1, CORE_POLICY_FULL, TR2, full, &R2) == SIM_E_TRACE);
    CK(strlen(TR2) < full && strncmp(TR, TR2, strlen(TR2)) == 0);
}
static void API_pos_exact_trace_buffer_is_enough(void)
{
    sim_setup_t su;
    size_t full;
    CK(run("1", 1, CORE_POLICY_FULL, TR, &R));
    full = strlen(TR);
    CK(sim_scenario("1", &su));
    CK(sim_run(&SIM, "1", &su, MAN, 1, CORE_POLICY_FULL, TR2, full + 1u, &R2) == SIM_OK && strcmp(TR, TR2) == 0);
}
/* S-31: CP-8 is a crash point; a step number with a non-digit or one too large is refused */
static void S31_pos_cp8_and_large_step(void)
{
    sim_crash_t c;
    CK(sim_crash_parse("CP-8", "power", &c) == 1 && c.point == SIM_CP_8 && c.power == 1);
    CK(sim_crash_parse("step:100000000000", "kill", &c) == 1 && c.step == UINT64_C(100000000000));
}
static void S31_neg_malformed_step_refused(void)
{
    sim_crash_t c;
    CK(sim_crash_parse("step:12a", "kill", &c) == 0);
    CK(sim_crash_parse("step:-1", "kill", &c) == 0);
    CK(sim_crash_parse("step:1000000000000000", "kill", &c) == 0);
}
/* S-20: a power loss at every early step (before and while the journal header is synced) still reads back as a
 * prefix of the run's records (the S-19 check with power = 1 passes; SIM_E_JCHECK otherwise) */
static void S20_pos_early_power_crash_reads_back_as_a_prefix(void)
{
    sim_setup_t su;
    uint64_t seed;
    uint32_t st, ok = 0, n = 0;
    char p[32];
    for (seed = 1; seed <= 20; seed++)
        for (st = 2; st <= 8; st++) {
            CK(sim_scenario("1", &su));
            snprintf(p, sizeof p, "step:%u", st);
            CK(sim_crash_parse(p, "power", &su.crash));
            n++;
            ok += run_setup("1", &su, seed, TR, &R) && R.crashed == 1 &&
                  (R.jstatus == J_ST_TORN || R.jstatus == J_ST_CLEAN || R.jstatus == J_ST_EMPTY ||
                   R.jstatus == J_ST_NO_HEADER);
        }
    CK(ok == n);
}

/* ---------------------------------------------------------------- S-37 sweep mode, S-38 tick parameter */
static long long st_step(const char *tr, const char *from_to)
{
    const char *p = strstr(tr, from_to);
    long long n;
    if (!p)
        return -1;
    while (p > tr && p[-1] != '\n')
        p--;
    return sscanf(p, "ST %lld", &n) == 1 ? n : -1;
}
static void S37_pos_sweep_publishes_candidate_signals_in_start(void)
{
    sim_setup_t su;
    uint32_t seed;
    int seen_ready = 0, seen_prio = 0, late = 0;
    for (seed = 1; seed <= 200; seed++) { /* a delivery crossing the VALIDATE entry is rare per run */
        long long sv, vv, tsv, tvv;
        const char *p;
        CK(load_manifests() && sim_scenario("1", &su));
        su.sweep = 1;
        CK(run_setup("1", &su, seed, TR, &R));
        CK(R.state == CORE_COMMITTED);
        sv = st_step(TR, " STAGE START\n");
        vv = st_step(TR, " START VALIDATE\n");
        tsv = step_time(TR, (uint64_t)sv);
        tvv = step_time(TR, (uint64_t)vv);
        CK(tsv >= 0 && tvv > tsv);
        for (p = TR; (p = strstr(p, "\nEV ")) != NULL;) {
            long long n, t, ts;
            char sig[32];
            p++;
            if (sscanf(p, "EV %lld %lld SMP sig=%31s fn=- ts=%lld", &n, &t, sig, &ts) != 4)
                continue;
            if (ts >= tsv && ts < tvv) {
                seen_ready += strcmp(sig, "candidate_ready") == 0;
                seen_prio += strcmp(sig, "candidate_priority") == 0;
                late += n > vv; /* taken in START, delivered in VALIDATE */
            }
        }
    }
    CK(seen_ready > 0 && seen_prio > 0); /* unsubscribed in START, published only in sweep mode */
    CK(late > 0);                         /* the delivery delay crosses the VALIDATE entry */
}
static void S37_neg_default_publishes_only_subscribed_and_instantly(void)
{
    uint32_t seed;
    for (seed = 1; seed <= 20; seed++) {
        const char *p;
        CK(run("1", seed, CORE_POLICY_FULL, TR, &R));
        CK(!has(TR, "type=NOTE name=not_subscribed ref=0") && !has(TR, "type=NOTE name=not_subscribed ref=2"));
        for (p = TR; (p = strstr(p, "\nEV ")) != NULL;) {
            long long n, t, ts;
            char sig[32];
            p++;
            if (sscanf(p, "EV %lld %lld SMP sig=%31s fn=%*s ts=%lld", &n, &t, sig, &ts) == 4)
                CK(ts == t); /* delivered at its publication instant (S-3.3) */
        }
    }
}
static void S37_pos_start_duration_below_the_start_timeout(void)
{
    sim_setup_t su;
    uint32_t seed;
    long long mx = 0;
    for (seed = 1; seed <= 50; seed++) {
        const char *e, *c;
        long long n, cn, t0, t1;
        CK(load_manifests() && sim_scenario("8", &su));
        su.sweep = 1;
        CK(run_setup("8", &su, seed, TR, &R));
        e = strstr(TR, " EFF kind=start ");
        c = strstr(TR, " kind=start out=1 ");
        CK(e && c);
        if (!e || !c)
            continue;
        while (e > TR && e[-1] != '\n')
            e--;
        while (c > TR && c[-1] != '\n')
            c--;
        CK(sscanf(e, "AC %lld", &n) == 1 && sscanf(c, "EV %lld %lld", &cn, &t1) == 2);
        t0 = step_time(TR, (uint64_t)n);
        CK(t1 - t0 >= 0 && t1 - t0 < 5000000); /* start_timeout_ms = 5000 (SPEC §14.2 example configuration) */
        if (t1 - t0 > mx)
            mx = t1 - t0;
    }
    CK(mx > 100000); /* the range extends beyond the default table (S-8: 20 … 100 ms) */
}
static void S38_pos_tick_period_is_a_parameter(void)
{
    sim_setup_t su;
    const char *p = TR;
    long long n, t, prev = -1;
    int ticks = 0, ok = 1;
    CK(load_manifests() && sim_scenario("1", &su));
    su.tick_us = 2000;
    CK(run_setup("1", &su, 1, TR, &R));
    while ((p = strstr(p, "\nEV ")) != NULL) {
        char kind[16];
        p++;
        if (sscanf(p, "EV %lld %lld %15s", &n, &t, kind) == 3 && strcmp(kind, "TICK") == 0) {
            ok = ok && t % 2000 == 0 && (prev < 0 || t - prev == 2000);
            prev = t;
            ticks++;
        }
    }
    CK(ticks > 100 && ok);
}
static void S38_neg_window_width_does_not_follow_the_tick(void)
{
    sim_setup_t su;
    const char *m;
    long long t0, u, w0, w1;
    CK(load_manifests() && sim_scenario("F-05a", &su));
    su.tick_us = 10000;
    CK(run_setup("F-05a", &su, 1, TR, &R));
    m = strstr(TR, "\nM ");
    CK(m != NULL);
    if (m) {
        CK(sscanf(m, "\nM %*s t0=%lld unknown_at=%lld window=%lld..%lld", &t0, &u, &w0, &w1) == 4);
        CK(w1 - w0 == SIM_WINDOW_US); /* the plan's +5 ms, not the 10 ms tick */
    }
}

/* S-39 adversarial mode: each class is injected (counted) and leaves visible traces; with adv = 0 nothing changes */
static void S39_pos_each_adversarial_class_injected(void)
{
    sim_setup_t su;
    uint32_t seed, k;
    uint64_t n[8] = {0}, calls = 0;
    int unk_ev = 0, unk_sig = 0, dup = 0, stale = 0, jd = 0;
    for (seed = 1; seed <= 20; seed++) {
        CK(load_manifests() && sim_scenario("1", &su));
        su.adv = SIM_ADV_ALL;
        su.limit_us = INT64_C(400000000);
        (void)run_setup("1", &su, seed, TR, &R);
        CK(R.err == SIM_OK && R.inv_fail == 0 && R.null_bad == 0);
        for (k = 0; k < 8; k++)
            n[k] += R.adv_n[k];
        calls += R.null_calls;
        unk_ev += has(TR, "type=NOTE name=unexpected_event");
        unk_sig += has(TR, "type=NOTE name=invalid_sample");
        dup += has(TR, "type=NOTE name=duplicate_completion") || has(TR, "type=NOTE name=late_completion") ||
               has(TR, "type=NOTE name=obsolete_completion");
        stale += has(TR, "type=NOTE name=stale_sample");
        jd += has(TR, "type=NOTE name=duplicate_durable");
    }
    for (k = 0; k < 8; k++)
        CK(n[k] > 0);
    CK(calls >= 3u * n[6]); /* three NULL calls per S-39 null step */
    CK(unk_ev > 0 && unk_sig > 0 && dup > 0 && stale > 0 && jd > 0);
}
static void S39_neg_adv_off_changes_nothing(void)
{
    sim_setup_t su;
    uint32_t seed, k;
    for (seed = 1; seed <= 5; seed++) {
        CK(load_manifests() && sim_scenario("10", &su));
        CK(run_setup("10", &su, seed, TR, &R));
        for (k = 0; k < 8; k++)
            CK(R.adv_n[k] == 0);
        CK(R.null_calls == 0);
        su.adv = SIM_ADV_DUP; /* one class on: the trace differs from the plain run */
        CK(run_setup("10", &su, seed, TR2, &R2) || R2.err == SIM_OK);
        CK(strcmp(TR, TR2) != 0 || R2.adv_n[0] == 0);
    }
}
/* S-40 observer: called once per core step, after the step, with the event of that step */
static uint64_t OBS_N, OBS_BAD;
static void obs_count(void *ctx, const sim_t *s, const core_event_t *ev)
{
    (void)ctx;
    OBS_N++;
    if (ev == NULL || s->steps != OBS_N || s->st.step_count != s->before.step_count + 1u)
        OBS_BAD++;
}
static void S40_pos_observer_called_after_every_step(void)
{
    sim_setup_t su;
    CK(load_manifests() && sim_scenario("1", &su));
    OBS_N = OBS_BAD = 0;
    su.observe = obs_count;
    CK(run_setup("1", &su, 1, TR, &R));
    CK(OBS_N == R.steps && OBS_BAD == 0 && R.steps > 0);
    /* the observer does not change the run */
    su.observe = NULL;
    CK(run_setup("1", &su, 1, TR2, &R2));
    CK(strcmp(TR, TR2) == 0);
}
static void S40_neg_no_observer_no_call(void)
{
    sim_setup_t su;
    CK(load_manifests() && sim_scenario("1", &su));
    OBS_N = 0;
    CK(run_setup("1", &su, 1, TR, &R));
    CK(OBS_N == 0);
}

static const th_case_t cases[] = {
    {"S5_pos_time_then_internal_then_canonical_then_insertion", S5_pos_time_then_internal_then_canonical_then_insertion},
    {"S5_pos_equal_items_keep_insertion_order", S5_pos_equal_items_keep_insertion_order},
    {"S5_neg_overflow_is_an_error", S5_neg_overflow_is_an_error},
    {"S6_pos_tick_every_5ms", S6_pos_tick_every_5ms},
    {"S37_pos_sweep_publishes_candidate_signals_in_start", S37_pos_sweep_publishes_candidate_signals_in_start},
    {"S37_neg_default_publishes_only_subscribed_and_instantly", S37_neg_default_publishes_only_subscribed_and_instantly},
    {"S37_pos_start_duration_below_the_start_timeout", S37_pos_start_duration_below_the_start_timeout},
    {"S38_pos_tick_period_is_a_parameter", S38_pos_tick_period_is_a_parameter},
    {"S38_neg_window_width_does_not_follow_the_tick", S38_neg_window_width_does_not_follow_the_tick},
    {"S39_pos_each_adversarial_class_injected", S39_pos_each_adversarial_class_injected},
    {"S39_neg_adv_off_changes_nothing", S39_neg_adv_off_changes_nothing},
    {"S40_pos_observer_called_after_every_step", S40_pos_observer_called_after_every_step},
    {"S40_neg_no_observer_no_call", S40_neg_no_observer_no_call},
    {"S6_neg_no_tick_off_the_grid", S6_neg_no_tick_off_the_grid},
    {"S8_pos_completion_latency_inside_the_table", S8_pos_completion_latency_inside_the_table},
    {"S9_pos_proxy_applies_a_higher_aid", S9_pos_proxy_applies_a_higher_aid},
    {"S9_neg_proxy_rejects_a_lower_or_equal_aid", S9_neg_proxy_rejects_a_lower_or_equal_aid},
    {"S27_pos_import_fail_injected_and_reported", S27_pos_import_fail_injected_and_reported},
    {"S27_neg_no_fault_no_f_line", S27_neg_no_fault_no_f_line},
    {"S28_pos_hang_never_completes", S28_pos_hang_never_completes},
    {"S28_neg_hang_of_another_kind_leaves_import_alone", S28_neg_hang_of_another_kind_leaves_import_alone},
    {"S19_pos_journal_reads_back_as_the_run", S19_pos_journal_reads_back_as_the_run},
    {"S19_neg_a_changed_byte_or_record_is_detected", S19_neg_a_changed_byte_or_record_is_detected},
    {"S18_pos_jd_only_after_a_finished_sync", S18_pos_jd_only_after_a_finished_sync},
    {"S18_neg_jfail_gives_one_jf_and_no_later_jd", S18_neg_jfail_gives_one_jf_and_no_later_jd},
    {"S20_pos_kill_keeps_every_record_and_recovers", S20_pos_kill_keeps_every_record_and_recovers},
    {"S20_pos_power_loses_unsynced_records_with_a_torn_tail", S20_pos_power_loses_unsynced_records_with_a_torn_tail},
    {"S31_neg_unknown_crash_point_refused", S31_neg_unknown_crash_point_refused},
    {"S31_pos_step_crash_before_the_named_step", S31_pos_step_crash_before_the_named_step},
    {"S22_pos_header_lines_exact", S22_pos_header_lines_exact},
    {"S22_neg_policy_always_named", S22_neg_policy_always_named},
    {"S24_pos_footer", S24_pos_footer},
    {"S24_pos_footer_counts_pass_with_unknown", S24_pos_footer_counts_pass_with_unknown},
    {"S23_pos_every_line_has_a_known_prefix", S23_pos_every_line_has_a_known_prefix},
    {"S25_neg_no_negative_number_no_path_no_hex_in_the_body", S25_neg_no_negative_number_no_path_no_hex_in_the_body},
    {"S1_pos_same_seed_same_trace", S1_pos_same_seed_same_trace},
    {"S1_neg_another_seed_another_trace", S1_neg_another_seed_another_trace},
    {"S33_pos_three_valued_count_every_step", S33_pos_three_valued_count_every_step},
    {"S33_neg_readiness_only_never_counts_bi2_bi8_as_pass", S33_neg_readiness_only_never_counts_bi2_bi8_as_pass},
    {"S29_pos_every_manifest_parses", S29_pos_every_manifest_parses},
    {"S29_neg_a_bad_manifest_is_refused", S29_neg_a_bad_manifest_is_refused},
    {"S29_pos_scenario_ids_known", S29_pos_scenario_ids_known},
    {"S29_neg_unknown_scenario_id", S29_neg_unknown_scenario_id},
    {"API_pos_err_and_model_names_defined_and_distinct", API_pos_err_and_model_names_defined_and_distinct},
    {"API_neg_out_of_range_names_are_a_fixed_string", API_neg_out_of_range_names_are_a_fixed_string},
    {"API_neg_null_or_invalid_run_arguments_refused", API_neg_null_or_invalid_run_arguments_refused},
    {"API_pos_valid_run_arguments_accepted", API_pos_valid_run_arguments_accepted},
    {"S30_neg_limit_is_an_error_unless_expected", S30_neg_limit_is_an_error_unless_expected},
    {"S30_pos_expected_limit_ends_the_run_ok", S30_pos_expected_limit_ends_the_run_ok},
    {"API_neg_trace_buffer_too_small_is_an_error", API_neg_trace_buffer_too_small_is_an_error},
    {"API_pos_exact_trace_buffer_is_enough", API_pos_exact_trace_buffer_is_enough},
    {"S31_pos_cp8_and_large_step", S31_pos_cp8_and_large_step},
    {"S31_neg_malformed_step_refused", S31_neg_malformed_step_refused},
    {"S20_pos_early_power_crash_reads_back_as_a_prefix", S20_pos_early_power_crash_reads_back_as_a_prefix},
};

int main(void) { return th_run("test_sim", cases, sizeof cases / sizeof cases[0]); }
