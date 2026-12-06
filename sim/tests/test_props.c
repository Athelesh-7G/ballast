/* sim/tests/test_props.c: property tests over random and adversarial event sequences (PROMPT 19 Task 8; docs/TRACE.md
 * P-1 … P-9). The sequences come from the simulator's generators: the S-32 campaign setup per seed (profile set,
 * manifest, candidate model, 0 … 3 faults, a crash point in one seed of four) with every S-39 adversarial class on
 * (duplicate and late completions, re-delivered stale samples, out-of-timestamp-order delivery, mode flips, events
 * of unknown type and samples of unknown signals, NULL arguments, duplicate journal-durable events), under both
 * policies, and every named scenario (the fault and timeout rows) with and without them. The checks are oracles kept here, written from docs/SPEC.md, and called after every core step through
 * the S-40 observer; they read the core state only through the public status functions and the raw state fields.
 *
 *   test_props [A..B]        seeds A … B (default 1 … PROPS_SEEDS); run from the repository root
 *
 * Any property failure is minimised (faults, crash and adversarial classes removed one at a time while the same
 * property still fails) and written to results/logs/props-fail-P<n>-seed<s>-<policy>.txt (seed, setup, trace tail).
 * Evidence class E-H: a model of the world on the simulated clock, not a QNX measurement. */
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sim.h"
#include "th.h"

#define PROPS_SEEDS 100u              /* verify-host bound; `make props-long` runs more */
#define PROPS_LIMIT_US INT64_C(400000000) /* 400 s: past every hold and timeout of the manifests (pre_s 120) */
#define TRCAP (1u << 24)

static sim_t SIM;
static char TR[TRCAP], TR2[TRCAP];
static core_manifest_t MAN[SIM_MF_COUNT];
static int man_loaded;
static uint64_t SEED_LO = 1, SEED_HI = PROPS_SEEDS;

/* ------------------------------------------------------------------------------------------------ helpers */
static int load_manifests(void)
{
    static uint8_t buf[8192];
    char path[256];
    size_t len;
    uint32_t i;
    FILE *f;
    if (man_loaded)
        return 1;
    for (i = 0; i < SIM_MF_COUNT; i++) {
        snprintf(path, sizeof path, "sim/manifests/%s", sim_manifest_file[i]);
        f = fopen(path, "rb");
        if (!f)
            return 0;
        len = fread(buf, 1, sizeof buf, f);
        fclose(f);
        if (sim_load_manifest(buf, len, &MAN[i]) != MF_OK)
            return 0;
    }
    man_loaded = 1;
    return 1;
}

static int is_terminal(uint32_t s)
{
    return s == CORE_COMMITTED || s == CORE_REJECTED || s == CORE_ROLLED_BACK || s == CORE_ATTENTION;
}
static const char *pol_name(uint32_t p) { return p == CORE_POLICY_READINESS_ONLY ? "readiness_only" : "full"; }

/* ------------------------------------------------------------------------------------------------ oracles */
enum { PV_3 = 0, PV_4, PV_5, PV_6, PV_N };
typedef struct {
    uint32_t policy;
    /* P-3: durability as the oracle derives it from the events (SPEC §12.5) and the records it saw emitted */
    uint32_t max_rec, durable, jf_rec;
    uint32_t intent_rec[CORE_K_COUNT], intent_aid[CORE_K_COUNT];
    uint32_t term_rec, switch_done_rec;
    /* P-4: all-PASS since (SPEC §10 hold-down), tracked over every evaluation in VALIDATE (P) and WATCH (C) */
    int64_t p_since, c_since;
    /* P-6: the terminal record */
    uint32_t term_seen, term_outcome, term_route_short, term_stop_short, term_ok;
    /* counts */
    uint64_t steps, promotes, commits, fc_checks, eff_checks, rep_checks;
    uint32_t nviol[PV_N];
    char first[PV_N][256];
} orc_t;

static void orc_init(orc_t *o, uint32_t policy)
{
    memset(o, 0, sizeof *o);
    o->policy = policy;
    o->p_since = -1;
    o->c_since = -1;
}

static void viol(orc_t *o, uint32_t p, uint64_t step, const char *what)
{
    if (o->nviol[p]++ == 0)
        snprintf(o->first[p], sizeof o->first[p], "step %" PRIu64 ": %s", step, what);
}

static int restricted(const core_state_t *st) { return st->man.allowed_modes != 6u; }
static int colocated(const core_state_t *st, uint32_t fn) { return st->prof[fn].cpu == st->man.cpu_affinity; }

static uint32_t sig_st(const core_state_t *st, uint32_t sig, uint32_t fn, int64_t now)
{
    return core_signal_status(st, sig, fn, now, NULL);
}

/* SPEC §10: every member of P (set 0) or C (set 1), or P_R / C_R under readiness_only, is PASS at now */
static int all_pass(const core_state_t *st, int64_t now, uint32_t set, uint32_t policy)
{
    uint32_t f;
    if (sig_st(st, CORE_SIG_READY, CORE_NONE, now) != CORE_PASS || sig_st(st, CORE_SIG_ALIVE, CORE_NONE, now) != CORE_PASS ||
        sig_st(st, CORE_SIG_ROUTE, CORE_NONE, now) != CORE_PASS)
        return 0;
    if (policy == CORE_POLICY_FULL) {
        if (sig_st(st, CORE_SIG_PRIORITY, CORE_NONE, now) != CORE_PASS)
            return 0;
        for (f = 0; f < st->nfn; f++)
            if ((set == CORE_SET_P || colocated(st, f)) && sig_st(st, CORE_SIG_FN, f, now) != CORE_PASS)
                return 0;
    }
    if (restricted(st) && !(st->mode_known && now - st->mode_ts_us < (int64_t)st->cfg.mode_max_age_ms * 1000))
        return 0;
    return 1;
}

static int forward_kind(uint32_t k)
{
    return k == CORE_K_IMPORT || k == CORE_K_STAGE || k == CORE_K_START || k == CORE_K_ROUTE_SWITCH ||
           k == CORE_K_REMOVE_PREVIOUS;
}

/* P-3: every forward effect and its DONE record only after its INTENT is durable; REPORT promotion_successful only
 * after DONE route_switch is durable; a terminal REPORT only after its terminal record is durable and the journal is
 * not broken (SPEC §12.5, §12.6; T-10, T-11, T-15, T-16, T-35, T-47, T-57) */
static void p3_step(orc_t *o, uint64_t step, const core_event_t *ev, const core_output_t *out)
{
    uint32_t i;
    char b[160];
    if (ev->type == CORE_EV_JD && ev->rec <= o->max_rec && ev->rec > o->durable && (o->jf_rec == 0 || ev->rec < o->jf_rec))
        o->durable = ev->rec;
    if (ev->type == CORE_EV_JF && ev->rec <= o->max_rec && ev->rec > o->durable && o->jf_rec == 0 && ev->rec != 0)
        o->jf_rec = ev->rec;
    for (i = 0; i < out->n_act; i++) {
        const core_action_t *a = &out->act[i];
        if (a->cls == CORE_ACT_J) {
            const core_jrec_t *j = &a->j;
            if (j->type == CORE_J_DONE && forward_kind(j->kind) &&
                !(o->intent_rec[j->kind] && o->intent_rec[j->kind] <= o->durable)) {
                snprintf(b, sizeof b, "DONE kind=%u rec=%u before its INTENT rec=%u is durable (durable=%u)", j->kind,
                         j->rec, o->intent_rec[j->kind], o->durable);
                viol(o, PV_3, step, b);
            }
            if (j->type == CORE_J_INTENT && j->kind < CORE_K_COUNT) {
                o->intent_rec[j->kind] = j->rec;
                o->intent_aid[j->kind] = j->aid;
            }
            if (j->type == CORE_J_DONE && j->kind == CORE_K_ROUTE_SWITCH && j->result == CORE_RES_OK)
                o->switch_done_rec = j->rec;
            if (j->type == CORE_J_DECISION &&
                (j->name == CORE_D_REJECT || j->name == CORE_D_COMMIT || j->name == CORE_D_TERMINAL))
                o->term_rec = j->rec;
            if (j->rec > o->max_rec)
                o->max_rec = j->rec;
        } else if (a->cls == CORE_ACT_EFF && forward_kind(a->eff.kind)) {
            uint32_t k = a->eff.kind;
            o->eff_checks++;
            if (!(o->intent_rec[k] && o->intent_aid[k] == a->eff.aid && o->intent_rec[k] <= o->durable)) {
                snprintf(b, sizeof b, "EFF kind=%u aid=%u before its INTENT (rec=%u aid=%u) is durable (durable=%u)", k,
                         a->eff.aid, o->intent_rec[k], o->intent_aid[k], o->durable);
                viol(o, PV_3, step, b);
            }
        } else if (a->cls == CORE_ACT_REPORT) {
            o->rep_checks++;
            if (a->rep.what == CORE_REP_PROMOTION_SUCCESSFUL) {
                if (!(o->switch_done_rec && o->switch_done_rec <= o->durable)) {
                    snprintf(b, sizeof b, "REPORT promotion_successful before DONE route_switch rec=%u is durable (%u)",
                             o->switch_done_rec, o->durable);
                    viol(o, PV_3, step, b);
                }
            } else if (!(o->term_rec && o->term_rec <= o->durable && o->jf_rec == 0)) {
                snprintf(b, sizeof b, "REPORT what=%u before terminal rec=%u is durable (durable=%u jf=%u)", a->rep.what,
                         o->term_rec, o->durable, o->jf_rec);
                viol(o, PV_3, step, b);
            }
        }
    }
}

