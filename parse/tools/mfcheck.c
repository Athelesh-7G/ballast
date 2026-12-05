/* parse/tools/mfcheck.c: host driver of the manifest parser (B2 Task 4; not part of the pure module).
 *   mfcheck dump  [--cpus MASK] FILE   parse FILE; print every field as key=value (exit 0) or "error NAME OFFSET" (exit 1)
 *   mfcheck batch [--cpus MASK]        read stdin lines, each the hex of one input (an empty line = empty input);
 *                                      print "CODE NAME CLASS OFFSET" per line, in order (exit 0; 2 on bad input)
 * MASK is the allowed candidate CPU mask (decimal or 0x hex), default 0xA = CPUs {1, 3}. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ballast_manifest.h"

static unsigned char in[MF_INPUT_MAX * 2u + 16u];

static void dump(const mf_manifest_t *m)
{
    printf("update_id=%s\nservice=%s\nversion.from=%s\nversion.to=%s\n", m->update_id, m->service, m->version_from,
           m->version_to);
    printf("package.file=%s\npackage.sha256=%s\npackage.image_ref=%s\n", m->pkg_file, m->pkg_sha256, m->image_ref);
    printf("target.ecu_id=%s\ntarget.arch=%s\ntarget.qnx=%s\ntarget.baseline=%s\n", m->ecu_id, m->arch, m->qnx,
           m->baseline);
    printf("requires.running_version=%s\nrequires.vehicle_mode_mask=%u\n", m->running_version, m->mode_mask);
    printf("placement.cpu_affinity=%u\nplacement.priority_cap=%u\n", m->cpu_affinity, m->priority_cap);
    printf("placement.security_context.run_as_user=%u\nplacement.security_context.run_as_group=%u\n", m->run_as_user,
           m->run_as_group);
    printf("readiness.port=%u\nreadiness.path=%s\nreadiness.probe_timeout_ms=%u\nreadiness.readiness_timeout_s=%u\n",
           m->port, m->path, m->probe_timeout_ms, m->readiness_timeout_s);
    printf("policy.window_ms=%u\npolicy.precondition_timeout_s=%u\npolicy.precondition_recheck_mask=%u\n", m->window_ms,
           m->precondition_timeout_s, m->recheck_mask);
    printf("policy.hold_down_s=%u\npolicy.rollback_window_s=%u\npolicy.evidence_timeout_s=%u\n", m->hold_down_s,
           m->rollback_window_s, m->evidence_timeout_s);
    printf("policy.watch_evidence_timeout_s=%u\n", m->watch_evidence_timeout_s);
}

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

int main(int argc, char **argv)
{
    uint32_t mask = 0xAu;
    int a = 2;
    mf_manifest_t m;
    size_t off = 0;
    if (argc < 2)
        goto usage;
    if (argc >= 4 && strcmp(argv[2], "--cpus") == 0) {
        mask = (uint32_t)strtoul(argv[3], NULL, 0);
        a = 4;
    }
    if (strcmp(argv[1], "dump") == 0 && argc == a + 1) {
        FILE *f = fopen(argv[a], "rb");
        size_t n;
        int rc;
        if (!f) {
            perror(argv[a]);
            return 2;
        }
        n = fread(in, 1, sizeof in, f);
        fclose(f);
        rc = mf_parse(in, n, mask, &m, &off);
        if (rc != MF_OK) {
            printf("error %s %zu\n", mf_err_name(rc), off);
            return 1;
        }
        dump(&m);
        return 0;
    }
    if (strcmp(argv[1], "batch") == 0 && argc == a) {
        static char line[sizeof in * 2u + 4u];
        while (fgets(line, sizeof line, stdin)) {
            size_t L = strlen(line), n = 0, i;
            int rc;
            if (L && line[L - 1] == '\n')
                line[--L] = '\0';
            else if (!feof(stdin)) {
                fprintf(stderr, "mfcheck: line too long\n");
                return 2;
            }
            if (L % 2u) {
                fprintf(stderr, "mfcheck: odd hex length\n");
                return 2;
            }
            for (i = 0; i < L; i += 2) {
                int h = hexval(line[i]), l = hexval(line[i + 1]);
                if (h < 0 || l < 0) {
                    fprintf(stderr, "mfcheck: bad hex\n");
                    return 2;
                }
                in[n++] = (unsigned char)(h * 16 + l);
            }
            rc = mf_parse(in, n, mask, &m, &off);
            if (rc == MF_OK && mf_recheck(&m, mask) != MF_OK) { /* M-23: an accepted input re-validates */
                fprintf(stderr, "mfcheck: accepted input failed mf_recheck\n");
                return 3;
            }
            printf("%d %s %s %zu\n", rc, mf_err_name(rc), mf_err_class(rc), rc == MF_OK ? (size_t)0 : off);
        }
        return 0;
    }
usage:
    fprintf(stderr, "usage: mfcheck dump [--cpus MASK] FILE | mfcheck batch [--cpus MASK]\n");
    return 2;
}
