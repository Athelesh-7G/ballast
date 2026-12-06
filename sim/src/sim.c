/* sim/src/sim.c: the seeded deterministic simulator (docs/SIM_SPEC.md S-1 … S-40): the driver around the pure core.
 * Pure C11 (checked by scripts/check-core-purity.sh --module sim): no clock, I/O, allocation, string.h, static
 * mutable state or floating point; the caller owns sim_t and the trace buffer. Every time is the simulated clock. */
#include "sim.h"

/* ================================================================ small pure helpers */
static int str_eq(const char *a, const char *b)
{
    if (!a || !b)
        return 0;
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}
static void zero(void *p, size_t n)
{
    unsigned char *c = (unsigned char *)p;
    while (n--)
        *c++ = 0;
}
static void copy(void *d, const void *s, size_t n)
{
    unsigned char *a = (unsigned char *)d;
    const unsigned char *b = (const unsigned char *)s;
    while (n--)
        *a++ = *b++;
}

/* one trace line under construction (S-23, S-25: decimal integers, no paths) */
typedef struct {
    char b[640];
    size_t n;
} ln_t;
static void ls(ln_t *l, const char *s)
{
    while (s && *s && l->n < sizeof l->b - 2u)
        l->b[l->n++] = *s++;
}
static void lu(ln_t *l, uint64_t v)
{
    char t[24];
    int k = 0;
    do {
        t[k++] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    } while (v);
    while (k && l->n < sizeof l->b - 2u)
        l->b[l->n++] = t[--k];
}
static void li(ln_t *l, int64_t v)
{
    if (v < 0) {
        ls(l, "-");
        lu(l, (uint64_t)(-(v + 1)) + 1u);
    } else
        lu(l, (uint64_t)v);
}
static void lkv(ln_t *l, const char *k, uint64_t v)
{
    ls(l, " ");
    ls(l, k);
    ls(l, "=");
    lu(l, v);
}
static void lx16(ln_t *l, uint64_t v)
{
    static const char hx[] = "0123456789abcdef";
    int i;
    for (i = 15; i >= 0; i--)
        if (l->n < sizeof l->b - 2u)
            l->b[l->n++] = hx[(v >> (4 * i)) & 15u];
}

/* ================================================================ names */
static const char *const KIND_NAME[CORE_K_COUNT] = {"import", "stage", "start", "route_switch", "remove_previous",
                                                    "contain", "route_restore", "stop_graceful", "stop_forced"};
static const char *const SIG_NAME[CORE_NSIG_CAND] = {"candidate_ready", "candidate_alive", "candidate_priority",
                                                     "route_confirmed"};
static const char *const BE_NAME[4] = {"NONE", "PREV", "CAND", "CLOSED"};
static const char *const MODE_NAME[3] = {"NONE", "PARKED", "DRIVE"};
static const char *const IR_NAME[] = {
    "OK", "NO_WORLD", "NO_STEP", "SPECIFIED_LATER", "EXTERNAL", "BAD_ID", "TWO_AUTHORITATIVE", "NONE_AUTHORITATIVE",
    "DRAIN_EXCEEDED", "PROMOTE_NOT_ALL_PASS", "PROMOTE_HOLD_SHORT", "UNKNOWN_TO_PASS_WITHOUT_SAMPLE",
    "REMOVE_BEFORE_COMMIT_DURABLE", "SWITCH_OK_WITHOUT_CONFIRMATION", "PROMOTION_REPORTED_UNDURABLE",
    "REPORT_UNDURABLE", "FAILED_TRANSITION_ADVANCED", "ROLLED_BACK_WORLD_MISMATCH", "ATTENTION_SHORTFALL_MISMATCH",
    "EFFECT_WITHOUT_CHECK", "POLICY_READINESS_ONLY", "UNCONFIRMED_ITEM", "NO_RECOVERY", "RECOVERY_MISMATCH",
    "RECOVERY_NOT_IDEMPOTENT"};
#define IR_N (sizeof IR_NAME / sizeof IR_NAME[0])
static const char *const ERR_NAME[SIM_E_COUNT] = {"SIM_OK",      "SIM_E_ARG",  "SIM_E_CONFIG",
                                                  "SIM_E_QUEUE", "SIM_E_JOURNAL", "SIM_E_JCHECK",
                                                  "SIM_E_CORE",  "SIM_E_TRACE", "SIM_E_LIMIT"};
static const char *const MODEL_NAME[SIM_M_COUNT] = {"good", "crash", "noready", "rc2", "rc3", "postfail", "hot"};
static const char *const PS_FN_NAME[SIM_PS_COUNT][2] = {{"lka_steer", 0}, {"mirror_ctl", 0}, {"lka_steer", "mirror_ctl"}};

const char *sim_err_name(int err) { return err >= 0 && err < SIM_E_COUNT ? ERR_NAME[err] : "?"; }
const char *sim_model_name(uint32_t model) { return model < SIM_M_COUNT ? MODEL_NAME[model] : "?"; }

/* ================================================================ manifests and ids (S-29, M-22) */
const char *const sim_manifest_file[SIM_MF_COUNT] = {
    "telematics-1.5.0.json",           "telematics-1.5.0-rc2.comfort.json", "telematics-1.5.0-rc2.steering.json",
    "telematics-1.5.0-rc3.comfort.json", "telematics-1.5.0-rc3.steering.json", "telematics-1.5.0-rc4.json",
    "telematics-1.5.0-rc5.json",       "telematics-1.5.0-tampered.json",    "telematics-2.0.0.parked.json"};
/* [ASSUMPTION] numeric ids: versions as in SPEC §14.2 (1.4.0 -> 140, 1.5.0 -> 150), release candidates 150n + n,
 * update ids 41 … 49 in template order */
const mf_id_t sim_ids[] = {
    {"1.4.0", 140},      {"1.5.0", 150},      {"1.5.0-rc2", 1502}, {"1.5.0-rc3", 1503},
    {"1.5.0-rc4", 1504}, {"1.5.0-rc5", 1505}, {"2.0.0", 200},
    {"upd-a10-ta-1.5.0", 41},           {"upd-a10-ta-1.5.0-rc2-comfort", 42}, {"upd-a10-ta-1.5.0-rc2-steering", 43},
    {"upd-a10-ta-1.5.0-rc3-comfort", 44}, {"upd-a10-ta-1.5.0-rc3-steering", 45}, {"upd-a11-ta-1.5.0-rc4", 46},
    {"upd-a11-ta-1.5.0-rc5", 47},       {"upd-a11-ta-1.5.0-tampered", 48},  {"upd-a11-ta-2.0.0", 49}};
const size_t sim_n_ids = sizeof sim_ids / sizeof sim_ids[0];

int sim_load_manifest(const uint8_t *buf, size_t len, core_manifest_t *out)
{
    mf_manifest_t m;
    int rc;
    if (!out)
        return MF_E_ARG;
    zero(out, sizeof *out);
    if (!buf)
        return MF_E_ARG;
    rc = mf_parse(buf, len, SIM_ALLOWED_CPU_MASK, &m, NULL);
    if (rc != MF_OK)
        return rc;
    return mf_to_core(&m, sim_ids, sim_n_ids, out);
}

/* ================================================================ configuration (S-29: SPEC §14.2) */
static core_config_t cfg_example(uint32_t policy)
{
    core_config_t c;
    zero(&c, sizeof c);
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
    c.mode_max_age_ms = 3000;
    c.policy_mode = policy;
    return c;
}
static core_profile_t prof_lka(void)
{
    core_profile_t p;
    zero(&p, sizeof p);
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
    p.allowed_cpu_mask = SIM_ALLOWED_CPU_MASK;
    return p;
}
static core_profile_t prof_mirror(void)
{
    core_profile_t p;
    zero(&p, sizeof p);
    p.cpu = 3;
    p.period_us = 50000;
    p.deadline_us = 40000;
    p.warn_us = 30000;
    p.window_ms = 1000;
    p.budget_samples = 20;
    p.max_misses = 2;
    p.max_age_ms = 150;
    p.unknown_reaction_ms = 500;
    p.allowed_cpu_mask = SIM_ALLOWED_CPU_MASK;
    return p;
}

/* ================================================================ candidate models (S-26) */
typedef struct {
    int64_t ready_after_us; /* < 0: never ready */
    uint32_t late, warn, priority, crash_at_start;
    int64_t fail_after_switch_us; /* > 0: stops running this long after the route switch */
} model_t;
static const model_t MODELS[SIM_M_COUNT] = {
    {100000, 0, 0, 60, 0, 0},  /* good */
    {100000, 0, 0, 60, 1, 0},  /* crash */
    {-1, 0, 0, 60, 0, 0},      /* noready */
    {100000, 1, 1, 60, 0, 0},  /* rc2 */
    {100000, 0, 1, 60, 0, 0},  /* rc3 */
    {100000, 0, 0, 60, 0, 300000}, /* postfail */
    {100000, 0, 0, 70, 0, 0},  /* hot */
};

/* runtime latencies µs (S-8), by effect kind */
static const int64_t LAT[CORE_K_COUNT][2] = {
    {50000, 200000}, {20000, 100000}, {20000, 100000}, {1000, 5000}, {20000, 100000},
    {1000, 3000},    {1000, 5000},    {10000, 150000}, {1000, 10000}};

