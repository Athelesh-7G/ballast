/* workloads/telematics-agent/tools/ta_cachegen.c: host tool (A11). Writes the reference v1 cache (ta_v1_generate) and
 * its v2 conversion (ta_v1_to_v2) to two files, so that target files can be compared by SHA-256 against what the
 * documented formats define. Usage: ta_cachegen V1_OUT V2_OUT. Built by scripts/test-candidates.sh. */
#include <stdio.h>
#include "../ta_logic.h"

static int put(const char *p, const char *b, size_t n) {
    FILE *f = fopen(p, "wb");
    if (!f) { perror(p); return -1; }
    size_t w = fwrite(b, 1, n, f);
    if (fclose(f) != 0 || w != n) { perror(p); return -1; }
    return 0;
}

int main(int argc, char **argv) {
    static char v1[16384], v2[16384];
    if (argc != 3) { fprintf(stderr, "usage: ta_cachegen V1_OUT V2_OUT\n"); return 2; }
    size_t n = ta_v1_generate(v1, sizeof v1);
    long m = n ? ta_v1_to_v2(v1, n, v2, sizeof v2) : -1;
    if (!n || m < 0) { fprintf(stderr, "ta_cachegen: generation failed\n"); return 1; }
    if (put(argv[1], v1, n) || put(argv[2], v2, (size_t)m)) return 1;
    printf("v1_bytes=%zu v2_bytes=%ld\n", n, m);
    return 0;
}
