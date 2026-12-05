/* tests/fuzz/fuzz.c: seeded mutation fuzzer for the manifest parser and the journal reader (B2 Task 6; docs/FUZZ.md).
 *
 *   fuzz [--target manifest|journal|all] [--seed N | --seeds A..B] [--iters N] [--templates DIR] [--replay DIR]
 *        [--corpus-out DIR] [--fail-dir DIR] [--time-limit-ms N] [--selftest-oracle | --selftest-crash]
 *
 * Inputs come only from the simulator PRNG (sim/include/sim_prng.h; xoshiro256** seeded by splitmix64): for seed s the
 * manifest target draws from stream 0 and the journal target from stream 1 of sim_rng_streams(s), so a seed gives
 * the same inputs on every host. Every input is copied into a heap buffer of exactly its length, so ASan reports
 * any read outside it. On an oracle failure, or on a crash (sanitizer death callback, fatal signal), the input is
 * written to <fail-dir>/fuzz-fail-<target>-s<seed>-i<iter>.hex (two '#' lines, then hex) and the harness exits 1
 * (oracle) or 128 + the signal number (crash; a sanitizer report ends in SIGABRT, so 134). Exit 2: usage error.
 * The last line of a run is "# fuzz: ..." with counts and an FNV-1a digest of every outcome (equal for equal
 * arguments). A host tool, not part of the pure modules. */
#define _POSIX_C_SOURCE 200809L
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "ballast_journal.h"
#include "ballast_manifest.h"
#include "sim_prng.h"

#define BUF_MAX 8192u
#define TPL_MAX 16
#define JSEED_MAX 8
#define RECS_MAX (BUF_MAX / J_REC_MIN + 2u)
#define CPU_MASK 0xAu /* allowed candidate CPUs {1, 3}: the default of parse/tools/mfcheck.c (config/functions.json) */
#define CORPUS_BUDGET 100000u /* bytes of hex text, both targets together (Prompt 19 Task 6: < 100 KB) */

enum { T_MANIFEST = 0, T_JOURNAL = 1 };
static const char *const TNAME[2] = {"manifest", "journal"};

/* ---- failure reporting (the crash path is async-signal-safe: open/write only) ---- */
static const char *fail_dir = "results/logs";
static int cur_target = -1;
static uint64_t cur_seed, cur_iter;
static uint8_t *cur_buf;
static size_t cur_len;

static size_t fmt_u64(char *p, uint64_t v)
{
    char t[24];
    size_t n = 0, i;
    do {
        t[n++] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    } while (v);
    for (i = 0; i < n; i++)
        p[i] = t[n - 1 - i];
    return n;
}
static size_t put_s(char *p, const char *s)
{
    size_t n = 0;
    while (s[n]) {
        p[n] = s[n];
        n++;
    }
    return n;
}
static void dump_input(const char *oracle)
{
    static char path[1024], line[160];
    static const char hx[] = "0123456789abcdef";
    size_t n = 0, i, k;
    int fd;
    if (cur_target < 0 || strlen(fail_dir) > 900)
        return;
    n += put_s(path + n, fail_dir);
    n += put_s(path + n, "/fuzz-fail-");
    n += put_s(path + n, TNAME[cur_target]);
    n += put_s(path + n, "-s");
    n += fmt_u64(path + n, cur_seed);
    n += put_s(path + n, "-i");
    n += fmt_u64(path + n, cur_iter);
    n += put_s(path + n, ".hex");
    path[n] = '\0';
    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0)
        return;
    n = put_s(line, "# ballast fuzz failure (B2 Task 6)\n# target=");
    n += put_s(line + n, TNAME[cur_target]);
    n += put_s(line + n, " seed=");
    n += fmt_u64(line + n, cur_seed);
    n += put_s(line + n, " iter=");
    n += fmt_u64(line + n, cur_iter);
    n += put_s(line + n, " oracle=");
    for (i = 0; oracle[i] && n < 150; i++)
        line[n++] = oracle[i];
    line[n++] = '\n';
    if (write(fd, line, n) < 0) {
        close(fd);
        return;
    }
    for (i = 0; cur_buf && i < cur_len; i += 64) {
        n = 0;
        for (k = i; k < cur_len && k < i + 64; k++) {
            line[n++] = hx[cur_buf[k] >> 4];
            line[n++] = hx[cur_buf[k] & 15u];
        }
        line[n++] = '\n';
        if (write(fd, line, n) < 0)
            break;
    }
    if (cur_len == 0 && write(fd, "\n", 1) < 0) {
        close(fd);
        return;
    }
    close(fd);
}
/* write the input, then exit 128 + sig (async-signal-safe) instead of re-raising: the failure is reported by the
 * exit status and the hex file, and no core file or crash report is left behind */
static void on_signal(int sig)
{
    dump_input("crash");
    _exit(128 + sig);
}
#if defined(__SANITIZE_ADDRESS__)
/* ASan's death callback runs before it exits; UBSan (-fno-sanitize-recover) exits without it. Both are told to
 * abort() instead of exiting, so the SIGABRT handler above writes the input on either path. */
void __sanitizer_set_death_callback(void (*callback)(void));
const char *__asan_default_options(void);
const char *__ubsan_default_options(void);
const char *__asan_default_options(void) { return "abort_on_error=1"; }
const char *__ubsan_default_options(void) { return "abort_on_error=1:print_stacktrace=1"; }
static void on_sanitizer_death(void) { dump_input("crash"); }
#endif

static int oracle_fail(const char *what)
{
    fprintf(stdout, "FAIL target=%s seed=%llu iter=%llu oracle=%s (input written to %s)\n", TNAME[cur_target],
            (unsigned long long)cur_seed, (unsigned long long)cur_iter, what, fail_dir);
    dump_input(what);
    return 1;
}

/* ---- an independent CRC-32C (table-driven; the reader's is bitwise) ---- */
static uint32_t crc_tab[256];
static void crc_init(void)
{
    uint32_t i, c;
    int k;
    for (i = 0; i < 256; i++) {
        c = i;
        for (k = 0; k < 8; k++)
            c = (c & 1u) ? (c >> 1) ^ 0x82F63B78u : c >> 1;
        crc_tab[i] = c;
    }
}
static uint32_t crc_ref(const uint8_t *p, size_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    size_t i;
    for (i = 0; i < n; i++)
        c = crc_tab[(c ^ p[i]) & 0xFFu] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}
