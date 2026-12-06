/* tests/ref/simexport.c: export simulator runs as ref-events sequences (PROMPT 23 C4 input source (1) and (2);
 * tests/ref/EVENTS.md). A host tool around the simulator library; it does not change the simulator.
 *   simexport scenarios <seed_a> <seed_b> <events_out> <expect_out>
 *       every named scenario (sim_scenario_id) x seeds a..b x both policies, plus scenario 8 at CP-5 ... CP-8, kill and
 *       power (seed a only)
 *   simexport campaign <seed_a> <seed_b> <adv 0|1> <events_out> <expect_out>
 *       the S-32 campaign generator per seed, both policies; with adv 1 every S-39 class (the property-test set-up:
 *       time limit 400 s, no step limit)
 *   simexport manifest <hexfile>...
 *       parse each corpus file with the real parser (sim_load_manifest) and print, per accepted manifest, its START event
 *       line (SPEC §14.1, via core_trace_step without output); a refused file prints "# <file> refused <error>"
 *   simexport journal <hexfile>...
 *       C-13: for each journal corpus file (hex text, '#' comments), the recovery sequences of every record-boundary
 *       prefix of its trusted prefix (below), with the CFG and PROF lines of scenario 1 seed 1 (policy full)
 * scenarios and campaign take an optional last argument RECOVER_OUT (C-13): for every exported run, one ref-events
 * sequence per record-boundary prefix of the simulator's journal bytes (the empty prefix and one per entry record; the
 * header-only prefix equals the empty one and is not repeated): CFG (txid = the prefix's transaction), "SEQ
 * <run>/r<i>", "EV 1 1000000 RECOVER ..." built by the real reader j_recovery_input (J-28; has_recovery = the last
 * DECISION rollback has reason recovery), two TICKs at +10 s and +20 s (the rollback's timeouts and the forced stop),
 * END (SPEC §12.8, tests/ref/EVENTS.md).
 * The events file carries CFG and PROF lines taken from the simulator's own core configuration after the run, then
 * "SEQ <name>", the run's EV lines (step 0 excluded) and "END". The expect file carries, per sequence, the core lines
 * of the simulator trace (EV, ST, AC; header, W, F, I, M and RC lines dropped) between "SEQ <name>" and "END": the C
 * driver must reproduce them exactly (a check of the driver). */
#define _POSIX_C_SOURCE 200809L
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ballast_manifest.h"
#include "sim.h"

#define TRCAP ((size_t)32 << 20)
#define PROPS_LIMIT_US INT64_C(400000000)

static sim_t SIM;
static core_manifest_t MAN[SIM_MF_COUNT];
static char TR[TRCAP];

static int load_manifests(void)
{
    static uint8_t buf[8192];
    char path[1024];
    for (uint32_t i = 0; i < SIM_MF_COUNT; i++) {
        FILE *f;
        size_t len;
        snprintf(path, sizeof path, "sim/manifests/%s", sim_manifest_file[i]);
        f = fopen(path, "rb");
        if (!f)
            return 0;
        len = fread(buf, 1, sizeof buf, f);
        fclose(f);
        if (sim_load_manifest(buf, len, &MAN[i]) != MF_OK)
            return 0;
    }
    return 1;
}

