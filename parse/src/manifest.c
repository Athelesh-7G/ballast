/* parse/src/manifest.c: the manifest parser (docs/MANIFEST_FORMAT.md, M-1 … M-23).
 *
 * One schema-driven recursive-descent pass over the bytes. Every byte the parser looks at is first checked for its
 * encoding (M-4), so the first error in byte order wins (§7). Recursion follows the nesting, which M-7 bounds at 3.
 * No allocation, no I/O, no static mutable state; the only tables are const. */
#include "ballast_manifest.h"

/* ---------------------------------------------------------------- schema (§4, §5) */
enum { T_OBJ, T_STR, T_UINT, T_MODES, T_STAGES, T_CPUS };
enum { X_NONE, X_PATH, X_RUNAS };
enum { O_TOP, O_VERSION, O_PACKAGE, O_TARGET, O_REQUIRES, O_PLACEMENT, O_SECCTX, O_READINESS, O_POLICY };

typedef struct {
    const char *key;
    uint8_t type, sub, special;
    size_t off; /* offset of the target field in mf_manifest_t (T_STR, T_UINT) */
    uint32_t lo, hi;
} fld_t;

typedef struct {
    const fld_t *f;
    uint32_t n;
} obj_t;

#define S_(k, m, x) {k, T_STR, 0, x, offsetof(mf_manifest_t, m), 0u, 0u}
#define U_(k, m, l, h, x) {k, T_UINT, 0, x, offsetof(mf_manifest_t, m), l, h}
#define O_(k, o) {k, T_OBJ, o, X_NONE, 0, 0u, 0u}
#define A_(k, t) {k, t, 0, X_NONE, 0, 0u, 0u}
#define MS 1000000u
#define MMS 1000000000u

static const fld_t F_TOP[] = {S_("update_id", update_id, X_NONE), S_("service", service, X_NONE),
                              O_("version", O_VERSION),            O_("package", O_PACKAGE),
                              O_("target", O_TARGET),              O_("requires", O_REQUIRES),
                              O_("placement", O_PLACEMENT),        O_("readiness", O_READINESS),
                              O_("policy", O_POLICY)};
static const fld_t F_VERSION[] = {S_("from", version_from, X_NONE), S_("to", version_to, X_NONE)};
static const fld_t F_PACKAGE[] = {S_("file", pkg_file, X_NONE), S_("sha256", pkg_sha256, X_NONE),
                                  S_("image_ref", image_ref, X_NONE)};
static const fld_t F_TARGET[] = {S_("ecu_id", ecu_id, X_NONE), S_("arch", arch, X_NONE), S_("qnx", qnx, X_NONE),
                                 S_("baseline", baseline, X_NONE)};
static const fld_t F_REQUIRES[] = {S_("running_version", running_version, X_NONE), A_("vehicle_mode", T_MODES)};
static const fld_t F_PLACEMENT[] = {A_("cpu_affinity", T_CPUS),
                                    U_("priority_cap", priority_cap, 1u, MF_PRIORITY_CAP_MAX, X_NONE),
                                    O_("security_context", O_SECCTX)};
static const fld_t F_SECCTX[] = {U_("run_as_user", run_as_user, 0u, 0xFFFFFFFFu, X_RUNAS),
                                 U_("run_as_group", run_as_group, 0u, 0xFFFFFFFFu, X_RUNAS)};
static const fld_t F_READINESS[] = {U_("port", port, 1u, 65535u, X_NONE), S_("path", path, X_PATH),
                                    U_("probe_timeout_ms", probe_timeout_ms, 1u, MMS, X_NONE),
                                    U_("readiness_timeout_s", readiness_timeout_s, 1u, MS, X_NONE)};
static const fld_t F_POLICY[] = {U_("window_ms", window_ms, 1u, MMS, X_NONE),
                                 U_("precondition_timeout_s", precondition_timeout_s, 1u, MS, X_NONE),
                                 A_("precondition_recheck", T_STAGES),
                                 U_("hold_down_s", hold_down_s, 0u, MS, X_NONE),
                                 U_("rollback_window_s", rollback_window_s, 0u, MS, X_NONE),
                                 U_("evidence_timeout_s", evidence_timeout_s, 1u, MS, X_NONE),
                                 U_("watch_evidence_timeout_s", watch_evidence_timeout_s, 1u, MS, X_NONE)};