/* P-4: DECISION promote only with P all PASS at that evaluation and continuously for hold_down_s; DECISION commit
 * only with C all PASS continuously for rollback_window_s (SPEC §10, T-28 … T-30, T-46). The oracle's "since" is
 * reset at every event whose post-step state has a member not PASS (T-29) and set at the first all-PASS event, so it
 * is never later than the core's hold_since (set at a TICK): the check is the SPEC's lower bound. */
static void p4_step(orc_t *o, uint64_t step, int64_t now, const core_state_t *bf, const core_state_t *af,
                    const core_output_t *out)
{
    uint32_t i;
    char b[160];
    for (i = 0; i < out->n_act; i++) {
        const core_action_t *a = &out->act[i];
        if (a->cls != CORE_ACT_J || a->j.type != CORE_J_DECISION)
            continue;
        if (a->j.name == CORE_D_PROMOTE) {
            int64_t need = (int64_t)bf->man.hold_down_s * 1000000;
            o->promotes++;
            if (bf->state != CORE_VALIDATE || !all_pass(bf, now, CORE_SET_P, o->policy) || o->p_since < 0 ||
                now - o->p_since < need) {
                snprintf(b, sizeof b, "promote: state=%s all_pass=%d since=%" PRId64 " now=%" PRId64 " hold_down=%" PRId64,
                         core_state_name(bf->state), all_pass(bf, now, CORE_SET_P, o->policy), o->p_since, now, need);
                viol(o, PV_4, step, b);
            }
        } else if (a->j.name == CORE_D_COMMIT) {
            int64_t need = (int64_t)bf->man.rollback_window_s * 1000000;
            o->commits++;
            if (bf->state != CORE_WATCH || !all_pass(bf, now, CORE_SET_C, o->policy) || o->c_since < 0 ||
                now - o->c_since < need) {
                snprintf(b, sizeof b, "commit: state=%s all_pass=%d since=%" PRId64 " now=%" PRId64 " window=%" PRId64,
                         core_state_name(bf->state), all_pass(bf, now, CORE_SET_C, o->policy), o->c_since, now, need);
                viol(o, PV_4, step, b);
            }
        }
    }
    if (af->state == CORE_VALIDATE) {
        if (!all_pass(af, now, CORE_SET_P, o->policy))
            o->p_since = -1;
        else if (o->p_since < 0)
            o->p_since = now;
    } else
        o->p_since = -1;
    if (af->state == CORE_WATCH) {
        if (!all_pass(af, now, CORE_SET_C, o->policy))
            o->c_since = -1;
        else if (o->c_since < 0)
            o->c_since = now;
    } else
        o->c_since = -1;
}

/* P-5: fail-closed. At a TICK in VALIDATE, PROMOTE or WATCH, a member of the evaluated set whose time since its timer
 * origin (last fresh sample, else t_sub; SPEC §9.2) has reached its outcome threshold (SPEC §9.2 table) must have
 * moved the core to ROLLBACK at this TICK; an off-CPU function in WATCH is NOTE only (T-45) and is not checked. */
static int64_t threshold_us(const core_state_t *st, uint32_t sig, uint32_t fn, uint32_t state)
{
    const core_manifest_t *m = &st->man;
    int watch = state == CORE_WATCH;
    if (sig == CORE_SIG_FN) {
        if (colocated(st, fn))
            return (int64_t)st->prof[fn].unknown_reaction_ms * 1000;
        return watch ? -1 : (int64_t)m->evidence_timeout_s * 1000000;
    }
    if (sig == CORE_SIG_READY)
        return (int64_t)(watch ? m->watch_evidence_timeout_s : m->readiness_timeout_s) * 1000000;
    return (int64_t)(watch ? m->watch_evidence_timeout_s : m->evidence_timeout_s) * 1000000;
}

static void p5_member(orc_t *o, uint64_t step, int64_t now, const core_state_t *bf, const core_state_t *af,
                      uint32_t sig, uint32_t fn)
{
    const core_sig_t *g = sig == CORE_SIG_FN ? &bf->fn[fn] : &bf->sig[sig];
    int64_t thr = threshold_us(bf, sig, fn, bf->state), el;
    char b[200];
    if (thr < 0 || !g->subscribed)
        return;
    el = now - (g->has_fresh ? g->last_fresh_us : g->t_sub_us);
    if (el < thr)
        return;
    o->fc_checks++;
    if (af->state != CORE_ROLLBACK && af->state != CORE_ROLLED_BACK && af->state != CORE_ATTENTION) {
        snprintf(b, sizeof b, "%s sig=%u fn=%u el=%" PRId64 " >= %" PRId64 " status=%u but %s -> %s", "fail-open", sig,
                 fn, el, thr, sig_st(bf, sig, fn, now), core_state_name(bf->state), core_state_name(af->state));
        viol(o, PV_5, step, b);
    }
}

static void p5_step(orc_t *o, uint64_t step, int64_t now, const core_event_t *ev, const core_state_t *bf,
                    const core_state_t *af)
{
    uint32_t f;
    if (ev->type != CORE_EV_TICK ||
        !(bf->state == CORE_VALIDATE || bf->state == CORE_PROMOTE || bf->state == CORE_WATCH))
        return;
    p5_member(o, step, now, bf, af, CORE_SIG_READY, CORE_NONE);
    p5_member(o, step, now, bf, af, CORE_SIG_ALIVE, CORE_NONE);
    p5_member(o, step, now, bf, af, CORE_SIG_ROUTE, CORE_NONE);
    if (o->policy == CORE_POLICY_FULL) {
        p5_member(o, step, now, bf, af, CORE_SIG_PRIORITY, CORE_NONE);
        for (f = 0; f < bf->nfn; f++)
            p5_member(o, step, now, bf, af, CORE_SIG_FN, f);
    }
    if (restricted(bf) && bf->mode_known) {
        int64_t thr = (int64_t)(bf->state == CORE_WATCH ? bf->man.watch_evidence_timeout_s : bf->man.evidence_timeout_s) *
                      1000000;
        if (now - bf->mode_ts_us >= thr) {
            o->fc_checks++;
            if (af->state != CORE_ROLLBACK && af->state != CORE_ROLLED_BACK && af->state != CORE_ATTENTION)
                viol(o, PV_5, step, "fail-open: restricted manifest, mode older than its timeout, no rollback");
        }
    }
}

/* P-6 (part): the terminal record states the exact shortfall: outcome and per-item causes equal SPEC Appendix A
 * (core_rollback_outcome of the final item statuses); ATTENTION names at least one shortfall, ROLLED_BACK none */
static void p6_step(orc_t *o, uint64_t step, const core_state_t *af, const core_output_t *out)
{
    uint32_t i;
    for (i = 0; i < out->n_act; i++) {
        const core_jrec_t *j = &out->act[i].j;
        core_rb_outcome_t x;
        if (out->act[i].cls != CORE_ACT_J || j->type != CORE_J_DECISION || j->name != CORE_D_TERMINAL)
            continue;
        x = core_rollback_outcome(af->rb_contain, af->rb_route, af->rb_route_cause, af->rb_stop, af->rb_stop_cause);
        o->term_seen = 1;
        o->term_outcome = j->outcome;
        o->term_route_short = j->route_short;
        o->term_stop_short = j->stop_short;
        o->term_ok = x.outcome == j->outcome && x.route_short == j->route_short && x.stop_short == j->stop_short &&
                     (j->outcome == CORE_ATTENTION) ==
                         (j->route_short != CORE_CAUSE_NONE || j->stop_short != CORE_CAUSE_NONE) &&
                     af->state == j->outcome;
        if (!o->term_ok)
            viol(o, PV_6, step, "terminal record: outcome or shortfall differs from SPEC Appendix A");
    }
}

static void observe(void *ctx, const sim_t *s, const core_event_t *ev)
{
    orc_t *o = (orc_t *)ctx;
    o->steps++;
    p3_step(o, s->steps, ev, &s->out);
    p4_step(o, s->steps, s->now, &s->before, &s->st, &s->out);
    p5_step(o, s->steps, s->now, ev, &s->before, &s->st);
    p6_step(o, s->steps, &s->st, &s->out);
}

/* ------------------------------------------------------------------------------------------------ runs */
typedef struct {
    uint64_t seed;
    uint32_t policy;
    sim_setup_t su;
    const char *part; /* A0, A, B (campaign_all) */
    const char *scen; /* the named scenario (part B), else NULL */
} run_t;

static void campaign(uint64_t seed, uint32_t policy, run_t *r)
{
    memset(r, 0, sizeof *r);
    r->seed = seed;
    r->policy = policy;
    sim_campaign_setup(seed, 0, &r->su);
    r->su.max_steps = 0;
    r->su.expect_limit = 0;
    r->su.limit_us = PROPS_LIMIT_US;
    r->su.adv = SIM_ADV_ALL;
    r->part = "A";
}

static int do_run(const run_t *r, orc_t *o, char *tr, sim_result_t *res)
{
    sim_setup_t su = r->su;
    orc_init(o, r->policy);
    su.observe = observe;
    su.observe_ctx = o;
    return sim_run(&SIM, "props", &su, MAN, r->seed, r->policy, tr, TRCAP, res);
}