static void put_cfg_tx(FILE *f, const sim_t *s, uint32_t txid);
static void put_cfg(FILE *f, const sim_t *s) { put_cfg_tx(f, s, s->st.txid); }
static void put_cfg_tx(FILE *f, const sim_t *s, uint32_t txid)
{
    const core_config_t *c = &s->cfg;
    fprintf(f,
            "CFG txid=%u init_now=0 policy=%s journal_timeout_ms=%u check_timeout_ms=%u import_timeout_ms=%u "
            "stage_timeout_ms=%u start_timeout_ms=%u route_switch_timeout_ms=%u remove_timeout_ms=%u "
            "contain_timeout_ms=%u route_restore_timeout_ms=%u stop_grace_ms=%u stop_forced_timeout_ms=%u "
            "ready_max_age_ms=%u ignored_note_cap=%u act_cap=%u mode_max_age_ms=%u\nPROFS\n",
            txid, c->policy_mode ? "readiness_only" : "full", c->journal_timeout_ms, c->check_timeout_ms,
            c->import_timeout_ms, c->stage_timeout_ms, c->start_timeout_ms, c->route_switch_timeout_ms,
            c->remove_timeout_ms, c->contain_timeout_ms, c->route_restore_timeout_ms, c->stop_grace_ms,
            c->stop_forced_timeout_ms, c->ready_max_age_ms, c->ignored_note_cap, c->act_cap, c->mode_max_age_ms);
    for (uint32_t i = 0; i < s->nfn; i++) {
        const core_profile_t *p = &s->prof[i];
        fprintf(f,
                "PROF cpu=%u period_us=%u deadline_us=%u warn_us=%u safety=%u window_ms=%u budget_samples=%u "
                "max_misses=%u has_warn_budget=%u max_warnings=%u max_age_ms=%u unknown_reaction_ms=%u "
                "allowed_cpu_mask=%u\n",
                p->cpu, p->period_us, p->deadline_us, p->warn_us, p->safety_relevant, p->window_ms, p->budget_samples,
                p->max_misses, p->has_warn_budget, p->max_warnings, p->max_age_ms, p->unknown_reaction_ms,
                p->allowed_cpu_mask);
    }
}

/* C-13: the recovery sequences of every record-boundary prefix of buf[0..len) (see the header comment) */
static FILE *REC;
static uint64_t REC_N;
/* C-17: a rollback-kind DONE of J-28 as the RECOVER line writes it (`-` or result:cause, SPEC §14.1) */
static void rb_fmt(char *b, const core_rb_done_t *d)
{
    static const char *const RS[] = {"ok", "failed", "timeout", "unavailable"};
    static const char *const CS[] = {"-", "error", "mismatch", "candidate_crash", "timeout"};
    if (!d->present)
        snprintf(b, 32, "-");
    else
        snprintf(b, 32, "%s:%s", d->result < 4u ? RS[d->result] : "?", d->cause < 5u ? CS[d->cause] : "?");
}
static void rec_one(FILE *f, const sim_t *cfgsrc, const char *name, uint32_t i, const uint8_t *buf, size_t len)
{
    j_recovery_t a;
    char il[128];
    size_t o = 0;
    memset(&a, 0, sizeof a);
    (void)j_recovery_input(buf, len, SIM.boot, &a);
    il[0] = '\0';
    for (uint32_t k = 0; k <= CORE_K_REMOVE_PREVIOUS; k++)
        if ((a.intent_mask >> k) & 1u) {
            static const char *const KN[] = {"import", "stage", "start", "route_switch", "remove_previous"};
            o += (size_t)snprintf(il + o, sizeof il - o, "%s%s", o ? "," : "", KN[k]);
        }
    put_cfg_tx(f, cfgsrc, a.has_tx ? a.txid : cfgsrc->st.txid);
    fprintf(f, "SEQ %s/r%u\n", name, i);
    if (a.has_tx) {
        char d3[3][32];
        rb_fmt(d3[0], &a.rb_route_restore);
        rb_fmt(d3[1], &a.rb_stop_graceful);
        rb_fmt(d3[2], &a.rb_stop_forced);
        fprintf(f, "EV 1 1000000 RECOVER tx=%u last=%u aid=%u intents=%s terminal=%u recovery=%u route_restore=%s "
                   "stop_graceful=%s stop_forced=%s\n",
                a.txid, a.last_rec, a.max_aid, o ? il : "-", a.has_terminal,
                (a.has_rollback && a.rollback_reason == CORE_R_RECOVERY) ? 1u : 0u, d3[0], d3[1], d3[2]);
    } else
        fprintf(f, "EV 1 1000000 RECOVER tx=- last=0 aid=0 intents=- terminal=0 recovery=0 route_restore=- "
                   "stop_graceful=- stop_forced=-\n");
    fprintf(f, "EV 2 11000000 TICK\nEV 3 21000000 TICK\nEND\n");
    REC_N++;
}
static void rec_prefixes(FILE *f, const sim_t *cfgsrc, const char *name, const uint8_t *src, size_t len)
{
    static uint8_t buf[SIM_J_MAX];
    j_reader_t r;
    j_record_t x;
    uint32_t i = 0;
    if (len > sizeof buf)
        len = sizeof buf;
    memcpy(buf, src, len);
    rec_one(f, cfgsrc, name, i++, buf, 0);
    j_reader_init(&r, buf, len);
    while (j_reader_next(&r, &x))
        if (x.kind != J_KIND_HEADER)
            rec_one(f, cfgsrc, name, i++, buf, r.off);
}