#define NF(a) (uint32_t)(sizeof(a) / sizeof((a)[0]))
static const obj_t OBJS[] = {{F_TOP, NF(F_TOP)},           {F_VERSION, NF(F_VERSION)},
                             {F_PACKAGE, NF(F_PACKAGE)},   {F_TARGET, NF(F_TARGET)},
                             {F_REQUIRES, NF(F_REQUIRES)}, {F_PLACEMENT, NF(F_PLACEMENT)},
                             {F_SECCTX, NF(F_SECCTX)},     {F_READINESS, NF(F_READINESS)},
                             {F_POLICY, NF(F_POLICY)}};
#define N_OBJS (sizeof OBJS / sizeof OBJS[0])

static const char PH_FILE[] = "@PACKAGE_FILE@";
static const char PH_SHA[] = "@PACKAGE_SHA256@";

/* ---------------------------------------------------------------- small pure helpers */
static int str_eq(const char *a, const char *b)
{
    size_t i;
    for (i = 0; a[i] && a[i] == b[i]; i++) {
    }
    return a[i] == b[i];
}
static size_t str_len_max(const char *s, size_t cap) /* cap if no NUL within cap bytes */
{
    size_t i;
    for (i = 0; i < cap && s[i]; i++) {
    }
    return i;
}
static void zero(void *p, size_t n)
{
    unsigned char *c = (unsigned char *)p;
    size_t i;
    for (i = 0; i < n; i++)
        c[i] = 0;
}
static int is_digit(uint8_t c) { return c >= '0' && c <= '9'; }

/* M-19: both placeholders, or a bare *.tar name and 64 lowercase hex */
static int package_ok(const char *file, const char *sha)
{
    size_t lf = str_len_max(file, MF_STR_MAX + 1u), ls = str_len_max(sha, MF_STR_MAX + 1u), i;
    if (str_eq(file, PH_FILE) && str_eq(sha, PH_SHA))
        return 1;
    if (lf < 4u || lf > MF_STR_MAX || !(file[lf - 4] == '.' && file[lf - 3] == 't' && file[lf - 2] == 'a' &&
                                         file[lf - 1] == 'r'))
        return 0;
    for (i = 0; i < lf; i++)
        if (file[i] == '/')
            return 0;
    if (ls != 64u)
        return 0;
    for (i = 0; i < ls; i++)
        if (!((sha[i] >= '0' && sha[i] <= '9') || (sha[i] >= 'a' && sha[i] <= 'f')))
            return 0;
    return 1;
}
/* M-21 */
static int migration_ok(const mf_manifest_t *m)
{
    if (!str_eq(m->version_to, "2.0.0"))
        return 1;
    return str_eq(m->version_from, "1.4.0") && str_eq(m->running_version, "1.4.0") && m->mode_mask == 2u;
}
static int cpu_ok(uint32_t cpu, uint32_t mask) { return cpu < 32u && ((mask >> cpu) & 1u) != 0u; }
static int uint_err(const fld_t *f, uint32_t v)
{
    if (v < f->lo || v > f->hi)
        return MF_E_RANGE;
    if (f->special == X_RUNAS && v != MF_RUN_AS)
        return MF_E_RUN_AS;
    return MF_OK;
}

/* ---------------------------------------------------------------- the parser */
typedef struct {
    const uint8_t *b;
    size_t n, p;
    int err;
    size_t eoff;
    uint32_t cpus;
    mf_manifest_t *out;
} ps_t;

