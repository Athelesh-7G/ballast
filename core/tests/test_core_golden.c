/* core/tests/test_core_golden.c: the golden decision traces of docs/SPEC.md §14.3–§14.5, byte for byte.
 * The expected text below is copied verbatim from SPEC §14 (generated from the SPEC code blocks; Example 2 and 3
 * reuse Example 1's steps as the SPEC states). The events are taken from the EV lines of the expected text, so
 * the trace writer's EV format is checked too. */
#include <stdlib.h>
#include "th.h"

static const char *const EX1_L[] = {
    "EV 0 0 INIT tx=7 nfn=1\n",
    "EV 1 1000 START update=42 from=140 to=150 running=140 modes=6 cpu=3 cap=60 recheck=3 window_ms=1000 pre_s=120 hold_s=1 rbw_s=1 ev_s=30 wev_s=5 probe_ms=2000 ready_s=30\n",
    "ST 1 IDLE CHECK\n",
    "AC 1 0 J rec=1 tx=7 type=DECISION name=update_request update=42 from=140 to=150\n",
    "EV 2 2000 CHECK target=1 version=1 digest=1 mode=2 seq=5 ts=1500\n",
    "ST 2 CHECK IMPORT\n",
    "AC 2 0 J rec=2 tx=7 type=DECISION name=check_passed mode=2 seq=5\n",
    "AC 2 1 J rec=3 tx=7 type=INTENT name=import aid=1\n",
    "EV 3 3000 JD rec=3\n",
    "AC 3 0 EFF kind=import tx=7 aid=1 deadline=5003000 arg=0\n",
    "EV 4 4000 CMP tx=7 aid=1 kind=import out=1 backend=0 running=0 mode=0 seq=0\n",
    "AC 4 0 J rec=4 tx=7 type=DONE name=import aid=1 result=ok cause=-\n",
    "EV 5 5000 JD rec=4\n",
    "ST 5 IMPORT STAGE\n",
    "AC 5 0 J rec=5 tx=7 type=INTENT name=stage aid=2\n",
    "EV 6 6000 JD rec=5\n",
    "AC 6 0 EFF kind=stage tx=7 aid=2 deadline=5006000 arg=0\n",
    "EV 7 7000 CMP tx=7 aid=2 kind=stage out=1 backend=0 running=0 mode=0 seq=0\n",
    "AC 7 0 J rec=6 tx=7 type=DONE name=stage aid=2 result=ok cause=-\n",
    "EV 8 8000 JD rec=6\n",
    "ST 8 STAGE START\n",
    "AC 8 0 J rec=7 tx=7 type=INTENT name=start aid=3\n",
    "EV 9 9000 JD rec=7\n",
    "AC 9 0 EFF kind=start tx=7 aid=3 deadline=5009000 arg=0\n",
    "EV 10 10000 CMP tx=7 aid=3 kind=start out=1 backend=0 running=1 mode=0 seq=0\n",
    "AC 10 0 J rec=8 tx=7 type=DONE name=start aid=3 result=ok cause=-\n",
    "EV 11 11000 JD rec=8\n",
    "ST 11 START VALIDATE\n",
    "EV 12 20000 SMP sig=candidate_ready fn=- ts=20000 a=1 b=0 c=0\n",
    "EV 13 20000 SMP sig=candidate_alive fn=- ts=20000 a=1 b=0 c=0\n",
    "EV 14 20000 SMP sig=candidate_priority fn=- ts=20000 a=1 b=10 c=0\n",
    "EV 15 20000 SMP sig=route_confirmed fn=- ts=20000 a=1 b=1 c=0\n",
    "EV 16 20000 SMP sig=fn fn=0 ts=20000 a=20 b=0 c=0\n",
    "EV 17 20000 TICK\n",
    "EV 18 120000 SMP sig=fn fn=0 ts=120000 a=20 b=0 c=0\n",
    "EV 19 220000 SMP sig=fn fn=0 ts=220000 a=20 b=0 c=0\n",
    "EV 20 320000 SMP sig=fn fn=0 ts=320000 a=20 b=0 c=0\n",
    "EV 21 420000 SMP sig=fn fn=0 ts=420000 a=20 b=0 c=0\n",
    "EV 22 520000 SMP sig=candidate_ready fn=- ts=520000 a=1 b=0 c=0\n",
    "EV 23 520000 SMP sig=candidate_alive fn=- ts=520000 a=1 b=0 c=0\n",
    "EV 24 520000 SMP sig=candidate_priority fn=- ts=520000 a=1 b=10 c=0\n",
    "EV 25 520000 SMP sig=route_confirmed fn=- ts=520000 a=1 b=1 c=0\n",
    "EV 26 520000 SMP sig=fn fn=0 ts=520000 a=20 b=0 c=0\n",
    "EV 27 620000 SMP sig=fn fn=0 ts=620000 a=20 b=0 c=0\n",
    "EV 28 720000 SMP sig=fn fn=0 ts=720000 a=20 b=0 c=0\n",
    "EV 29 820000 SMP sig=fn fn=0 ts=820000 a=20 b=0 c=0\n",
    "EV 30 920000 SMP sig=fn fn=0 ts=920000 a=20 b=0 c=0\n",
    "EV 31 1020000 SMP sig=fn fn=0 ts=1020000 a=20 b=0 c=0\n",
    "EV 32 1020000 TICK\n",
    "ST 32 VALIDATE PROMOTE\n",
    "AC 32 0 J rec=9 tx=7 type=DECISION name=promote hold_us=1000000 f0=0/0/20\n",
    "AC 32 1 J rec=10 tx=7 type=INTENT name=route_switch aid=4\n",
    "EV 33 1021000 JD rec=10\n",
    "AC 33 0 EFF kind=route_switch tx=7 aid=4 deadline=1121000 arg=5\n",
    "EV 34 1022000 CMP tx=7 aid=4 kind=route_switch out=1 backend=2 running=0 mode=2 seq=5\n",
    "AC 34 0 J rec=11 tx=7 type=DONE name=route_switch aid=4 result=ok cause=-\n",
    "EV 35 1023000 JD rec=11\n",
    "ST 35 PROMOTE WATCH\n",
    "AC 35 0 REPORT tx=7 what=promotion_successful rec=11\n",
    "EV 36 1120000 SMP sig=route_confirmed fn=- ts=1120000 a=1 b=2 c=0\n",
    "EV 37 1120000 SMP sig=fn fn=0 ts=1120000 a=20 b=0 c=0\n",
    "EV 38 1120000 TICK\n",
    "EV 39 1220000 SMP sig=fn fn=0 ts=1220000 a=20 b=0 c=0\n",
    "EV 40 1320000 SMP sig=fn fn=0 ts=1320000 a=20 b=0 c=0\n",
    "EV 41 1420000 SMP sig=candidate_ready fn=- ts=1420000 a=1 b=0 c=0\n",
    "EV 42 1420000 SMP sig=candidate_alive fn=- ts=1420000 a=1 b=0 c=0\n",
    "EV 43 1420000 SMP sig=candidate_priority fn=- ts=1420000 a=1 b=10 c=0\n",
    "EV 44 1420000 SMP sig=route_confirmed fn=- ts=1420000 a=1 b=2 c=0\n",
    "EV 45 1420000 SMP sig=fn fn=0 ts=1420000 a=20 b=0 c=0\n",
    "EV 46 1520000 SMP sig=fn fn=0 ts=1520000 a=20 b=0 c=0\n",
    "EV 47 1620000 SMP sig=fn fn=0 ts=1620000 a=20 b=0 c=0\n",
    "EV 48 1720000 SMP sig=fn fn=0 ts=1720000 a=20 b=0 c=0\n",
    "EV 49 1820000 SMP sig=fn fn=0 ts=1820000 a=20 b=0 c=0\n",
    "EV 50 1920000 SMP sig=fn fn=0 ts=1920000 a=20 b=0 c=0\n",
    "EV 51 2020000 SMP sig=fn fn=0 ts=2020000 a=20 b=0 c=0\n",
    "EV 52 2120000 SMP sig=fn fn=0 ts=2120000 a=20 b=0 c=0\n",
    "EV 53 2120000 TICK\n",
    "ST 53 WATCH COMMITTED\n",
    "AC 53 0 J rec=12 tx=7 type=DECISION name=commit pass_us=1000000 offcpu=0 ignored=0 suppressed=0\n",
    "AC 53 1 J rec=13 tx=7 type=INTENT name=remove_previous aid=5\n",
    "EV 54 2121000 JD rec=13\n",
    "AC 54 0 EFF kind=remove_previous tx=7 aid=5 deadline=7121000 arg=0\n",
    "AC 54 1 REPORT tx=7 what=committed rec=12\n",
    "EV 55 2122000 CMP tx=7 aid=5 kind=remove_previous out=1 backend=0 running=0 mode=0 seq=0\n",
    "AC 55 0 J rec=14 tx=7 type=DONE name=remove_previous aid=5 result=ok cause=-\n",
    "EV 56 2123000 JD rec=14\n",
    NULL};
