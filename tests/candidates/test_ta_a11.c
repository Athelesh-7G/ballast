/* tests/candidates/test_ta_a11.c: host tests of the A11 additions to workloads/telematics-agent/ta_logic.c, plain gcc.
 * v1 cache generator (deterministic, a few KiB, version-independent), v1 -> v2 conversion (determinism, per-record
 * checksum, malformed input refused), migration (never writes under v1, idempotent, an interrupted conversion leaves no
 * v2 and the next start redoes it cleanly), rc5 /health 503 body, rc4 start decision, migration state reporting. */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../../workloads/telematics-agent/ta_logic.h"

static int checks, fails;
#define CHECK(name, cond) do { checks++; if (cond) printf("ok   %s\n", name); else { fails++; printf("FAIL %s\n", name); } } while (0)

static long readf(const char *p, char *b, size_t cap) {
    int fd = open(p, O_RDONLY); if (fd < 0) return -1;
    long n = read(fd, b, cap); close(fd); return n;
}
static int exists(const char *p) { struct stat sb; return stat(p, &sb) == 0; }
static void path(char *o, size_t n, const char *base, const char *rel) { snprintf(o, n, "%s/%s", base, rel); }
/* explicit cleanup of the known layout (no recursive delete) */
static void cleanup(const char *base) {
    const char *files[] = {"telematics/v1/cache.dat", "telematics/v2/cache.dat", "telematics/v2.tmp/cache.dat"};
    const char *dirs[] = {"telematics/v1", "telematics/v2", "telematics/v2.tmp", "telematics"};
    char p[512];
    path(p, sizeof p, base, "telematics/v1"); chmod(p, 0755);
    path(p, sizeof p, base, "telematics/v1/cache.dat"); chmod(p, 0644);
    for (size_t i = 0; i < 3; i++) { path(p, sizeof p, base, files[i]); unlink(p); }
    for (size_t i = 0; i < 4; i++) { path(p, sizeof p, base, dirs[i]); rmdir(p); }
    rmdir(base);
}
static char *mkbase(char *tmpl) { strcpy(tmpl, "/tmp/ta_a11_XXXXXX"); return mkdtemp(tmpl); }

