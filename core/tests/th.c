/* core/tests/th.c: test harness implementation (see th.h). */
#include "th.h"

static th_t th_storage;
th_t *T = &th_storage;
int th_test_failed;
th_hook_fn th_hook;
static int th_total_checks, th_total_fails;

void th_ck(int ok, const char *file, int line, const char *what)
{
    th_total_checks++;
    if (!ok) {
        th_total_fails++;
        th_test_failed = 1;
        printf("    check failed %s:%d: %s\n", file, line, what);
    }
}

void th_ck_str(const char *got, const char *want, const char *file, int line)
{
    th_total_checks++;
    if (strcmp(got, want) != 0) {
        th_total_fails++;
        th_test_failed = 1;
        printf("    text mismatch %s:%d\n    --- want\n%s    --- got\n%s    ---\n", file, line, want, got);
    }
}

int th_run(const char *suite, const th_case_t *cases, size_t n)
{
    size_t i, failed = 0;
    for (i = 0; i < n; i++) {
        th_test_failed = 0;
        cases[i].fn();
        printf("%s %s\n", th_test_failed ? "FAIL" : "ok  ", cases[i].id);
        if (th_test_failed)
            failed++;
    }
    printf("%s: %zu tests, %zu failed (%d checks, %d failed)\n", suite, n, failed, th_total_checks, th_total_fails);
    return failed ? 1 : 0;
}

core_config_t th_cfg(void)
{
    core_config_t c;
    memset(&c, 0, sizeof c);
    c.journal_timeout_ms = 100;
    c.check_timeout_ms = 1000;
    c.import_timeout_ms = 5000;
    c.stage_timeout_ms = 5000;
    c.start_timeout_ms = 5000;
    c.route_switch_timeout_ms = 100;
    c.remove_timeout_ms = 5000;
    c.contain_timeout_ms = 50;
    c.route_restore_timeout_ms = 100;
    c.stop_grace_ms = 200;
    c.stop_forced_timeout_ms = 50;
    c.ready_max_age_ms = 1000;
    c.ignored_note_cap = 16;
    c.act_cap = 16;
    c.mode_max_age_ms = 3000; /* SPEC §14.2 [ASSUMPTION]; policy_mode = full (0) */
    return c;
}

core_manifest_t th_m1(void)
{
    core_manifest_t m;
    memset(&m, 0, sizeof m);
    m.update_id = 42;
    m.version_from = 140;
    m.version_to = 150;
    m.running_version = 140;
    m.allowed_modes = 6;
    m.cpu_affinity = 3;
    m.priority_cap = 60;
    m.recheck = 3;
    m.window_ms = 1000;
    m.precondition_timeout_s = 120;
    m.hold_down_s = 1;
    m.rollback_window_s = 1;
    m.evidence_timeout_s = 30;
    m.watch_evidence_timeout_s = 5;
    m.probe_timeout_ms = 2000;
    m.readiness_timeout_s = 30;
    return m;
}

core_manifest_t th_m2(void)
{
    core_manifest_t m = th_m1();
    m.cpu_affinity = 1;
    return m;
}

core_profile_t th_mirror(void)
{
    core_profile_t p;
    memset(&p, 0, sizeof p);
    p.cpu = 3;
    p.period_us = 50000;
    p.deadline_us = 40000;
    p.warn_us = 30000;
    p.safety_relevant = 0;
    p.window_ms = 1000;
    p.budget_samples = 20;
    p.max_misses = 2;
    p.has_warn_budget = 0;
    p.max_warnings = 0;
    p.max_age_ms = 150;
    p.unknown_reaction_ms = 500;
    p.allowed_cpu_mask = (1u << 1) | (1u << 3);
    return p;
}

core_profile_t th_lka(void)
{
    core_profile_t p;
    memset(&p, 0, sizeof p);
    p.cpu = 1;
    p.period_us = 10000;
    p.deadline_us = 5000;
    p.warn_us = 3000;
    p.safety_relevant = 1;
    p.window_ms = 1000;
    p.budget_samples = 100;
    p.max_misses = 0;
    p.has_warn_budget = 1;
    p.max_warnings = 0;
    p.max_age_ms = 30;
    p.unknown_reaction_ms = 50;
    p.allowed_cpu_mask = (1u << 1) | (1u << 3);
    return p;
}

