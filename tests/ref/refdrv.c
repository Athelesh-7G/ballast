/* tests/ref/refdrv.c: the step C trace driver (PROMPT 23 C4; docs/REFMODEL.md). Reads ref-events sequences
 * (tests/ref/EVENTS.md), runs the real core_step on each event and prints the canonical decision trace (SPEC §14.1)
 * with core_trace_step, so that it can be compared byte for byte with tests/ref/refmodel.py on the same input.
 * After every step it also runs the invariant evaluator core_invariants_all (BI-1 ... BI-13) on the snapshot (state
 * before and after, event, now, output and the WORLD of the sequence, if any); every FAIL is printed to stderr as
 * "INV <seq> <step> BI-<k> FAIL <reason>". When a WORLD is set, a step whose state after is ROLLED_BACK or ATTENTION
 * is followed by "B11 <step> <result> [<reason>]" on stdout (the BI-11 result, compared with the model).
 *   refdrv FILE         (a host test tool: stdio and a fixed-size stack; not part of the pure core)
 * Exit 0 when every step returned CORE_OK; the stderr summary line counts steps, invariant FAILs and BI-11 results. */
#define _POSIX_C_SOURCE 200809L
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ballast_core.h"

#define LINE_MAX_LEN 4096
#define STACK_MAX 64
#define TR_CAP 65536

static const char *const SIG_N[] = {"candidate_ready", "candidate_alive", "candidate_priority", "route_confirmed", "fn"};
static const char *const KIND_N[] = {"import", "stage", "start", "route_switch", "remove_previous", "contain",
                                     "route_restore", "stop_graceful", "stop_forced"};
static const char *const EV_N[] = {"START", "CHECK", "CMP", "JD", "JF", "SMP", "MODE", "TICK", "CUNAV"};
static const char *const RES_N[] = {"PASS", "FAIL", "NOT_EVALUABLE", "PASS_WITH_UNKNOWN"};
static const char *const IR_N[] = {
    "OK", "NO_WORLD", "NO_STEP", "SPECIFIED_LATER", "EXTERNAL", "BAD_ID", "TWO_AUTHORITATIVE", "NONE_AUTHORITATIVE",
    "DRAIN_EXCEEDED", "PROMOTE_NOT_ALL_PASS", "PROMOTE_HOLD_SHORT", "UNKNOWN_TO_PASS_WITHOUT_SAMPLE",
    "REMOVE_BEFORE_COMMIT_DURABLE", "SWITCH_OK_WITHOUT_CONFIRMATION", "PROMOTION_REPORTED_UNDURABLE", "REPORT_UNDURABLE",
    "FAILED_TRANSITION_ADVANCED", "ROLLED_BACK_WORLD_MISMATCH", "ATTENTION_SHORTFALL_MISMATCH", "EFFECT_WITHOUT_CHECK",
    "POLICY_READINESS_ONLY", "UNCONFIRMED_ITEM", "NO_RECOVERY", "RECOVERY_MISMATCH", "RECOVERY_NOT_IDEMPOTENT"};

typedef struct {
    core_state_t st;
    uint64_t step;
    int have_world;
    core_world_t world;
} frame_t;

static core_config_t CFG;
static uint32_t TXID, NFN;
static int64_t INIT_NOW;
static core_profile_t PROF[CORE_FN_MAX];
static frame_t CUR, STACK[STACK_MAX];
static int SP;
static char SEQ[256];
static char TRBUF[TR_CAP];
static uint64_t N_STEPS, N_INV_FAIL, N_ERR, N_B11[4], N_REC, N_BI7_PASS;

static void die(const char *msg, const char *line)
{
    fprintf(stderr, "refdrv: %s: %s\n", msg, line);
    exit(2);
}

static int64_t num(const char *v, const char *line)
{
    char *e;
    long long x;
    if (!strcmp(v, "-"))
        return 0;
    x = strtoll(v, &e, 10);
    if (*e)
        die("bad number", line);
    return (int64_t)x;
}

static uint32_t u32(const char *v, const char *line) { return (uint32_t)num(v, line); }

static int name_idx(const char *v, const char *const *names, int n)
{
    for (int i = 0; i < n; i++)
        if (!strcmp(v, names[i]))
            return i;
    return -1;
}

/* key=value tokens after the first one; calls set(key, value) */
static void kv_each(char *rest, const char *line, void (*set)(const char *, const char *, const char *))
{
    char *save = NULL;
    for (char *t = strtok_r(rest, " ", &save); t; t = strtok_r(NULL, " ", &save)) {
        char *eq = strchr(t, '=');
        if (!eq)
            die("expected key=value", line);
        *eq = '\0';
        set(t, eq + 1, line);
    }
}