/* ================================================================ scenarios (SIM_SPEC §8, §9) */
#define AT(k, a, anc, t) {k, a, anc, t}
#define NOF {0, 0, 0, 0}
typedef struct {
    const char *id;
    uint32_t pset, mf, model, bad, mode0, nfault;
    sim_fault_t f[2];
    uint32_t cp, power, window;
    int64_t limit_us;
} scen_t;
enum { BAD_NONE = 0, BAD_TARGET, BAD_VERSION, BAD_DIGEST };
#define PK CORE_MODE_PARKED
#define DR CORE_MODE_DRIVE
#define VAL CORE_VALIDATE
#define WAT CORE_WATCH
#define ABS SIM_AT_ABS
static const scen_t SCEN[] = {
    {"1", SIM_PS_BOTH, SIM_MF_150, SIM_M_GOOD, 0, DR, 0, {NOF, NOF}, 0, 0, 0, 0},
    {"2", SIM_PS_BOTH, SIM_MF_RC4, SIM_M_CRASH, 0, DR, 0, {NOF, NOF}, 0, 0, 0, 0},
    {"3", SIM_PS_BOTH, SIM_MF_RC5, SIM_M_NOREADY, 0, DR, 0, {NOF, NOF}, 0, 0, 0, 0},
    {"4", SIM_PS_LKA, SIM_MF_RC2_STEERING, SIM_M_RC2, 0, DR, 0, {NOF, NOF}, 0, 0, 0, 0},
    {"5", SIM_PS_BOTH, SIM_MF_RC2_STEERING, SIM_M_RC2, 0, DR, 0, {NOF, NOF}, 0, 0, 0, 0},
    {"6", SIM_PS_BOTH, SIM_MF_RC2_STEERING, SIM_M_RC2, 0, DR, 0, {NOF, NOF}, 0, 0, 0, 0},
    {"7", SIM_PS_MIRROR, SIM_MF_150, SIM_M_GOOD, 0, DR, 1, {AT(SIM_F_NEVER, CORE_SIG_ROUTE, ABS, 0), NOF}, 0, 0, 0, 0},
    {"8", SIM_PS_MIRROR, SIM_MF_150, SIM_M_GOOD, 0, DR, 0, {NOF, NOF}, 0, 0, 0, 0},
    {"9", SIM_PS_MIRROR, SIM_MF_150, SIM_M_POSTFAIL, 0, DR, 0, {NOF, NOF}, 0, 0, 0, 0},
    {"10", SIM_PS_LKA, SIM_MF_RC2_STEERING, SIM_M_RC2, 0, DR, 0, {NOF, NOF}, 0, 0, 0, 0},
    {"11", SIM_PS_MIRROR, SIM_MF_TAMPERED, SIM_M_GOOD, BAD_DIGEST, DR, 0, {NOF, NOF}, 0, 0, 0, 0},
    {"11-target", SIM_PS_MIRROR, SIM_MF_150, SIM_M_GOOD, BAD_TARGET, DR, 0, {NOF, NOF}, 0, 0, 0, 0},
    {"11-version", SIM_PS_MIRROR, SIM_MF_150, SIM_M_GOOD, BAD_VERSION, DR, 0, {NOF, NOF}, 0, 0, 0, 0},
    {"12-cpu3", SIM_PS_BOTH, SIM_MF_RC2_COMFORT, SIM_M_RC2, 0, DR, 0, {NOF, NOF}, 0, 0, 0, 0},
    {"12-cpu1", SIM_PS_BOTH, SIM_MF_RC2_STEERING, SIM_M_RC2, 0, DR, 0, {NOF, NOF}, 0, 0, 0, 0},
    {"13", SIM_PS_MIRROR, SIM_MF_200_PARKED, SIM_M_GOOD, 0, PK, 1, {AT(SIM_F_MODE, DR, VAL, 100000), NOF}, 0, 0, 0,
     INT64_C(130000000)},
    {"F-01", SIM_PS_MIRROR, SIM_MF_150, SIM_M_GOOD, 0, DR, 1, {AT(SIM_F_IMPORT_FAIL, 0, ABS, 0), NOF}, 0, 0, 0, 0},
    {"F-02", SIM_PS_MIRROR, SIM_MF_150, SIM_M_GOOD, 0, DR, 1, {AT(SIM_F_STAGE_FAIL, 0, ABS, 0), NOF}, 0, 0, 0, 0},
    {"F-03", SIM_PS_MIRROR, SIM_MF_RC4, SIM_M_CRASH, 0, DR, 0, {NOF, NOF}, 0, 0, 0, 0},
    {"F-04", SIM_PS_MIRROR, SIM_MF_RC5, SIM_M_NOREADY, 0, DR, 0, {NOF, NOF}, 0, 0, 0, 0},
    {"F-05a", SIM_PS_LKA, SIM_MF_RC2_STEERING, SIM_M_GOOD, 0, DR, 1, {AT(SIM_F_HB_STOP, 0, VAL, 100000), NOF}, 0, 0, 1, 0},
    {"F-05a-watch", SIM_PS_LKA, SIM_MF_RC2_STEERING, SIM_M_GOOD, 0, DR, 1, {AT(SIM_F_HB_STOP, 0, WAT, 200000), NOF}, 0, 0, 1, 0},
    {"F-05b", SIM_PS_MIRROR, SIM_MF_150, SIM_M_GOOD, 0, DR, 1, {AT(SIM_F_HB_STOP, 0, VAL, 100000), NOF}, 0, 0, 1, 0},
    {"F-05b-watch", SIM_PS_MIRROR, SIM_MF_150, SIM_M_GOOD, 0, DR, 1, {AT(SIM_F_HB_STOP, 0, WAT, 200000), NOF}, 0, 0, 1, 0},
    {"F-06", SIM_PS_LKA, SIM_MF_RC2_STEERING, SIM_M_GOOD, 0, DR, 1, {AT(SIM_F_HB_FREEZE, 0, VAL, 100000), NOF}, 0, 0, 1, 0},
    {"F-06-mirror", SIM_PS_MIRROR, SIM_MF_150, SIM_M_GOOD, 0, DR, 1, {AT(SIM_F_HB_FREEZE, 0, VAL, 100000), NOF}, 0, 0, 1, 0},
    {"F-06b", SIM_PS_MIRROR, SIM_MF_150, SIM_M_GOOD, 0, DR, 1, {AT(SIM_F_ALIVE_STOP, 0, CORE_PROMOTE, 0), NOF}, 0, 0, 0, 0},
    {"F-06c", SIM_PS_BOTH, SIM_MF_RC2_STEERING, SIM_M_GOOD, 0, DR, 1, {AT(SIM_F_HB_STOP, 1, VAL, 100000), NOF}, 0, 0, 0, 0},
    {"F-06c-watch", SIM_PS_BOTH, SIM_MF_RC2_STEERING, SIM_M_GOOD, 0, DR, 1, {AT(SIM_F_HB_STOP, 1, WAT, 100000), NOF}, 0, 0, 0, 0},
    {"F-07", SIM_PS_LKA, SIM_MF_RC3_STEERING, SIM_M_RC3, 0, DR, 0, {NOF, NOF}, 0, 0, 0, 0},
    {"F-08", SIM_PS_LKA, SIM_MF_RC2_STEERING, SIM_M_RC2, 0, DR, 0, {NOF, NOF}, 0, 0, 0, 0},
    {"F-09", SIM_PS_MIRROR, SIM_MF_150, SIM_M_GOOD, 0, DR, 1, {AT(SIM_F_SWITCH_FAIL, 0, ABS, 0), NOF}, 0, 0, 0, 0},
    {"F-10", SIM_PS_MIRROR, SIM_MF_150, SIM_M_GOOD, 0, DR, 0, {NOF, NOF}, SIM_CP_6, 0, 0, 0},
    {"F-11", SIM_PS_MIRROR, SIM_MF_150, SIM_M_POSTFAIL, 0, DR, 0, {NOF, NOF}, 0, 0, 0, 0},
    {"F-12", SIM_PS_MIRROR, SIM_MF_150, SIM_M_GOOD, 0, DR, 0, {NOF, NOF}, SIM_CP_8, 0, 0, 0},
    {"F-13", SIM_PS_LKA, SIM_MF_RC2_STEERING, SIM_M_RC2, 0, DR, 1, {AT(SIM_F_IGNORE_STOP, 0, ABS, 0), NOF}, 0, 0, 0, 0},
    {"F-14", SIM_PS_MIRROR, SIM_MF_150, SIM_M_POSTFAIL, 0, DR, 1, {AT(SIM_F_RESTORE_FAIL, 0, ABS, 0), NOF}, 0, 0, 0, 0},
    {"F-17", SIM_PS_MIRROR, SIM_MF_150, SIM_M_GOOD, 0, DR, 0, {NOF, NOF}, SIM_CP_5, 1, 0, 0},
    {"F-18", SIM_PS_MIRROR, SIM_MF_150, SIM_M_GOOD, 0, DR, 1, {AT(SIM_F_HANG, CORE_K_IMPORT, ABS, 0), NOF}, 0, 0, 0, 0},
    /* F-19 (plan §9.2: mode not allowed in START or VALIDATE -> HOLD, previous serving, ROLLBACK after
     * precondition_timeout_s; SPEC T-11/T-13, T-31/T-33) and the separate CHECK hold (SPEC T-05/T-06) */
    {"F-19-start", SIM_PS_MIRROR, SIM_MF_200_PARKED, SIM_M_GOOD, 0, PK, 1, {AT(SIM_F_MODE, DR, CORE_START, 0), NOF}, 0,
     0, 0, INT64_C(130000000)},
    {"F-19-validate", SIM_PS_MIRROR, SIM_MF_200_PARKED, SIM_M_GOOD, 0, PK, 1, {AT(SIM_F_MODE, DR, VAL, 300000), NOF},
     0, 0, 0, INT64_C(130000000)},
    {"F-19-check", SIM_PS_MIRROR, SIM_MF_200_PARKED, SIM_M_GOOD, 0, DR, 1, {AT(SIM_F_MODE, PK, ABS, 2000000), NOF}, 0, 0,
     0, 0},
    {"F-19b", SIM_PS_MIRROR, SIM_MF_200_PARKED, SIM_M_GOOD, 0, PK, 1, {AT(SIM_F_MODE_AT_SWITCH, 0, ABS, 0), NOF}, 0, 0, 0, 0},
    {"F-20", SIM_PS_MIRROR, SIM_MF_150, SIM_M_GOOD, 0, DR, 0, {NOF, NOF}, SIM_CP_8, 1, 0, 0},
    {"F-21-alive", SIM_PS_MIRROR, SIM_MF_150, SIM_M_GOOD, 0, DR, 1, {AT(SIM_F_NEVER, CORE_SIG_ALIVE, ABS, 0), NOF}, 0, 0, 1, 0},
    {"F-21-priority", SIM_PS_MIRROR, SIM_MF_150, SIM_M_GOOD, 0, DR, 1, {AT(SIM_F_NEVER, CORE_SIG_PRIORITY, ABS, 0), NOF}, 0, 0, 1, 0},
    {"F-21-lka", SIM_PS_LKA, SIM_MF_RC2_STEERING, SIM_M_GOOD, 0, DR, 1, {AT(SIM_F_NEVER, CORE_SIG_FN + 0u, ABS, 0), NOF}, 0, 0, 1, 0},
    {"jfail", SIM_PS_MIRROR, SIM_MF_150, SIM_M_GOOD, 0, DR, 1, {AT(SIM_F_JFAIL, 3, ABS, 0), NOF}, 0, 0, 0, 0},
    {"jstall", SIM_PS_MIRROR, SIM_MF_150, SIM_M_GOOD, 0, DR, 1, {AT(SIM_F_JSTALL, 3, ABS, 0), NOF}, 0, 0, 0, 0},
};
#define NSCEN (sizeof SCEN / sizeof SCEN[0])