int th_init_cfg(const core_profile_t *prof, uint32_t nfn, const core_config_t *cfg)
{
    memset(T, 0, sizeof *T);
    T->rc = core_init(&T->st, 7, nfn, prof, cfg, 0);
    CK(T->rc == CORE_OK); /* every harness init is a valid configuration; invalid ones call core_init directly */
    core_trace_begin(&T->trace, T->full, sizeof T->full);
    core_trace_init_line_p(&T->trace, 0, 7, nfn, cfg ? cfg->policy_mode : 0u);
    T->now = 0;
    return T->rc;
}

int th_init(const core_profile_t *prof, uint32_t nfn)
{
    core_config_t c = th_cfg();
    return th_init_cfg(prof, nfn, &c);
}

int th_init_mirror(void)
{
    core_profile_t p = th_mirror();
    return th_init(&p, 1);
}

int th_init_lka(void)
{
    core_profile_t p = th_lka();
    return th_init(&p, 1);
}

int th_init_both(void)
{
    core_profile_t p[2];
    p[0] = th_mirror();
    p[0].cpu = 1; /* off-CPU for M1 (cpu 3); mirror timing so that the 100 ms feed keeps it fresh */
    p[1] = th_mirror();
    return th_init(p, 2);
}

static core_event_t e0(uint32_t type)
{
    core_event_t e;
    memset(&e, 0, sizeof e);
    e.type = type;
    return e;
}

core_event_t e_start(const core_manifest_t *m)
{
    core_event_t e = e0(CORE_EV_START);
    e.manifest = *m;
    return e;
}

core_event_t e_check(uint32_t t, uint32_t v, uint32_t d, uint32_t mode, uint32_t seq, int64_t ts)
{
    core_event_t e = e0(CORE_EV_CHECK);
    e.target_ok = t;
    e.version_ok = v;
    e.digest_ok = d;
    e.mode = mode;
    e.mode_seq = seq;
    e.ts_us = ts;
    return e;
}

core_event_t e_cmp(uint32_t aid, uint32_t kind, uint32_t out, uint32_t backend, uint32_t running, uint32_t mode,
                   uint32_t seq)
{
    core_event_t e = e0(CORE_EV_CMP);
    e.txid = 7;
    e.aid = aid;
    e.kind = kind;
    e.out = out;
    e.backend = backend;
    e.running = running;
    e.mode = mode;
    e.mode_seq = seq;
    return e;
}

core_event_t e_cmptx(uint32_t txid, uint32_t aid, uint32_t kind, uint32_t out, uint32_t backend, uint32_t running)
{
    core_event_t e = e_cmp(aid, kind, out, backend, running, 0, 0);
    e.txid = txid;
    return e;
}

core_event_t e_jd(uint32_t rec)
{
    core_event_t e = e0(CORE_EV_JD);
    e.rec = rec;
    return e;
}

core_event_t e_jf(uint32_t rec)
{
    core_event_t e = e0(CORE_EV_JF);
    e.rec = rec;
    return e;
}

core_event_t e_smp(uint32_t sig, uint32_t fn, int64_t ts, uint32_t a, uint32_t b, uint32_t c)
{
    core_event_t e = e0(CORE_EV_SMP);
    e.sig = sig;
    e.fn = fn;
    e.ts_us = ts;
    e.a = a;
    e.b = b;
    e.c = c;
    return e;
}

core_event_t e_mode(uint32_t mode, uint32_t seq, int64_t ts)
{
    core_event_t e = e0(CORE_EV_MODE);
    e.mode = mode;
    e.mode_seq = seq;
    e.ts_us = ts;
    return e;
}

core_event_t e_tick(void) { return e0(CORE_EV_TICK); }
core_event_t e_cunav(void) { return e0(CORE_EV_CUNAV); }

/* Render the step (without its EV line) with the step number replaced by '*'. */
static void th_render_last(int64_t now, const core_event_t *ev)
{
    static char buf[16384];
    core_trace_t t;
    const char *p;
    char *o = T->last, *end = T->last + sizeof T->last - 1;
    core_trace_begin(&t, buf, sizeof buf);
    core_trace_step(&t, T->st.step_count, now, ev, &T->out);
    p = strchr(buf, '\n');
    p = p ? p + 1 : buf + strlen(buf);
    while (*p && o < end) {
        /* line: "ST n ..." or "AC n ..." */
        if ((p[0] == 'S' || p[0] == 'A') && p[2] == ' ') {
            *o++ = p[0];
            *o++ = p[1];
            *o++ = ' ';
            *o++ = '*';
            p += 3;
            while (*p >= '0' && *p <= '9')
                p++;
        }
        while (*p && *p != '\n' && o < end)
            *o++ = *p++;
        if (*p == '\n' && o < end)
            *o++ = *p++;
    }
    *o = '\0';
}

