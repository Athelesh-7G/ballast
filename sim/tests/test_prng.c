/* sim/tests/test_prng.c: the simulator PRNG against known-answer vectors of an independent Python implementation
 * (tests/scripts/prng_kat.py; docs/SIM_SPEC.md S-2, S-3). Every expected value below is pasted from that script's
 * output. */
#include <stdio.h>
#include <string.h>

#include "sim_prng.h"
#include "th.h"

static void PRNG_kat_splitmix64(void)
{
    static const uint64_t w0[4] = {UINT64_C(0xe220a8397b1dcdaf), UINT64_C(0x6e789e6aa1b965f4),
                                   UINT64_C(0x06c45d188009454f), UINT64_C(0xf88bb8a8724c81ec)};
    static const uint64_t w1[4] = {UINT64_C(0x157a3807a48faa9d), UINT64_C(0xd573529b34a1d093),
                                   UINT64_C(0x2f90b72e996dccbe), UINT64_C(0xa2d419334c4667ec)};
    uint64_t x = 0, y = UINT64_C(0x0123456789ABCDEF);
    int i;
    for (i = 0; i < 4; i++) {
        CK(sim_splitmix64(&x) == w0[i]);
        CK(sim_splitmix64(&y) == w1[i]);
    }
}

static void PRNG_kat_xoshiro_state_1234(void)
{
    static const uint64_t w[4] = {UINT64_C(0x0000000000002d00), UINT64_C(0x0000000000000000),
                                  UINT64_C(0x000000005a007080), UINT64_C(0x10e0000000009d80)};
    sim_rng_t g = {{1, 2, 3, 4}};
    int i;
    for (i = 0; i < 4; i++)
        CK(sim_rng_next(&g) == w[i]);
}

static void PRNG_kat_streams(void)
{
    static const uint64_t s1[SIM_NCOMP][2] = {
        {UINT64_C(0xb3f2af6d0fc710c5), UINT64_C(0x853b559647364cea)},
        {UINT64_C(0x458df629d8b843a8), UINT64_C(0xd14224b2094538be)},
        {UINT64_C(0x6ba2853a8f9ab35c), UINT64_C(0x73df73266c60db9c)},
        {UINT64_C(0x41495bbaf3c923eb), UINT64_C(0x5708d4d65d57dd36)},
        {UINT64_C(0x6b5b30a956862ed1), UINT64_C(0x66cb2352a60ee73b)},
        {UINT64_C(0xf2cace19b707b7d4), UINT64_C(0x4952fd714c300742)},
        {UINT64_C(0xe92b0d810594b68e), UINT64_C(0xb25546bc509b3070)}};
    static const uint64_t s42[SIM_NCOMP][2] = {
        {UINT64_C(0x15780b2e0c2ec716), UINT64_C(0x6104d9866d113a7e)},
        {UINT64_C(0xfe647e5153400883), UINT64_C(0x7fcb8e42f6a75c30)},
        {UINT64_C(0x74ea6fa5b404cb63), UINT64_C(0xc30cf7fab43cbe38)},
        {UINT64_C(0x46cfa1d25e24982c), UINT64_C(0xb606bc1da08ce61e)},
        {UINT64_C(0x1280592a37658ea5), UINT64_C(0xf8c287509164c2a9)},
        {UINT64_C(0xca2a6fd9c338741e), UINT64_C(0xfe17f358530a6c13)},
        {UINT64_C(0xc9c17e2f3c220039), UINT64_C(0x1231e18fb2fc3464)}};
    sim_rng_t g[SIM_NCOMP], h[SIM_NCOMP];
    int k;
    sim_rng_streams(1, g, SIM_NCOMP);
    sim_rng_streams(42, h, SIM_NCOMP);
    for (k = 0; k < (int)SIM_NCOMP; k++) {
        CK(sim_rng_next(&g[k]) == s1[k][0] && sim_rng_next(&g[k]) == s1[k][1]);
        CK(sim_rng_next(&h[k]) == s42[k][0] && sim_rng_next(&h[k]) == s42[k][1]);
    }
}

static void PRNG_kat_uniform(void)
{
    static const uint64_t w[5] = {167768, 180232, 177492, 55663, 60641};
    static const uint64_t w9[10] = {6, 3, 5, 4, 3, 7, 6, 1, 5, 8};
    sim_rng_t g[SIM_NCOMP];
    int i;
    sim_rng_streams(42, g, 1);
    for (i = 0; i < 5; i++)
        CK(sim_uniform(&g[0], 50000, 200000) == w[i]);
    sim_rng_streams(42, g, 1);
    CK(sim_uniform(&g[0], 0, UINT64_MAX) == UINT64_C(0x15780b2e0c2ec716));
    sim_rng_streams(7, g, 5);
    for (i = 0; i < 10; i++)
        CK(sim_uniform(&g[4], 1, 9) == w9[i]);
}

/* S-2: drawing from one component never shifts another component's draws */
static void PRNG_neg_components_independent(void)
{
    sim_rng_t a[SIM_NCOMP], b[SIM_NCOMP];
    int i, k, same = 1;
    sim_rng_streams(99, a, SIM_NCOMP);
    sim_rng_streams(99, b, SIM_NCOMP);
    for (i = 0; i < 1000; i++)
        (void)sim_rng_next(&a[0]); /* extra draws in component 0 only */
    for (k = 1; k < (int)SIM_NCOMP; k++)
        for (i = 0; i < 16; i++)
            same = same && sim_rng_next(&a[k]) == sim_rng_next(&b[k]);
    CK(same);
    sim_rng_streams(99, b, SIM_NCOMP); /* and component 0 itself did move */
    CK(sim_rng_next(&a[0]) != sim_rng_next(&b[0]));
}

static void PRNG_neg_lo_above_hi_no_draw(void)
{
    sim_rng_t g[1], h[1];
    sim_rng_streams(5, g, 1);
    sim_rng_streams(5, h, 1);
    CK(sim_uniform(&g[0], 10, 9) == 10);
    CK(sim_rng_next(&g[0]) == sim_rng_next(&h[0])); /* no draw was consumed */
    CK(sim_uniform(&g[0], 3, 3) == 3);
}

static const th_case_t cases[] = {
    {"PRNG_kat_splitmix64", PRNG_kat_splitmix64},
    {"PRNG_kat_xoshiro_state_1234", PRNG_kat_xoshiro_state_1234},
    {"PRNG_kat_streams", PRNG_kat_streams},
    {"PRNG_kat_uniform", PRNG_kat_uniform},
    {"PRNG_neg_components_independent", PRNG_neg_components_independent},
    {"PRNG_neg_lo_above_hi_no_draw", PRNG_neg_lo_above_hi_no_draw},
};

int main(void) { return th_run("test_prng", cases, sizeof cases / sizeof cases[0]); }