static int fail(ps_t *s, int code, size_t at)
{
    if (s->err == MF_OK) {
        s->err = code;
        s->eoff = at;
    }
    return 0;
}
/* M-4 at offset i */
static int enc_ok(ps_t *s, size_t i)
{
    uint8_t c = s->b[i];
    if (c >= 0x80u)
        return fail(s, MF_E_NON_ASCII, i);
    if ((c < 0x20u && c != 0x09u && c != 0x0Au && c != 0x0Du) || c == 0x7Fu)
        return fail(s, MF_E_CTRL, i);
    return 1;
}
/* 1: a valid byte in *c; 0: end of input (no error); -1: encoding error */
static int peek(ps_t *s, uint8_t *c)
{
    if (s->p >= s->n)
        return 0;
    if (!enc_ok(s, s->p))
        return -1;
    *c = s->b[s->p];
    return 1;
}
static int skip_ws(ps_t *s)
{
    uint8_t c = 0;
    int r;
    while ((r = peek(s, &c)) == 1 && (c == ' ' || c == '\t' || c == '\n' || c == '\r'))
        s->p++;
    return r >= 0;
}
/* the byte after whitespace must be `want` (consumed) */
static int expect(ps_t *s, uint8_t want)
{
    uint8_t c = 0;
    int r;
    if (!skip_ws(s))
        return 0;
    r = peek(s, &c);
    if (r < 0)
        return 0;
    if (r == 0 || c != want)
        return fail(s, MF_E_SYNTAX, s->p);
    s->p++;
    return 1;
}
/* M-5, M-8: a string at s->p (which is '"'); copied into dst[MF_STR_MAX + 1] */
static int pstr(ps_t *s, char *dst, size_t *len)
{
    size_t k = 0;
    s->p++;
    for (;;) {
        uint8_t c;
        if (s->p >= s->n)
            return fail(s, MF_E_SYNTAX, s->n);
        if (!enc_ok(s, s->p))
            return 0;
        c = s->b[s->p];
        if (c == '"')
            break;
        if (c == '\\')
            return fail(s, MF_E_ESCAPE, s->p);
        if (c < 0x20u)
            return fail(s, MF_E_SYNTAX, s->p); /* TAB, LF, CR inside a string */
        if (k >= MF_STR_MAX)
            return fail(s, MF_E_STR_LONG, s->p);
        dst[k++] = (char)c;
        s->p++;
    }
    dst[k] = '\0';
    s->p++;
    *len = k;
    return 1;
}
/* M-5, M-9: an unsigned integer at s->p (a digit) */
static int puint(ps_t *s, uint32_t *v)
{
    size_t start = s->p;
    uint64_t x = 0;
    if (s->b[s->p] == '0') {
        s->p++;
        if (s->p < s->n && is_digit(s->b[s->p]))
            return fail(s, MF_E_NUM, s->p); /* leading zero */
    } else {
        while (s->p < s->n && is_digit(s->b[s->p])) {
            x = x * 10u + (uint64_t)(s->b[s->p] - '0');
            if (x > 0xFFFFFFFFu)
                return fail(s, MF_E_NUM_RANGE, start);
            s->p++;
        }
    }
    if (s->p < s->n && (s->b[s->p] == '.' || s->b[s->p] == 'e' || s->b[s->p] == 'E'))
        return fail(s, MF_E_NUM, s->p);
    *v = (uint32_t)x;
    return 1;
}
/* a value that is not a string, number or container: M-5 codes */
static int bad_start(ps_t *s, uint8_t c)
{
    if (c == '-')
        return fail(s, MF_E_NUM, s->p);
    if (c == 't' || c == 'f' || c == 'n' || c == 'N' || c == 'I')
        return fail(s, MF_E_LITERAL, s->p);
    return fail(s, MF_E_SYNTAX, s->p);
}

static int pobject(ps_t *s, uint32_t oi, uint32_t depth);