int S(int64_t now, core_event_t ev)
{
    static core_state_t before;
    if (th_hook)
        before = T->st;
    memset(&T->out, 0, sizeof T->out);
    T->rc = core_step(&T->st, &ev, now, &T->out);
    T->now = now;
    T->last[0] = '\0';
    if (T->rc == CORE_OK) {
        core_trace_step(&T->trace, T->st.step_count, now, &ev, &T->out);
        th_render_last(now, &ev);
        if (th_hook)
            th_hook(&before, &ev, now);
    }
    return T->rc;
}

int th_count(uint32_t cls)
{
    uint32_t i;
    int n = 0;
    for (i = 0; i < T->out.n_act && i < CORE_ACT_CAP_MAX; i++)
        if (T->out.act[i].cls == cls)
            n++;
    return n;
}

const core_action_t *th_j(uint32_t type, uint32_t name)
{
    uint32_t i;
    for (i = 0; i < T->out.n_act && i < CORE_ACT_CAP_MAX; i++)
        if (T->out.act[i].cls == CORE_ACT_J && T->out.act[i].j.type == type && T->out.act[i].j.name == name)
            return &T->out.act[i];
    return NULL;
}

const core_action_t *th_eff(uint32_t kind)
{
    uint32_t i;
    for (i = 0; i < T->out.n_act && i < CORE_ACT_CAP_MAX; i++)
        if (T->out.act[i].cls == CORE_ACT_EFF && T->out.act[i].eff.kind == kind)
            return &T->out.act[i];
    return NULL;
}

const core_action_t *th_rep(uint32_t what)
{
    uint32_t i;
    for (i = 0; i < T->out.n_act && i < CORE_ACT_CAP_MAX; i++)
        if (T->out.act[i].cls == CORE_ACT_REPORT && T->out.act[i].rep.what == what)
            return &T->out.act[i];
    return NULL;
}

int th_note(uint32_t name) { return th_j(CORE_J_NOTE, name) != NULL; }

void th_to_check(const core_manifest_t *m)
{
    CK(S(1000, e_start(m)) == CORE_OK);
    CK(T->st.state == CORE_CHECK);
}

void th_to_import(const core_manifest_t *m)
{
    th_to_check(m);
    CK(S(2000, e_check(1, 1, 1, CORE_MODE_DRIVE, 5, 1500)) == CORE_OK);
    CK(T->st.state == CORE_IMPORT);
}

void th_to_validate(const core_manifest_t *m)
{
    th_to_import(m);
    S(3000, e_jd(3));
    S(4000, e_cmp(1, CORE_K_IMPORT, 1, 0, 0, 0, 0));
    S(5000, e_jd(4));
    S(6000, e_jd(5));
    S(7000, e_cmp(2, CORE_K_STAGE, 1, 0, 0, 0, 0));
    S(8000, e_jd(6));
    S(9000, e_jd(7));
    S(10000, e_cmp(3, CORE_K_START, 1, 0, 1, 0, 0));
    S(11000, e_jd(8));
    CK(T->st.state == CORE_VALIDATE);
    CK(T->st.next_rec == 9 && T->st.next_aid == 4);
}

static uint32_t th_expected_backend(void)
{
    return T->st.switch_done ? CORE_BACKEND_CAND : CORE_BACKEND_PREV;
}

static void th_fns(int64_t now)
{
    uint32_t i;
    for (i = 0; i < T->st.nfn; i++)
        S(now, e_smp(CORE_SIG_FN, i, now, T->st.prof[i].budget_samples, 0, 0));
}

void th_all_pass(int64_t now)
{
    S(now, e_smp(CORE_SIG_READY, 0, now, CORE_READY, 0, 0));
    S(now, e_smp(CORE_SIG_ALIVE, 0, now, CORE_RUNNING, 0, 0));
    S(now, e_smp(CORE_SIG_PRIORITY, 0, now, CORE_OBSERVED, 10, 0));
    S(now, e_smp(CORE_SIG_ROUTE, 0, now, CORE_OBSERVED, th_expected_backend(), 0));
    th_fns(now);
}

void th_feed(int64_t t0, int64_t t1)
{
    int64_t t;
    for (t = t0; t <= t1; t += 100000) {
        if ((t - t0) % 500000 == 0)
            th_all_pass(t);
        else
            th_fns(t);
    }
}