const char *sim_scenario_id(uint32_t i) { return i < NSCEN ? SCEN[i].id : NULL; }

int sim_scenario(const char *id, sim_setup_t *su)
{
    uint32_t i, k;
    if (!id || !su)
        return 0;
    for (i = 0; i < NSCEN; i++)
        if (str_eq(id, SCEN[i].id))
            break;
    if (i == NSCEN)
        return 0;
    zero(su, sizeof *su);
    su->pset = SCEN[i].pset;
    su->mf = SCEN[i].mf;
    su->model = SCEN[i].model;
    su->target_ok = SCEN[i].bad != BAD_TARGET;
    su->version_ok = SCEN[i].bad != BAD_VERSION;
    su->digest_ok = SCEN[i].bad != BAD_DIGEST;
    su->mode0 = SCEN[i].mode0;
    su->nfault = SCEN[i].nfault;
    for (k = 0; k < su->nfault; k++)
        su->fault[k] = SCEN[i].f[k];
    su->crash.point = SCEN[i].cp;
    su->crash.power = SCEN[i].power;
    su->window = SCEN[i].window;
    su->limit_us = SCEN[i].limit_us;
    return 1;
}

int sim_crash_parse(const char *point, const char *kind, sim_crash_t *out)
{
    sim_crash_t c;
    if (!point || !kind || !out)
        return 0;
    zero(&c, sizeof c);
    if (str_eq(kind, "kill"))
        c.power = 0;
    else if (str_eq(kind, "power"))
        c.power = 1;
    else
        return 0;
    if (str_eq(point, "CP-5"))
        c.point = SIM_CP_5;
    else if (str_eq(point, "CP-6"))
        c.point = SIM_CP_6;
    else if (str_eq(point, "CP-7"))
        c.point = SIM_CP_7;
    else if (str_eq(point, "CP-8"))
        c.point = SIM_CP_8;
    else if (point[0] == 's' && point[1] == 't' && point[2] == 'e' && point[3] == 'p' && point[4] == ':' && point[5]) {
        const char *p = point + 5;
        uint64_t v = 0;
        for (; *p; p++) {
            if (*p < '0' || *p > '9' || v > UINT64_C(100000000000))
                return 0;
            v = v * 10u + (uint64_t)(*p - '0');
        }
        if (v == 0)
            return 0;
        c.point = SIM_CP_STEP;
        c.step = v;
    } else
        return 0;
    *out = c;
    return 1;
}

/* S-32: a profile set, a manifest, a candidate model and 0 … 3 faults per seed (component 5) */
void sim_campaign_setup(uint64_t seed, uint64_t max_steps, sim_setup_t *su)
{
    sim_rng_t g[SIM_NCOMP];
    sim_rng_t *r = &g[SIM_C_CAMPAIGN];
    uint32_t k, nfn;
    if (!su)
        return;
    sim_rng_streams(seed, g, SIM_NCOMP);
    zero(su, sizeof *su);
    su->pset = (uint32_t)sim_uniform(r, 0, SIM_PS_COUNT - 1u);
    su->mf = (uint32_t)sim_uniform(r, 0, SIM_MF_COUNT - 1u);
    su->model = (uint32_t)sim_uniform(r, 0, SIM_M_COUNT - 1u);
    su->target_ok = sim_uniform(r, 0, 19) != 0;
    su->version_ok = sim_uniform(r, 0, 19) != 0;
    su->digest_ok = su->mf != SIM_MF_TAMPERED && sim_uniform(r, 0, 19) != 0;
    su->mode0 = su->mf == SIM_MF_200_PARKED && sim_uniform(r, 0, 3) != 0 ? CORE_MODE_PARKED
                                                                          : (uint32_t)sim_uniform(r, 1, 2);
    nfn = su->pset == SIM_PS_BOTH ? 2u : 1u;
    su->nfault = (uint32_t)sim_uniform(r, 0, 3);
    for (k = 0; k < su->nfault; k++) {
        sim_fault_t *f = &su->fault[k];
        f->kind = (uint32_t)sim_uniform(r, SIM_F_IMPORT_FAIL, SIM_F_COUNT - 1u);
        f->anchor = SIM_AT_ABS;
        switch (f->kind) {
        case SIM_F_HANG:
            f->arg = (uint32_t)sim_uniform(r, 0, CORE_K_COUNT - 1u);
            break;
        case SIM_F_HB_STOP:
        case SIM_F_HB_FREEZE:
            f->arg = (uint32_t)sim_uniform(r, 0, nfn - 1u);
            break;
        case SIM_F_NEVER: {
            uint32_t v = (uint32_t)sim_uniform(r, 0, CORE_NSIG_CAND + nfn - 1u);
            f->arg = v < CORE_NSIG_CAND ? v : CORE_SIG_FN + (v - CORE_NSIG_CAND);
            break;
        }
        case SIM_F_MODE:
            f->arg = (uint32_t)sim_uniform(r, 1, 2);
            break;
        case SIM_F_JFAIL:
        case SIM_F_JSTALL:
            f->arg = (uint32_t)sim_uniform(r, 1, 20);
            break;
        default:
            break;
        }
        if (f->kind == SIM_F_HB_STOP || f->kind == SIM_F_HB_FREEZE || f->kind == SIM_F_ALIVE_STOP ||
            f->kind == SIM_F_MODE) {
            static const uint32_t ANCH[4] = {SIM_AT_ABS, CORE_VALIDATE, CORE_PROMOTE, CORE_WATCH};
            f->anchor = ANCH[sim_uniform(r, 0, 3)];
            f->at_us = (int64_t)sim_uniform(r, 0, 1500000);
        }
    }
    if (sim_uniform(r, 0, 3) == 0) {
        su->crash.point = (uint32_t)sim_uniform(r, SIM_CP_5, SIM_CP_STEP);
        su->crash.power = (uint32_t)sim_uniform(r, 0, 1);
        su->crash.step = sim_uniform(r, 1, max_steps ? max_steps : 2000u);
    }
    su->max_steps = max_steps;
    su->expect_limit = 1;
}

/* ================================================================ event queue (S-5) */
void sim_q_init(sim_queue_t *q)
{
    q->n = 0;
    q->next_seq = 0;
}

int sim_q_push(sim_queue_t *q, const sim_item_t *it)
{
    if (q->n >= SIM_Q_MAX)
        return SIM_E_QUEUE;
    q->it[q->n] = *it;
    q->it[q->n].seq = q->next_seq++;
    q->n++;
    return SIM_OK;
}

/* 1 if a must be delivered before b */
static int q_before(const sim_item_t *a, const sim_item_t *b)
{
    int c;
    if (a->t != b->t)
        return a->t < b->t;
    if (a->internal != b->internal)
        return a->internal > b->internal;
    if (!a->internal) {
        c = core_event_canon_cmp(&a->ev, &b->ev);
        if (c)
            return c < 0;
    }
    return a->seq < b->seq;
}

int sim_q_pop(sim_queue_t *q, sim_item_t *out)
{
    uint32_t i, best = 0;
    if (!q->n)
        return 0;
    for (i = 1; i < q->n; i++)
        if (q_before(&q->it[i], &q->it[best]))
            best = i;
    *out = q->it[best];
    q->it[best] = q->it[q->n - 1u];
    q->n--;
    return 1;
}

/* ================================================================ proxy (S-9) */
int sim_proxy_apply(sim_proxy_t *p, uint32_t aid, uint32_t backend)
{
    if (aid <= p->last_aid)
        return 0;
    p->last_aid = aid;
    p->backend = backend;
    return 1;
}

/* ================================================================ the driver */
enum { IK_CHECK = 1, IK_GEN_FN, IK_GEN_CAND, IK_GEN_MODE, IK_RT, IK_PROXY, IK_SYNC, IK_FAULT, IK_POSTFAIL, IK_CRASH };
#define CAND_PERIOD_US 200000 /* S-13, S-14 [ASSUMPTION] */
#define MODE_PERIOD_US 500000 /* S-16 [ASSUMPTION] */
#define TAIL_US 1000000       /* S-30 */

static void emit(sim_t *s, ln_t *l)
{
    core_trace_t *t = &s->tr;
    l->b[l->n++] = '\n';
    if (t->overflow || t->len + l->n + 1u > t->cap) {
        t->overflow = 1;
        return;
    }
    copy(t->buf + t->len, l->b, l->n);
    t->len += l->n;
    t->buf[t->len] = '\0';
}

static void fail(sim_t *s, uint32_t err)
{
    if (s->res.err == SIM_OK)
        s->res.err = err;
}

static void push(sim_t *s, const sim_item_t *it)
{
    if (sim_q_push(&s->q, it) != SIM_OK)
        fail(s, SIM_E_QUEUE);
}
static void push_internal(sim_t *s, int64_t t, uint32_t ik, uint32_t ia)
{
    sim_item_t it;
    zero(&it, sizeof it);
    it.t = t;
    it.internal = 1;
    it.ik = ik;
    it.ia = ia;
    push(s, &it);
}
static void push_event(sim_t *s, int64_t t, const core_event_t *ev)
{
    sim_item_t it;
    zero(&it, sizeof it);
    it.t = t;
    it.ev = *ev;
    push(s, &it);
}