/* the property verdicts of one run (P-1, P-3 … P-6); P-2 needs a second run */
enum { P1 = 1, P2, P3, P4, P5, P6, P7, P8, P9 };
static int internal_err(uint32_t e) { return e != SIM_OK && e != SIM_E_LIMIT; }
static int p1_ok(const sim_result_t *x) { return x->inv_fail == 0 && !internal_err(x->err) && x->null_bad == 0; }
static int p6_ok(const sim_result_t *x, const orc_t *o)
{
    if (x->crashed)
        return 1; /* a crashed run ends at the crash: P-7 */
    if (x->err != SIM_OK || !is_terminal(x->state))
        return 0; /* a stall (time limit) or an internal error */
    if (!(x->reported || SIM.st.report_blocked_noted))
        return 0; /* terminal but neither reported nor report_blocked: silent */
    if ((x->state == CORE_ROLLED_BACK || x->state == CORE_ATTENTION) && !(o->term_seen && o->term_ok))
        return 0;
    return 1;
}
static int fails(uint32_t p, const sim_result_t *x, const orc_t *o)
{
    switch (p) {
    case P1: return !p1_ok(x);
    case P3: return o->nviol[PV_3] != 0;
    case P4: return o->nviol[PV_4] != 0;
    case P5: return o->nviol[PV_5] != 0;
    case P6: return o->nviol[PV_6] != 0 || !p6_ok(x, o);
    default: return 0;
    }
}

static void setup_text(const run_t *r, char *b, size_t cap)
{
    const sim_setup_t *u = &r->su;
    size_t n;
    uint32_t k;
    n = (size_t)snprintf(b, cap, "part=%s scenario=%s ", r->part ? r->part : "-", r->scen ? r->scen : "campaign");
    n += (size_t)snprintf(b + n, cap - n,
                         "seed=%" PRIu64 " policy=%s pset=%u mf=%s model=%s oks=%u%u%u mode0=%u adv=0x%x crash=%u:%u@%" PRIu64
                         " nfault=%u",
                         r->seed, pol_name(r->policy), u->pset, sim_manifest_file[u->mf], sim_model_name(u->model),
                         u->target_ok, u->version_ok, u->digest_ok, u->mode0, u->adv, u->crash.point, u->crash.power,
                         u->crash.step, u->nfault);
    for (k = 0; k < u->nfault && n < cap; k++)
        n += (size_t)snprintf(b + n, cap - n, " f%u=kind%u/arg%u/anchor%u/at%" PRId64, k, u->fault[k].kind,
                              u->fault[k].arg, u->fault[k].anchor, u->fault[k].at_us);
}

/* minimise a failing run: drop faults, the crash and adversarial classes one at a time while property p still fails;
 * save seed, setup and the trace tail under results/logs/ */
static void minimise_and_save(uint32_t p, const run_t *r0)
{
    static orc_t o;
    static sim_result_t x;
    run_t r = *r0, t;
    uint32_t k, bit;
    char path[160], setup[1024];
    FILE *f;
    for (k = r.su.nfault; k-- > 0;) {
        t = r;
        t.su.fault[k] = t.su.fault[t.su.nfault - 1u];
        t.su.nfault--;
        do_run(&t, &o, TR2, &x);
        if (fails(p, &x, &o))
            r = t;
    }
    if (r.su.crash.point) {
        t = r;
        t.su.crash.point = SIM_CP_NONE;
        do_run(&t, &o, TR2, &x);
        if (fails(p, &x, &o))
            r = t;
    }
    for (bit = 1; bit <= SIM_ADV_ALL; bit <<= 1)
        if (r.su.adv & bit) {
            t = r;
            t.su.adv &= ~bit;
            do_run(&t, &o, TR2, &x);
            if (fails(p, &x, &o))
                r = t;
        }
    do_run(&r, &o, TR2, &x);
    setup_text(&r, setup, sizeof setup);
    snprintf(path, sizeof path, "results/logs/props-fail-P%u-seed%" PRIu64 "-%s.txt", p, r.seed, pol_name(r.policy));
    f = fopen(path, "w");
    if (f) {
        size_t len = strlen(TR2), from = len > 12000 ? len - 12000 : 0;
        uint32_t v;
        fprintf(f, "# property P-%u failed (minimised). E-H, simulated clock.\n# %s\n", p, setup);
        fprintf(f, "# err=%s state=%s reported=%u inv_fail=%u null_bad=%u crashed=%u\n", sim_err_name((int)x.err),
                core_state_name(x.state), x.reported, x.inv_fail, x.null_bad, x.crashed);
        for (v = 0; v < PV_N; v++)
            if (o.nviol[v])
                fprintf(f, "# violation P-%u: %s\n", v + 3u, o.first[v]);
        fprintf(f, "# trace tail:\n%s", TR2 + from);
        fclose(f);
    }
    printf("  P-%u FAIL minimised: %s -> %s\n", p, setup, path);
}

/* ------------------------------------------------------------------------------------------------ the campaign */
typedef struct {
    uint64_t runs, crashed, steps, promotes, commits, fc_checks, eff_checks, rep_checks, limit;
    uint64_t adv[8], null_calls;
    uint64_t end[CORE_STATE_COUNT];
    uint32_t bad[10];
    uint64_t pwu_runs; /* runs with a BI-11 PASS_WITH_UNKNOWN (Q-44): counted apart, never as pass */
} tally_t;

/* the runs, both policies each: (A0) the plain S-32 campaign of every seed; (A) the same campaign with every S-39
 * adversarial class; (B) every named scenario (SIM_SPEC §8, §9: the timeout and fault rows) for the first SCEN_SEEDS
 * seeds of the range, adversarial on odd seeds */
#define SCEN_SEEDS 10u
static int next_run(uint64_t *i, run_t *r)
{
    uint64_t na = (SEED_HI - SEED_LO + 1u) * 2u, ns = 0, nb, j;
    static const char *const PART[3] = {"A0", "A", "B"};
    uint32_t nid = 0;
    while (sim_scenario_id(nid))
        nid++;
    ns = SEED_HI - SEED_LO + 1u < SCEN_SEEDS ? SEED_HI - SEED_LO + 1u : SCEN_SEEDS;
    nb = (uint64_t)nid * ns * 2u;
    if (*i < 2u * na) {
        campaign(SEED_LO + (*i % na) / 2u, (uint32_t)(*i % 2u), r);
        if (*i < na)
            r->su.adv = 0;
        r->part = PART[*i < na ? 0 : 1];
    } else if (*i < 2u * na + nb) {
        j = *i - 2u * na;
        memset(r, 0, sizeof *r);
        r->policy = (uint32_t)(j % 2u);
        r->seed = SEED_LO + (j / 2u) % ns;
        r->scen = sim_scenario_id((uint32_t)(j / 2u / ns));
        if (!sim_scenario(r->scen, &r->su))
            return 0;
        r->su.adv = r->seed % 2u ? SIM_ADV_ALL : 0u;
        r->part = PART[2];
    } else
        return 0;
    (*i)++;
    return 1;
}

static void campaign_all(tally_t *T_, int with_p2)
{
    static orc_t o, o2;
    static sim_result_t x, y;
    uint64_t seed, it = 0;
    uint32_t pol, p, k;
    run_t r;
    memset(T_, 0, sizeof *T_);
    if (!load_manifests()) {
        CK(!"manifests load");
        return;
    }
    while (next_run(&it, &r)) {
        seed = r.seed;
        pol = r.policy;
        {
            do_run(&r, &o, TR, &x);
            T_->runs++;
            T_->crashed += x.crashed;
            T_->steps += x.steps;
            T_->promotes += o.promotes;
            T_->commits += o.commits;
            T_->fc_checks += o.fc_checks;
            T_->eff_checks += o.eff_checks;
            T_->rep_checks += o.rep_checks;
            T_->limit += x.err == SIM_E_LIMIT;
            T_->pwu_runs += x.inv_pwu ? 1u : 0u;
            T_->null_calls += x.null_calls;
            for (k = 0; k < 8; k++)
                T_->adv[k] += x.adv_n[k];
            if (!x.crashed && x.state < CORE_STATE_COUNT)
                T_->end[x.state]++;
            for (p = P1; p <= P6; p++) {
                if (p == P2) {
                    if (!with_p2)
                        continue;
                    do_run(&r, &o2, TR2, &y);
                    if (!(x.digest == y.digest && strcmp(TR, TR2) == 0)) {
                        if (T_->bad[p]++ == 0)
                            printf("  P-2 FAIL seed=%" PRIu64 " %s: two runs differ\n", seed, pol_name(pol));
                    }
                    continue;
                }
                if (p == P1 && fails(p, &x, &o) && T_->bad[p] < 400u) {
                    const char *tl = strstr(TR, "name=terminal ");
                    const char *te = tl ? strchr(tl, '\n') : NULL;
                    printf("  P-1 run FAIL part=%s scenario=%s seed=%" PRIu64 " %s adv=0x%x err=%s state=%s", r.part,
                           r.scen ? r.scen : "campaign", seed,
                           pol_name(pol), r.su.adv, sim_err_name((int)x.err), core_state_name(x.state));
                    for (k = 1; k <= 13; k++)
                        if (x.inv[k][1])
                            printf(" BI-%u_fail=%u", k, x.inv[k][1]);
                    printf(" null_bad=%u world_backend=%u world_running=%u | %.*s\n", x.null_bad, x.end_backend,
                           x.end_running, tl && te ? (int)(te - tl) : 1, tl && te ? tl : "-");
                }
                if (fails(p, &x, &o) && T_->bad[p]++ == 0) {
                    printf("  P-%u FAIL seed=%" PRIu64 " %s: err=%s state=%s inv_fail=%u null_bad=%u %s\n", p, seed,
                           pol_name(pol), sim_err_name((int)x.err), core_state_name(x.state), x.inv_fail, x.null_bad,
                           p >= P3 && p <= P6 ? o.first[p - P3] : "");
                    minimise_and_save(p, &r);
                    do_run(&r, &o, TR, &x); /* restore this run's oracle for the next properties */
                }
            }
        }
    }
}