/* M-10, M-16, M-17: an array at s->p (which is '['), at nesting depth `depth` */
static int parray(ps_t *s, const fld_t *f, uint32_t depth)
{
    size_t start = s->p;
    uint32_t count = 0, mask = 0, cpu = 0;
    uint8_t c = 0;
    int r;
    s->p++;
    if (!skip_ws(s))
        return 0;
    if ((r = peek(s, &c)) < 0)
        return 0;
    if (r == 1 && c == ']') {
        s->p++;
    } else {
        for (;;) {
            size_t es;
            if (!skip_ws(s) || (r = peek(s, &c)) < 0)
                return 0;
            es = s->p;
            if (r == 0)
                return fail(s, MF_E_SYNTAX, s->n);
            if (count == MF_ARRAY_MAX)
                return fail(s, MF_E_ARRAY_LONG, es);
            if (c == '{' || c == '[')
                return fail(s, depth + 1u > MF_DEPTH_MAX ? MF_E_DEPTH : MF_E_TYPE, es);
            if (c == '"') {
                char e[MF_STR_MAX + 1];
                size_t el;
                uint32_t bit;
                if (f->type == T_CPUS)
                    return fail(s, MF_E_TYPE, es);
                if (!pstr(s, e, &el))
                    return 0;
                if (f->type == T_MODES) {
                    bit = str_eq(e, "PARKED") ? 2u : str_eq(e, "DRIVE") ? 4u : 0u;
                    if (bit == 0u || (mask & bit))
                        return fail(s, MF_E_MODE, es);
                } else {
                    bit = str_eq(e, "START") ? 1u : str_eq(e, "PROMOTE") ? 2u : 0u;
                    if (bit == 0u || (mask & bit))
                        return fail(s, MF_E_RECHECK, es);
                }
                mask |= bit;
            } else if (is_digit(c)) {
                uint32_t v = 0;
                if (f->type != T_CPUS)
                    return fail(s, MF_E_TYPE, es);
                if (!puint(s, &v))
                    return 0;
                if (count == 0u)
                    cpu = v;
            } else {
                return bad_start(s, c);
            }
            count++;
            if (!skip_ws(s) || (r = peek(s, &c)) < 0)
                return 0;
            if (r == 0)
                return fail(s, MF_E_SYNTAX, s->n);
            if (c == ']') {
                s->p++;
                break;
            }
            if (c != ',')
                return fail(s, MF_E_SYNTAX, s->p);
            s->p++;
            if (!skip_ws(s) || (r = peek(s, &c)) < 0)
                return 0;
            if (r == 1 && c == ']')
                return fail(s, MF_E_SYNTAX, s->p); /* trailing comma */
        }
    }
    if (f->type == T_MODES) {
        if (count == 0u)
            return fail(s, MF_E_MODE, start);
        s->out->mode_mask = mask;
    } else if (f->type == T_STAGES) {
        s->out->recheck_mask = mask;
    } else {
        if (count != 1u || !cpu_ok(cpu, s->cpus))
            return fail(s, MF_E_CPU, start);
        s->out->cpu_affinity = cpu;
    }
    return 1;
}

/* M-13 … M-20: the value of field f, inside an object at depth `depth` */
static int pvalue(ps_t *s, const fld_t *f, uint32_t depth)
{
    uint8_t c = 0;
    int r = peek(s, &c);
    size_t vs = s->p;
    if (r < 0)
        return 0;
    if (r == 0)
        return fail(s, MF_E_SYNTAX, s->n);
    if (c == '{' || c == '[') {
        if (depth + 1u > MF_DEPTH_MAX)
            return fail(s, MF_E_DEPTH, vs);
        if (c == '{' && f->type == T_OBJ)
            return pobject(s, f->sub, depth + 1u);
        if (c == '[' && (f->type == T_MODES || f->type == T_STAGES || f->type == T_CPUS))
            return parray(s, f, depth + 1u);
        return fail(s, MF_E_TYPE, vs);
    }
    if (c == '"') {
        char *dst = (char *)s->out + f->off;
        size_t len = 0;
        if (f->type != T_STR)
            return fail(s, MF_E_TYPE, vs);
        if (!pstr(s, dst, &len))
            return 0;
        if (len == 0u)
            return fail(s, MF_E_EMPTY_STR, vs);
        if (f->special == X_PATH && dst[0] != '/')
            return fail(s, MF_E_PATH, vs);
        return 1;
    }
    if (is_digit(c)) {
        uint32_t v = 0;
        int e;
        if (f->type != T_UINT)
            return fail(s, MF_E_TYPE, vs);
        if (!puint(s, &v))
            return 0;
        if ((e = uint_err(f, v)) != MF_OK)
            return fail(s, e, vs);
        *(uint32_t *)(void *)((char *)s->out + f->off) = v;
        return 1;
    }
    return bad_start(s, c);
}