/* Example 2: line 0 and step 1 (cpu=1); steps 1 to 11 continue exactly as in Example 1; then: */
static const char *const EX2_HEAD_L[] = {
    "EV 0 0 INIT tx=7 nfn=1\n",
    "EV 1 1000 START update=42 from=140 to=150 running=140 modes=6 cpu=1 cap=60 recheck=3 window_ms=1000 pre_s=120 hold_s=1 rbw_s=1 ev_s=30 wev_s=5 probe_ms=2000 ready_s=30\n",
    NULL};
static const char *const EX2_TAIL_L[] = {
    "EV 12 20000 SMP sig=fn fn=0 ts=20000 a=100 b=3 c=0\n",
    "EV 13 20000 TICK\n",
    "ST 13 VALIDATE ROLLBACK\n",
    "AC 13 0 J rec=9 tx=7 type=DECISION name=rollback reason=evidence_fail what=fn fn=0 m1=3 m2=0 m3=100 contain=pending route=not_needed stop=pending\n",
    "AC 13 1 EFF kind=contain tx=7 aid=4 deadline=70000 arg=0\n",
    "AC 13 2 EFF kind=stop_graceful tx=7 aid=5 deadline=220000 arg=0\n",
    "EV 14 21000 CMP tx=7 aid=4 kind=contain out=1 backend=0 running=0 mode=0 seq=0\n",
    "AC 14 0 J rec=10 tx=7 type=DONE name=contain aid=4 result=ok cause=-\n",
    "EV 15 22000 CMP tx=7 aid=5 kind=stop_graceful out=1 backend=0 running=0 mode=0 seq=0\n",
    "ST 15 ROLLBACK ROLLED_BACK\n",
    "AC 15 0 J rec=11 tx=7 type=DONE name=stop_graceful aid=5 result=ok cause=-\n",
    "AC 15 1 J rec=12 tx=7 type=DECISION name=terminal outcome=ROLLED_BACK contain=done route=not_needed stop=graceful_done shortfall=- left=image,container ignored=0 suppressed=0\n",
    "EV 16 23000 JD rec=12\n",
    "AC 16 0 REPORT tx=7 what=rolled_back rec=12\n",
    NULL};