static tally_t TALLY;
static int tally_done;
static void tally(void)
{
    uint32_t k;
    if (tally_done)
        return;
    tally_done = 1;
    campaign_all(&TALLY, 1);
    printf("  runs: campaign seeds=%" PRIu64 "..%" PRIu64 " plain (A0) and adversarial (A) + named scenarios x first %u seeds (B), x 2 policies: runs=%" PRIu64 " crashed=%" PRIu64 " steps=%" PRIu64
           " time_limit=%" PRIu64 "\n",
           SEED_LO, SEED_HI, SCEN_SEEDS, TALLY.runs, TALLY.crashed, TALLY.steps, TALLY.limit);
    printf("  failing runs per property: P-1=%u P-1_pass_with_unknown=%" PRIu64 " P-2=%u P-3=%u P-4=%u P-5=%u P-6=%u\n",
           TALLY.bad[P1], TALLY.pwu_runs, TALLY.bad[P2], TALLY.bad[P3], TALLY.bad[P4], TALLY.bad[P5], TALLY.bad[P6]);
    printf("  ends:");
    for (k = 0; k < CORE_STATE_COUNT; k++)
        if (TALLY.end[k])
            printf(" %s=%" PRIu64, core_state_name(k), TALLY.end[k]);
    printf("\n  oracle checks: promote=%" PRIu64 " commit=%" PRIu64 " fail_closed=%" PRIu64 " forward_effects=%" PRIu64
           " reports=%" PRIu64 "\n",
           TALLY.promotes, TALLY.commits, TALLY.fc_checks, TALLY.eff_checks, TALLY.rep_checks);
    printf("  adversarial injections: dup=%" PRIu64 " late=%" PRIu64 " stale=%" PRIu64 " delayed=%" PRIu64
           " mode_flip=%" PRIu64 " unknown=%" PRIu64 " null_steps=%" PRIu64 " jd_dup=%" PRIu64 " null_calls=%" PRIu64 "\n",
           TALLY.adv[0], TALLY.adv[1], TALLY.adv[2], TALLY.adv[3], TALLY.adv[4], TALLY.adv[5], TALLY.adv[6],
           TALLY.adv[7], TALLY.null_calls);
}

/* ------------------------------------------------------------------------------------------------ P-1 … P-6 */
static void P1_invariants_hold_for_all_seeds(void)
{
    tally();
    CK(TALLY.runs > 0 && TALLY.bad[P1] == 0);
}
static void P2_deterministic_per_seed(void)
{
    tally();
    CK(TALLY.runs > 0 && TALLY.bad[P2] == 0);
}
static void P3_no_effect_or_report_before_durable(void)
{
    tally();
    CK(TALLY.eff_checks > 0 && TALLY.rep_checks > 0 && TALLY.bad[P3] == 0);
}
static void P4_promote_and_commit_only_after_hold(void)
{
    tally();
    CK(TALLY.promotes > 0 && TALLY.commits > 0 && TALLY.bad[P4] == 0);
}
static void P5_fail_closed_unknown_beyond_timeout(void)
{
    tally();
    CK(TALLY.fc_checks > 0 && TALLY.bad[P5] == 0);
}
static void P6_terminal_or_attention_never_silent(void)
{
    tally();
    CK(TALLY.bad[P6] == 0 && TALLY.limit == 0);
}
/* every adversarial class was exercised (the campaign is not vacuous) */
static void P0_every_adversarial_class_exercised(void)
{
    uint32_t k;
    tally();
    for (k = 0; k < 8; k++)
        CK(TALLY.adv[k] > 0);
    CK(TALLY.null_calls > 0);
}

/* ------------------------------------------------------------------------------------------------ P-7 */
/* Exact equivalence tested (the SPEC defines no recovery, D7; the simulator applies only the Q-39 default, S-21):
 * for a crash before core step k (kill and power), compared with the uninterrupted run of the same seed and setup:
 *  (a) the trace up to the crash is byte-identical to the uninterrupted trace, and the uninterrupted trace continues
 *      there with step k;
 *  (b) kill: the reader returns CLEAN with exactly the J records the uninterrupted run emitted in steps < k;
 *      power: CLEAN or TORN with at most that many (only synced records survive, S-20);
 *  (c) building the recovery input twice from the surviving journal gives the same result (F-15: pure);
 *  (d) the recovered world is fail-closed: if the journal holds no terminal record (Q-39 acts), the previous
 *      version serves (backend PREV) and the candidate is not running; if it holds one, the core state at the crash
 *      is that terminal state and equals the uninterrupted run's end state.
 * The same terminal decision as the uninterrupted run is NOT required when the crash precedes the terminal record:
 * the Q-39 default always ends fail-closed toward last-known-good, so an uninterrupted COMMITTED becomes a recovered
 * world on PREV (counted below as `commit_lost_by_design`). */
static uint32_t j_before(const char *tr, uint64_t k)
{
    const char *p = tr;
    uint32_t n = 0;
    while ((p = strstr(p, "\nAC ")) != NULL) {
        uint64_t st = strtoull(p + 4, NULL, 10);
        const char *q = strchr(p + 4, ' ');
        p += 4;
        if (q && st < k && strncmp(strchr(q + 1, ' ') + 1, "J ", 2) == 0)
            n++;
    }
    return n;
}

typedef struct {
    uint64_t runs, prefix, journal, pure, failclosed, term_same, commit_lost;
    uint32_t bad;
    /* C-12: core_recover (SPEC §12.8) against the simulator's Q-39 default on every journal prefix */
    uint64_t rv_prefixes, rv_same, rv_records_only, rv_contain_extra, rv_aid_shift, rv_bi7_pass, rv_rerun, rv_resume;
    uint32_t rv_bad;
    /* C-17 (Q-57 (b)): interrupted recoveries (p7c_source) */
    uint64_t ir_sources, ir_distinct, ir_runs, ir_depth[3], ir_conv, ir_bi7, ir_completed;
    uint32_t ir_bad, ir_capped;
} p7_t;
static void p7c_source(const uint8_t *buf, size_t len, const core_recovery_in_t *in, p7_t *t, int quiet);

/* C-12 (PROMPT 25 R2): the core recovery entry on one journal prefix, compared with j_q39_default (J-29, the
 * simulator's recovery). Same act / restore / stop is required. Differences that SPEC §12.8 RV-4 implies and the
 * Q-39 default lacks are counted per class, never hidden: records_only (no start or switch INTENT: the core still
 * journals NOTE, DECISION rollback, DECISION terminal; Q-39 takes no action), contain_extra (a start INTENT: the core
 * also contains, §8.1), aid_shift (with a contain the restore and stop aids are one higher than Q-39's). Every other
 * difference or a BI-7 result other than PASS is bad. C-17 (Q-57 (b), RV-7 / RV-10): the core re-run on its own
 * output yields nothing when that output holds the terminal record, otherwise (a recovery in progress) the same
 * effects again and no record; anything else is bad. A prefix whose last DECISION rollback has reason recovery is
 * counted as rv_resume and not compared with Q-39 (the simulator writes none: its restart applies Q-39, S-21). */