static int is_terminal(uint32_t st)
{
    return st == CORE_COMMITTED || st == CORE_REJECTED || st == CORE_ROLLED_BACK || st == CORE_ATTENTION;
}
/* the core evaluates evidence (samples are processed): not ROLLBACK, not terminal (S-11 … S-14) */
static int live(const sim_t *s)
{
    return s->core_alive && s->st.state != CORE_ROLLBACK && !is_terminal(s->st.state);
}

static const char *fn_name(const sim_t *s, uint32_t fn)
{
    return fn < 2u && PS_FN_NAME[s->su.pset][fn] ? PS_FN_NAME[s->su.pset][fn] : "?";
}

/* the fault text of S-27 (time faults without "@t": the F line carries the time) */
static void fault_text(const sim_t *s, ln_t *l, const sim_fault_t *f)
{
    switch (f->kind) {
    case SIM_F_IMPORT_FAIL: ls(l, "import_fail"); break;
    case SIM_F_STAGE_FAIL: ls(l, "stage_fail"); break;
    case SIM_F_HANG: ls(l, "hang:"); ls(l, f->arg < CORE_K_COUNT ? KIND_NAME[f->arg] : "?"); break;
    case SIM_F_IGNORE_STOP: ls(l, "ignore_stop"); break;
    case SIM_F_SWITCH_FAIL: ls(l, "switch_fail"); break;
    case SIM_F_RESTORE_FAIL: ls(l, "restore_fail"); break;
    case SIM_F_HB_STOP: ls(l, "hb_stop:"); lu(l, f->arg); break;
    case SIM_F_HB_FREEZE: ls(l, "hb_freeze:"); lu(l, f->arg); break;
    case SIM_F_NEVER:
        ls(l, "never:");
        ls(l, f->arg < CORE_NSIG_CAND ? SIG_NAME[f->arg] : fn_name(s, f->arg - CORE_SIG_FN));
        break;
    case SIM_F_ALIVE_STOP: ls(l, "alive_stop"); break;
    case SIM_F_MODE: ls(l, "mode:"); ls(l, f->arg <= 2u ? MODE_NAME[f->arg] : "?"); break;
    case SIM_F_MODE_AT_SWITCH: ls(l, "mode_at_switch"); break;
    case SIM_F_JFAIL: ls(l, "jfail@"); lu(l, f->arg); break;
    case SIM_F_JSTALL: ls(l, "jstall@"); lu(l, f->arg); break;
    default: ls(l, "?"); break;
    }
}

static void fline(sim_t *s, uint32_t i)
{
    ln_t l;
    if (s->fault_fl[i])
        return;
    s->fault_fl[i] = 1;
    l.n = 0;
    ls(&l, "F ");
    li(&l, s->now);
    ls(&l, " ");
    fault_text(s, &l, &s->su.fault[i]);
    emit(s, &l);
}

/* the index of an active fault of this kind (and argument, if arg_match), or -1; writes its F line if asked */
static int fault(sim_t *s, uint32_t kind, int arg_match, uint32_t arg, int flag)
{
    uint32_t i;
    for (i = 0; i < s->su.nfault; i++)
        if (s->su.fault[i].kind == kind && s->fault_on[i] && (!arg_match || s->su.fault[i].arg == arg)) {
            if (flag)
                fline(s, i);
            return (int)i;
        }
    return -1;
}

static void wline(sim_t *s, const char *field, const char *sval, uint64_t uval)
{
    ln_t l;
    l.n = 0;
    ls(&l, "W ");
    li(&l, s->now);
    ls(&l, " ");
    ls(&l, field);
    ls(&l, "=");
    if (sval)
        ls(&l, sval);
    else
        lu(&l, uval);
    emit(s, &l);
}

static int64_t draw(sim_t *s, uint32_t comp, int64_t lo, int64_t hi)
{
    return (int64_t)sim_uniform(&s->rng[comp], (uint64_t)lo, (uint64_t)hi);
}

/* ---------------------------------------------------------------- S-39 adversarial mode (property tests) */
static int adv_on(const sim_t *s, uint32_t bit) { return (s->su.adv & bit) != 0u; }
static int64_t adraw(sim_t *s, int64_t lo, int64_t hi)
{
    return (int64_t)sim_uniform(&s->adv_rng, (uint64_t)lo, (uint64_t)hi);
}
static void adv_count(sim_t *s, uint32_t bit)
{
    uint32_t k = 0;
    while (k < SIM_ADV_NCLASS && (1u << k) != bit)
        k++;
    if (k < SIM_ADV_NCLASS)
        s->res.adv_n[k]++;
}
/* a sample of signal slot (candidate signal k, or CORE_NSIG_CAND + function i) taken now, delivered after delay */
static void push_sample(sim_t *s, int64_t delay, const core_event_t *ev, uint32_t slot)
{
    int64_t t = s->now + delay;
    if (!s->su.sweep && adv_on(s, SIM_ADV_DELAY)) {
        int64_t d = adraw(s, 0, SIM_ADV_DELAY_US);
        t += d;
        if (d > 0)
            adv_count(s, SIM_ADV_DELAY);
    }
    push_event(s, t, ev);
    if (adv_on(s, SIM_ADV_STALE) && s->adv_prev_at[slot] >= 0 && adraw(s, 0, 7) == 0) {
        /* the previous sample (a real earlier reading) again, after the newer one */
        push_event(s, (t > s->adv_prev_at[slot] ? t : s->adv_prev_at[slot]) + 1, &s->adv_prev[slot]);
        adv_count(s, SIM_ADV_STALE);
    }
    if (s->su.adv) {
        s->adv_prev[slot] = *ev;
        s->adv_prev_at[slot] = t;
    }
}
/* events of an unknown type and samples of an unknown signal (SPEC T-63, §9.3 invalid_sample) */
static void adv_unknown(sim_t *s)
{
    core_event_t ev;
    zero(&ev, sizeof ev);
    ev.type = adraw(s, 0, 1) ? (uint32_t)(CORE_EV_CUNAV + 1 + adraw(s, 0, 5)) : 0u;
    push_event(s, s->now, &ev);
    zero(&ev, sizeof ev);
    ev.type = CORE_EV_SMP;
    ev.sig = (uint32_t)adraw(s, CORE_SIG_FN + 1, CORE_SIG_FN + 5);
    ev.fn = CORE_NONE;
    ev.ts_us = s->now;
    ev.a = 1;
    push_event(s, s->now, &ev);
    adv_count(s, SIM_ADV_UNKNOWN);
}
static int same_bytes(const void *a, const void *b, size_t n)
{
    const unsigned char *x = a, *y = b;
    size_t i;
    for (i = 0; i < n; i++)
        if (x[i] != y[i])
            return 0;
    return 1;
}
/* SPEC §12.8: core_step with a NULL argument returns E_ARG and writes nothing (s->before is scratch here: step()
 * overwrites it right after) */
static void adv_null(sim_t *s, const core_event_t *ev)
{
    core_output_t o;
    uint32_t bad = 0;
    s->before = s->st;
    zero(&o, sizeof o);
    bad += core_step(NULL, ev, s->now, &o) != CORE_E_ARG;
    bad += core_step(&s->st, NULL, s->now, &o) != CORE_E_ARG || !same_bytes(&s->st, &s->before, sizeof s->st);
    bad += core_step(&s->st, ev, s->now, NULL) != CORE_E_ARG || !same_bytes(&s->st, &s->before, sizeof s->st);
    s->res.null_calls += 3u;
    adv_count(s, SIM_ADV_NULL);
    if (bad) {
        ln_t l;
        s->res.null_bad += bad;
        l.n = 0;
        ls(&l, "I ");
        lu(&l, s->steps + 1u);
        ls(&l, " NULL-ARG FAIL");
        emit(s, &l);
    }
}

/* ---------------------------------------------------------------- world: mode (S-16) */
static void mode_publish(sim_t *s)
{
    core_event_t ev;
    s->mode_seq++;
    s->mode_ts = s->now;
    if (!live(s))
        return;
    zero(&ev, sizeof ev);
    ev.type = CORE_EV_MODE;
    ev.mode = s->mode;
    ev.mode_seq = s->mode_seq;
    ev.ts_us = s->now;
    push_event(s, s->now, &ev);
}
static void mode_set(sim_t *s, uint32_t m)
{
    s->mode = m;
    wline(s, "mode", m <= 2u ? MODE_NAME[m] : "?", 0);
    mode_publish(s);
}

/* ---------------------------------------------------------------- world: evidence generators (S-11 … S-14) */
static void gen_fn(sim_t *s, uint32_t i)
{
    const core_profile_t *p = &s->prof[i];
    const model_t *m = &MODELS[s->su.model];
    uint32_t late = 0, warn = 0;
    int stop, frz;
    if (s->cand_running && !s->cand_contained && s->cand_cpu == p->cpu) {
        late = m->late; /* S-12 declared interference */
        warn = m->warn;
    }
    if (s->core_alive && is_terminal(s->st.state) && s->terminal_at >= 0) { /* S-30 tail (scenario 6) */
        s->res.tail_windows++;
        if (late > p->max_misses || (p->has_warn_budget && warn > p->max_warnings))
            s->res.tail_over_budget++;
    }
    stop = fault(s, SIM_F_HB_STOP, 1, i, 0);
    frz = fault(s, SIM_F_HB_FREEZE, 1, i, 0);
    if (live(s) && s->st.fn[i].subscribed && stop < 0) {
        int nv = fault(s, SIM_F_NEVER, 1, CORE_SIG_FN + i, 0);
        if (nv >= 0)
            fline(s, (uint32_t)nv);
        else {
            core_event_t ev;
            zero(&ev, sizeof ev);
            ev.type = CORE_EV_SMP;
            ev.sig = CORE_SIG_FN;
            ev.fn = i;
            ev.ts_us = frz >= 0 ? s->fault_at[frz] : s->now;
            ev.a = p->budget_samples;
            ev.b = late;
            ev.c = warn;
            s->fn_last_ts[i] = ev.ts_us;
            push_sample(s, 0, &ev, CORE_NSIG_CAND + i);
        }
    }
    push_internal(s, s->now + (int64_t)p->period_us, IK_GEN_FN, i);
}