/* Example 3: steps 0-38 identical to Example 1, then: */
static const char *const EX3_TAIL_L[] = {
    "EV 39 1150000 SMP sig=candidate_alive fn=- ts=1150000 a=2 b=0 c=0\n",
    "EV 40 1150000 TICK\n",
    "ST 40 WATCH ROLLBACK\n",
    "AC 40 0 J rec=12 tx=7 type=DECISION name=rollback reason=evidence_fail what=candidate_alive fn=- m1=2 m2=0 m3=0 contain=pending route=pending stop=pending\n",
    "AC 40 1 EFF kind=contain tx=7 aid=5 deadline=1200000 arg=0\n",
    "AC 40 2 EFF kind=route_restore tx=7 aid=6 deadline=1250000 arg=0\n",
    "AC 40 3 EFF kind=stop_graceful tx=7 aid=7 deadline=1350000 arg=0\n",
    "EV 41 1151000 CMP tx=7 aid=6 kind=route_restore out=1 backend=2 running=0 mode=0 seq=0\n",
    "AC 41 0 J rec=13 tx=7 type=DONE name=route_restore aid=6 result=failed cause=mismatch\n",
    "EV 42 1152000 CMP tx=7 aid=5 kind=contain out=1 backend=0 running=0 mode=0 seq=0\n",
    "AC 42 0 J rec=14 tx=7 type=DONE name=contain aid=5 result=ok cause=-\n",
    "EV 43 1153000 CMP tx=7 aid=7 kind=stop_graceful out=1 backend=0 running=1 mode=0 seq=0\n",
    "AC 43 0 J rec=15 tx=7 type=DONE name=stop_graceful aid=7 result=failed cause=mismatch\n",
    "AC 43 1 EFF kind=stop_forced tx=7 aid=8 deadline=1203000 arg=0\n",
    "EV 44 1160000 CMP tx=7 aid=8 kind=stop_forced out=1 backend=0 running=0 mode=0 seq=0\n",
    "ST 44 ROLLBACK ATTENTION\n",
    "AC 44 0 J rec=16 tx=7 type=DONE name=stop_forced aid=8 result=ok cause=-\n",
    "AC 44 1 J rec=17 tx=7 type=DECISION name=terminal outcome=ATTENTION contain=done route=failed stop=done shortfall=route_not_restored:mismatch left=image,container ignored=0 suppressed=0\n",
    "EV 45 1161000 JD rec=17\n",
    "AC 45 0 REPORT tx=7 what=attention rec=17\n",
    NULL};