static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static void wr32(uint8_t *p, uint32_t v)
{
    int i;
    for (i = 0; i < 4; i++)
        p[i] = (uint8_t)(v >> (8 * i));
}

/* ---- seeds ---- */
typedef struct {
    uint8_t b[BUF_MAX];
    size_t n;
} input_t;
static input_t TPL[TPL_MAX];
static int ntpl;
static input_t JS[JSEED_MAX];
static int njs;

static int cmp_str(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

static int load_templates(const char *dir)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    char *names[TPL_MAX];
    int n = 0, i;
    if (!d) {
        fprintf(stderr, "fuzz: cannot open %s: %s\n", dir, strerror(errno));
        return -1;
    }
    while ((e = readdir(d)) != NULL) {
        size_t L = strlen(e->d_name);
        if (L > 5 && strcmp(e->d_name + L - 5, ".json") == 0 && n < TPL_MAX)
            names[n++] = strdup(e->d_name);
    }
    closedir(d);
    qsort(names, (size_t)n, sizeof names[0], cmp_str); /* readdir order is not deterministic */
    for (i = 0; i < n; i++) {
        char path[1024];
        FILE *f;
        snprintf(path, sizeof path, "%s/%s", dir, names[i]);
        f = fopen(path, "rb");
        if (!f) {
            fprintf(stderr, "fuzz: cannot open %s\n", path);
            return -1;
        }
        TPL[i].n = fread(TPL[i].b, 1, BUF_MAX, f);
        fclose(f);
        free(names[i]);
    }
    ntpl = n;
    return n;
}

