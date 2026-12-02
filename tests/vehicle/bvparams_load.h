/* Loads the rendered parameter file (build/host/a8.params, made from config/functions.json) so the tests
 * use the configured values, not copies of them. */
#ifndef BVPARAMS_LOAD_H
#define BVPARAMS_LOAD_H
#include <stdio.h>
#include <stdlib.h>
#include "../../vehicle/common/bv_params.h"

static char bvt_params_text[16384];
static size_t bvt_params_len;
static bv_params bvt_load_params(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: %s <rendered params file>\n", argv[0]); exit(2); }
    FILE *f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); exit(2); }
    bvt_params_len = fread(bvt_params_text, 1, sizeof bvt_params_text - 1, f);
    fclose(f);
    bv_params p;
    char err[160];
    if (bv_params_parse(bvt_params_text, bvt_params_len, &p, err, sizeof err)) { fprintf(stderr, "params: %s\n", err); exit(2); }
    return p;
}
#endif