static char EX1[1 << 13], EX2_HEAD[1024], EX2_TAIL[2048], EX3_TAIL[4096];
static char want[1 << 16];

/* join the SPEC lines (ISO C limits one string literal to 4095 characters) */
static void join(char *dst, size_t cap, const char *const *lines)
{
    size_t l = 0;
    dst[0] = '\0';
    for (; *lines; lines++) {
        size_t n = strlen(*lines);
        if (l + n + 1 > cap)
            break;
        memcpy(dst + l, *lines, n + 1);
        l += n;
    }
}
static void join_all(void)
{
    join(EX1, sizeof EX1, EX1_L);
    join(EX2_HEAD, sizeof EX2_HEAD, EX2_HEAD_L);
    join(EX2_TAIL, sizeof EX2_TAIL, EX2_TAIL_L);
    join(EX3_TAIL, sizeof EX3_TAIL, EX3_TAIL_L);
}

static const char *const SIG_NAMES[] = {"candidate_ready", "candidate_alive", "candidate_priority", "route_confirmed", "fn"};
static const char *const KIND_NAMES[] = {"import", "stage", "start", "route_switch", "remove_previous",
                                         "contain", "route_restore", "stop_graceful", "stop_forced"};

static uint32_t name_or_num(const char *v, const char *const *names, size_t n)
{
    size_t i;
    for (i = 0; i < n; i++)
        if (strcmp(v, names[i]) == 0)
            return (uint32_t)i;
    return (uint32_t)strtoul(v, NULL, 10);
}