static unsigned cfg_seen, prof_seen;
static core_profile_t P1;

static void set_cfg(const char *k, const char *v, const char *line)
{
    static const char *const K[] = {"txid", "init_now", "policy", "journal_timeout_ms", "check_timeout_ms",
                                    "import_timeout_ms", "stage_timeout_ms", "start_timeout_ms",
                                    "route_switch_timeout_ms", "remove_timeout_ms", "contain_timeout_ms",
                                    "route_restore_timeout_ms", "stop_grace_ms", "stop_forced_timeout_ms",
                                    "ready_max_age_ms", "ignored_note_cap", "act_cap", "mode_max_age_ms"};
    uint32_t *F[] = {&TXID, NULL, &CFG.policy_mode, &CFG.journal_timeout_ms, &CFG.check_timeout_ms,
                     &CFG.import_timeout_ms, &CFG.stage_timeout_ms, &CFG.start_timeout_ms, &CFG.route_switch_timeout_ms,
                     &CFG.remove_timeout_ms, &CFG.contain_timeout_ms, &CFG.route_restore_timeout_ms, &CFG.stop_grace_ms,
                     &CFG.stop_forced_timeout_ms, &CFG.ready_max_age_ms, &CFG.ignored_note_cap, &CFG.act_cap,
                     &CFG.mode_max_age_ms};
    int i = name_idx(k, K, (int)(sizeof K / sizeof K[0]));
    if (i < 0)
        die("unknown CFG key", line);
    cfg_seen |= 1u << i;
    if (i == 1)
        INIT_NOW = num(v, line);
    else if (i == 2) {
        if (!strcmp(v, "full"))
            CFG.policy_mode = CORE_POLICY_FULL;
        else if (!strcmp(v, "readiness_only"))
            CFG.policy_mode = CORE_POLICY_READINESS_ONLY;
        else
            die("bad policy", line);
    } else
        *F[i] = u32(v, line);
}

static void set_prof(const char *k, const char *v, const char *line)
{
    static const char *const K[] = {"cpu", "period_us", "deadline_us", "warn_us", "safety", "window_ms",
                                    "budget_samples", "max_misses", "has_warn_budget", "max_warnings", "max_age_ms",
                                    "unknown_reaction_ms", "allowed_cpu_mask"};
    uint32_t *F[] = {&P1.cpu, &P1.period_us, &P1.deadline_us, &P1.warn_us, &P1.safety_relevant, &P1.window_ms,
                     &P1.budget_samples, &P1.max_misses, &P1.has_warn_budget, &P1.max_warnings, &P1.max_age_ms,
                     &P1.unknown_reaction_ms, &P1.allowed_cpu_mask};
    int i = name_idx(k, K, (int)(sizeof K / sizeof K[0]));
    if (i < 0)
        die("unknown PROF key", line);
    prof_seen |= 1u << i;
    *F[i] = u32(v, line);
}

static core_event_t EV;

static void set_ev(const char *k, const char *v, const char *line)
{
    core_manifest_t *m = &EV.manifest;
    struct { const char *k; uint32_t *f; } U[] = {
        {"update", &m->update_id}, {"from", &m->version_from}, {"to", &m->version_to}, {"running", &m->running_version},
        {"modes", &m->allowed_modes}, {"cpu", &m->cpu_affinity}, {"cap", &m->priority_cap}, {"recheck", &m->recheck},
        {"window_ms", &m->window_ms}, {"pre_s", &m->precondition_timeout_s}, {"hold_s", &m->hold_down_s},
        {"rbw_s", &m->rollback_window_s}, {"ev_s", &m->evidence_timeout_s}, {"wev_s", &m->watch_evidence_timeout_s},
        {"probe_ms", &m->probe_timeout_ms}, {"ready_s", &m->readiness_timeout_s}, {"target", &EV.target_ok},
        {"version", &EV.version_ok}, {"digest", &EV.digest_ok}, {"mode", &EV.mode}, {"seq", &EV.mode_seq},
        {"tx", &EV.txid}, {"aid", &EV.aid}, {"out", &EV.out}, {"backend", &EV.backend}, {"running", &EV.running},
        {"rec", &EV.rec}, {"fn", &EV.fn}, {"a", &EV.a}, {"b", &EV.b}, {"c", &EV.c}};
    int i;
    if (!strcmp(k, "ts")) {
        EV.ts_us = num(v, line);
        return;
    }
    if (!strcmp(k, "sig")) {
        i = name_idx(v, SIG_N, 5);
        EV.sig = i >= 0 ? (uint32_t)i : u32(v, line);
        return;
    }
    if (!strcmp(k, "kind")) {
        i = name_idx(v, KIND_N, 9);
        EV.kind = i >= 0 ? (uint32_t)i : u32(v, line);
        return;
    }
    /* "running" is a START key (running_version) and a CMP key (running): resolved by the event type */
    if (!strcmp(k, "running") && EV.type == CORE_EV_CMP) {
        EV.running = u32(v, line);
        return;
    }
    for (i = 0; i < (int)(sizeof U / sizeof U[0]); i++)
        if (!strcmp(k, U[i].k)) {
            *U[i].f = u32(v, line);
            return;
        }
    die("unknown EV key", line);
}