/* M-11, M-12: an object at s->p (which is '{') */
static int pobject(ps_t *s, uint32_t oi, uint32_t depth)
{
    const obj_t *o = &OBJS[oi];
    uint32_t seen = 0, all = (1u << o->n) - 1u, i;
    uint8_t c = 0;
    int r;
    size_t close;
    s->p++;
    if (!skip_ws(s) || (r = peek(s, &c)) < 0)
        return 0;
    if (r == 1 && c == '}') {
        close = s->p;
    } else {
        for (;;) {
            char key[MF_STR_MAX + 1];
            size_t ks, kl;
            if (!skip_ws(s) || (r = peek(s, &c)) < 0)
                return 0;
            ks = s->p;
            if (r == 0)
                return fail(s, MF_E_SYNTAX, s->n);
            if (c != '"')
                return fail(s, MF_E_SYNTAX, ks);
            if (!pstr(s, key, &kl))
                return 0;
            for (i = 0; i < o->n && !str_eq(key, o->f[i].key); i++) {
            }
            if (i == o->n)
                return fail(s, MF_E_UNKNOWN_KEY, ks);
            if (seen & (1u << i))
                return fail(s, MF_E_DUP_KEY, ks);
            seen |= 1u << i;
            if (!expect(s, ':') || !skip_ws(s) || !pvalue(s, &o->f[i], depth) || !skip_ws(s))
                return 0;
            if ((r = peek(s, &c)) < 0)
                return 0;
            if (r == 0)
                return fail(s, MF_E_SYNTAX, s->n);
            if (c == '}') {
                close = s->p;
                break;
            }
            if (c != ',')
                return fail(s, MF_E_SYNTAX, s->p);
            s->p++;
        }
    }
    if (seen != all)
        return fail(s, MF_E_MISSING_KEY, close);
    if (oi == O_PACKAGE && !package_ok(s->out->pkg_file, s->out->pkg_sha256))
        return fail(s, MF_E_PACKAGE, close);
    s->p = close + 1u;
    return 1;
}

int mf_parse(const uint8_t *buf, size_t len, uint32_t allowed_cpu_mask, mf_manifest_t *out, size_t *err_off)
{
    ps_t s;
    uint8_t c = 0;
    int r;
    if (!out || !buf) {
        if (err_off)
            *err_off = 0;
        if (out)
            zero(out, sizeof *out);
        return MF_E_ARG;
    }
    zero(out, sizeof *out);
    s.b = buf;
    s.n = len;
    s.p = 0;
    s.err = MF_OK;
    s.eoff = 0;
    s.cpus = allowed_cpu_mask;
    s.out = out;
    if (len == 0u)
        fail(&s, MF_E_EMPTY, 0);
    else if (len > MF_INPUT_MAX)
        fail(&s, MF_E_TOO_LONG, MF_INPUT_MAX);
    else if (skip_ws(&s) && (r = peek(&s, &c)) >= 0) {
        if (r == 0)
            fail(&s, MF_E_SYNTAX, s.n);
        else if (c == '{') {
            if (pobject(&s, O_TOP, 1u) && skip_ws(&s) && (r = peek(&s, &c)) >= 0) {
                if (r == 1)
                    fail(&s, MF_E_TRAILING, s.p);
                else if (!migration_ok(out))
                    fail(&s, MF_E_MIGRATION, s.n);
            }
        } else if (c == '[' || c == '"' || is_digit(c))
            fail(&s, MF_E_TYPE, s.p);
        else
            bad_start(&s, c);
    }
    if (s.err != MF_OK) {
        zero(out, sizeof *out);
        if (err_off)
            *err_off = s.eoff;
        return s.err;
    }
    if (err_off)
        *err_off = 0;
    return MF_OK;
}

/* ---------------------------------------------------------------- M-23 re-validation */
static int str_err(const char *v)
{
    size_t i, l = str_len_max(v, MF_STR_MAX + 1u);
    if (l > MF_STR_MAX)
        return MF_E_STR_LONG;
    if (l == 0u)
        return MF_E_EMPTY_STR;
    for (i = 0; i < l; i++) {
        uint8_t c = (uint8_t)v[i];
        if (c >= 0x80u)
            return MF_E_NON_ASCII;
        if (c < 0x20u || c == 0x7Fu)
            return MF_E_CTRL;
        if (c == '\\')
            return MF_E_ESCAPE;
        if (c == '"')
            return MF_E_SYNTAX;
    }
    return MF_OK;
}

int mf_recheck(const mf_manifest_t *m, uint32_t allowed_cpu_mask)
{
    uint32_t oi, i;
    int e;
    if (!m)
        return MF_E_ARG;
    for (oi = 0; oi < N_OBJS; oi++) {
        for (i = 0; i < OBJS[oi].n; i++) {
            const fld_t *f = &OBJS[oi].f[i];
            if (f->type == T_STR) {
                const char *v = (const char *)m + f->off;
                if ((e = str_err(v)) != MF_OK)
                    return e;
                if (f->special == X_PATH && v[0] != '/')
                    return MF_E_PATH;
            } else if (f->type == T_UINT) {
                if ((e = uint_err(f, *(const uint32_t *)(const void *)((const char *)m + f->off))) != MF_OK)
                    return e;
            }
        }
    }
    if (m->mode_mask != 2u && m->mode_mask != 4u && m->mode_mask != 6u)
        return MF_E_MODE;
    if (m->recheck_mask > 3u)
        return MF_E_RECHECK;
    if (!cpu_ok(m->cpu_affinity, allowed_cpu_mask))
        return MF_E_CPU;
    if (!package_ok(m->pkg_file, m->pkg_sha256))
        return MF_E_PACKAGE;
    if (!migration_ok(m))
        return MF_E_MIGRATION;
    return MF_OK;
}