static const uint8_t BOOT_A[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
static const uint8_t BOOT_B[16] = {0xB1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 0xC0};

static core_jrec_t jr(uint32_t type, uint32_t name, uint32_t txid, uint32_t rec)
{
    core_jrec_t j;
    memset(&j, 0, sizeof j);
    j.type = type;
    j.name = name;
    j.txid = txid;
    j.rec = rec;
    j.fn = CORE_NONE;
    if (type == CORE_J_INTENT || type == CORE_J_DONE)
        j.kind = name;
    return j;
}
static int jadd(j_writer_t *w, input_t *x, core_jrec_t j, uint32_t state, const uint8_t *boot, int64_t ts)
{
    size_t n = 0;
    if (j_writer_entry(w, &j, state, boot, ts, x->b + x->n, BUF_MAX - x->n, &n) != J_OK)
        return -1;
    x->n += n;
    return 0;
}
static int jhdr(j_writer_t *w, input_t *x, uint32_t policy, uint32_t nfn)
{
    j_header_t h;
    size_t n = 0;
    h.policy_mode = policy;
    h.nfn = nfn;
    h.config_digest = UINT64_C(0x1122334455667788);
    j_writer_init(w);
    x->n = 0;
    if (j_writer_header(w, &h, BOOT_A, 1000, x->b, BUF_MAX, &n) != J_OK)
        return -1;
    x->n = n;
    return 0;
}
/* valid journals covering every record type, both policies, nfn 0, 1 and 4, two transactions and a boot change */
static int build_journal_seeds(void)
{
    j_writer_t w;
    core_jrec_t j;
    int e = 0;
    uint32_t i;
    /* 0: a rolled-back transaction (nfn 1) */
    e |= jhdr(&w, &JS[0], CORE_POLICY_FULL, 1);
    j = jr(CORE_J_DECISION, CORE_D_UPDATE_REQUEST, 7, 1);
    j.u1 = 42;
    j.u2 = 140;
    j.u3 = 150;
    e |= jadd(&w, &JS[0], j, CORE_CHECK, BOOT_A, 1000);
    j = jr(CORE_J_DECISION, CORE_D_CHECK_PASSED, 7, 2);
    j.u1 = CORE_MODE_DRIVE;
    j.u2 = 5;
    e |= jadd(&w, &JS[0], j, CORE_IMPORT, BOOT_A, 2000);
    j = jr(CORE_J_INTENT, CORE_K_IMPORT, 7, 3);
    j.aid = 1;
    e |= jadd(&w, &JS[0], j, CORE_IMPORT, BOOT_A, 2000);
    j = jr(CORE_J_DONE, CORE_K_IMPORT, 7, 4);
    j.aid = 1;
    e |= jadd(&w, &JS[0], j, CORE_STAGE, BOOT_A, 4000);
    j = jr(CORE_J_HOLD, CORE_H_UNKNOWN, 7, 5);
    j.what_cls = CORE_WHAT_SIG;
    j.what = CORE_SIG_FN;
    j.fn = 0;
    j.reason = CORE_R_AWAITING_FIRST_SAMPLE;
    e |= jadd(&w, &JS[0], j, CORE_VALIDATE, BOOT_A, 11000);
    j = jr(CORE_J_DECISION, CORE_D_PROMOTE, 7, 6);
    j.dur_us = 1000000;
    j.nfn = 1;
    j.win[0][2] = 20;
    e |= jadd(&w, &JS[0], j, CORE_PROMOTE, BOOT_A, 1020000);
    j = jr(CORE_J_INTENT, CORE_K_ROUTE_SWITCH, 7, 7);
    j.aid = 4;
    e |= jadd(&w, &JS[0], j, CORE_PROMOTE, BOOT_A, 1020000);
    j = jr(CORE_J_DECISION, CORE_D_ROLLBACK, 7, 8);
    j.reason = CORE_R_CANDIDATE_CRASH;
    j.what_cls = CORE_WHAT_SIG;
    j.what = CORE_SIG_ALIVE;
    j.m1 = -7;
    j.contain = CORE_CT_PENDING;
    j.route = CORE_RT_PENDING;
    j.stop = CORE_SP_PENDING;
    e |= jadd(&w, &JS[0], j, CORE_ROLLBACK, BOOT_A, 1150000);
    j = jr(CORE_J_DECISION, CORE_D_TERMINAL, 7, 9);
    j.outcome = CORE_ATTENTION;
    j.route = CORE_RT_TIMEOUT;
    j.route_short = CORE_CAUSE_TIMEOUT;
    j.left = 3;
    j.ignored = 3;
    e |= jadd(&w, &JS[0], j, CORE_ATTENTION, BOOT_A, 1350000);
    j = jr(CORE_J_NOTE, CORE_N_JOURNAL_FAILED, 7, 10);
    j.ref = 9;
    e |= jadd(&w, &JS[0], j, CORE_ATTENTION, BOOT_A, 1350000);
    /* 1: readiness_only, nfn 4: promote with 4 windows, commit, then a new transaction after a reboot */
    e |= jhdr(&w, &JS[1], CORE_POLICY_READINESS_ONLY, 4);
    j = jr(CORE_J_DECISION, CORE_D_PROMOTE, 3, 20);
    j.nfn = 4;
    for (i = 0; i < 4; i++)
        j.win[i][2] = 100 + i;
    e |= jadd(&w, &JS[1], j, CORE_PROMOTE, BOOT_A, 5000);
    j = jr(CORE_J_DONE, CORE_K_ROUTE_SWITCH, 3, 21);
    j.aid = 9;
    e |= jadd(&w, &JS[1], j, CORE_WATCH, BOOT_A, 6000);
    j = jr(CORE_J_DECISION, CORE_D_COMMIT, 3, 22);
    j.dur_us = 60000000;
    j.offcpu = 1;
    e |= jadd(&w, &JS[1], j, CORE_COMMITTED, BOOT_A, 7000);
    j = jr(CORE_J_DECISION, CORE_D_REJECT, 4, 1);
    j.reason = CORE_R_DIGEST_MISMATCH;
    e |= jadd(&w, &JS[1], j, CORE_REJECTED, BOOT_B, 10);
    j = jr(CORE_J_HOLD, CORE_H_ROUTE_SWITCH_FAILED, 4, 2);
    j.what_cls = CORE_WHAT_KIND;
    j.what = CORE_K_ROUTE_SWITCH;
    j.reason = CORE_R_TIMEOUT;
    e |= jadd(&w, &JS[1], j, CORE_REJECTED, BOOT_B, 20);
    /* 2: nfn 0, header and one rejection */
    e |= jhdr(&w, &JS[2], CORE_POLICY_FULL, 0);
    j = jr(CORE_J_DECISION, CORE_D_REJECT, 1, 1);
    j.reason = CORE_R_TARGET_MISMATCH;
    e |= jadd(&w, &JS[2], j, CORE_REJECTED, BOOT_A, 1000);
    /* 3: the header alone */
    e |= jhdr(&w, &JS[3], CORE_POLICY_FULL, 2);
    /* 4: seed 0 with a torn last record */
    JS[4] = JS[0];
    JS[4].n -= 7;
    njs = 5;
    return e ? -1 : 0;
}

/* ---- mutations ---- */
static sim_rng_t RNG;
static uint64_t U(uint64_t lo, uint64_t hi) { return sim_uniform(&RNG, lo, hi); }
static size_t pos(size_t n) { return n ? (size_t)U(0, n - 1) : 0; }

static void ins(input_t *x, size_t at, const uint8_t *p, size_t k)
{
    if (at > x->n)
        at = x->n;
    if (x->n + k > BUF_MAX)
        k = BUF_MAX - x->n;
    memmove(x->b + at + k, x->b + at, x->n - at);
    memcpy(x->b + at, p, k);
    x->n += k;
}
static void del(input_t *x, size_t at, size_t k)
{
    if (at >= x->n)
        return;
    if (at + k > x->n)
        k = x->n - at;
    memmove(x->b + at, x->b + at + k, x->n - at - k);
    x->n -= k;
}
/* the span of a JSON value after a ':' (to the next ',' or '}' at any depth): manifest structure mutations */
static int value_span(const input_t *x, size_t *a, size_t *b)
{
    size_t i, k, cnt = 0, pick;
    for (i = 0; i < x->n; i++)
        cnt += x->b[i] == ':';
    if (!cnt)
        return 0;
    pick = (size_t)U(0, cnt - 1);
    for (i = 0, k = 0; i < x->n; i++)
        if (x->b[i] == ':' && k++ == pick)
            break;
    *a = i + 1;
    for (*b = *a; *b < x->n && x->b[*b] != ',' && x->b[*b] != '}'; (*b)++)
        ;
    return 1;
}
static void replace_value(input_t *x, const char *text)
{
    size_t a, b;
    if (!value_span(x, &a, &b))
        return;
    del(x, a, b - a);
    ins(x, a, (const uint8_t *)text, strlen(text));
}

static const char *const NUMS[] = {" 4294967296", " 18446744073709551616", " 99999999999999999999999999999999999",
                                   " -1", " 1e9", " 0x10", " 00", " 1.0", " 65536", " 0", " 61",
                                   " 4294967295"};
static const uint8_t BAD_UTF8[][4] = {{0xC3, 0x28}, {0xA0, 0xA1}, {0xE2, 0x28, 0xA1}, {0xF0, 0x28, 0x8C, 0xBC},
                                      {0xFF}, {0xC0, 0xAF}, {0xED, 0xA0, 0x80}, {0xC3, 0xA9}};
static const size_t BAD_UTF8_N[] = {2, 2, 3, 4, 1, 2, 3, 2};

/* the k-th occurrence (0-based, picked at random) of byte c, or n if there is none */
static size_t nth_byte(const input_t *x, uint8_t c, int even_only)
{
    size_t i, cnt = 0, k = 0, pick;
    for (i = 0; i < x->n; i++)
        cnt += x->b[i] == c;
    if (even_only)
        cnt = (cnt + 1) / 2;
    if (!cnt)
        return x->n;
    pick = (size_t)U(0, cnt - 1) * (even_only ? 2u : 1u);
    for (i = 0; i < x->n; i++)
        if (x->b[i] == c && k++ == pick)
            return i;
    return x->n;
}

/* grow toward a size limit, landing within 2 of it: a string near MF_STR_MAX (M-8), an array near MF_ARRAY_MAX
 * (M-10), the whole input near MF_INPUT_MAX (M-3) */
static void grow_to_limit(input_t *x)
{
    static uint8_t fill[MF_INPUT_MAX + 8u];
    size_t q, c, cur, target, k;
    switch ((int)U(0, 2)) {
    case 0: /* an opening quote (an even-numbered one), then 'a' until the string is MF_STR_MAX - 2 … + 2 long */
        q = nth_byte(x, '"', 1);
        if (q >= x->n)
            break;
        for (c = q + 1; c < x->n && x->b[c] != '"'; c++)
            ;
        cur = c - q - 1;
        target = (size_t)U(MF_STR_MAX - 2u, MF_STR_MAX + 2u);
        if (target > cur) {
            memset(fill, 'a', target - cur);
            ins(x, q + 1, fill, target - cur);
        }
        break;
    case 1: /* after a '[', 1 … MF_ARRAY_MAX + 1 more elements "1, " */
        q = nth_byte(x, '[', 0);
        if (q >= x->n)
            break;
        k = (size_t)U(1, MF_ARRAY_MAX + 1u);
        for (c = 0; c < k; c++)
            memcpy(fill + 3u * c, "1, ", 3);
        ins(x, q + 1, fill, 3u * k);
        break;
    default: /* trailing spaces until the input is MF_INPUT_MAX - 2 … + 2 bytes */
        target = (size_t)U(MF_INPUT_MAX - 2u, MF_INPUT_MAX + 2u);
        if (target > x->n) {
            memset(fill, ' ', target - x->n);
            ins(x, x->n, fill, target - x->n);
        }
        break;
    }
}

static void mutate_manifest(input_t *x)
{
    int m = (int)U(0, 12);
    uint8_t r[16];
    size_t i, k, a, b;
    switch (m) {
    case 0: /* bit flip */
        if (x->n)
            x->b[pos(x->n)] ^= (uint8_t)(1u << U(0, 7));
        break;
    case 1: /* byte set */
        if (x->n)
            x->b[pos(x->n)] = (uint8_t)U(0, 255);
        break;
    case 2: /* insert random bytes */
        k = (size_t)U(1, 8);
        for (i = 0; i < k; i++)
            r[i] = (uint8_t)U(0, 255);
        ins(x, pos(x->n + 1), r, k);
        break;
    case 3: /* delete a range */
        del(x, pos(x->n), (size_t)U(1, 16));
        break;
    case 4: /* truncate */
        x->n = pos(x->n + 1);
        break;
    case 5: { /* splice: prefix of this input + suffix of a template */
        const input_t *o = &TPL[U(0, (uint64_t)ntpl - 1)];
        size_t cut = pos(x->n + 1), from = pos(o->n + 1);
        if (cut + (o->n - from) <= BUF_MAX) {
            memcpy(x->b + cut, o->b + from, o->n - from);
            x->n = cut + (o->n - from);
        }
        break;
    }
    case 6: { /* deep nesting of arrays or objects (1 … 40 levels) in place of a value */
        char nest[256], closers[64];
        size_t na = 0, nc = 0;
        k = (size_t)U(1, 40);
        nest[na++] = ' ';
        for (i = 0; i < k; i++) {
            if (U(0, 1)) {
                nest[na++] = '[';
                closers[nc++] = ']';
            } else {
                memcpy(nest + na, "{\"x\":", 5);
                na += 5;
                closers[nc++] = '}';
            }
        }
        nest[na++] = '1';
        while (nc)
            nest[na++] = closers[--nc];
        nest[na] = '\0';
        replace_value(x, nest);
        break;
    }
    case 7: /* huge or malformed numbers */
        replace_value(x, NUMS[U(0, sizeof NUMS / sizeof NUMS[0] - 1)]);
        break;
    case 8: /* invalid UTF-8 */
        k = (size_t)U(0, sizeof BAD_UTF8_N / sizeof BAD_UTF8_N[0] - 1);
        ins(x, pos(x->n + 1), BAD_UTF8[k], BAD_UTF8_N[k]);
        break;
    case 9: /* NUL bytes */
        k = (size_t)U(1, 4);
        memset(r, 0, sizeof r);
        if (U(0, 1) && x->n)
            x->b[pos(x->n)] = 0;
        else
            ins(x, pos(x->n + 1), r, k);
        break;
    case 10: /* duplicate a "key": value pair after itself */
        if (value_span(x, &a, &b)) {
            size_t ks = a; /* back to the opening quote of the key */
            while (ks > 0 && x->b[ks - 1] != '{' && x->b[ks - 1] != ',')
                ks--;
            if (b > ks && b - ks < 512) {
                uint8_t pair[520];
                pair[0] = ',';
                memcpy(pair + 1, x->b + ks, b - ks);
                ins(x, b, pair, b - ks + 1);
            }
        }
        break;
    case 11: /* grow toward a size limit */
        grow_to_limit(x);
        break;
    default: /* copy a chunk within the input */
        if (x->n) {
            uint8_t chunk[64];
            a = pos(x->n);
            k = (size_t)U(1, 64);
            if (a + k > x->n)
                k = x->n - a;
            memcpy(chunk, x->b + a, k);
            ins(x, pos(x->n + 1), chunk, k);
        }
        break;
    }
}

/* walk the records by their rec_len and repair CRCs (and, half the time, the chain), so that mutations reach the
 * rules behind the CRC (seq, txid, rec, time, enumerations) */
static void repair_crcs(input_t *x, int chain)
{
    size_t o = 0;
    uint32_t prev = 0;
    while (o + 6 <= x->n) {
        size_t L = (size_t)x->b[o + 4] | ((size_t)x->b[o + 5] << 8);
        if (L < J_REC_MIN || L > J_REC_MAX || o + L > x->n)
            break;
        if (chain && o)
            wr32(x->b + o + 12, prev);
        wr32(x->b + o + L - 4, crc_ref(x->b + o, L - 4));
        prev = rd32(x->b + o + L - 4);
        o += L;
    }
}

static void mutate_journal(input_t *x)
{
    int m = (int)U(0, 9);
    uint8_t r[J_REC_MAX];
    size_t i, k, a;
    switch (m) {
    case 0:
        if (x->n)
            x->b[pos(x->n)] ^= (uint8_t)(1u << U(0, 7));
        break;
    case 1:
        if (x->n)
            x->b[pos(x->n)] = (uint8_t)U(0, 255);
        break;
    case 2:
        k = (size_t)U(1, 8);
        for (i = 0; i < k; i++)
            r[i] = (uint8_t)U(0, 255);
        ins(x, pos(x->n + 1), r, k);
        break;
    case 3:
        del(x, pos(x->n), (size_t)U(1, 32));
        break;
    case 4:
        x->n = pos(x->n + 1);
        break;
    case 5: { /* splice two journals */
        const input_t *o = &JS[U(0, (uint64_t)njs - 1)];
        size_t cut = pos(x->n + 1), from = pos(o->n + 1);
        if (cut + (o->n - from) <= BUF_MAX) {
            memcpy(x->b + cut, o->b + from, o->n - from);
            x->n = cut + (o->n - from);
        }
        break;
    }
    case 6: /* NUL bytes */
        k = (size_t)U(1, 8);
        memset(r, 0, k);
        ins(x, pos(x->n + 1), r, k);
        break;
    case 7: /* an extreme value in a 1-, 2-, 4- or 8-byte field (rec_len 0xFFFF, seq, txid, ts, slots …) */
        if (x->n >= 8) {
            static const uint64_t ext[] = {0, 1, 0xFF, 0xFFFF, 0xFFFFFFFFu, UINT64_C(0x8000000000000000),
                                           UINT64_MAX, UINT64_C(0x4000000000000001), 168, 169, 63, 64};
            size_t w = (size_t)1u << U(0, 3);
            uint64_t v = ext[U(0, sizeof ext / sizeof ext[0] - 1)];
            a = pos(x->n - w + 1);
            for (i = 0; i < w; i++)
                x->b[a + i] = (uint8_t)(v >> (8 * i));
        }
        break;
    case 8: /* duplicate a record-sized chunk (a repeated record or a second header) */
        if (x->n) {
            a = U(0, 1) ? 0 : pos(x->n);
            k = (size_t)U(J_REC_MIN, J_REC_MAX);
            if (a + k > x->n)
                k = x->n - a;
            memcpy(r, x->b + a, k);
            ins(x, pos(x->n + 1), r, k);
        }
        break;
    default: /* swap two bytes */
        if (x->n >= 2) {
            size_t p1 = pos(x->n), p2 = pos(x->n);
            uint8_t t = x->b[p1];
            x->b[p1] = x->b[p2];
            x->b[p2] = t;
        }
        break;
    }
}

/* ---- oracles ---- */
static double ms_since(const struct timespec *t0)
{
    struct timespec t1;
    clock_gettime(CLOCK_MONOTONIC, &t1);
    return (double)(t1.tv_sec - t0->tv_sec) * 1e3 + (double)(t1.tv_nsec - t0->tv_nsec) / 1e6;
}

static int str_ok(const char *s)
{
    size_t i;
    for (i = 0; i <= MF_STR_MAX; i++) {
        if (s[i] == '\0')
            return 1;
        if ((unsigned char)s[i] < 0x20 || (unsigned char)s[i] > 0x7E)
            return 0;
    }
    return 0;
}

/* returns 0 = pass, 1 = oracle failure; *key = outcome class, *acc = accepted */
static int check_manifest(const uint8_t *in, size_t n, uint32_t *key, int *acc)
{
    static mf_manifest_t m, m2, zero;
    size_t off = 0, off2 = 0;
    int rc, rc2;
    uint8_t *h = malloc(n ? n : 1);
    if (!h)
        return oracle_fail("malloc");
    memcpy(h, in, n);
    rc = mf_parse(h, n, CPU_MASK, &m, &off);
    rc2 = mf_parse(h, n, CPU_MASK, &m2, &off2);
    free(h);
    *key = (uint32_t)rc;
    *acc = rc == MF_OK;
    if (rc < 0 || rc >= MF_E_COUNT || strcmp(mf_err_name(rc), "?") == 0)
        return oracle_fail("result_code_out_of_range");
    if (rc != rc2 || off != off2 || memcmp(&m, &m2, sizeof m) != 0)
        return oracle_fail("not_deterministic");
    if (rc != MF_OK) {
        if (off > n)
            return oracle_fail("error_offset_past_input");
        if (memcmp(&m, &zero, sizeof m) != 0)
            return oracle_fail("output_not_zeroed_on_error");
        return 0;
    }
    if (mf_recheck(&m, CPU_MASK) != MF_OK)
        return oracle_fail("accepted_manifest_fails_recheck");
    if (!str_ok(m.update_id) || !str_ok(m.service) || !str_ok(m.version_from) || !str_ok(m.version_to) ||
        !str_ok(m.pkg_file) || !str_ok(m.pkg_sha256) || !str_ok(m.image_ref) || !str_ok(m.ecu_id) ||
        !str_ok(m.arch) || !str_ok(m.qnx) || !str_ok(m.baseline) || !str_ok(m.running_version) || !str_ok(m.path))
        return oracle_fail("accepted_string_not_printable_or_unterminated");
    if (m.priority_cap < 1u || m.priority_cap > MF_PRIORITY_CAP_MAX || m.run_as_user != MF_RUN_AS ||
        m.run_as_group != MF_RUN_AS || (m.mode_mask != 2u && m.mode_mask != 4u && m.mode_mask != 6u) ||
        m.cpu_affinity > 31u || ((CPU_MASK >> m.cpu_affinity) & 1u) == 0u || m.port < 1u || m.port > 65535u ||
        m.path[0] != '/' || m.recheck_mask > 3u)
        return oracle_fail("accepted_value_outside_plan_limits");
    return 0;
}

static j_record_t RECS[RECS_MAX];
static uint8_t RE[BUF_MAX + J_REC_MAX];

static uint32_t walk(const uint8_t *b, size_t n, j_reader_t *r, int keep)
{
    j_record_t x;
    uint32_t k = 0;
    j_reader_init(r, b, n);
    while (j_reader_next(r, keep && k < RECS_MAX ? &RECS[k] : &x))
        k++;
    return k;
}

/* field-wise (the structure has padding, so no memcmp) */
static int recovery_eq(const j_recovery_t *a, const j_recovery_t *b)
{
    uint32_t i;
    if (a->status != b->status || a->err != b->err || a->valid_len != b->valid_len || a->tail_off != b->tail_off ||
        a->tail_len != b->tail_len || a->nrec != b->nrec || a->has_header != b->has_header ||
        a->hdr.policy_mode != b->hdr.policy_mode || a->hdr.nfn != b->hdr.nfn ||
        a->hdr.config_digest != b->hdr.config_digest || a->has_tx != b->has_tx || a->txid != b->txid ||
        a->last_state != b->last_state || a->last_rec != b->last_rec || a->intent_mask != b->intent_mask ||
        a->n_open != b->n_open || a->open_overflow != b->open_overflow || a->max_aid != b->max_aid ||
        a->route_switch_ok != b->route_switch_ok || a->has_rollback != b->has_rollback ||
        a->rollback_reason != b->rollback_reason || a->has_terminal != b->has_terminal ||
        a->terminal_name != b->terminal_name || a->has_last != b->has_last || a->last_ts != b->last_ts ||
        a->cross_boot != b->cross_boot || memcmp(a->last_boot, b->last_boot, J_BOOT_ID_LEN) != 0)
        return 0;
    for (i = 0; i < a->n_open && i < J_OPEN_MAX; i++)
        if (a->open[i].kind != b->open[i].kind || a->open[i].aid != b->open[i].aid)
            return 0;
    return 1;
}

static int check_journal(const uint8_t *in, size_t n, uint32_t *key, int *acc)
{
    j_reader_t R, R2;
    j_recovery_t v1, v2;
    j_q39_t q1, q2;
    uint32_t k, nrec;
    int e1, e2;
    size_t end = 0;
    uint8_t enc[J_REC_MAX];
    uint8_t *h = malloc(n ? n : 1);
    int res = 0;
    if (!h)
        return oracle_fail("malloc");
    memcpy(h, in, n);
    nrec = walk(h, n, &R, 1);
    *key = R.status * 64u + R.err;
    *acc = R.status == J_ST_CLEAN;
    if (R.status == J_ST_WALKING || nrec != R.nrec || nrec > RECS_MAX) {
        res = oracle_fail("walk_did_not_end");
        goto out;
    }
    for (k = 0; k < nrec; k++) { /* every returned record: contiguous from 0, inside the buffer, CRC and chain valid */
        const j_record_t *x = &RECS[k];
        if (x->off != end || x->len < J_REC_MIN || x->len > J_REC_MAX || x->off + x->len > n) {
            res = oracle_fail("record_not_contiguous_or_outside_buffer");
            goto out;
        }
        if (crc_ref(h + x->off, x->len - 4) != rd32(h + x->off + x->len - 4) ||
            x->crc != rd32(h + x->off + x->len - 4)) {
            res = oracle_fail("returned_record_with_bad_crc");
            goto out;
        }
        if (x->prev_crc != (k ? RECS[k - 1].crc : 0u) || x->seq != k || (k == 0) != (x->kind == J_KIND_HEADER)) {
            res = oracle_fail("returned_record_breaks_chain_seq_or_header");
            goto out;
        }
        /* canonical: re-encoding the decoded record gives the same bytes */
        {
            size_t L = 0;
            int e = x->kind == J_KIND_HEADER
                        ? j_encode_header(&x->hdr, x->boot_id, x->ts_us, enc, sizeof enc, &L, NULL)
                        : j_encode_entry(&x->j, x->state, R.hdr.nfn, x->seq, x->prev_crc, x->boot_id, x->ts_us, enc,
                                         sizeof enc, &L, NULL);
            if (e != J_OK || L != x->len || memcmp(enc, h + x->off, L) != 0) {
                res = oracle_fail("re_encoding_differs");
                goto out;
            }
        }
        end += x->len;
    }
    if (R.off != end || R.tail_off != end || R.tail_len != n - end || (n == 0) != (R.status == J_ST_EMPTY) ||
        (R.status == J_ST_CLEAN) != (n > 0 && R.tail_len == 0)) {
        res = oracle_fail("status_or_tail_inconsistent");
        goto out;
    }
    if (R.work > 2u * (uint64_t)n + 2u * J_REC_MAX) {
        res = oracle_fail("work_above_j19_bound");
        goto out;
    }
    if (walk(h, end, &R2, 0) != nrec || R2.status != (end ? J_ST_CLEAN : J_ST_EMPTY)) {
        res = oracle_fail("trusted_prefix_not_clean_alone");
        goto out;
    }
    if (R.have_hdr) { /* J-24: appending after the trusted prefix reads back CLEAN with one more record */
        j_writer_t w;
        core_jrec_t j;
        size_t L = 0;
        memset(&j, 0, sizeof j);
        j.type = CORE_J_NOTE;
        j.name = CORE_N_BUSY;
        j.fn = CORE_NONE;
        j.txid = R.last_kind == J_KIND_ENTRY ? R.last_txid : 1u;
        j.rec = R.last_kind == J_KIND_ENTRY ? R.last_rec + 1u : 1u;
        if (j_writer_resume(&w, &R) != J_OK) {
            res = oracle_fail("resume_refused");
            goto out;
        }
        if (j.rec != 0u) {
            memcpy(RE, h, end);
            if (j_writer_entry(&w, &j, CORE_IDLE, R.last_boot, R.last_ts, RE + end, sizeof RE - end, &L) != J_OK ||
                walk(RE, end + L, &R2, 0) != nrec + 1u || R2.status != J_ST_CLEAN) {
                res = oracle_fail("append_after_prefix_not_clean");
                goto out;
            }
        }
    }
    if (j_recovery_input(h, n, BOOT_A, &v1) != J_OK || j_recovery_input(h, n, BOOT_A, &v2) != J_OK ||
        !recovery_eq(&v1, &v2) || v1.status != R.status || v1.nrec != nrec || v1.valid_len != end) {
        res = oracle_fail("recovery_input_inconsistent");
        goto out;
    }
    e1 = j_q39_default(&v1, &q1); /* J_E_ENUM only when no aid is left */
    e2 = j_q39_default(&v2, &q2);
    if ((e1 != J_OK && e1 != J_E_ENUM) || e1 != e2 || q1.act != q2.act || q1.restore != q2.restore ||
        q1.stop != q2.stop || q1.next_aid != q2.next_aid || (q1.act && (v1.has_terminal || !v1.has_tx))) {
        res = oracle_fail("recovery_input_inconsistent");
        goto out;
    }
out:
    free(h);
    return res;
}

/* ---- corpus ---- */
static const char *corpus_dir;
static size_t corpus_bytes;
typedef struct {
    int have;
    size_t n;
    uint8_t b[BUF_MAX];
    uint64_t seed, iter;
} best_t;
static best_t BEST_M[MF_E_COUNT], BEST_J[J_ST_COUNT * 64];

static void corpus_note(int t, uint32_t key, const uint8_t *b, size_t n)
{
    best_t *x;
    if (!corpus_dir)
        return;
    if (t == T_MANIFEST) {
        if (key >= MF_E_COUNT)
            return;
        x = &BEST_M[key];
    } else {
        if (key >= J_ST_COUNT * 64u)
            return;
        x = &BEST_J[key];
    }
    if (x->have && x->n <= n)
        return; /* keep the shortest input of each outcome class */
    x->have = 1;
    x->n = n;
    memcpy(x->b, b, n);
    x->seed = cur_seed;
    x->iter = cur_iter;
}

static int dir_empty_or_absent(const char *d)
{
    DIR *p = opendir(d);
    struct dirent *e;
    int empty = 1;
    if (!p)
        return 1;
    while ((e = readdir(p)) != NULL)
        if (strcmp(e->d_name, ".") && strcmp(e->d_name, ".."))
            empty = 0;
    closedir(p);
    return empty;
}

static int corpus_write(void)
{
    char d[1024], path[1200];
    int t, k, nfile = 0;
    for (t = 0; t < 2; t++) {
        int nkeys = t == T_MANIFEST ? MF_E_COUNT : J_ST_COUNT * 64;
        snprintf(d, sizeof d, "%s/%s", corpus_dir, TNAME[t]);
        mkdir(corpus_dir, 0755);
        mkdir(d, 0755);
        for (k = 0; k < nkeys; k++) {
            best_t *x = t == T_MANIFEST ? &BEST_M[k] : &BEST_J[k];
            char name[64];
            FILE *f;
            size_t i, cost;
            if (!x->have)
                continue;
            if (t == T_MANIFEST)
                snprintf(name, sizeof name, "%s", mf_err_name(k));
            else
                snprintf(name, sizeof name, "%s-%s", j_status_name(k / 64), j_err_name(k % 64));
            cost = 2 * x->n + x->n / 32 + 160;
            if (corpus_bytes + cost > CORPUS_BUDGET) {
                fprintf(stderr, "fuzz: corpus budget reached, %s/%s not written\n", TNAME[t], name);
                continue;
            }
            snprintf(path, sizeof path, "%s/%s.hex", d, name);
            f = fopen(path, "w");
            if (!f)
                return -1;
            fprintf(f, "# ballast fuzz corpus (B2 Task 6): target=%s class=%s len=%zu\n# from seed=%llu iter=%llu\n",
                    TNAME[t], name, x->n, (unsigned long long)x->seed, (unsigned long long)x->iter);
            for (i = 0; i < x->n; i++)
                fprintf(f, "%02x%s", x->b[i], (i % 32 == 31 || i + 1 == x->n) ? "\n" : "");
            if (x->n == 0)
                fprintf(f, "\n");
            corpus_bytes += (size_t)ftell(f);
            fclose(f);
            nfile++;
        }
    }
    printf("# corpus: %d files, %zu bytes of hex text in %s\n", nfile, corpus_bytes, corpus_dir);
    return 0;
}

/* ---- replay of a checked-in corpus (hex text, '#' comments) ---- */
static int hexval(int c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}
static int read_hex(const char *path, input_t *x)
{
    FILE *f = fopen(path, "r");
    int c, hi = -1, comment = 0;
    x->n = 0;
    if (!f)
        return -1;
    while ((c = fgetc(f)) != EOF) {
        if (c == '#')
            comment = 1;
        if (c == '\n')
            comment = 0;
        if (comment || c == ' ' || c == '\n' || c == '\r' || c == '\t')
            continue;
        if (hexval(c) < 0 || x->n >= BUF_MAX) {
            fclose(f);
            return -1;
        }
        if (hi < 0) {
            hi = hexval(c);
        } else {
            x->b[x->n++] = (uint8_t)(hi * 16 + hexval(c));
            hi = -1;
        }
    }
    fclose(f);
    return hi < 0 ? 0 : -1;
}

/* ---- driver ---- */
static uint64_t digest = UINT64_C(0xcbf29ce484222325);
static void mix(uint64_t v)
{
    int i;
    for (i = 0; i < 8; i++) {
        digest ^= (v >> (8 * i)) & 0xFFu;
        digest *= UINT64_C(0x100000001b3);
    }
}
static unsigned long long n_in[2], n_acc[2], n_rep[2];
static double time_limit_ms = 1000.0, max_ms[2];

static int run_one(int t, const input_t *x)
{
    struct timespec t0;
    uint32_t key = 0;
    int acc = 0, rc;
    double ms;
    cur_buf = (uint8_t *)x->b;
    cur_len = x->n;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    rc = t == T_MANIFEST ? check_manifest(x->b, x->n, &key, &acc) : check_journal(x->b, x->n, &key, &acc);
    ms = ms_since(&t0);
    if (rc)
        return rc;
    if (ms > max_ms[t])
        max_ms[t] = ms;
    if (ms > time_limit_ms)
        return oracle_fail("time_limit");
    n_in[t]++;
    n_acc[t] += (unsigned)acc;
    mix(((uint64_t)t << 40) | ((uint64_t)key << 8) | (uint64_t)acc);
    mix(x->n);
    corpus_note(t, key, x->b, x->n);
    return 0;
}

static int fuzz_target(int t, uint64_t seed, uint64_t iters, int selftest)
{
    sim_rng_t g[2];
    static input_t x;
    uint64_t i;
    int k, nm;
    sim_rng_streams(seed, g, 2);
    RNG = g[t];
    cur_target = t;
    cur_seed = seed;
    for (i = 0; i < iters; i++) {
        cur_iter = i;
        x = t == T_MANIFEST ? TPL[U(0, (uint64_t)ntpl - 1)] : JS[U(0, (uint64_t)njs - 1)];
        nm = (int)U(1, 4);
        for (k = 0; k < nm; k++)
            if (t == T_MANIFEST)
                mutate_manifest(&x);
            else
                mutate_journal(&x);
        if (t == T_JOURNAL && U(0, 1))
            repair_crcs(&x, (int)U(0, 1));
        if (selftest == 1) {
            cur_buf = x.b;
            cur_len = x.n;
            return oracle_fail("selftest");
        }
        if (selftest == 2) { /* a deliberate heap over-read, to prove the crash path */
            volatile uint8_t *p = malloc(4);
            volatile size_t idx = 4u + (x.n & 1u); /* opaque to the compiler: the over-read happens at run time */
            cur_buf = x.b;
            cur_len = x.n;
            if (p)
                printf("%u\n", p[idx]);
            free((void *)p);
            raise(SIGSEGV); /* the strict build has no ASan: take the signal path */
        }
        if (run_one(t, &x))
            return 1;
    }
    return 0;
}

static int replay(const char *dir)
{
    int t;
    for (t = 0; t < 2; t++) {
        char d[1024], *names[512];
        DIR *p;
        struct dirent *e;
        int n = 0, i, rc = 0;
        snprintf(d, sizeof d, "%s/%s", dir, TNAME[t]);
        p = opendir(d);
        if (!p) {
            fprintf(stderr, "fuzz: cannot open %s\n", d);
            return 2;
        }
        while ((e = readdir(p)) != NULL) {
            size_t L = strlen(e->d_name);
            if (L > 4 && strcmp(e->d_name + L - 4, ".hex") == 0 && n < 512)
                names[n++] = strdup(e->d_name);
        }
        closedir(p);
        qsort(names, (size_t)n, sizeof names[0], cmp_str);
        cur_target = t;
        cur_seed = 0;
        for (i = 0; i < n; i++) {
            static input_t x;
            char path[1200];
            snprintf(path, sizeof path, "%s/%s", d, names[i]);
            cur_iter = (uint64_t)i;
            if (read_hex(path, &x) != 0) {
                fprintf(stderr, "fuzz: bad hex in %s\n", path);
                rc = 2;
            } else if (!rc && run_one(t, &x)) {
                printf("FAIL replay %s\n", path);
                rc = 1;
            }
            free(names[i]);
        }
        n_rep[t] += (unsigned)n;
        if (rc)
            return rc;
    }
    return 0;
}

static int parse_u64(const char *s, uint64_t *v)
{
    char *e;
    unsigned long long x;
    if (!s || !*s || *s == '-')
        return -1;
    errno = 0;
    x = strtoull(s, &e, 0);
    if (errno || *e)
        return -1;
    *v = (uint64_t)x;
    return 0;
}

static int usage(void)
{
    fprintf(stderr, "usage: fuzz [--target manifest|journal|all] [--seed N | --seeds A..B] [--iters N] "
                    "[--templates DIR] [--replay DIR] [--corpus-out DIR] [--fail-dir DIR] [--time-limit-ms N] "
                    "[--selftest-oracle | --selftest-crash]\n");
    return 2;
}

int main(int argc, char **argv)
{
    const char *templates = "config/manifests", *replay_dir = NULL;
    uint64_t s0 = 1, s1 = 1, iters = 1000, s, tl = 1000;
    int tmask = 3, selftest = 0, a, t;
    for (a = 1; a < argc; a++) {
        const char *o = argv[a], *v = a + 1 < argc ? argv[a + 1] : NULL;
        if (strcmp(o, "--selftest-oracle") == 0) {
            selftest = 1;
            continue;
        }
        if (strcmp(o, "--selftest-crash") == 0) {
            selftest = 2;
            continue;
        }
        if (!v)
            return usage();
        a++;
        if (strcmp(o, "--target") == 0) {
            if (strcmp(v, "manifest") == 0)
                tmask = 1;
            else if (strcmp(v, "journal") == 0)
                tmask = 2;
            else if (strcmp(v, "all") == 0)
                tmask = 3;
            else
                return usage();
        } else if (strcmp(o, "--seed") == 0) {
            if (parse_u64(v, &s0))
                return usage();
            s1 = s0;
        } else if (strcmp(o, "--seeds") == 0) {
            const char *dots = strstr(v, "..");
            char lo[32];
            if (!dots || (size_t)(dots - v) >= sizeof lo)
                return usage();
            memcpy(lo, v, (size_t)(dots - v));
            lo[dots - v] = '\0';
            if (parse_u64(lo, &s0) || parse_u64(dots + 2, &s1) || s1 < s0)
                return usage();
        } else if (strcmp(o, "--iters") == 0) {
            if (parse_u64(v, &iters))
                return usage();
        } else if (strcmp(o, "--time-limit-ms") == 0) {
            if (parse_u64(v, &tl) || tl == 0)
                return usage();
        } else if (strcmp(o, "--templates") == 0) {
            templates = v;
        } else if (strcmp(o, "--replay") == 0) {
            replay_dir = v;
        } else if (strcmp(o, "--corpus-out") == 0) {
            corpus_dir = v;
        } else if (strcmp(o, "--fail-dir") == 0) {
            fail_dir = v;
        } else {
            return usage();
        }
    }
    time_limit_ms = (double)tl;
    if (corpus_dir) {
        char d[1024];
        for (t = 0; t < 2; t++) {
            snprintf(d, sizeof d, "%s/%s", corpus_dir, TNAME[t]);
            if (!dir_empty_or_absent(d)) {
                fprintf(stderr, "fuzz: %s is not empty; refusing to overwrite a corpus (review and move it first)\n",
                        d);
                return 2;
            }
        }
    }
    signal(SIGSEGV, on_signal);
    signal(SIGBUS, on_signal);
    signal(SIGFPE, on_signal);
    signal(SIGILL, on_signal);
    signal(SIGABRT, on_signal);
#if defined(__SANITIZE_ADDRESS__)
    __sanitizer_set_death_callback(on_sanitizer_death);
#endif
    crc_init();
    if (crc_ref((const uint8_t *)"123456789", 9) != 0xE3069283u) {
        fprintf(stderr, "fuzz: reference CRC-32C check value wrong\n");
        return 2;
    }
    if (load_templates(templates) <= 0 || build_journal_seeds() != 0) {
        fprintf(stderr, "fuzz: no manifest templates in %s, or journal seeds not built\n", templates);
        return 2;
    }
    if (replay_dir) {
        int rc = replay(replay_dir);
        if (rc)
            return rc;
    }
    for (s = s0;; s++) {
        for (t = 0; t < 2; t++)
            if ((tmask >> t) & 1)
                if (fuzz_target(t, s, iters, selftest))
                    return 1;
        if (s == s1)
            break;
    }
    if (corpus_dir && corpus_write() != 0) {
        fprintf(stderr, "fuzz: cannot write the corpus\n");
        return 2;
    }
    printf("# fuzz: seeds=%llu..%llu iters=%llu manifest inputs=%llu accepted=%llu replayed=%llu | journal inputs=%llu "
           "clean=%llu replayed=%llu | digest=0x%016llx\n",
           (unsigned long long)s0, (unsigned long long)s1, (unsigned long long)iters, n_in[0], n_acc[0], n_rep[0],
           n_in[1], n_acc[1], n_rep[1], (unsigned long long)digest);
    fprintf(stderr, "fuzz: slowest input %.3f ms (manifest), %.3f ms (journal); limit %.0f ms\n", max_ms[0], max_ms[1],
            time_limit_ms);
    return 0;
}