/* one run -> one sequence in both files; returns the number of INIT lines seen (1 expected) */
static int export_run(FILE *ev, FILE *ex, const char *name, const sim_setup_t *su, uint64_t seed, uint32_t policy)
{
    int inits = 0;
    char *p, *nl;
    sim_result_t r;
    sim_run(&SIM, name, su, MAN, seed, policy, TR, TRCAP, &r);
    if (REC)
        rec_prefixes(REC, &SIM, name, SIM.jbuf, SIM.jlen);
    put_cfg(ev, &SIM);
    fprintf(ev, "SEQ %s\n", name);
    fprintf(ex, "SEQ %s\n", name);
    for (p = TR; *p; p = nl + 1) {
        nl = strchr(p, '\n');
        if (!nl)
            break;
        *nl = '\0';
        if (!strncmp(p, "EV 0 ", 5)) {
            inits++;
            fprintf(ex, "%s\n", p);
        } else if (!strncmp(p, "EV ", 3)) {
            fprintf(ev, "%s\n", p);
            fprintf(ex, "%s\n", p);
        } else if (!strncmp(p, "ST ", 3) || !strncmp(p, "AC ", 3))
            fprintf(ex, "%s\n", p);
        *nl = '\n';
    }
    fprintf(ev, "END\n");
    fprintf(ex, "END\n");
    if (inits != 1)
        fprintf(stderr, "simexport: %s: %d INIT lines\n", name, inits);
    return inits;
}

static int open2(const char *a, const char *b, FILE **fa, FILE **fb)
{
    *fa = fopen(a, "w");
    *fb = fopen(b, "w");
    return *fa && *fb;
}