/* ---------------------------------------------------------------- M-22 conversion */
static int lookup(const char *s, const mf_id_t *ids, size_t n, uint32_t *id)
{
    size_t i;
    for (i = 0; i < n; i++)
        if (ids[i].str && str_eq(s, ids[i].str)) {
            *id = ids[i].id;
            return 1;
        }
    return 0;
}

int mf_to_core(const mf_manifest_t *m, const mf_id_t *ids, size_t n_ids, core_manifest_t *out)
{
    core_manifest_t c;
    if (!out)
        return MF_E_ARG;
    zero(out, sizeof *out);
    if (!m || !ids)
        return MF_E_ARG;
    zero(&c, sizeof c);
    if (!lookup(m->update_id, ids, n_ids, &c.update_id) || !lookup(m->version_from, ids, n_ids, &c.version_from) ||
        !lookup(m->version_to, ids, n_ids, &c.version_to) ||
        !lookup(m->running_version, ids, n_ids, &c.running_version))
        return MF_E_ID;
    c.allowed_modes = m->mode_mask;
    c.cpu_affinity = m->cpu_affinity;
    c.priority_cap = m->priority_cap;
    c.recheck = m->recheck_mask;
    c.window_ms = m->window_ms;
    c.precondition_timeout_s = m->precondition_timeout_s;
    c.hold_down_s = m->hold_down_s;
    c.rollback_window_s = m->rollback_window_s;
    c.evidence_timeout_s = m->evidence_timeout_s;
    c.watch_evidence_timeout_s = m->watch_evidence_timeout_s;
    c.probe_timeout_ms = m->probe_timeout_ms;
    c.readiness_timeout_s = m->readiness_timeout_s;
    *out = c;
    return MF_OK;
}

/* ---------------------------------------------------------------- names (§8) */
static const char *const ERR_NAMES[] = {
    "MF_OK",          "MF_E_EMPTY",       "MF_E_TOO_LONG",    "MF_E_NON_ASCII", "MF_E_CTRL",       "MF_E_SYNTAX",
    "MF_E_LITERAL",   "MF_E_NUM",         "MF_E_ESCAPE",      "MF_E_TRAILING",  "MF_E_DEPTH",      "MF_E_TYPE",
    "MF_E_STR_LONG",  "MF_E_NUM_RANGE",   "MF_E_ARRAY_LONG",  "MF_E_DUP_KEY",   "MF_E_UNKNOWN_KEY", "MF_E_MISSING_KEY",
    "MF_E_RANGE",     "MF_E_EMPTY_STR",   "MF_E_PATH",        "MF_E_RECHECK",   "MF_E_MODE",       "MF_E_CPU",
    "MF_E_RUN_AS",    "MF_E_PACKAGE",     "MF_E_MIGRATION",   "MF_E_ID",        "MF_E_ARG"};
static const char *const ERR_CLASSES[] = {
    "accept", "SIZE",  "SIZE",  "ENCODING", "ENCODING", "SYNTAX", "SYNTAX", "SYNTAX", "SYNTAX", "SYNTAX",
    "TYPE",   "TYPE",  "LIMIT", "LIMIT",    "LIMIT",    "KEY",    "KEY",    "KEY",    "RANGE",  "VALUE",
    "VALUE",  "VALUE", "MODE",  "CPU",      "RUN_AS",   "PACKAGE", "MIGRATION", "ID", "ARG"};
typedef char err_names_complete[(sizeof ERR_NAMES / sizeof ERR_NAMES[0]) == MF_E_COUNT ? 1 : -1];
typedef char err_classes_complete[(sizeof ERR_CLASSES / sizeof ERR_CLASSES[0]) == MF_E_COUNT ? 1 : -1];

const char *mf_err_name(int err) { return err >= 0 && err < MF_E_COUNT ? ERR_NAMES[err] : "?"; }
const char *mf_err_class(int err) { return err >= 0 && err < MF_E_COUNT ? ERR_CLASSES[err] : "?"; }