static void gen_cand(sim_t *s)
{
    const model_t *m = &MODELS[s->su.model];
    uint32_t k;
    for (k = 0; k < CORE_NSIG_CAND; k++) {
        core_event_t ev;
        int nv;
        if (!live(s) ||
            !(s->st.sig[k].subscribed || (s->su.sweep && k != CORE_SIG_ROUTE && s->st.state == CORE_START)))
            continue; /* S-37: in sweep mode the candidate signals are also published in START (truthful readings) */
        if (k == CORE_SIG_ALIVE && fault(s, SIM_F_ALIVE_STOP, 0, 0, 0) >= 0)
            continue;
        nv = fault(s, SIM_F_NEVER, 1, k, 0);
        if (nv >= 0) {
            fline(s, (uint32_t)nv);
            continue;
        }
        zero(&ev, sizeof ev);
        ev.type = CORE_EV_SMP;
        ev.sig = k;
        ev.fn = CORE_NONE;
        ev.ts_us = s->now;
        switch (k) {
        case CORE_SIG_READY:
            ev.a = s->cand_running && m->ready_after_us >= 0 && s->now - s->running_since >= m->ready_after_us
                       ? CORE_READY
                       : CORE_NOT_READY;
            break;
        case CORE_SIG_ALIVE:
            ev.a = s->cand_running ? CORE_RUNNING : CORE_NOT_RUNNING;
            break;
        case CORE_SIG_PRIORITY:
            ev.a = s->cand_running ? CORE_OBSERVED : CORE_SIG_UNAVAILABLE;
            ev.b = s->cand_running ? s->cand_priority : 0u;
            break;
        default:
            ev.a = s->proxy.backend == SIM_BE_CLOSED ? CORE_SIG_UNAVAILABLE : CORE_OBSERVED;
            ev.b = s->proxy.backend == SIM_BE_CLOSED ? 0u : s->proxy.backend;
            break;
        }
        push_sample(s, s->su.sweep ? draw(s, SIM_C_EVIDENCE, 0, SIM_SWEEP_DELAY_US) : 0, &ev, k);
    }
    if (adv_on(s, SIM_ADV_UNKNOWN) && live(s) && adraw(s, 0, 7) == 0)
        adv_unknown(s);
    push_internal(s, s->now + CAND_PERIOD_US, IK_GEN_CAND, 0);
}

/* ---------------------------------------------------------------- world: runtime and proxy (S-7 … S-9) */
static void completion(sim_t *s, const sim_eff_t *e, uint32_t out, int route)
{
    core_event_t ev;
    zero(&ev, sizeof ev);
    ev.type = CORE_EV_CMP;
    ev.txid = e->txid;
    ev.aid = e->aid;
    ev.kind = e->kind;
    ev.out = out;
    ev.backend = s->proxy.backend == SIM_BE_CLOSED ? CORE_BACKEND_NONE : s->proxy.backend;
    ev.running = s->cand_running;
    if (route && e->kind == CORE_K_ROUTE_SWITCH) { /* the post-switch mode re-read (SPEC §5.3) */
        ev.mode = s->mode;
        ev.mode_seq = s->mode_seq;
    }
    {
        int64_t t = s->now;
        if (adv_on(s, SIM_ADV_LATE) && adraw(s, 0, 7) == 0) {
            t += adraw(s, 1, 2000000);
            adv_count(s, SIM_ADV_LATE);
        }
        push_event(s, t, &ev);
        if (adv_on(s, SIM_ADV_DUP) && adraw(s, 0, 3) == 0) {
            push_event(s, t + adraw(s, 0, 50000), &ev);
            adv_count(s, SIM_ADV_DUP);
        }
    }
}

static void set_running(sim_t *s, uint32_t v)
{
    if (s->cand_running == v)
        return;
    s->cand_running = v;
    if (v)
        s->running_since = s->now;
    wline(s, "candidate_running", NULL, v);
}

static void rt_done(sim_t *s, uint32_t slot)
{
    sim_eff_t *e = &s->eff[slot];
    const model_t *m = &MODELS[s->su.model];
    uint32_t out = 1;
    e->used = 0;
    switch (e->kind) {
    case CORE_K_IMPORT:
        if (fault(s, SIM_F_IMPORT_FAIL, 0, 0, 1) >= 0)
            out = 2;
        else if (!s->image_present) {
            s->image_present = 1;
            wline(s, "image_present", NULL, 1);
        }
        break;
    case CORE_K_STAGE:
        if (fault(s, SIM_F_STAGE_FAIL, 0, 0, 1) >= 0)
            out = 2;
        else if (!s->container_created) {
            s->container_created = 1;
            wline(s, "container_created", NULL, 1);
        }
        break;
    case CORE_K_START:
        if (!m->crash_at_start) {
            s->cand_priority = m->priority;
            s->cand_cpu = s->man.cpu_affinity;
            s->cand_contained = 0;
            set_running(s, 1);
        }
        break;
    case CORE_K_CONTAIN:
        if (!s->cand_contained) {
            s->cand_contained = 1;
            s->cand_priority = 1;
            wline(s, "candidate_contained", NULL, 1);
        }
        break;
    case CORE_K_STOP_GRACEFUL:
        if (fault(s, SIM_F_IGNORE_STOP, 0, 0, s->cand_running ? 1 : 0) < 0)
            set_running(s, 0);
        break;
    case CORE_K_STOP_FORCED:
        set_running(s, 0);
        break;
    case CORE_K_REMOVE_PREVIOUS:
        if (!s->prev_removed) {
            s->prev_removed = 1;
            wline(s, "prev_removed", NULL, 1);
        }
        break;
    default:
        break;
    }
    completion(s, e, out, 0);
}

static void crash(sim_t *s, const char *point);

static void proxy_op(sim_t *s, uint32_t slot)
{
    sim_eff_t *e = &s->eff[slot];
    uint32_t target = e->kind == CORE_K_ROUTE_SWITCH ? SIM_BE_CAND : SIM_BE_PREV;
    uint32_t out = 1, applied = 0;
    e->used = 0;
    if (fault(s, e->kind == CORE_K_ROUTE_SWITCH ? SIM_F_SWITCH_FAIL : SIM_F_RESTORE_FAIL, 0, 0, 1) >= 0)
        out = 2; /* the proxy refuses: backend unchanged [ASSUMPTION: reported as an error] */
    else {
        uint32_t was = s->proxy.backend;
        applied = (uint32_t)sim_proxy_apply(&s->proxy, e->aid, target);
        if (applied && was != s->proxy.backend)
            wline(s, "backend", BE_NAME[s->proxy.backend], 0);
        wline(s, "proxy_last_aid", NULL, s->proxy.last_aid);
    }
    if (applied && e->kind == CORE_K_ROUTE_SWITCH) {
        if (fault(s, SIM_F_MODE_AT_SWITCH, 0, 0, 1) >= 0)
            mode_set(s, s->mode == CORE_MODE_PARKED ? CORE_MODE_DRIVE : CORE_MODE_PARKED);
        if (MODELS[s->su.model].fail_after_switch_us > 0)
            push_internal(s, s->now + MODELS[s->su.model].fail_after_switch_us, IK_POSTFAIL, 0);
        if (s->su.crash.point == SIM_CP_7 && !s->res.crashed) {
            crash(s, "CP-7"); /* after the proxy applied the switch, before its completion was delivered */
            return;
        }
    }
    completion(s, e, out, 1);
}

static void effect(sim_t *s, const core_eff_t *x)
{
    uint32_t i;
    int h;
    h = fault(s, SIM_F_HANG, 1, x->kind, 1);
    if (h >= 0)
        return; /* S-28: the operation never takes effect and never completes */
    for (i = 0; i < SIM_EFF_MAX && s->eff[i].used; i++)
        ;
    if (i == SIM_EFF_MAX) {
        fail(s, SIM_E_QUEUE);
        return;
    }
    s->eff[i].used = 1;
    s->eff[i].kind = x->kind;
    s->eff[i].aid = x->aid;
    s->eff[i].txid = x->txid;
    if (x->kind == CORE_K_ROUTE_SWITCH || x->kind == CORE_K_ROUTE_RESTORE)
        push_internal(s, s->now + draw(s, SIM_C_PROXY, 1000, 5000), IK_PROXY, i);
    else if (x->kind == CORE_K_START && s->su.sweep) /* S-37: any start duration below the start timeout */
        push_internal(s, s->now + draw(s, SIM_C_RUNTIME, 0, (int64_t)s->cfg.start_timeout_ms * 1000 - 1), IK_RT, i);
    else if (x->kind < CORE_K_COUNT)
        push_internal(s, s->now + draw(s, SIM_C_RUNTIME, LAT[x->kind][0], LAT[x->kind][1]), IK_RT, i);
}

/* ---------------------------------------------------------------- world: journal (S-17, S-18) */
static int jfault_in(sim_t *s, uint32_t kind, uint32_t lo, uint32_t hi)
{
    uint32_t i;
    for (i = 0; i < s->su.nfault; i++)
        if (s->su.fault[i].kind == kind && s->su.fault[i].arg > lo && s->su.fault[i].arg <= hi)
            return (int)i;
    return -1;
}

/* the I/O thread writes the queued records once no sync is running (write and fsync are sequential, J-26) */
static void flush_writes(sim_t *s)
{
    uint32_t deliver, rec;
    while (!s->sync_busy && s->nwritten < s->nj) {
        (void)j_sync_write(&s->js, s->jrec[s->nwritten].rec, 1, &deliver, &rec);
        s->nwritten++;
    }
}

static void sync_start(sim_t *s)
{
    int st;
    flush_writes(s);
    if (s->sync_busy || s->sync_stalled || s->js.broken || s->jlen <= s->durable_len)
        return;
    s->sync_hi = s->js.last_rec;
    s->sync_len = s->nwritten ? s->jend[s->nwritten - 1u] : s->jlen;
    st = jfault_in(s, SIM_F_JSTALL, s->js.durable_rec, s->sync_hi);
    if (st >= 0) { /* a sync that never finishes (S-18) */
        s->fault_on[st] = 1;
        fline(s, (uint32_t)st);
        s->sync_stalled = 1;
        return;
    }
    s->sync_busy = 1;
    push_internal(s, s->now + draw(s, SIM_C_JOURNAL, 1000, 9000), IK_SYNC, 0);
}