static const core_action_t *p7_eff(const core_output_t *o, uint32_t kind)
{
    uint32_t i;
    for (i = 0; i < o->n_act && i < CORE_ACT_CAP_MAX; i++)
        if (o->act[i].cls == CORE_ACT_EFF && o->act[i].eff.kind == kind)
            return &o->act[i];
    return NULL;
}
static void p7_recover_prefix(const uint8_t *buf, size_t len, p7_t *t, int quiet)
{
    static core_state_t st, before;
    static core_output_t o, o2;
    j_recovery_t a;
    j_q39_t q;
    core_recovery_in_t in, x;
    core_snapshot_t sn;
    const core_action_t *er, *es, *ec;
    uint32_t i, nj = 0, r = 0, bad = 0, act;
    memset(&a, 0, sizeof a);
    memset(&q, 0, sizeof q);
    (void)j_recovery_input(buf, len, SIM.boot, &a);
    (void)j_q39_default(&a, &q);
    memset(&in, 0, sizeof in);
    in.has_tx = a.has_tx;
    in.txid = a.txid;
    in.last_rec = a.last_rec;
    in.max_aid = a.max_aid;
    in.intent_mask = a.intent_mask;
    in.has_terminal = a.has_terminal;
    in.has_recovery = a.has_rollback && a.rollback_reason == CORE_R_RECOVERY;
    in.route_restore = a.rb_route_restore; /* C-16 J-28 */
    in.stop_graceful = a.rb_stop_graceful;
    in.stop_forced = a.rb_stop_forced;
    t->rv_prefixes++;
    if (core_init(&st, a.has_tx ? a.txid : 1u, SIM.st.nfn, SIM.st.prof, &SIM.st.cfg, 0) != CORE_OK) {
        bad = 1;
        goto out;
    }
    before = st;
    memset(&o, 0, sizeof o);
    if (core_recover(&st, &in, 1000, &o) != CORE_OK) {
        bad = 2;
        goto out;
    }
    er = p7_eff(&o, CORE_K_ROUTE_RESTORE);
    es = p7_eff(&o, CORE_K_STOP_GRACEFUL);
    ec = p7_eff(&o, CORE_K_CONTAIN);
    act = o.n_act > 0u;
    if (in.has_recovery && !in.has_terminal)
        t->rv_resume++;
    else if ((er != NULL) != (q.restore != 0u) || (es != NULL) != (q.stop != 0u))
        bad = 3;
    else if (act != q.act) {
        if (!q.act && act && !er && !es)
            t->rv_records_only++;
        else
            bad = 4;
    } else
        t->rv_same++;
    if (in.has_recovery && !in.has_terminal)
        ; /* RV-10: checked by BI-7 below and by p7c_source */
    else if ((ec != NULL) != (es != NULL))
        bad = 5;
    else if (ec)
        t->rv_contain_extra++;
    if (er && !in.has_recovery && er->eff.aid != q.next_aid) {
        if (ec && er->eff.aid == q.next_aid + 1u)
            t->rv_aid_shift++;
        else
            bad = 6;
    }
    memset(&sn, 0, sizeof sn);
    sn.before = &before;
    sn.after = &st;
    sn.now_us = 1000;
    sn.output = &o;
    sn.recovery = &in;
    if (core_invariant(7, &sn, &r) == CORE_INV_PASS)
        t->rv_bi7_pass++;
    else
        bad = 7;
    x = in;
    for (i = 0; i < o.n_act; i++)
        if (o.act[i].cls == CORE_ACT_J) {
            nj++;
            if (o.act[i].j.type == CORE_J_DECISION && o.act[i].j.name == CORE_D_ROLLBACK &&
                o.act[i].j.reason == CORE_R_RECOVERY) {
                x.has_recovery = 1; /* J-28: the new DECISION rollback ends the earlier rollback's DONEs */
                memset(&x.route_restore, 0, sizeof x.route_restore);
                memset(&x.stop_graceful, 0, sizeof x.stop_graceful);
                memset(&x.stop_forced, 0, sizeof x.stop_forced);
            }
            if (o.act[i].j.type == CORE_J_DECISION && o.act[i].j.name == CORE_D_TERMINAL)
                x.has_terminal = 1;
        }
    x.last_rec = in.last_rec + nj;
    (void)core_init(&st, a.has_tx ? a.txid : 1u, SIM.st.nfn, SIM.st.prof, &SIM.st.cfg, 0);
    memset(&o2, 0, sizeof o2);
    if (core_recover(&st, &x, 2000, &o2) != CORE_OK)
        bad = 8;
    else if (x.has_terminal || !x.has_tx) {
        if (o2.n_act == 0u)
            t->rv_rerun++;
        else
            bad = 8;
    } else {
        uint32_t e1 = 0, e2 = 0, j2 = 0, same = 1;
        for (i = 0; i < o2.n_act; i++)
            if (o2.act[i].cls == CORE_ACT_J)
                j2++;
        for (i = 0; i < o.n_act; i++)
            if (o.act[i].cls == CORE_ACT_EFF) {
                while (e2 < o2.n_act && o2.act[e2].cls != CORE_ACT_EFF)
                    e2++;
                if (e2 >= o2.n_act || o2.act[e2].eff.kind != o.act[i].eff.kind)
                    same = 0;
                e1++;
                e2++;
            }
        while (e2 < o2.n_act && o2.act[e2].cls != CORE_ACT_EFF)
            e2++;
        if (same && j2 == 0u && e1 > 0u && e2 >= o2.n_act)
            t->rv_rerun++;
        else
            bad = 8;
    }
    if (!bad && in.has_tx && !in.has_terminal)
        p7c_source(buf, len, &in, t, quiet); /* C-17: interrupted recoveries from this prefix */
out:
    if (bad && t->rv_bad++ == 0 && !quiet)
        printf("  P-7 core_recover FAIL class=%u len=%zu tx=%u last=%u aid=%u mask=%u term=%u q39=%u/%u/%u n_act=%u\n",
               bad, len, in.txid, in.last_rec, in.max_aid, in.intent_mask, in.has_terminal, q.act, q.restore, q.stop,
               o.n_act);
}
/* C-17 (PROMPT 26, Q-57 (b); SPEC §12.8 RV-7 / RV-10, BI-7 (2), plan §7.4 CP-11 / F-15): convergence of an interrupted
 * recovery, with the real journal writer (j_writer_entry) and reader (j_recovery_input). Source: a record-boundary
 * journal prefix whose last transaction has no terminal record; sources with an identical recovery input are swept
 * once (the core is deterministic in the input, RV-7). The uninterrupted recovery: core_recover on a fresh core_init
 * state, then the success completions of its effects (CMP ok, backend PREV, not running), one per core_step in issue
 * order, every J record appended. A crash after each record the recovery appended (every record-boundary prefix,
 * the completed journal included) is resumed the same way; depth 2: each resumed recovery is crashed again after
 * each record it appended and resumed (two further crashes). Required on every run: the reader is CLEAN, BI-7 PASS on
 * the recovery step, the journal ends with a terminal record whose outcome, contain, route, stop, shortfall and left
 * equal the uninterrupted recovery's, the uninterrupted outcome is ROLLED_BACK, and the transaction holds exactly one
 * DECISION rollback with reason recovery. At most P7C_CAP recovery runs. */
#define P7C_CAP 50000u
#define P7C_SEEN_MAX 4096u
static core_recovery_in_t P7C_SEEN[P7C_SEEN_MAX];
static uint32_t P7C_NSEEN;
static uint8_t P7C_BUF[3][SIM_J_MAX];
typedef struct {
    core_jrec_t term;
    uint32_t has_term, ndec;
} p7c_end_t;
static core_recovery_in_t p7c_in(const j_recovery_t *a)
{
    core_recovery_in_t in;
    memset(&in, 0, sizeof in);
    in.has_tx = a->has_tx;
    in.txid = a->txid;
    in.last_rec = a->last_rec;
    in.max_aid = a->max_aid;
    in.intent_mask = a->intent_mask;
    in.has_terminal = a->has_terminal;
    in.has_recovery = a->has_rollback && a->rollback_reason == CORE_R_RECOVERY;
    in.route_restore = a->rb_route_restore;
    in.stop_graceful = a->rb_stop_graceful;
    in.stop_forced = a->rb_stop_forced;
    return in;
}
static int p7c_append(j_writer_t *w, uint8_t *buf, size_t *len, const core_output_t *o, uint32_t state, int64_t *ts)
{
    uint32_t i;
    size_t n;
    for (i = 0; i < o->n_act; i++)
        if (o->act[i].cls == CORE_ACT_J) {
            if (j_writer_entry(w, &o->act[i].j, state, SIM.boot, (*ts)++, buf + *len, SIM_J_MAX - *len, &n) != J_OK)
                return 0;
            *len += n;
        }
    return 1;
}
/* the terminal record and the count of DECISION rollback recovery of the last transaction in buf[0..len) */
static int p7c_scan(const uint8_t *buf, size_t len, p7c_end_t *e)
{
    j_reader_t r;
    j_record_t x;
    uint32_t tx = 0, have = 0;
    memset(e, 0, sizeof *e);
    j_reader_init(&r, buf, len);
    while (j_reader_next(&r, &x)) {
        if (x.kind == J_KIND_HEADER)
            continue;
        if (!have || x.txid != tx) {
            memset(e, 0, sizeof *e);
            tx = x.txid;
            have = 1;
        }
        if (x.j.type == CORE_J_DECISION && x.j.name == CORE_D_TERMINAL) {
            e->term = x.j;
            e->has_term = 1;
        }
        if (x.j.type == CORE_J_DECISION && x.j.name == CORE_D_ROLLBACK && x.j.reason == CORE_R_RECOVERY)
            e->ndec++;
    }
    return r.status == J_ST_CLEAN;
}
/* one recovery on buf[0..len), records appended in place; *end = the new length; 0 = bad */
static int p7c_run(uint8_t *buf, size_t len, size_t *end, p7_t *t)
{
    static core_state_t st, before;
    static core_output_t o;
    j_reader_t r;
    j_record_t x;
    j_writer_t w;
    j_recovery_t a;
    core_recovery_in_t in;
    core_snapshot_t sn;
    uint32_t qk[16], qa[16], nq = 0, h = 0, i, ir = 0, guard = 0;
    int64_t now = 1000, ts;
    t->ir_runs++;
    *end = len;
    j_reader_init(&r, buf, len);
    while (j_reader_next(&r, &x))
        ;
    if (r.status != J_ST_CLEAN || j_writer_resume(&w, &r) != J_OK)
        return 0;
    ts = r.last_ts + 1;
    memset(&a, 0, sizeof a);
    (void)j_recovery_input(buf, len, SIM.boot, &a);
    in = p7c_in(&a);
    if (core_init(&st, in.txid, SIM.st.nfn, SIM.st.prof, &SIM.st.cfg, 0) != CORE_OK)
        return 0;
    before = st;
    memset(&o, 0, sizeof o);
    if (core_recover(&st, &in, now, &o) != CORE_OK)
        return 0;
    memset(&sn, 0, sizeof sn);
    sn.before = &before;
    sn.after = &st;
    sn.now_us = now;
    sn.output = &o;
    sn.recovery = &in;
    if (core_invariant(7, &sn, &ir) != CORE_INV_PASS)
        return 0;
    t->ir_bi7++;
    if (in.has_terminal)
        t->ir_completed++;
    for (;;) {
        if (!p7c_append(&w, buf, end, &o, st.state, &ts))
            return 0;
        for (i = 0; i < o.n_act; i++)
            if (o.act[i].cls == CORE_ACT_EFF && nq < 16u) {
                qk[nq] = o.act[i].eff.kind;
                qa[nq++] = o.act[i].eff.aid;
            }
        if (st.state != CORE_ROLLBACK)
            return 1;
        if (h >= nq || guard++ > 16u)
            return 0; /* a rollback that waits for nothing it issued */
        now += 1000;
        memset(&o, 0, sizeof o);
        if (core_step(&st, (core_event_t[]){e_cmptx(in.txid, qa[h], qk[h], 1, CORE_BACKEND_PREV, 0)}, now, &o) !=
            CORE_OK)
            return 0;
        h++;
    }
}
static int p7c_same(const core_jrec_t *a, const core_jrec_t *b)
{
    return a->outcome == b->outcome && a->contain == b->contain && a->route == b->route && a->stop == b->stop &&
           a->route_short == b->route_short && a->stop_short == b->stop_short && a->left == b->left;
}
/* crash after each record appended in buf[lvl][from .. to), resume, compare; recurse to depth 2 */
static void p7c_crashes(int lvl, size_t from, size_t to, const core_jrec_t *ref, p7_t *t, int quiet)
{
    j_reader_t r;
    j_record_t x;
    size_t cut, end;
    p7c_end_t e;
    j_reader_init(&r, P7C_BUF[lvl], to);
    while (j_reader_next(&r, &x)) {
        if (r.off <= from)
            continue;
        cut = r.off;
        if (t->ir_runs >= P7C_CAP) {
            t->ir_capped = 1;
            return;
        }
        memcpy(P7C_BUF[lvl + 1], P7C_BUF[lvl], cut);
        t->ir_depth[lvl]++;
        if (!p7c_run(P7C_BUF[lvl + 1], cut, &end, t) || !p7c_scan(P7C_BUF[lvl + 1], end, &e) || !e.has_term ||
            !p7c_same(&e.term, ref) || e.ndec != 1u) {
            if (t->ir_bad++ == 0 && !quiet)
                printf("  P-7 interrupted recovery FAIL depth=%d cut=%zu end=%zu term=%u ndec=%u\n", lvl + 1, cut, end,
                       e.has_term, e.ndec);
            continue;
        }
        t->ir_conv++;
        if (lvl + 1 < 2)
            p7c_crashes(lvl + 1, cut, end, ref, t, quiet);
    }
}
static void p7c_source(const uint8_t *buf, size_t len, const core_recovery_in_t *in, p7_t *t, int quiet)
{
    core_recovery_in_t k = *in;
    size_t end;
    p7c_end_t e;
    uint32_t i;
    t->ir_sources++;
    k.txid = 0; /* the behaviour does not depend on the txid value */
    for (i = 0; i < P7C_NSEEN; i++)
        if (memcmp(&P7C_SEEN[i], &k, sizeof k) == 0)
            return;
    if (P7C_NSEEN >= P7C_SEEN_MAX || t->ir_runs >= P7C_CAP) {
        t->ir_capped = 1;
        return;
    }
    P7C_SEEN[P7C_NSEEN++] = k;
    t->ir_distinct++;
    memcpy(P7C_BUF[0], buf, len);
    if (!p7c_run(P7C_BUF[0], len, &end, t) || !p7c_scan(P7C_BUF[0], end, &e) || !e.has_term || e.ndec != 1u ||
        e.term.outcome != CORE_ROLLED_BACK) {
        if (t->ir_bad++ == 0 && !quiet)
            printf("  P-7 interrupted recovery FAIL source len=%zu end=%zu term=%u ndec=%u outcome=%u\n", len, end,
                   e.has_term, e.ndec, e.term.outcome);
        return;
    }
    p7c_crashes(0, len, end, &e.term, t, quiet);
}