/* the value of key k in an EV line ("k=v"), copied to buf */
static const char *kv(const char *line, const char *k, char *buf, size_t cap)
{
    size_t kl = strlen(k), i = 0;
    const char *p = line;
    buf[0] = '\0';
    while ((p = strstr(p, k)) != NULL) {
        if ((p == line || p[-1] == ' ') && p[kl] == '=') {
            p += kl + 1;
            while (*p && *p != ' ' && *p != '\n' && i + 1 < cap)
                buf[i++] = *p++;
            buf[i] = '\0';
            return buf;
        }
        p += kl;
    }
    return buf;
}
static uint32_t ku(const char *line, const char *k)
{
    char b[64];
    return (uint32_t)strtoul(kv(line, k, b, sizeof b), NULL, 10);
}
static int64_t ki(const char *line, const char *k)
{
    char b[64];
    return (int64_t)strtoll(kv(line, k, b, sizeof b), NULL, 10);
}

/* parse "EV n now TYPE ..." into an event; returns 0 for INIT */
static int parse_ev(const char *line, int64_t *now, core_event_t *e)
{
    char type[16], b[64];
    unsigned long long n;
    long long t;
    memset(e, 0, sizeof *e);
    if (sscanf(line, "EV %llu %lld %15s", &n, &t, type) != 3)
        return -1;
    *now = (int64_t)t;
    if (strcmp(type, "INIT") == 0)
        return 0;
    if (strcmp(type, "START") == 0) {
        core_manifest_t *m = &e->manifest;
        e->type = CORE_EV_START;
        m->update_id = ku(line, "update"); m->version_from = ku(line, "from"); m->version_to = ku(line, "to");
        m->running_version = ku(line, "running"); m->allowed_modes = ku(line, "modes");
        m->cpu_affinity = ku(line, "cpu"); m->priority_cap = ku(line, "cap"); m->recheck = ku(line, "recheck");
        m->window_ms = ku(line, "window_ms"); m->precondition_timeout_s = ku(line, "pre_s");
        m->hold_down_s = ku(line, "hold_s"); m->rollback_window_s = ku(line, "rbw_s");
        m->evidence_timeout_s = ku(line, "ev_s"); m->watch_evidence_timeout_s = ku(line, "wev_s");
        m->probe_timeout_ms = ku(line, "probe_ms"); m->readiness_timeout_s = ku(line, "ready_s");
    } else if (strcmp(type, "CHECK") == 0) {
        e->type = CORE_EV_CHECK;
        e->target_ok = ku(line, "target"); e->version_ok = ku(line, "version"); e->digest_ok = ku(line, "digest");
        e->mode = ku(line, "mode"); e->mode_seq = ku(line, "seq"); e->ts_us = ki(line, "ts");
    } else if (strcmp(type, "CMP") == 0) {
        e->type = CORE_EV_CMP;
        e->txid = ku(line, "tx"); e->aid = ku(line, "aid");
        e->kind = name_or_num(kv(line, "kind", b, sizeof b), KIND_NAMES, 9);
        e->out = ku(line, "out"); e->backend = ku(line, "backend"); e->running = ku(line, "running");
        e->mode = ku(line, "mode"); e->mode_seq = ku(line, "seq");
    } else if (strcmp(type, "JD") == 0 || strcmp(type, "JF") == 0) {
        e->type = type[1] == 'D' ? CORE_EV_JD : CORE_EV_JF;
        e->rec = ku(line, "rec");
    } else if (strcmp(type, "SMP") == 0) {
        e->type = CORE_EV_SMP;
        e->sig = name_or_num(kv(line, "sig", b, sizeof b), SIG_NAMES, 5);
        kv(line, "fn", b, sizeof b);
        e->fn = strcmp(b, "-") == 0 ? 0 : (uint32_t)strtoul(b, NULL, 10);
        e->ts_us = ki(line, "ts"); e->a = ku(line, "a"); e->b = ku(line, "b"); e->c = ku(line, "c");
    } else if (strcmp(type, "MODE") == 0) {
        e->type = CORE_EV_MODE;
        e->mode = ku(line, "mode"); e->mode_seq = ku(line, "seq"); e->ts_us = ki(line, "ts");
    } else if (strcmp(type, "TICK") == 0) {
        e->type = CORE_EV_TICK;
    } else if (strcmp(type, "CUNAV") == 0) {
        e->type = CORE_EV_CUNAV;
    } else {
        return -1;
    }
    return 1;
}