static void sync_done(sim_t *s)
{
    uint32_t deliver = J_DELIVER_NONE, rec = 0;
    int f;
    core_event_t ev;
    s->sync_busy = 0;
    f = jfault_in(s, SIM_F_JFAIL, s->js.durable_rec, s->sync_hi);
    if (f >= 0) {
        s->fault_on[f] = 1;
        fline(s, (uint32_t)f);
        (void)j_sync_fsync(&s->js, 0, &deliver, &rec);
    } else {
        (void)j_sync_fsync(&s->js, 1, &deliver, &rec);
        s->durable_len = s->sync_len;
    }
    if (deliver != J_DELIVER_NONE && s->core_alive) {
        zero(&ev, sizeof ev);
        ev.type = deliver == J_DELIVER_JD ? CORE_EV_JD : CORE_EV_JF;
        ev.rec = rec;
        push_event(s, s->now, &ev);
        if (deliver == J_DELIVER_JD && adv_on(s, SIM_ADV_JD) && adraw(s, 0, 7) == 0) {
            push_event(s, s->now + adraw(s, 0, 10000), &ev);
            adv_count(s, SIM_ADV_JD);
        }
        if (deliver == J_DELIVER_JD && s->su.crash.point == SIM_CP_8 && s->switch_done_rec &&
            rec >= s->switch_done_rec && !s->crash_armed) {
            s->crash_armed = 1; /* CP-8: in WATCH, 200 ms after DONE route_switch was durable */
            push_internal(s, s->now + 200000, IK_CRASH, 0);
        }
    }
    sync_start(s);
}

static void journal_append(sim_t *s, const core_jrec_t *j)
{
    size_t len = 0;
    if (s->nj >= SIM_JREC_MAX ||
        j_writer_entry(&s->jw, j, s->st.state, s->boot, s->now, s->jbuf + s->jlen, SIM_J_MAX - s->jlen, &len) != J_OK) {
        fail(s, SIM_E_JOURNAL);
        return;
    }
    s->jlen += len;
    s->jrec[s->nj] = *j;
    s->jstate[s->nj] = s->st.state;
    s->jend[s->nj] = s->jlen;
    s->nj++;
    sync_start(s);
}

/* ---------------------------------------------------------------- S-19: read-back check */
static int render_jrec(const core_jrec_t *j, char *buf, size_t cap)
{
    core_trace_t t;
    core_output_t o;
    core_event_t ev;
    zero(&o, sizeof o);
    zero(&ev, sizeof ev);
    ev.type = CORE_EV_TICK;
    o.n_act = 1;
    o.act[0].cls = CORE_ACT_J;
    o.act[0].j = *j;
    core_trace_begin(&t, buf, cap);
    core_trace_step(&t, 1, 0, &ev, &o);
    return !t.overflow;
}

int sim_journal_check(const uint8_t *buf, size_t len, const core_jrec_t *jrec, const uint32_t *jstate, uint32_t n,
                      uint32_t nfn, int torn_ok, uint32_t *status, uint32_t *nrec)
{
    j_reader_t r;
    j_record_t x;
    uint32_t k = 0;
    int ok = 1;
    char a[1024], b[1024];
    *status = J_ST_WALKING;
    *nrec = 0;
    if (!buf || !jrec || !jstate)
        return 0;
    j_reader_init(&r, buf, len);
    while (j_reader_next(&r, &x)) {
        if (x.kind == J_KIND_HEADER) {
            ok = ok && x.hdr.nfn == nfn;
            continue;
        }
        if (k >= n || x.state != jstate[k] || !render_jrec(&x.j, a, sizeof a) || !render_jrec(&jrec[k], b, sizeof b) ||
            !str_eq(a, b))
            ok = 0;
        k++;
    }
    *status = r.status;
    *nrec = k;
    return ok && k == n && (r.status == J_ST_CLEAN || (torn_ok && r.status == J_ST_TORN));
}

/* ---------------------------------------------------------------- crash and restart (S-20, S-21) */
static void rc_line(sim_t *s, ln_t *l) { emit(s, l); }

static void crash(sim_t *s, const char *point)
{
    ln_t l;
    j_recovery_t rv;
    j_q39_t q;
    int qrc;
    s->res.crashed = 1;
    s->res.state = s->st.state;
    s->res.reported = s->st.report_done;
    s->core_alive = 0;
    sim_q_init(&s->q); /* S-20: the core state and the pending events are discarded */
    l.n = 0;
    ls(&l, "RC crash=");
    ls(&l, point);
    ls(&l, s->su.crash.power ? " kind=power" : " kind=kill");
    lkv(&l, "step", s->steps);
    lkv(&l, "now", (uint64_t)s->now);
    ls(&l, " state=");
    ls(&l, core_state_name(s->st.state));
    rc_line(s, &l);
    if (s->su.crash.power) {
        size_t keep = s->durable_len, torn = 0;
        uint32_t k;
        uint64_t b0, b1;
        int i;
        for (k = 0; k < s->nj && s->jend[k] <= keep; k++)
            ;
        if (s->jlen > keep) { /* the first record not synced may be left torn (FM-4 style) */
            size_t start = keep, end = k < s->nj ? s->jend[k] : s->jlen;
            if (keep == 0 && s->nj && s->jend[0] > J_HDR_LEN)
                end = J_HDR_LEN; /* the header itself was not synced */
            if (end - start > 1u)
                torn = (size_t)draw(s, SIM_C_FAULTS, 1, (int64_t)(end - start - 1u));
        }
        s->jlen = keep + torn;
        l.n = 0;
        ls(&l, "RC power journal_len=");
        lu(&l, s->jlen);
        lkv(&l, "durable_len", keep);
        lkv(&l, "torn", torn);
        rc_line(s, &l);
        b0 = sim_rng_next(&s->rng[SIM_C_BOOT]);
        b1 = sim_rng_next(&s->rng[SIM_C_BOOT]);
        for (i = 0; i < 8; i++) {
            s->boot[i] = (uint8_t)(b0 >> (8 * i));
            s->boot[8 + i] = (uint8_t)(b1 >> (8 * i));
        }
        set_running(s, 0); /* [ASSUMPTION] every guest process stops at a power loss */
        s->proxy.backend = SIM_BE_CLOSED;
        s->proxy.last_aid = 0;
        wline(s, "backend", "CLOSED", 0);
    }
    /* S-21 restart: reader, recovery input, Q-39 default applied to the world (no core step) */
    (void)j_recovery_input(s->jbuf, s->jlen, s->boot, &rv);
    l.n = 0;
    ls(&l, "RC journal status=");
    ls(&l, j_status_name((int)rv.status));
    lkv(&l, "nrec", rv.nrec);
    lkv(&l, "valid_len", rv.valid_len);
    lkv(&l, "tail_len", rv.tail_len);
    lkv(&l, "cross_boot", rv.cross_boot);
    lkv(&l, "has_terminal", rv.has_terminal);
    lkv(&l, "max_aid", rv.max_aid);
    rc_line(s, &l);
    if (s->su.crash.power) { /* plan §7.3 step 5: the proxy starts CLOSED, then serves PREV */
        s->proxy.backend = SIM_BE_PREV;
        wline(s, "backend", "PREV", 0);
        l.n = 0;
        ls(&l, "RC boot proxy=PREV");
        rc_line(s, &l);
    }
    zero(&q, sizeof q);
    qrc = j_q39_default(&rv, &q);
    l.n = 0;
    ls(&l, "RC q39_default");
    lkv(&l, "act", q.act);
    lkv(&l, "restore", q.restore);
    lkv(&l, "stop", q.stop);
    lkv(&l, "next_aid", q.next_aid);
    lkv(&l, "rc", (uint64_t)(qrc < 0 ? 0 : qrc));
    ls(&l, " simulator_only=Q-39");
    rc_line(s, &l);
    s->res.q39_act = q.act;
    s->res.q39_restore = q.restore;
    s->res.q39_stop = q.stop;
    if (q.act && q.restore) {
        uint32_t was = s->proxy.backend, applied = (uint32_t)sim_proxy_apply(&s->proxy, q.next_aid, SIM_BE_PREV);
        if (applied && was != s->proxy.backend)
            wline(s, "backend", BE_NAME[s->proxy.backend], 0);
        l.n = 0;
        ls(&l, "RC restore");
        lkv(&l, "aid", q.next_aid);
        lkv(&l, "applied", applied);
        ls(&l, " backend=");
        ls(&l, BE_NAME[s->proxy.backend]);
        rc_line(s, &l);
    }
    if (q.act && q.stop) {
        uint32_t forced = 0;
        int ig = fault(s, SIM_F_IGNORE_STOP, 0, 0, s->cand_running ? 1 : 0);
        if (ig < 0)
            set_running(s, 0);
        else if (s->cand_running) {
            forced = 1;
            set_running(s, 0);
        }
        l.n = 0;
        ls(&l, "RC stop");
        lkv(&l, "forced", forced);
        lkv(&l, "running", s->cand_running);
        rc_line(s, &l);
    }
}