/* every record-boundary prefix of the journal in SIM (the empty prefix and the header-only prefix included) */
static void p7_recover_all_prefixes(p7_t *t, int quiet)
{
    static uint8_t buf[SIM_J_MAX];
    j_reader_t r;
    j_record_t x;
    size_t len = SIM.jlen;
    memcpy(buf, SIM.jbuf, len);
    p7_recover_prefix(buf, 0, t, quiet);
    j_reader_init(&r, buf, len);
    while (j_reader_next(&r, &x))
        p7_recover_prefix(buf, r.off, t, quiet);
}

static int p7_one(uint64_t seed, uint32_t pol, uint32_t power, p7_t *t, int quiet)
{
    static orc_t o;
    static sim_result_t u, c;
    run_t r;
    uint64_t k, x;
    const char *rc, *b0u, *b0c;
    size_t pre;
    uint32_t nj;
    j_recovery_t a, b;
    char want[32];
    int ok = 1;
    campaign(seed, pol, &r);
    r.su.crash.point = SIM_CP_NONE;
    do_run(&r, &o, TR, &u);
    if (!power)
        p7_recover_all_prefixes(t, quiet); /* C-12: every prefix of the uninterrupted run's journal */
    if (u.steps < 2)
        return 1;
    x = seed * UINT64_C(0x9E3779B97F4A7C15) + power;
    k = 1u + sim_splitmix64(&x) % u.steps;
    r.su.crash.point = SIM_CP_STEP;
    r.su.crash.power = power;
    r.su.crash.step = k;
    do_run(&r, &o, TR2, &c);
    t->runs++;
    /* (a) */
    rc = strstr(TR2, "\nRC crash=");
    b0u = strstr(TR, "\nEV 0 ");
    b0c = strstr(TR2, "\nEV 0 ");
    pre = rc && b0c && rc > b0c ? (size_t)(rc - b0c) + 1u : 0; /* the header differs (it names the crash) */
    snprintf(want, sizeof want, "EV %" PRIu64 " ", k);
    if (c.crashed && pre && b0u && memcmp(b0u, b0c, pre) == 0 && strncmp(b0u + pre, want, strlen(want)) == 0)
        t->prefix++;
    else
        ok = 0;
    /* (b) */
    nj = j_before(TR, k);
    if (power ? (c.jrecords <= nj && (c.jstatus == J_ST_CLEAN || c.jstatus == J_ST_TORN))
              : (c.jrecords == nj && c.jstatus == J_ST_CLEAN))
        t->journal++;
    else
        ok = 0;
    /* (c) */
    memset(&a, 0, sizeof a);
    memset(&b, 0, sizeof b);
    (void)j_recovery_input(SIM.jbuf, SIM.jlen, SIM.boot, &a);
    (void)j_recovery_input(SIM.jbuf, SIM.jlen, SIM.boot, &b);
    if (memcmp(&a, &b, sizeof a) == 0)
        t->pure++;
    else
        ok = 0;
    p7_recover_prefix(SIM.jbuf, SIM.jlen, t, quiet); /* C-12: the journal the crash left (kill or power) */
    /* (d) */
    if (!a.has_terminal) { /* Q-39 acts (or there is nothing to undo): fail-closed toward last-known-good */
        if (c.end_backend == SIM_BE_PREV && !c.end_running)
            t->failclosed++;
        else
            ok = 0;
        if (u.state == CORE_COMMITTED)
            t->commit_lost++;
    } else if (is_terminal(c.state) && c.state == u.state && !c.q39_act)
        t->term_same++;
    else
        ok = 0; /* a terminal record survived but the decision differs, or Q-39 acted on it */
    if (!ok && t->bad++ == 0 && !quiet)
        printf("  P-7 FAIL seed=%" PRIu64 " %s crash=step:%" PRIu64 ":%s crashed=%u prefix=%d jrec=%u/%u jst=%u q39=%u "
               "backend=%u running=%u state=%s/%s\n",
               seed, pol_name(pol), k, power ? "power" : "kill", c.crashed, pre && b0u && memcmp(b0u, b0c, pre) == 0, c.jrecords,
               nj, c.jstatus, c.q39_act, c.end_backend, c.end_running, core_state_name(c.state),
               core_state_name(u.state));
    return ok;
}

static void P7_crash_recovery_equivalence(void)
{
    p7_t t;
    uint64_t seed;
    uint32_t pol, pw;
    memset(&t, 0, sizeof t);
    if (!load_manifests()) {
        CK(!"manifests load");
        return;
    }
    for (seed = SEED_LO; seed <= SEED_HI; seed++)
        for (pol = CORE_POLICY_FULL; pol <= CORE_POLICY_READINESS_ONLY; pol++)
            for (pw = 0; pw <= 1; pw++)
                (void)p7_one(seed, pol, pw, &t, 0);
    printf("  P-7 runs=%" PRIu64 " prefix_identical=%" PRIu64 " journal_prefix=%" PRIu64 " recovery_input_pure=%" PRIu64
           " fail_closed=%" PRIu64 " terminal_same=%" PRIu64 " commit_lost_by_design=%" PRIu64 " bad=%u\n",
           t.runs, t.prefix, t.journal, t.pure, t.failclosed, t.term_same, t.commit_lost, t.bad);
    CK(t.runs > 0 && t.bad == 0 && t.prefix == t.runs && t.failclosed > 0 && t.term_same > 0);
    printf("  P-7 core_recover prefixes=%" PRIu64 " same_act_restore_stop=%" PRIu64 " records_only=%" PRIu64
           " contain_extra=%" PRIu64 " aid_shift=%" PRIu64 " bi7_pass=%" PRIu64 " rerun_own_output=%" PRIu64
           " resume=%" PRIu64 " bad=%u\n",
           t.rv_prefixes, t.rv_same, t.rv_records_only, t.rv_contain_extra, t.rv_aid_shift, t.rv_bi7_pass, t.rv_rerun,
           t.rv_resume, t.rv_bad);
    CK(t.rv_prefixes > 0 && t.rv_bad == 0 && t.rv_bi7_pass == t.rv_prefixes && t.rv_rerun == t.rv_prefixes);
    CK(t.rv_same + t.rv_records_only + t.rv_resume == t.rv_prefixes);
    printf("  P-7 interrupted recovery sources=%" PRIu64 " distinct_inputs=%" PRIu64 " recovery_runs=%" PRIu64
           " cap=%u capped=%u crash1=%" PRIu64 " crash2=%" PRIu64 " converged=%" PRIu64 " completed_prefix=%" PRIu64
           " bi7_pass=%" PRIu64 " bad=%u\n",
           t.ir_sources, t.ir_distinct, t.ir_runs, P7C_CAP, t.ir_capped, t.ir_depth[0], t.ir_depth[1], t.ir_conv,
           t.ir_completed, t.ir_bi7, t.ir_bad);
    CK(t.ir_distinct > 0 && t.ir_bad == 0 && t.ir_depth[0] > 0 && t.ir_depth[1] > 0 && t.ir_bi7 == t.ir_runs);
    CK(t.ir_conv == t.ir_depth[0] + t.ir_depth[1] && t.ir_completed > 0);
}

