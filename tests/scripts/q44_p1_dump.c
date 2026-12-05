/* tests/scripts/q44_p1_dump.c: write the full trace of every P-1 failing run (PROMPT 19-C step S1, Q-44).
 * Host tool, built and run by tests/scripts/q44_classify.py; not part of any library and not a test.
 *
 * It includes sim/tests/test_props.c unchanged, so the runs are enumerated and executed exactly as test_props does
 * (next_run, do_run, p1_ok: same setups, same observer, same seeds, both policies). For every run whose P-1 verdict
 * fails it writes <dir>/<n>.trace: one "# run ..." header line (the test_props setup text and the end-of-run result
 * fields), then the complete simulator trace. Nothing is minimised or changed.
 *
 *   q44_p1_dump A..B DIR     prints "# q44-dump: runs=<n> p1_fail=<n>" at the end; exit 0, or 2 on a usage error
 * Evidence class E-H (host simulator, simulated clock). */
#define main test_props_main_unused
#include "../../sim/tests/test_props.c"
#undef main

int main(int argc, char **argv)
{
    static orc_t o;
    static sim_result_t x;
    uint64_t it = 0, nrun = 0, nfail = 0;
    run_t r;
    char *dots;
    if (argc != 3 || !(dots = strstr(argv[1], ".."))) {
        fprintf(stderr, "usage: q44_p1_dump A..B DIR\n");
        return 2;
    }
    SEED_LO = strtoull(argv[1], NULL, 10);
    SEED_HI = strtoull(dots + 2, NULL, 10);
    if (SEED_LO == 0 || SEED_HI < SEED_LO || !load_manifests()) {
        fprintf(stderr, "q44_p1_dump: bad seed range or manifests not loaded (run from the repository root)\n");
        return 2;
    }
    while (next_run(&it, &r)) {
        nrun++;
        do_run(&r, &o, TR, &x);
        if (!p1_ok(&x)) {
            char path[512], setup[1024];
            FILE *f;
            setup_text(&r, setup, sizeof setup);
            snprintf(path, sizeof path, "%s/%06" PRIu64 ".trace", argv[2], nfail);
            f = fopen(path, "w");
            if (!f) {
                fprintf(stderr, "q44_p1_dump: cannot write %s\n", path);
                return 1;
            }
            fprintf(f, "# run %s err=%s state=%s inv_fail=%u null_bad=%u crashed=%u end_backend=%u end_running=%u\n",
                    setup, sim_err_name((int)x.err), core_state_name(x.state), x.inv_fail, x.null_bad, x.crashed,
                    x.end_backend, x.end_running);
            fputs(TR, f);
            fclose(f);
            nfail++;
        }
    }
    printf("# q44-dump: runs=%" PRIu64 " p1_fail=%" PRIu64 "\n", nrun, nfail);
    return 0;
}