int main(void) {
    static char a[65536], b[65536], c[65536], d[65536];
    /* --- v1 generator --- */
    size_t n1 = ta_v1_generate(a, sizeof a), n2 = ta_v1_generate(b, sizeof b);
    CHECK("v1_deterministic", n1 > 0 && n1 == n2 && !memcmp(a, b, n1));
    CHECK("v1_few_kib", n1 >= 2048 && n1 <= 8192);
    CHECK("v1_header", !strncmp(a, "TELEMATICS-CACHE v1\n", 20));
    { int k = 0; for (size_t i = 0; i < n1; i++) k += a[i] == '\n';
      CHECK("v1_records_count", !memchr(a, 0, n1) && k == TA_V1_RECORDS + 3); /* header, seed line, records, end line with the crc32 */ }
    CHECK("v1_small_cap_refused", ta_v1_generate(b, 100) == 0);
    /* --- conversion --- */
    long m1 = ta_v1_to_v2(a, n1, c, sizeof c), m2 = ta_v1_to_v2(a, n1, d, sizeof d);
    CHECK("v2_deterministic", m1 > 0 && m1 == m2 && !memcmp(c, d, (size_t)m1));
    CHECK("v2_header", !strncmp(c, "TELEMATICS-CACHE v2\n", 20));
    { char h[96]; snprintf(h, sizeof h, "records %d source v1 crc32 %08x\n", TA_V1_RECORDS, ta_crc32(a, n1)); CHECK("v2_source_crc", strstr(c, h) == c + 20); }
    { /* every record line carries the crc32 of its v1 payload */
      const char *l = strchr(strchr(c, '\n') + 1, '\n') + 1; int okc = 1, k = 0;
      for (; *l && k < TA_V1_RECORDS; k++) { char pay[22]; unsigned crc; memcpy(pay, l, 21); pay[21] = 0;
          if (sscanf(l + 22, "%8x", &crc) != 1 || crc != ta_crc32(pay, 21) || l[30] != '\n') okc = 0;
          l += 31; }
      CHECK("v2_per_record_crc", okc && k == TA_V1_RECORDS); }
    CHECK("crc32_known_vector", ta_crc32("123456789", 9) == 0xcbf43926u);
    memcpy(b, a, n1); b[40] ^= 1;
    CHECK("v2_refuses_malformed_v1", ta_v1_to_v2(b, n1, d, sizeof d) == -1);
    CHECK("v2_refuses_truncated_v1", ta_v1_to_v2(a, n1 - 5, d, sizeof d) == -1);
    CHECK("v2_refuses_small_out", ta_v1_to_v2(a, n1, d, 100) == -1);
    /* --- cache init (1.x) writes exactly the generated v1 --- */
    char t1[32], p[512]; char *base = mkbase(t1); ta_cache_result cr;
    ta_cache_init(base, "1.4.0", &cr);
    path(p, sizeof p, base, "telematics/v1/cache.dat");
    long r = readf(p, b, sizeof b);
    CHECK("cache_init_writes_v1_content", cr.file_created == 1 && cr.err == 0 && r == (long)n1 && !memcmp(a, b, n1));
    ta_cache_init(base, "1.5.0", &cr);
    r = readf(p, b, sizeof b);
    CHECK("cache_init_existing_unchanged", cr.file_existed == 1 && r == (long)n1 && !memcmp(a, b, n1));
    /* --- migration: normal path, v1 made read-only so any write under v1 would fail --- */
    char v1d[512]; path(v1d, sizeof v1d, base, "telematics/v1");
    chmod(p, 0444); chmod(v1d, 0555);
    ta_migrate_result mr;
    ta_migrate(base, 0, &mr);
    char v2f[512]; path(v2f, sizeof v2f, base, "telematics/v2/cache.dat");
    r = readf(v2f, d, sizeof d);
    CHECK("migrate_creates_v2", mr.state == TA_MIG_MIGRATED && mr.err == 0 && r == m1 && !memcmp(c, d, (size_t)m1) && mr.v2_bytes == m1);
    r = readf(p, b, sizeof b);
    CHECK("migrate_v1_unchanged", r == (long)n1 && !memcmp(a, b, n1));
    path(p, sizeof p, base, "telematics/v2.tmp");
    CHECK("migrate_no_tmp_left", !exists(p));
    struct stat s1, s2; stat(v2f, &s1);
    ta_migrate(base, 0, &mr);
    stat(v2f, &s2); r = readf(v2f, d, sizeof d);
    CHECK("migrate_idempotent_already_present", mr.state == TA_MIG_ALREADY_PRESENT && r == m1 && !memcmp(c, d, (size_t)m1) && s1.st_ino == s2.st_ino && s1.st_mtime == s2.st_mtime);
    cleanup(base);
    /* --- interruption at each step: no v2, v1 unchanged; the next start migrates cleanly --- */
    for (int k = 1; k <= 3; k++) {
        char t2[32]; char *bb = mkbase(t2); ta_cache_init(bb, "1.4.0", &cr);
        ta_migrate(bb, k, &mr);
        char q[512], nm[96]; path(q, sizeof q, bb, "telematics/v2");
        snprintf(nm, sizeof nm, "interrupt_after_step_%d_leaves_no_v2", k);
        CHECK(nm, mr.state == TA_MIG_FAILED && !exists(q));
        path(q, sizeof q, bb, "telematics/v1/cache.dat"); r = readf(q, b, sizeof b);
        snprintf(nm, sizeof nm, "interrupt_after_step_%d_v1_unchanged", k);
        CHECK(nm, r == (long)n1 && !memcmp(a, b, n1));
        ta_migrate(bb, 0, &mr);
        path(q, sizeof q, bb, "telematics/v2/cache.dat"); r = readf(q, d, sizeof d);
        char q2[512]; path(q2, sizeof q2, bb, "telematics/v2.tmp");
        snprintf(nm, sizeof nm, "restart_after_step_%d_redoes_cleanly", k);
        CHECK(nm, mr.state == TA_MIG_MIGRATED && r == m1 && !memcmp(c, d, (size_t)m1) && !exists(q2));
        cleanup(bb);
    }
    /* --- no v1: nothing to migrate (state none), no v2 created; malformed v1: failed, no v2 --- */
    { char t3[32]; char *bb = mkbase(t3); ta_migrate(bb, 0, &mr); char q[512]; path(q, sizeof q, bb, "telematics/v2");
      CHECK("no_v1_state_none", mr.state == TA_MIG_NONE && mr.err == ENOENT && !exists(q)); cleanup(bb); }
    { char t4[32]; char *bb = mkbase(t4); ta_cache_init(bb, "1.4.0", &cr); char q[512]; path(q, sizeof q, bb, "telematics/v1/cache.dat");
      int fd = open(q, O_WRONLY); if (fd >= 0) { if (pwrite(fd, "X", 1, 40) != 1) { } close(fd); }
      ta_migrate(bb, 0, &mr); path(q, sizeof q, bb, "telematics/v2");
      CHECK("malformed_v1_failed_no_v2", mr.state == TA_MIG_FAILED && mr.err == EINVAL && !exists(q) && mr.where[0]); cleanup(bb); }
    /* --- migration state reporting --- */
    { char j[512]; ta_migrate_result x = {TA_MIG_MIGRATED, 0, "", 4000, 0};
      CHECK("json_migrated", ta_migration_json(j, sizeof j, &x) > 0 && strstr(j, "\"data_version\":2") && strstr(j, "\"state\":\"migrated\"") && strstr(j, "\"errno\":0") && strstr(j, "\"v2_bytes\":4000"));
      ta_migrate_result y = {TA_MIG_FAILED, EACCES, "mkdir v2.tmp", -1, 0};
      CHECK("json_failed_errno", ta_migration_json(j, sizeof j, &y) > 0 && strstr(j, "\"state\":\"failed\"") && strstr(j, "\"errno\":13") && strstr(j, "\"where\":\"mkdir v2.tmp\""));
      CHECK("state_names", !strcmp(ta_mig_state_name(TA_MIG_NONE), "none") && !strcmp(ta_mig_state_name(TA_MIG_ALREADY_PRESENT), "already_present") && !strcmp(ta_mig_state_name(99), "unknown"));
      CHECK("json_small_buffer", ta_migration_json(j, 10, &x) == -1); }
    /* --- rc5 readiness and rc4 start decision --- */
    { char out[2048]; const char *h = "GET /health HTTP/1.1\r\n\r\n", *v = "GET /version HTTP/1.1\r\n\r\n";
      CHECK("rc5_health_503", ta_http_route_ready(h, strlen(h), "1.5.0-rc5", "{}", 0, out, sizeof out) == 503 && strstr(out, "HTTP/1.0 503 Service Unavailable") && strstr(out, "\r\n\r\n" TA_NOT_READY_BODY));
      CHECK("rc5_body_exact", !strcmp(TA_NOT_READY_BODY, "{\"ready\":false,\"reason\":\"not_ready\"}"));
      CHECK("rc5_version_200", ta_http_route_ready(v, strlen(v), "1.5.0-rc5", "{}", 0, out, sizeof out) == 200 && strstr(out, "1.5.0-rc5"));
      CHECK("ready_health_200", ta_http_route_ready(h, strlen(h), "1.5.0", "{\"x\":1}", 1, out, sizeof out) == 200 && strstr(out, "{\"x\":1}"));
      CHECK("route_wrapper_ready", ta_http_route(h, strlen(h), "1.5.0", "{}", out, sizeof out) == 200); }
    CHECK("rc4_must_abort", ta_start_action(TA_FAULT_ABORT_ON_START) == TA_START_ABORT);
    CHECK("others_serve", ta_start_action(TA_FAULT_NONE) == TA_START_SERVE && ta_start_action(TA_FAULT_NEVER_READY) == TA_START_SERVE);
    CHECK("rc4_fatal_line", !strcmp(ta_fatal_line(), "ev=fatal reason=declared_test_fault_rc4 action=abort"));
    printf("tests/candidates/test_ta_a11.c: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