/* ------------------------------------------------------------------------------------------------ P-9 */
/* healthy-candidate liveness (PROMPT 19-B Task 8): S-37 sweep mode (start durations over [0, start timeout), the
 * candidate signals also published in START, delivery delayed), all candidate evidence healthy once running ->
 * COMMITTED and reported under both policies; full needs a protected-healthy world (scenarios 1, 8, 12-cpu3), and
 * readiness_only also commits scenarios 10 and 12-cpu1 (protected functions not consulted, D9). */
static const struct {
    const char *id;
    uint32_t policy;
} P9_ROWS[] = {
    {"1", CORE_POLICY_FULL},           {"8", CORE_POLICY_FULL},           {"12-cpu3", CORE_POLICY_FULL},
    {"1", CORE_POLICY_READINESS_ONLY}, {"8", CORE_POLICY_READINESS_ONLY}, {"12-cpu3", CORE_POLICY_READINESS_ONLY},
    {"10", CORE_POLICY_READINESS_ONLY}, {"12-cpu1", CORE_POLICY_READINESS_ONLY},
};

static uint32_t p9_run(const char *id, uint32_t pol, uint64_t seed, sim_result_t *x)
{
    static orc_t o;
    run_t r;
    memset(&r, 0, sizeof r);
    r.seed = seed;
    r.policy = pol;
    if (!sim_scenario(id, &r.su))
        return 0;
    r.su.sweep = 1;
    do_run(&r, &o, TR, x);
    return x->err == SIM_OK && x->inv_fail == 0 && x->state == CORE_COMMITTED && x->reported && o.nviol[PV_3] == 0 &&
           o.nviol[PV_4] == 0 && o.nviol[PV_5] == 0;
}

static void P9_healthy_candidate_commits(void)
{
    static sim_result_t x;
    uint64_t seed, n = 0, ok = 0;
    uint32_t i;
    if (!load_manifests()) {
        CK(!"manifests load");
        return;
    }
    for (i = 0; i < sizeof P9_ROWS / sizeof P9_ROWS[0]; i++)
        for (seed = SEED_LO; seed <= SEED_HI; seed++) {
            n++;
            if (p9_run(P9_ROWS[i].id, P9_ROWS[i].policy, seed, &x))
                ok++;
            else if (n - ok == 1)
                printf("  P-9 FAIL scenario %s %s seed=%" PRIu64 ": err=%s state=%s reported=%u inv_fail=%u\n",
                       P9_ROWS[i].id, pol_name(P9_ROWS[i].policy), seed, sim_err_name((int)x.err),
                       core_state_name(x.state), x.reported, x.inv_fail);
        }
    printf("  P-9 sweep runs=%" PRIu64 " committed=%" PRIu64 "\n", n, ok);
    CK(n > 0 && ok == n);
}

/* ------------------------------------------------------------------------------------------------ negatives */
/* Each oracle is shown not to be vacuous: a state, output or result that breaks the property is detected. */
static core_state_t SNAP_B, SNAP_A;
static core_output_t SNAP_O;
static int64_t SNAP_NOW;
static int snap_taken;
static void snap_promote(void *ctx, const sim_t *s, const core_event_t *ev)
{
    uint32_t i;
    (void)ctx;
    (void)ev;
    for (i = 0; i < s->out.n_act && !snap_taken; i++)
        if (s->out.act[i].cls == CORE_ACT_J && s->out.act[i].j.type == CORE_J_DECISION &&
            s->out.act[i].j.name == CORE_D_PROMOTE) {
            SNAP_B = s->before;
            SNAP_A = s->st;
            SNAP_O = s->out;
            SNAP_NOW = s->now;
            snap_taken = 1;
        }
}
static int take_promote_snapshot(void)
{
    static sim_result_t x;
    sim_setup_t su;
    if (snap_taken)
        return 1;
    if (!load_manifests() || !sim_scenario("1", &su))
        return 0;
    su.observe = snap_promote;
    su.observe_ctx = NULL;
    (void)sim_run(&SIM, "1", &su, MAN, 1, CORE_POLICY_FULL, TR, TRCAP, &x);
    return snap_taken;
}

static void P3_neg_effect_before_intent_durable_detected(void)
{
    orc_t o;
    core_event_t ev;
    core_output_t out;
    orc_init(&o, CORE_POLICY_FULL);
    memset(&ev, 0, sizeof ev);
    memset(&out, 0, sizeof out);
    ev.type = CORE_EV_TICK;
    out.n_act = 2;
    out.act[0].cls = CORE_ACT_J;
    out.act[0].j.rec = 10;
    out.act[0].j.type = CORE_J_INTENT;
    out.act[0].j.kind = CORE_K_ROUTE_SWITCH;
    out.act[0].j.aid = 4;
    out.act[1].cls = CORE_ACT_EFF;
    out.act[1].eff.kind = CORE_K_ROUTE_SWITCH;
    out.act[1].eff.aid = 4;
    o.max_rec = 9;
    o.durable = 9;
    p3_step(&o, 1, &ev, &out); /* INTENT rec 10 not durable, the effect in the same step */
    CK(o.nviol[PV_3] == 1);
    /* positive control: once rec 10 is durable the same effect is accepted */
    ev.type = CORE_EV_JD;
    ev.rec = 10;
    out.n_act = 0;
    p3_step(&o, 2, &ev, &out);
    out.n_act = 1;
    out.act[0] = out.act[1];
    p3_step(&o, 3, &ev, &out);
    CK(o.nviol[PV_3] == 1 && o.durable == 10);
}

static void P3_neg_report_before_terminal_durable_detected(void)
{
    orc_t o;
    core_event_t ev;
    core_output_t out;
    orc_init(&o, CORE_POLICY_FULL);
    memset(&ev, 0, sizeof ev);
    memset(&out, 0, sizeof out);
    ev.type = CORE_EV_TICK;
    out.n_act = 2;
    out.act[0].cls = CORE_ACT_J;
    out.act[0].j.rec = 15;
    out.act[0].j.type = CORE_J_DECISION;
    out.act[0].j.name = CORE_D_COMMIT;
    out.act[1].cls = CORE_ACT_REPORT;
    out.act[1].rep.what = CORE_REP_COMMITTED;
    o.max_rec = 14;
    o.durable = 14;
    p3_step(&o, 1, &ev, &out);
    CK(o.nviol[PV_3] == 1);
    /* a journal failure before the record: a later REPORT is still a violation */
    ev.type = CORE_EV_JF;
    ev.rec = 15;
    out.n_act = 0;
    p3_step(&o, 2, &ev, &out);
    ev.type = CORE_EV_JD;
    ev.rec = 15;
    p3_step(&o, 3, &ev, &out); /* conflicting: not durable */
    out.n_act = 1;
    out.act[0].cls = CORE_ACT_REPORT;
    out.act[0].rep.what = CORE_REP_COMMITTED;
    p3_step(&o, 4, &ev, &out);
    CK(o.nviol[PV_3] == 2 && o.jf_rec == 15 && o.durable == 14);
}

static void P4_neg_promote_with_short_hold_detected(void)
{
    orc_t o;
    int64_t hd;
    CK(take_promote_snapshot());
    if (!snap_taken)
        return;
    hd = (int64_t)SNAP_B.man.hold_down_s * 1000000;
    /* positive control: the real decision with a hold of exactly hold_down is accepted */
    orc_init(&o, CORE_POLICY_FULL);
    o.p_since = SNAP_NOW - hd;
    p4_step(&o, 1, SNAP_NOW, &SNAP_B, &SNAP_A, &SNAP_O);
    CK(o.nviol[PV_4] == 0 && o.promotes == 1);
    /* 1 µs short of hold_down */
    orc_init(&o, CORE_POLICY_FULL);
    o.p_since = SNAP_NOW - hd + 1;
    p4_step(&o, 1, SNAP_NOW, &SNAP_B, &SNAP_A, &SNAP_O);
    CK(o.nviol[PV_4] == 1);
    /* never all-PASS */
    orc_init(&o, CORE_POLICY_FULL);
    p4_step(&o, 1, SNAP_NOW, &SNAP_B, &SNAP_A, &SNAP_O);
    CK(o.nviol[PV_4] == 1);
}