/* ---------------------------------------------------------------- S-34 reaction windows */
static void window_watch(sim_t *s, const core_output_t *o, uint32_t before_state)
{
    const sim_fault_t *f = &s->su.fault[0];
    sim_window_t *w = &s->res.win;
    uint32_t sig, fn, reason = CORE_R_NONE, st, i;
    if (!s->win_on || !s->fault_on[0])
        return;
    sig = f->kind == SIM_F_NEVER && f->arg < CORE_NSIG_CAND ? f->arg : CORE_SIG_FN;
    fn = sig == CORE_SIG_FN ? (f->kind == SIM_F_NEVER ? f->arg - CORE_SIG_FN : f->arg) : CORE_NONE;
    if (!w->unknown_us && live(s)) {
        const core_sig_t *g = sig == CORE_SIG_FN ? &s->st.fn[fn] : &s->st.sig[sig];
        st = core_signal_status(&s->st, sig, fn, s->now, &reason);
        if (g->subscribed && st == CORE_UNKNOWN &&
            (reason == CORE_R_MISSING_HEARTBEAT || reason == CORE_R_STALE_SAMPLE || reason == CORE_R_NEVER_PUBLISHED)) {
            w->unknown_us = s->now;
            if (f->kind == SIM_F_NEVER)
                w->t0_us = g->t_sub_us; /* "exactly as if it had stopped at t_sub" (plan F-21) */
            else
                w->t0_us = s->fn_last_ts[fn]; /* the last timestamp the world published */
            if (sig == CORE_SIG_FN)
                w->max_age_us = (int64_t)s->prof[fn].max_age_ms * 1000;
            else
                w->max_age_us = (int64_t)(sig == CORE_SIG_READY ? s->cfg.ready_max_age_ms : CORE_OTHER_MAX_AGE_MS) * 1000;
        }
    }
    for (i = 0; i < o->n_act; i++) {
        const core_action_t *a = &o->act[i];
        if (a->cls == CORE_ACT_J && a->j.type == CORE_J_DECISION && a->j.name == CORE_D_ROLLBACK && !w->decision_us) {
            ln_t l;
            w->decision_us = s->now;
            if (sig == CORE_SIG_FN)
                w->reaction_us = (int64_t)s->prof[fn].unknown_reaction_ms * 1000;
            else
                w->reaction_us = (int64_t)(before_state == CORE_WATCH ? s->man.watch_evidence_timeout_s
                                                                      : s->man.evidence_timeout_s) *
                                 1000000;
            w->ok = w->unknown_us && w->unknown_us >= w->t0_us + w->max_age_us &&
                    w->unknown_us <= w->t0_us + w->max_age_us + SIM_WINDOW_US &&
                    w->decision_us >= w->t0_us + w->reaction_us &&
                    w->decision_us <= w->t0_us + w->reaction_us + SIM_WINDOW_US;
            l.n = 0;
            ls(&l, "M ");
            fault_text(s, &l, f);
            lkv(&l, "t0", (uint64_t)w->t0_us);
            lkv(&l, "unknown_at", (uint64_t)w->unknown_us);
            ls(&l, " window=");
            lu(&l, (uint64_t)(w->t0_us + w->max_age_us));
            ls(&l, "..");
            lu(&l, (uint64_t)(w->t0_us + w->max_age_us + SIM_WINDOW_US));
            lkv(&l, "decision_at", (uint64_t)w->decision_us);
            ls(&l, " window=");
            lu(&l, (uint64_t)(w->t0_us + w->reaction_us));
            ls(&l, "..");
            lu(&l, (uint64_t)(w->t0_us + w->reaction_us + SIM_WINDOW_US));
            ls(&l, w->ok ? " result=PASS" : " result=OUTSIDE");
            ls(&l, " simulated clock, not a QNX measurement");
            emit(s, &l);
        }
    }
}

/* ---------------------------------------------------------------- one core step */
static void invariants(sim_t *s, const core_event_t *ev)
{
    core_world_t w;
    core_snapshot_t sn;
    core_inv_summary_t sum;
    uint32_t k;
    zero(&w, sizeof w);
    w.present = 1;
    w.proxy_closed = s->proxy.backend == SIM_BE_CLOSED;
    w.authoritative_prev = s->proxy.backend == SIM_BE_PREV;
    w.authoritative_cand = s->proxy.backend == SIM_BE_CAND;
    w.candidate_running = s->cand_running; /* S-10: connections not modelled (drain clause of BI-1 not exercised) */
    sn.before = &s->before;
    sn.after = &s->st;
    sn.event = ev;
    sn.now_us = s->now;
    sn.output = &s->out;
    sn.world = &w;
    sn.recovery = NULL; /* C-11: a core_step snapshot */
    core_invariants_all(&sn, &sum);
    for (k = 1; k <= 13; k++) {
        uint32_t r = sum.result[k] <= CORE_INV_PASS_WITH_UNKNOWN ? sum.result[k] : CORE_INV_FAIL;
        s->res.inv[k][r]++;
        if (sum.reason[k] < SIM_IR_N)
            s->res.inv_reason[k][sum.reason[k]]++;
        if (r == CORE_INV_FAIL) {
            ln_t l;
            l.n = 0;
            ls(&l, "I ");
            lu(&l, s->steps);
            ls(&l, " BI-");
            lu(&l, k);
            ls(&l, " FAIL ");
            ls(&l, sum.reason[k] < IR_N ? IR_NAME[sum.reason[k]] : "?");
            emit(s, &l);
        }
    }
}

static void step(sim_t *s, const core_event_t *ev)
{
    uint32_t i, k, before_state = s->st.state;
    int rc;
    if (adv_on(s, SIM_ADV_NULL) && adraw(s, 0, 15) == 0)
        adv_null(s, ev);
    s->before = s->st;
    rc = core_step(&s->st, ev, s->now, &s->out);
    if (rc != CORE_OK) {
        fail(s, SIM_E_CORE);
        return;
    }
    s->steps++;
    core_trace_step(&s->tr, s->steps, s->now, ev, &s->out);
    invariants(s, ev);
    window_watch(s, &s->out, before_state);
    if (s->su.observe) /* S-40 */
        s->su.observe(s->su.observe_ctx, s, ev);
    for (i = 0; i < s->out.n_act && s->core_alive; i++) {
        const core_action_t *a = &s->out.act[i];
        if (a->cls == CORE_ACT_J) {
            journal_append(s, &a->j);
            if (a->j.type == CORE_J_DONE && a->j.kind == CORE_K_ROUTE_SWITCH && a->j.result == CORE_RES_OK)
                s->switch_done_rec = a->j.rec;
            if (a->j.type == CORE_J_DECISION && a->j.name == CORE_D_PROMOTE && s->su.crash.point == SIM_CP_5) {
                crash(s, "CP-5"); /* after DECISION(promote), before INTENT(route) */
                return;
            }
        } else if (a->cls == CORE_ACT_EFF) {
            if (a->eff.kind == CORE_K_ROUTE_SWITCH && ev->type == CORE_EV_JD && s->su.crash.point == SIM_CP_6) {
                crash(s, "CP-6"); /* the switch request is lost with the process */
                return;
            }
            effect(s, &a->eff);
        }
    }
    if (ev->type == CORE_EV_TICK) {
        core_event_t t;
        zero(&t, sizeof t);
        t.type = CORE_EV_TICK;
        push_event(s, s->now + (s->su.tick_us > 0 ? s->su.tick_us : SIM_TICK_US), &t);
    }
    if (s->st.state != before_state)
        for (k = 0; k < s->su.nfault; k++)
            if (s->su.fault[k].anchor == s->st.state && !s->fault_sched[k]) {
                s->fault_sched[k] = 1;
                push_internal(s, s->now + s->su.fault[k].at_us, IK_FAULT, k);
            }
    if (is_terminal(s->st.state) && (s->st.report_done || s->st.report_blocked_noted) && s->terminal_at < 0)
        s->terminal_at = s->now;
}

static void internal(sim_t *s, const sim_item_t *it)
{
    core_event_t ev;
    switch (it->ik) {
    case IK_CHECK:
        zero(&ev, sizeof ev);
        ev.type = CORE_EV_CHECK;
        ev.target_ok = s->su.target_ok;
        ev.version_ok = s->su.version_ok;
        ev.digest_ok = s->su.digest_ok;
        ev.mode = s->mode;
        ev.mode_seq = s->mode_seq;
        ev.ts_us = s->mode_ts;
        push_event(s, s->now, &ev);
        break;
    case IK_GEN_FN:
        gen_fn(s, it->ia);
        break;
    case IK_GEN_CAND:
        gen_cand(s);
        break;
    case IK_GEN_MODE:
        if (adv_on(s, SIM_ADV_MODE) && s->core_alive && adraw(s, 0, 7) == 0) {
            adv_count(s, SIM_ADV_MODE);
            mode_set(s, s->mode == CORE_MODE_PARKED ? CORE_MODE_DRIVE : CORE_MODE_PARKED); /* publishes */
        } else
            mode_publish(s);
        push_internal(s, s->now + MODE_PERIOD_US, IK_GEN_MODE, 0);
        break;
    case IK_RT:
        rt_done(s, it->ia);
        break;
    case IK_PROXY:
        proxy_op(s, it->ia);
        break;
    case IK_SYNC:
        sync_done(s);
        break;
    case IK_FAULT:
        s->fault_on[it->ia] = 1;
        s->fault_at[it->ia] = s->now;
        fline(s, it->ia);
        if (s->su.fault[it->ia].kind == SIM_F_MODE)
            mode_set(s, s->su.fault[it->ia].arg);
        break;
    case IK_POSTFAIL:
        set_running(s, 0);
        break;
    case IK_CRASH:
        crash(s, "CP-8");
        break;
    default:
        break;
    }
}

static void header(sim_t *s, const char *id)
{
    ln_t l;
    uint32_t i;
    static const char *const CP_NAME[] = {"", "CP-5", "CP-6", "CP-7", "CP-8", "step:"};
    l.n = 0;
    ls(&l, "# ballast-sim trace 1");
    emit(s, &l);
    l.n = 0;
    ls(&l, "# spec=SPEC-B2-D10");
    emit(s, &l);
    l.n = 0;
    ls(&l, "# scenario=");
    ls(&l, id);
    lkv(&l, "seed", s->seed);
    ls(&l, s->policy == CORE_POLICY_READINESS_ONLY ? " policy=readiness_only" : " policy=full");
    if (s->su.crash.point != SIM_CP_NONE && s->su.crash.point <= SIM_CP_STEP) {
        ls(&l, " crash=");
        ls(&l, CP_NAME[s->su.crash.point]);
        if (s->su.crash.point == SIM_CP_STEP)
            lu(&l, s->su.crash.step);
        ls(&l, s->su.crash.power ? ":power" : ":kill");
    }
    emit(s, &l);
    l.n = 0;
    ls(&l, "# config_digest=");
    lx16(&l, j_config_digest(&s->cfg, s->prof, s->nfn));
    emit(s, &l);
    l.n = 0;
    ls(&l, "# manifest=");
    ls(&l, sim_manifest_file[s->su.mf]);
    ls(&l, " profiles=");
    for (i = 0; i < s->nfn; i++) {
        if (i)
            ls(&l, ",");
        ls(&l, fn_name(s, i));
    }
    emit(s, &l);
}