static void print_trace(void)
{
    fputs(TRBUF, stdout);
}

static void seq_start(const char *line)
{
    core_trace_t t;
    int rc;
    if (cfg_seen != (1u << 18) - 1)
        die("CFG incomplete before SEQ", line);
    memset(&CUR, 0, sizeof CUR);
    SP = 0;
    rc = core_init(&CUR.st, TXID, NFN, PROF, &CFG, INIT_NOW);
    if (rc != CORE_OK)
        die("core_init refused the configuration", line);
    printf("%s\n", line);
    core_trace_begin(&t, TRBUF, sizeof TRBUF);
    core_trace_init_line_p(&t, INIT_NOW, TXID, NFN, CFG.policy_mode);
    print_trace();
}

/* C-13: "EV n now RECOVER tx= last= aid= intents= terminal= recovery=" (EVENTS.md, SPEC §14.1): core_recover on the
 * sequence's fresh state; BI-7 is evaluated on the recovery snapshot (and counted), every FAIL printed as for steps.
 * C-17 (Q-57 (b)): plus route_restore= stop_graceful= stop_forced=, each `-` or result:cause (RV-1) */
static core_recovery_in_t RIN;
static uint32_t rin_seen;
static void rb_done(core_rb_done_t *d, const char *v, const char *line)
{
    static const char *const RS[] = {"ok", "failed", "timeout", "unavailable"};
    static const char *const CS[] = {"-", "error", "mismatch", "candidate_crash", "timeout"};
    char b[64], *c;
    int r, k;
    memset(d, 0, sizeof *d);
    if (!strcmp(v, "-"))
        return;
    snprintf(b, sizeof b, "%s", v);
    c = strchr(b, ':');
    if (!c)
        die("bad RECOVER DONE value", line);
    *c++ = '\0';
    r = name_idx(b, RS, 4);
    k = name_idx(c, CS, 5);
    if (r < 0 || k < 0)
        die("bad RECOVER DONE value", line);
    d->present = 1;
    d->result = (uint32_t)r;
    d->cause = (uint32_t)k;
}
static void set_rin(const char *k, const char *v, const char *line)
{
    if (!strcmp(k, "tx")) {
        RIN.has_tx = strcmp(v, "-") != 0;
        RIN.txid = RIN.has_tx ? u32(v, line) : 0u;
        rin_seen |= 1u;
    } else if (!strcmp(k, "last")) {
        RIN.last_rec = u32(v, line);
        rin_seen |= 2u;
    } else if (!strcmp(k, "aid")) {
        RIN.max_aid = u32(v, line);
        rin_seen |= 4u;
    } else if (!strcmp(k, "intents")) {
        char b[256], *sv = NULL;
        snprintf(b, sizeof b, "%s", v);
        RIN.intent_mask = 0;
        if (strcmp(b, "-"))
            for (char *t = strtok_r(b, ",", &sv); t; t = strtok_r(NULL, ",", &sv)) {
                int i = name_idx(t, KIND_N, 5);
                if (i < 0)
                    die("bad RECOVER intent", line);
                RIN.intent_mask |= 1u << i;
            }
        rin_seen |= 8u;
    } else if (!strcmp(k, "terminal")) {
        RIN.has_terminal = u32(v, line);
        rin_seen |= 16u;
    } else if (!strcmp(k, "recovery")) {
        RIN.has_recovery = u32(v, line);
        rin_seen |= 32u;
    } else if (!strcmp(k, "route_restore")) {
        rb_done(&RIN.route_restore, v, line);
        rin_seen |= 64u;
    } else if (!strcmp(k, "stop_graceful")) {
        rb_done(&RIN.stop_graceful, v, line);
        rin_seen |= 128u;
    } else if (!strcmp(k, "stop_forced")) {
        rb_done(&RIN.stop_forced, v, line);
        rin_seen |= 256u;
    } else
        die("unknown RECOVER key", line);
}
static void do_recover(char *rest, int64_t now, const char *line)
{
    core_state_t before = CUR.st;
    core_output_t out;
    core_trace_t t;
    core_snapshot_t snap;
    core_inv_summary_t sum;
    int rc;
    memset(&RIN, 0, sizeof RIN);
    rin_seen = 0;
    kv_each(rest, line, set_rin);
    if (rin_seen != 511u)
        die("RECOVER incomplete", line);
    memset(&out, 0, sizeof out);
    rc = core_recover(&CUR.st, &RIN, now, &out);
    CUR.step++;
    N_STEPS++;
    N_REC++;
    if (rc != CORE_OK) {
        printf("ERR %" PRIu64 " rc=%d\n", CUR.step, rc);
        N_ERR++;
        return;
    }
    core_trace_begin(&t, TRBUF, sizeof TRBUF);
    core_trace_recover(&t, CUR.step, now, &RIN, &out);
    if (t.overflow)
        die("trace buffer overflow", line);
    print_trace();
    memset(&snap, 0, sizeof snap);
    snap.before = &before;
    snap.after = &CUR.st;
    snap.now_us = now;
    snap.output = &out;
    snap.world = CUR.have_world ? &CUR.world : NULL;
    snap.recovery = &RIN;
    core_invariants_all(&snap, &sum);
    if (sum.result[7] == CORE_INV_PASS)
        N_BI7_PASS++;
    for (uint32_t k = 1; k <= 13; k++)
        if (sum.result[k] == CORE_INV_FAIL) {
            fprintf(stderr, "INV %s %" PRIu64 " BI-%u FAIL %s\n", SEQ, CUR.step, k,
                    sum.reason[k] < sizeof IR_N / sizeof IR_N[0] ? IR_N[sum.reason[k]] : "?");
            N_INV_FAIL++;
        }
}