int main(int argc, char **argv)
{
    char name[128];
    FILE *ev, *ex;
    uint64_t a, b, n = 0;
    int bad = 0;
    if (argc >= 3 && !strcmp(argv[1], "manifest")) {
        static uint8_t buf[8192];
        static char line[16384];
        for (int i = 2; i < argc; i++) {
            FILE *f = fopen(argv[i], "r");
            size_t len = 0;
            int c, hi = -1, rc;
            core_manifest_t m;
            core_event_t e;
            core_trace_t t;
            if (!f)
                return 2;
            while ((c = fgetc(f)) != EOF) { /* '#' lines are comments; the rest is hex text */
                if (c == '#') {
                    while ((c = fgetc(f)) != EOF && c != '\n')
                        ;
                    continue;
                }
                int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
                if (v < 0)
                    continue;
                if (hi < 0)
                    hi = v;
                else if (len < sizeof buf) {
                    buf[len++] = (uint8_t)(hi * 16 + v);
                    hi = -1;
                }
            }
            fclose(f);
            rc = sim_load_manifest(buf, len, &m);
            if (rc != MF_OK) {
                printf("# %s refused %s\n", argv[i], mf_err_name(rc));
                continue;
            }
            memset(&e, 0, sizeof e);
            e.type = CORE_EV_START;
            e.manifest = m;
            core_trace_begin(&t, line, sizeof line);
            core_trace_step(&t, 1, 1000, &e, NULL);
            printf("%s", line);
        }
        return 0;
    }
    if (!load_manifests()) {
        fprintf(stderr, "simexport: cannot load sim/manifests\n");
        return 2;
    }
    if (argc >= 3 && !strcmp(argv[1], "journal")) { /* C-13: the journal corpus */
        static uint8_t buf[SIM_J_MAX];
        sim_setup_t su;
        sim_result_t r0;
        sim_scenario("1", &su);
        sim_run(&SIM, "cfg", &su, MAN, 1, 0, TR, TRCAP, &r0); /* only for its CFG / PROF values and boot id */
        for (int i = 2; i < argc; i++) {
            FILE *f = fopen(argv[i], "r");
            size_t len = 0;
            int c, hi = -1;
            const char *base = strrchr(argv[i], '/');
            if (!f)
                return 2;
            while ((c = fgetc(f)) != EOF) {
                if (c == '#') {
                    while ((c = fgetc(f)) != EOF && c != '\n')
                        ;
                    continue;
                }
                int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
                if (v < 0)
                    continue;
                if (hi < 0)
                    hi = v;
                else if (len < sizeof buf) {
                    buf[len++] = (uint8_t)(hi * 16 + v);
                    hi = -1;
                }
            }
            fclose(f);
            rec_prefixes(stdout, &SIM, base ? base + 1 : argv[i], buf, len);
        }
        fprintf(stderr, "simexport: %" PRIu64 " journal-prefix recovery sequences\n", REC_N);
        return 0;
    }
    if ((argc == 7 && !strcmp(argv[1], "scenarios")) || (argc == 8 && !strcmp(argv[1], "campaign"))) {
        REC = fopen(argv[argc - 1], "w");
        if (!REC)
            return 2;
        argc--;
    }
    if (argc == 6 && !strcmp(argv[1], "scenarios")) {
        static const char *const CP[] = {"CP-5", "CP-6", "CP-7", "CP-8"};
        a = strtoull(argv[2], NULL, 10);
        b = strtoull(argv[3], NULL, 10);
        if (!open2(argv[4], argv[5], &ev, &ex))
            return 2;
        for (uint32_t i = 0; sim_scenario_id(i); i++)
            for (uint64_t s = a; s <= b; s++)
                for (uint32_t pol = 0; pol < 2; pol++) {
                    sim_setup_t su;
                    sim_scenario(sim_scenario_id(i), &su);
                    snprintf(name, sizeof name, "sc%s-s%" PRIu64 "-%s", sim_scenario_id(i), s, pol ? "ro" : "full");
                    bad += export_run(ev, ex, name, &su, s, pol) != 1;
                    n++;
                }
        for (uint32_t c = 0; c < 4; c++)
            for (uint32_t k = 0; k < 2; k++) {
                sim_setup_t su;
                sim_scenario("8", &su);
                sim_crash_parse(CP[c], k ? "power" : "kill", &su.crash);
                snprintf(name, sizeof name, "sc8-%s-%s-s%" PRIu64 "-full", CP[c], k ? "power" : "kill", a);
                bad += export_run(ev, ex, name, &su, a, 0) != 1;
                n++;
            }
    } else if (argc == 7 && !strcmp(argv[1], "campaign")) {
        int adv = atoi(argv[4]);
        a = strtoull(argv[2], NULL, 10);
        b = strtoull(argv[3], NULL, 10);
        if (!open2(argv[5], argv[6], &ev, &ex))
            return 2;
        for (uint64_t s = a; s <= b; s++)
            for (uint32_t pol = 0; pol < 2; pol++) {
                sim_setup_t su;
                sim_campaign_setup(s, 0, &su);
                su.max_steps = 0;
                su.expect_limit = 0;
                su.limit_us = PROPS_LIMIT_US;
                su.adv = adv ? SIM_ADV_ALL : 0u;
                snprintf(name, sizeof name, "campaign%s-s%" PRIu64 "-%s", adv ? "-adv" : "", s, pol ? "ro" : "full");
                bad += export_run(ev, ex, name, &su, s, pol) != 1;
                n++;
            }
    } else {
        fprintf(stderr, "usage: simexport scenarios A B EVENTS EXPECT [RECOVER_OUT] | campaign A B ADV EVENTS EXPECT [RECOVER_OUT] | "
                        "manifest HEX... | journal HEX...\n");
        return 2;
    }
    fclose(ev);
    fclose(ex);
    if (REC) {
        fclose(REC);
        fprintf(stderr, "simexport: %" PRIu64 " journal-prefix recovery sequences\n", REC_N);
    }
    fprintf(stderr, "simexport: %" PRIu64 " runs exported, %d with an unexpected INIT count\n", n, bad);
    return bad ? 1 : 0;
}