static void P4_neg_promote_with_member_not_pass_detected(void)
{
    orc_t o;
    core_state_t b;
    CK(take_promote_snapshot());
    if (!snap_taken)
        return;
    b = SNAP_B;
    b.sig[CORE_SIG_PRIORITY].value = CORE_FAIL; /* a fresh FAIL member at the decision */
    orc_init(&o, CORE_POLICY_FULL);
    o.p_since = 0; /* all-PASS since t = 0: well over hold_down (times are >= 0; -1 is "none") */
    p4_step(&o, 1, SNAP_NOW, &b, &SNAP_A, &SNAP_O);
    CK(o.nviol[PV_4] == 1);
    /* under readiness_only candidate_priority is not in P_R: the same decision is accepted (D9) */
    orc_init(&o, CORE_POLICY_READINESS_ONLY);
    o.p_since = 0; /* all-PASS since t = 0: well over hold_down (times are >= 0; -1 is "none") */
    p4_step(&o, 1, SNAP_NOW, &b, &SNAP_A, &SNAP_O);
    CK(o.nviol[PV_4] == 0);
}

static void P5_neg_unknown_beyond_timeout_without_rollback_detected(void)
{
    orc_t o;
    core_state_t b;
    core_event_t tick;
    int64_t thr;
    CK(take_promote_snapshot());
    if (!snap_taken)
        return;
    b = SNAP_B; /* VALIDATE */
    memset(&tick, 0, sizeof tick);
    tick.type = CORE_EV_TICK;
    thr = (int64_t)b.man.evidence_timeout_s * 1000000;
    b.sig[CORE_SIG_ALIVE].has_fresh = 0;
    b.sig[CORE_SIG_ALIVE].t_sub_us = SNAP_NOW - thr; /* el = evidence_timeout_s exactly (inclusive) */
    orc_init(&o, CORE_POLICY_FULL);
    p5_step(&o, 1, SNAP_NOW, &tick, &b, &b); /* the core stayed in VALIDATE */
    CK(o.nviol[PV_5] == 1);
    /* positive control: 1 µs before the threshold nothing is required */
    b.sig[CORE_SIG_ALIVE].t_sub_us = SNAP_NOW - thr + 1;
    orc_init(&o, CORE_POLICY_FULL);
    p5_step(&o, 1, SNAP_NOW, &tick, &b, &b);
    CK(o.nviol[PV_5] == 0);
}

static void P6_neg_stall_and_wrong_shortfall_detected(void)
{
    orc_t o;
    sim_result_t x;
    core_state_t a;
    core_output_t out;
    memset(&x, 0, sizeof x);
    orc_init(&o, CORE_POLICY_FULL);
    x.err = SIM_E_LIMIT;
    x.state = CORE_VALIDATE;
    CK(!p6_ok(&x, &o)); /* a stall */
    x.err = SIM_OK;
    CK(!p6_ok(&x, &o)); /* ended but not terminal */
    /* ATTENTION with no shortfall named */
    memset(&a, 0, sizeof a);
    memset(&out, 0, sizeof out);
    a.state = CORE_ATTENTION;
    a.rb_route = CORE_RT_FAILED;
    a.rb_route_cause = CORE_CAUSE_ERROR;
    a.rb_stop = CORE_SP_DONE;
    a.rb_contain = CORE_CT_DONE;
    out.n_act = 1;
    out.act[0].cls = CORE_ACT_J;
    out.act[0].j.type = CORE_J_DECISION;
    out.act[0].j.name = CORE_D_TERMINAL;
    out.act[0].j.outcome = CORE_ATTENTION;
    out.act[0].j.route_short = CORE_CAUSE_NONE;
    p6_step(&o, 1, &a, &out);
    CK(o.nviol[PV_6] == 1);
    /* positive control: the exact shortfall is accepted */
    orc_init(&o, CORE_POLICY_FULL);
    out.act[0].j.route_short = CORE_CAUSE_ERROR;
    p6_step(&o, 1, &a, &out);
    CK(o.nviol[PV_6] == 0 && o.term_ok);
}

static void P1_neg_invariant_fail_or_null_violation_detected(void)
{
    sim_result_t x;
    memset(&x, 0, sizeof x);
    CK(p1_ok(&x));
    x.inv_fail = 1;
    CK(!p1_ok(&x));
    x.inv_fail = 0;
    x.null_bad = 1;
    CK(!p1_ok(&x));
    x.null_bad = 0;
    x.err = SIM_E_CORE;
    CK(!p1_ok(&x));
}

static void P2_neg_one_changed_byte_detected(void)
{
    static orc_t o;
    static sim_result_t x, y;
    run_t r;
    if (!load_manifests()) {
        CK(!"manifests load");
        return;
    }
    campaign(3, CORE_POLICY_FULL, &r);
    do_run(&r, &o, TR, &x);
    do_run(&r, &o, TR2, &y);
    CK(x.digest == y.digest && strcmp(TR, TR2) == 0);
    TR2[200] = TR2[200] == 'X' ? 'Y' : 'X';
    CK(strcmp(TR, TR2) != 0);
    /* a different seed gives a different trace */
    campaign(4, CORE_POLICY_FULL, &r);
    do_run(&r, &o, TR2, &y);
    CK(x.digest != y.digest);
}

static void P7_neg_changed_prefix_detected(void)
{
    static orc_t o;
    static sim_result_t u, c;
    run_t r;
    const char *rc;
    char *a0, *c0;
    if (!load_manifests()) {
        CK(!"manifests load");
        return;
    }
    if (!sim_scenario("1", &r.su))
        return;
    r.seed = 1;
    r.policy = CORE_POLICY_FULL;
    do_run(&r, &o, TR, &u);
    r.su.crash.point = SIM_CP_STEP;
    r.su.crash.step = 50;
    do_run(&r, &o, TR2, &c);
    rc = strstr(TR2, "\nRC crash=");
    a0 = strstr(TR, "\nEV 0 ");
    c0 = strstr(TR2, "\nEV 0 ");
    CK(rc != NULL && a0 != NULL && c0 != NULL && memcmp(a0, c0, (size_t)(rc - c0) + 1u) == 0);
    if (rc && c0) {
        c0[40] ^= 1; /* one changed byte inside the compared prefix */
        CK(memcmp(a0, c0, (size_t)(rc - c0) + 1u) != 0);
    }
    /* a crash before step 50 of a committing scenario does not commit: the recovered world is fail-closed */
    CK(c.crashed && !is_terminal(c.state) && c.end_backend == SIM_BE_PREV && !c.end_running &&
       u.state == CORE_COMMITTED);
}

static void P9_neg_crashing_candidate_never_commits(void)
{
    static sim_result_t x;
    uint64_t seed, committed = 0;
    if (!load_manifests()) {
        CK(!"manifests load");
        return;
    }
    for (seed = 1; seed <= 20; seed++) {
        (void)p9_run("2", CORE_POLICY_FULL, seed, &x);
        committed += x.state == CORE_COMMITTED;
        (void)p9_run("2", CORE_POLICY_READINESS_ONLY, seed, &x);
        committed += x.state == CORE_COMMITTED;
    }
    CK(committed == 0);
}

static const th_case_t cases[] = {
    {"P0_every_adversarial_class_exercised", P0_every_adversarial_class_exercised},
    {"P1_invariants_hold_for_all_seeds", P1_invariants_hold_for_all_seeds},
    {"P1_neg_invariant_fail_or_null_violation_detected", P1_neg_invariant_fail_or_null_violation_detected},
    {"P2_deterministic_per_seed", P2_deterministic_per_seed},
    {"P2_neg_one_changed_byte_detected", P2_neg_one_changed_byte_detected},
    {"P3_no_effect_or_report_before_durable", P3_no_effect_or_report_before_durable},
    {"P3_neg_effect_before_intent_durable_detected", P3_neg_effect_before_intent_durable_detected},
    {"P3_neg_report_before_terminal_durable_detected", P3_neg_report_before_terminal_durable_detected},
    {"P4_promote_and_commit_only_after_hold", P4_promote_and_commit_only_after_hold},
    {"P4_neg_promote_with_short_hold_detected", P4_neg_promote_with_short_hold_detected},
    {"P4_neg_promote_with_member_not_pass_detected", P4_neg_promote_with_member_not_pass_detected},
    {"P5_fail_closed_unknown_beyond_timeout", P5_fail_closed_unknown_beyond_timeout},
    {"P5_neg_unknown_beyond_timeout_without_rollback_detected", P5_neg_unknown_beyond_timeout_without_rollback_detected},
    {"P6_terminal_or_attention_never_silent", P6_terminal_or_attention_never_silent},
    {"P6_neg_stall_and_wrong_shortfall_detected", P6_neg_stall_and_wrong_shortfall_detected},
    {"P7_crash_recovery_equivalence", P7_crash_recovery_equivalence},
    {"P7_neg_changed_prefix_detected", P7_neg_changed_prefix_detected},
    {"P9_healthy_candidate_commits", P9_healthy_candidate_commits},
    {"P9_neg_crashing_candidate_never_commits", P9_neg_crashing_candidate_never_commits},
};

int main(int argc, char **argv)
{
    if (argc > 1) {
        char *dots = strstr(argv[1], "..");
        if (!dots) {
            fprintf(stderr, "usage: test_props [A..B]\n");
            return 2;
        }
        SEED_LO = strtoull(argv[1], NULL, 10);
        SEED_HI = strtoull(dots + 2, NULL, 10);
        if (SEED_LO == 0 || SEED_HI < SEED_LO) {
            fprintf(stderr, "test_props: bad seed range\n");
            return 2;
        }
    }
    printf("test_props: seeds %" PRIu64 "..%" PRIu64 " (E-H, simulated clock, not a QNX measurement)\n", SEED_LO,
           SEED_HI);
    return th_run("test_props", cases, sizeof cases / sizeof cases[0]);
}