static void do_event(char *line)
{
    char copy[LINE_MAX_LEN], *save = NULL, *tok, *rest;
    core_state_t before = CUR.st;
    core_output_t out;
    core_trace_t t;
    core_snapshot_t snap;
    core_inv_summary_t sum;
    int64_t now;
    int rc, ti;
    strcpy(copy, line);
    memset(&EV, 0, sizeof EV);
    strtok_r(copy, " ", &save);                                   /* EV */
    strtok_r(NULL, " ", &save);                                   /* n (ignored) */
    tok = strtok_r(NULL, " ", &save);
    if (!tok)
        die("short EV line", line);
    now = num(tok, line);
    tok = strtok_r(NULL, " ", &save);
    if (!tok)
        die("short EV line", line);
    if (!strcmp(tok, "RECOVER")) {
        do_recover(save ? save : (char *)"", now, line);
        return;
    }
    ti = name_idx(tok, EV_N, 9);
    EV.type = ti >= 0 ? (uint32_t)(ti + 1) : u32(tok, line);
    rest = save ? save : (char *)"";
    if (*rest)
        kv_each(rest, line, set_ev);
    memset(&out, 0, sizeof out);
    rc = core_step(&CUR.st, &EV, now, &out);
    CUR.step++;
    N_STEPS++;
    if (rc != CORE_OK) {
        printf("ERR %" PRIu64 " rc=%d\n", CUR.step, rc);
        N_ERR++;
        return;
    }
    core_trace_begin(&t, TRBUF, sizeof TRBUF);
    core_trace_step(&t, CUR.step, now, &EV, &out);
    if (t.overflow)
        die("trace buffer overflow", line);
    print_trace();
    snap.before = &before;
    snap.after = &CUR.st;
    snap.event = &EV;
    snap.now_us = now;
    snap.output = &out;
    snap.world = CUR.have_world ? &CUR.world : NULL;
    snap.recovery = NULL; /* C-11: a core_step snapshot (recovery steps: RECOVER lines) */
    core_invariants_all(&snap, &sum);
    for (uint32_t k = 1; k <= 13; k++)
        if (sum.result[k] == CORE_INV_FAIL) {
            fprintf(stderr, "INV %s %" PRIu64 " BI-%u FAIL %s\n", SEQ, CUR.step, k,
                    sum.reason[k] < sizeof IR_N / sizeof IR_N[0] ? IR_N[sum.reason[k]] : "?");
            N_INV_FAIL++;
        }
    if (CUR.have_world && (CUR.st.state == CORE_ROLLED_BACK || CUR.st.state == CORE_ATTENTION)) {
        uint32_t reason = 0, r = core_invariant(11, &snap, &reason);
        N_B11[r & 3u]++;
        if (r == CORE_INV_PASS)
            printf("B11 %" PRIu64 " PASS\n", CUR.step);
        else
            printf("B11 %" PRIu64 " %s %s\n", CUR.step, RES_N[r & 3u],
                   reason < sizeof IR_N / sizeof IR_N[0] ? IR_N[reason] : "?");
    }
}

