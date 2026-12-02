/* Host tool: error of the plant's remainder step (ONE explicit-Euler step over everything past
 * max_substeps sub-steps) against 1 ms sub-steps over the same gap. Output is E-H evidence for
 * docs/VEHICLE_HARNESS.md section 5 and the P-A8 proposal on the remainder step. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "../common/bv_model.h"
#include "../common/bv_params.h"

int main(int argc, char **argv) {
    if (argc != 2) { fprintf(stderr, "usage: %s <rendered params>\n", argv[0]); return 2; }
    static char text[16384];
    FILE *f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 2; }
    size_t n = fread(text, 1, sizeof text - 1, f);
    fclose(f);
    bv_params p;
    char err[160];
    if (bv_params_parse(text, n, &p, err, sizeof err)) { fprintf(stderr, "%s\n", err); return 2; }
    const int gaps_ms[] = {21, 35, 100, 500};
    struct { const char *name; double s, ey, epsi, delta; } st[] = {
        {"bend, delta=0, e_y=0.2 m, e_psi=0.01 rad", 120.0, 0.2, 0.01, 0.0},
        {"bend, delta=L*kappa (feed-forward), e_y=0, e_psi=0", 120.0, 0.0, 0.0, 0.0 /* set below */},
        {"bend, delta=+0.10 (clamp), e_y=0.5 m, e_psi=-0.02 rad", 120.0, 0.5, -0.02, 0.10},
    };
    st[1].delta = p.wheelbase_m * p.bend_kappa;
    printf("# plant remainder-step error table (E-H, host, from %s)\n", argv[1]);
    printf("# remainder = gap - max_substeps*substep; method: %lld x %lld us Euler + ONE Euler step over the remainder, vs 1 ms Euler throughout\n",
           (long long)p.max_substeps, (long long)p.substep_us);
    printf("state,gap_ms,remainder_ms,lag,abs_err_e_y_m,abs_err_e_psi_rad,abs_err_s_m\n");
    for (size_t k = 0; k < sizeof st / sizeof st[0]; k++)
        for (int i = 0; i < 4; i++) {
            bv_plant a, ref;
            bv_plant_init(&a, 0);
            a.x.s = st[k].s;
            a.x.e_y = st[k].ey;
            a.x.e_psi = st[k].epsi;
            ref = a;
            int64_t gap = (int64_t)gaps_ms[i] * 1000;
            bv_plant_advance(&a, &p, gap, p.v_mps, st[k].delta);
            for (int64_t t = p.substep_us; t <= gap; t += p.substep_us) bv_plant_advance(&ref, &p, t, p.v_mps, st[k].delta);
            printf("\"%s\",%d,%.3f,%d,%.6e,%.6e,%.6e\n", st[k].name, gaps_ms[i], (double)a.lag_us / 1000.0, a.lag, fabs(a.x.e_y - ref.x.e_y),
                   fabs(a.x.e_psi - ref.x.e_psi), fabs(a.x.s - ref.x.s));
        }
    return 0;
}