/* deliver every EV line of text (after INIT) in order */
static void replay(const char *text)
{
    const char *p = text;
    char line[512];
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        if (len >= sizeof line)
            len = sizeof line - 1;
        memcpy(line, p, len);
        line[len] = '\0';
        if (strncmp(line, "EV ", 3) == 0) {
            int64_t now;
            core_event_t e;
            int r = parse_ev(line, &now, &e);
            CK(r >= 0);
            if (r == 1)
                CK(S(now, e) == CORE_OK);
        }
        p += len + (nl ? 1 : 0);
    }
}

/* append text up to (not including) the line starting with mark; the whole text if mark is NULL or absent */
static void cat_until(char *dst, size_t cap, const char *text, const char *mark)
{
    const char *end = mark ? strstr(text, mark) : NULL;
    size_t n = end ? (size_t)(end - text) : strlen(text), l = strlen(dst);
    if (l + n + 1 > cap)
        n = cap - l - 1;
    memcpy(dst + l, text, n);
    dst[l + n] = '\0';
}

static void golden_example1_clean_rollout(void)
{
    th_init_mirror();
    replay(EX1);
    CK(T->trace.overflow == 0);
    CK_STR(T->full, EX1);
    CK(T->st.state == CORE_COMMITTED && T->st.report_done == 1);
}

static void golden_example2_validate_rollback_lka(void)
{
    const char *from = strstr(EX1, "ST 1 IDLE CHECK\n");
    want[0] = '\0';
    cat_until(want, sizeof want, EX2_HEAD, NULL);
    CK(from != NULL);
    if (from)
        cat_until(want, sizeof want, from, "EV 12 ");
    cat_until(want, sizeof want, EX2_TAIL, NULL);
    th_init_lka();
    replay(want);
    CK(T->trace.overflow == 0);
    CK_STR(T->full, want);
    CK(T->st.state == CORE_ROLLED_BACK);
}

static void golden_example3_watch_rollback_attention(void)
{
    want[0] = '\0';
    cat_until(want, sizeof want, EX1, "EV 39 ");
    cat_until(want, sizeof want, EX3_TAIL, NULL);
    th_init_mirror();
    replay(want);
    CK(T->trace.overflow == 0);
    CK_STR(T->full, want);
    CK(T->st.state == CORE_ATTENTION);
}

/* negative: a one-field change in an input event changes the trace (the golden check is not vacuous) */
static void golden_negative_changed_input_differs(void)
{
    static char alt[sizeof EX1];
    char *p;
    memcpy(alt, EX1, sizeof EX1);
    p = strstr(alt, "EV 34 1022000 CMP tx=7 aid=4 kind=route_switch out=1 backend=2");
    CK(p != NULL);
    if (p)
        p[strlen("EV 34 1022000 CMP tx=7 aid=4 kind=route_switch out=1 backend=")] = '1';
    th_init_mirror();
    replay(alt);
    CK(strcmp(T->full, EX1) != 0);
    CK(T->st.state != CORE_COMMITTED);
}

static const th_case_t cases[] = {
    {"golden_example1_clean_rollout", golden_example1_clean_rollout},
    {"golden_example2_validate_rollback_lka", golden_example2_validate_rollback_lka},
    {"golden_example3_watch_rollback_attention", golden_example3_watch_rollback_attention},
    {"golden_negative_changed_input_differs", golden_negative_changed_input_differs},
};

int main(void)
{
    join_all();
    return th_run("test_core_golden", cases, sizeof cases / sizeof cases[0]);
}