static void set_world(char *rest, const char *line)
{
    char *save = NULL;
    memset(&CUR.world, 0, sizeof CUR.world);
    CUR.world.present = 1;
    for (char *t = strtok_r(rest, " ", &save); t; t = strtok_r(NULL, " ", &save)) {
        char *eq = strchr(t, '=');
        if (!eq)
            die("bad WORLD", line);
        *eq = '\0';
        if (!strcmp(t, "prev"))
            CUR.world.authoritative_prev = u32(eq + 1, line);
        else if (!strcmp(t, "cand"))
            CUR.world.authoritative_cand = u32(eq + 1, line);
        else if (!strcmp(t, "closed"))
            CUR.world.proxy_closed = u32(eq + 1, line);
        else if (!strcmp(t, "running"))
            CUR.world.candidate_running = u32(eq + 1, line);
        else
            die("bad WORLD key", line);
    }
    CUR.have_world = 1;
}

int main(int argc, char **argv)
{
    char line[LINE_MAX_LEN], work[LINE_MAX_LEN];
    FILE *f;
    if (argc != 2) {
        fprintf(stderr, "usage: refdrv FILE\n");
        return 2;
    }
    f = strcmp(argv[1], "-") ? fopen(argv[1], "r") : stdin;
    if (!f) {
        fprintf(stderr, "refdrv: cannot read %s\n", argv[1]);
        return 2;
    }
    while (fgets(line, sizeof line, f)) {
        size_t n = strlen(line);
        char *sp;
        if (n && line[n - 1] == '\n')
            line[--n] = '\0';
        if (!n || line[0] == '#')
            continue;
        strcpy(work, line);
        sp = strchr(work, ' ');
        if (sp)
            *sp++ = '\0';
        if (!strcmp(work, "CFG")) {
            memset(&CFG, 0, sizeof CFG);
            cfg_seen = 0;
            kv_each(sp ? sp : (char *)"", line, set_cfg);
        } else if (!strcmp(work, "PROFS"))
            NFN = 0;
        else if (!strcmp(work, "PROF")) {
            memset(&P1, 0, sizeof P1);
            prof_seen = 0;
            kv_each(sp ? sp : (char *)"", line, set_prof);
            if (prof_seen != (1u << 13) - 1 || NFN >= CORE_FN_MAX)
                die("PROF incomplete or too many", line);
            PROF[NFN++] = P1;
        } else if (!strcmp(work, "SEQ")) {
            snprintf(SEQ, sizeof SEQ, "%s", sp ? sp : "?");
            seq_start(line);
        } else if (!strcmp(work, "WORLD"))
            set_world(sp ? sp : (char *)"", line);
        else if (!strcmp(work, "PUSH")) {
            if (SP >= STACK_MAX)
                die("PUSH stack full", line);
            STACK[SP++] = CUR;
            printf("PUSH\n");
        } else if (!strcmp(work, "POP")) {
            if (SP <= 0)
                die("POP without PUSH", line);
            CUR = STACK[--SP];
            printf("POP\n");
        } else if (!strcmp(work, "END"))
            printf("END\n");
        else if (!strcmp(work, "EV"))
            do_event(line);
        else
            die("unknown line", line);
    }
    if (f != stdin)
        fclose(f);
    fflush(stdout);
    fprintf(stderr, "refdrv: recover_steps=%" PRIu64 " bi7_pass=%" PRIu64 "\n", N_REC, N_BI7_PASS);
    fprintf(stderr, "refdrv: steps=%" PRIu64 " errors=%" PRIu64 " inv_fail=%" PRIu64 " b11 pass=%" PRIu64 " fail=%" PRIu64
                    " ne=%" PRIu64 " pwu=%" PRIu64 "\n",
            N_STEPS, N_ERR, N_INV_FAIL, N_B11[0], N_B11[1], N_B11[2], N_B11[3]);
    return N_ERR ? 1 : 0;
}