static void footer(sim_t *s)
{
    ln_t l;
    uint32_t k, r;
    l.n = 0;
    ls(&l, "# end");
    lkv(&l, "steps", s->res.steps);
    lkv(&l, "now", (uint64_t)s->res.now_us);
    ls(&l, " state=");
    ls(&l, core_state_name(s->res.state));
    lkv(&l, "reported", s->res.reported);
    emit(s, &l);
    for (k = 1; k <= 13; k++) {
        l.n = 0;
        ls(&l, "# inv BI-");
        lu(&l, k);
        lkv(&l, "pass", s->res.inv[k][0]);
        lkv(&l, "fail", s->res.inv[k][1]);
        lkv(&l, "ne", s->res.inv[k][2]);
        if (s->res.inv[k][3]) /* S-24: printed only when not 0 (B1 traces unchanged) */
            lkv(&l, "pwu", s->res.inv[k][3]);
        for (r = 1; r < IR_N; r++)
            if (s->res.inv_reason[k][r])
                lkv(&l, IR_NAME[r], s->res.inv_reason[k][r]);
        emit(s, &l);
    }
    l.n = 0;
    ls(&l, "# inv total");
    lkv(&l, "pass", s->res.inv_pass);
    lkv(&l, "fail", s->res.inv_fail);
    lkv(&l, "ne", s->res.inv_ne);
    if (s->res.inv_pwu)
        lkv(&l, "pwu", s->res.inv_pwu);
    emit(s, &l);
}

int sim_run(sim_t *s, const char *scenario_id, const sim_setup_t *su, const core_manifest_t man[SIM_MF_COUNT],
            uint64_t seed, uint32_t policy, char *trace, size_t cap, sim_result_t *res)
{
    core_event_t ev;
    j_header_t h;
    size_t len = 0;
    uint32_t i, k;
    uint64_t b0, b1;
    int64_t limit;
    sim_item_t it;
    if (!s || !scenario_id || !su || !man || !trace || cap < 2u || !res || su->pset >= SIM_PS_COUNT ||
        su->mf >= SIM_MF_COUNT || su->model >= SIM_M_COUNT || su->nfault > SIM_FAULT_MAX ||
        policy > CORE_POLICY_READINESS_ONLY || su->adv > SIM_ADV_ALL) {
        if (res)
            res->err = SIM_E_ARG;
        if (trace && cap)
            trace[0] = '\0';
        return SIM_E_ARG;
    }
    zero(s, sizeof *s);
    s->su = *su;
    s->man = man[su->mf];
    s->seed = seed;
    s->policy = policy;
    s->terminal_at = -1;
    sim_rng_streams(seed, s->rng, SIM_NCOMP);
    if (su->adv) { /* S-39: the stream after the S-3 components; the S-3 streams are unchanged */
        sim_rng_t g[SIM_NCOMP + 1];
        sim_rng_streams(seed, g, SIM_NCOMP + 1);
        s->adv_rng = g[SIM_NCOMP];
        for (i = 0; i < CORE_NSIG_CAND + CORE_FN_MAX; i++)
            s->adv_prev_at[i] = -1;
    }
    s->cfg = cfg_example(policy);
    if (su->pset == SIM_PS_LKA)
        s->prof[s->nfn++] = prof_lka();
    else if (su->pset == SIM_PS_MIRROR)
        s->prof[s->nfn++] = prof_mirror();
    else {
        s->prof[s->nfn++] = prof_lka();
        s->prof[s->nfn++] = prof_mirror();
    }
    core_trace_begin(&s->tr, trace, cap);
    sim_q_init(&s->q);
    s->proxy.backend = SIM_BE_PREV; /* the previous version serves */
    s->mode = su->mode0 == CORE_MODE_PARKED ? CORE_MODE_PARKED : CORE_MODE_DRIVE;
    s->win_on = su->window && su->nfault > 0 &&
                (su->fault[0].kind == SIM_F_HB_STOP || su->fault[0].kind == SIM_F_HB_FREEZE ||
                 su->fault[0].kind == SIM_F_NEVER);
    s->res.win.checked = s->win_on;
    header(s, scenario_id);
    if (core_init(&s->st, SIM_TXID, s->nfn, s->prof, &s->cfg, 0) != CORE_OK) {
        fail(s, SIM_E_CONFIG);
        goto out;
    }
    s->core_alive = 1;
    core_trace_init_line_p(&s->tr, 0, SIM_TXID, s->nfn, policy);
    /* S-17: the journal header with a boot id from component 6 */
    b0 = sim_rng_next(&s->rng[SIM_C_BOOT]);
    b1 = sim_rng_next(&s->rng[SIM_C_BOOT]);
    for (i = 0; i < 8u; i++) {
        s->boot[i] = (uint8_t)(b0 >> (8u * i));
        s->boot[8u + i] = (uint8_t)(b1 >> (8u * i));
    }
    j_writer_init(&s->jw);
    j_sync_init(&s->js);
    h.policy_mode = policy;
    h.nfn = s->nfn;
    h.config_digest = j_config_digest(&s->cfg, s->prof, s->nfn);
    if (j_writer_header(&s->jw, &h, s->boot, 0, s->jbuf, SIM_J_MAX, &len) != J_OK) {
        fail(s, SIM_E_JOURNAL);
        goto out;
    }
    s->jlen = len;
    sync_start(s);
    /* time faults with an absolute time; the others are armed from the start */
    for (k = 0; k < su->nfault; k++) {
        uint32_t kd = su->fault[k].kind;
        if (kd == SIM_F_HB_STOP || kd == SIM_F_HB_FREEZE || kd == SIM_F_ALIVE_STOP || kd == SIM_F_MODE) {
            if (su->fault[k].anchor == SIM_AT_ABS) {
                s->fault_sched[k] = 1;
                push_internal(s, su->fault[k].at_us, IK_FAULT, k);
            }
        } else if (kd != SIM_F_JFAIL && kd != SIM_F_JSTALL)
            s->fault_on[k] = 1;
    }
    /* S-30: START at 1000 µs, the CHECK result 5 … 50 ms later; S-6 TICKs; generators with their phases */
    zero(&ev, sizeof ev);
    ev.type = CORE_EV_START;
    ev.manifest = s->man;
    push_event(s, 1000, &ev);
    push_internal(s, 1000 + draw(s, SIM_C_RUNTIME, 5000, 50000), IK_CHECK, 0);
    zero(&ev, sizeof ev);
    ev.type = CORE_EV_TICK;
    push_event(s, s->su.tick_us > 0 ? s->su.tick_us : SIM_TICK_US, &ev);
    for (i = 0; i < s->nfn; i++)
        push_internal(s, draw(s, SIM_C_EVIDENCE, 0, (int64_t)s->prof[i].period_us - 1), IK_GEN_FN, i);
    push_internal(s, draw(s, SIM_C_EVIDENCE, 0, CAND_PERIOD_US - 1), IK_GEN_CAND, 0);
    push_internal(s, 0, IK_GEN_MODE, 0);
    limit = su->limit_us > 0 ? su->limit_us : SIM_LIMIT_US;
    while (s->res.err == SIM_OK && s->core_alive) {
        if (s->tr.overflow) {
            fail(s, SIM_E_TRACE);
            break;
        }
        if (!sim_q_pop(&s->q, &it))
            break;
        if (s->terminal_at >= 0 && it.t > s->terminal_at + TAIL_US)
            break;
        if (it.t > limit || (su->max_steps && s->steps >= su->max_steps && !it.internal)) {
            if (!su->expect_limit)
                fail(s, SIM_E_LIMIT);
            break;
        }
        s->now = it.t;
        if (it.internal) {
            internal(s, &it);
            continue;
        }
        if (su->crash.point == SIM_CP_STEP && s->steps + 1u == su->crash.step) {
            crash(s, "step");
            break;
        }
        step(s, &it.ev);
    }
out:
    if (!s->res.crashed) {
        s->res.state = s->st.state;
        s->res.reported = s->st.report_done;
    }
    s->res.steps = s->steps;
    s->res.now_us = s->now;
    for (k = 1; k <= 13; k++) {
        s->res.inv_pass += s->res.inv[k][0];
        s->res.inv_fail += s->res.inv[k][1];
        s->res.inv_ne += s->res.inv[k][2];
        s->res.inv_pwu += s->res.inv[k][3];
    }
    if (s->win_on && !s->res.win.decision_us) { /* the window was armed but no rollback decision came */
        ln_t l;
        l.n = 0;
        ls(&l, "M ");
        fault_text(s, &l, &s->su.fault[0]);
        ls(&l, " decision_at=none result=OUTSIDE simulated clock, not a QNX measurement");
        emit(s, &l);
    }
    {
        uint32_t n = 0, st = 0, nrec = 0;
        while (n < s->nj && s->jend[n] <= s->jlen)
            n++;
        if (s->res.err == SIM_OK && s->jlen &&
            !sim_journal_check(s->jbuf, s->jlen, s->jrec, s->jstate, n, s->nfn,
                               s->res.crashed && s->su.crash.power, &st, &nrec))
            fail(s, SIM_E_JCHECK);
        else if (s->jlen)
            (void)sim_journal_check(s->jbuf, s->jlen, s->jrec, s->jstate, n, s->nfn, 1, &st, &nrec);
        s->res.jstatus = st;
        s->res.jrecords = nrec;
    }
    s->res.end_backend = s->proxy.backend;
    s->res.end_running = s->cand_running;
    footer(s);
    if (s->tr.overflow)
        fail(s, SIM_E_TRACE);
    s->res.digest = j_fnv1a64(J_FNV_BASIS, (const uint8_t *)trace, s->tr.len);
    *res = s->res;
    return (int)s->res.err;
}