void th_to_promote(const core_manifest_t *m)
{
    th_to_validate(m);
    th_feed(20000, 20000);
    S(20000, e_tick());
    th_feed(120000, 1020000);
    S(1020000, e_tick());
    CK(T->st.state == CORE_PROMOTE && T->st.phase == CORE_PH_INTENT_WAIT);
    CK(T->st.next_rec == 11 && T->st.next_aid == 5);
}

void th_to_switch(const core_manifest_t *m)
{
    th_to_promote(m);
    S(1021000, e_jd(10));
    CK(T->st.state == CORE_PROMOTE && T->st.phase == CORE_PH_EFFECT_WAIT);
}

void th_to_watch(const core_manifest_t *m)
{
    th_to_switch(m);
    S(1022000, e_cmp(4, CORE_K_ROUTE_SWITCH, 1, CORE_BACKEND_CAND, 0, CORE_MODE_DRIVE, 5));
    S(1023000, e_jd(11));
    CK(T->st.state == CORE_WATCH);
    CK(T->st.next_rec == 12 && T->st.next_aid == 5);
}

/* shared scenario helpers (see th.h) */
core_manifest_t th_m_drive_only(void)
{
    core_manifest_t m = th_m1();
    m.allowed_modes = 1u << CORE_MODE_DRIVE; /* 4 */
    return m;
}

/* --- helpers to reach intermediate points of the forward lifecycle (Example 1 times) --- */
void th_to_import_effect(const core_manifest_t *m) /* IMPORT EFFECT_WAIT: EFF import at 3000 (deadline 5003000) */
{
    th_to_import(m);
    S(3000, e_jd(3));
}
void th_to_import_done(const core_manifest_t *m) /* IMPORT DONE_WAIT (DONE rec 4) */
{
    th_to_import_effect(m);
    S(4000, e_cmp(1, CORE_K_IMPORT, 1, 0, 0, 0, 0));
}
void th_to_stage_done(const core_manifest_t *m) /* STAGE DONE_WAIT (DONE rec 6) */
{
    th_to_import_done(m);
    S(5000, e_jd(4));
    S(6000, e_jd(5));
    S(7000, e_cmp(2, CORE_K_STAGE, 1, 0, 0, 0, 0));
}
void th_to_start_intent(const core_manifest_t *m) /* START INTENT_WAIT (INTENT rec 7, aid 3) at 8000 */
{
    th_to_stage_done(m);
    S(8000, e_jd(6));
    CK(T->st.state == CORE_START && T->st.phase == CORE_PH_INTENT_WAIT);
}
void th_to_start_effect(const core_manifest_t *m) /* START EFFECT_WAIT: EFF start at 9000 */
{
    th_to_start_intent(m);
    S(9000, e_jd(7));
    CK(T->st.phase == CORE_PH_EFFECT_WAIT);
}
void th_to_start_prehold(void) /* drive-only manifest; mode PARKED before the START INTENT is durable */
{
    core_manifest_t m = th_m_drive_only();
    th_to_start_intent(&m);
    S(8500, e_mode(CORE_MODE_PARKED, 6, 8500));
    S(9000, e_jd(7));
}
void th_validate_rollback(void) /* VALIDATE -> ROLLBACK at 30000: contain aid 4 (dl 80000), graceful aid 5 (dl 230000), next rec 10 */
{
    core_manifest_t m = th_m1();
    th_to_validate(&m);
    th_all_pass(20000);
    S(20000, e_tick());
    S(30000, e_smp(CORE_SIG_ALIVE, 0, 30000, CORE_NOT_RUNNING, 0, 0));
    S(30000, e_tick());
    CK(T->st.state == CORE_ROLLBACK);
}
void th_watch_rollback(void) /* Example 3: WATCH -> ROLLBACK at 1150000: aids 5/6/7, deadlines 1200000/1250000/1350000, next rec 13 */
{
    core_manifest_t m = th_m1();
    th_to_watch(&m);
    S(1150000, e_smp(CORE_SIG_ALIVE, 0, 1150000, CORE_NOT_RUNNING, 0, 0));
    S(1150000, e_tick());
    CK(T->st.state == CORE_ROLLBACK);
}
void th_check_hold(core_manifest_t *m) /* CHECK hold at 2000 (HOLD rec 2), drive-only manifest */
{
    *m = th_m_drive_only();
    th_to_check(m);
    S(2000, e_check(1, 1, 1, CORE_MODE_PARKED, 5, 1500));
    CK(T->st.phase == CORE_PH_CHECK_HOLD);
}

