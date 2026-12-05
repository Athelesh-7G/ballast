/* sim/src/prng.c: xoshiro256** seeded by splitmix64, one stream per component (docs/SIM_SPEC.md S-2, S-3).
 * Pure C11: no clock, I/O, allocation or static state; the caller owns every generator state. */
#include "sim_prng.h"

uint64_t sim_splitmix64(uint64_t *x)
{
    uint64_t z;
    *x += UINT64_C(0x9E3779B97F4A7C15);
    z = *x;
    z = (z ^ (z >> 30)) * UINT64_C(0xBF58476D1CE4E5B9);
    z = (z ^ (z >> 27)) * UINT64_C(0x94D049BB133111EB);
    return z ^ (z >> 31);
}

static uint64_t rotl(uint64_t v, unsigned k) { return (v << k) | (v >> (64u - k)); }

uint64_t sim_rng_next(sim_rng_t *g)
{
    const uint64_t r = rotl(g->s[1] * 5u, 7) * 9u;
    const uint64_t t = g->s[1] << 17;
    g->s[2] ^= g->s[0];
    g->s[3] ^= g->s[1];
    g->s[1] ^= g->s[2];
    g->s[0] ^= g->s[3];
    g->s[2] ^= t;
    g->s[3] = rotl(g->s[3], 45);
    return r;
}

uint64_t sim_uniform(sim_rng_t *g, uint64_t lo, uint64_t hi)
{
    uint64_t span, v;
    if (lo > hi)
        return lo;
    span = hi - lo + 1u; /* 0 only for the full range */
    v = sim_rng_next(g);
    return span ? lo + v % span : v;
}

void sim_rng_streams(uint64_t seed, sim_rng_t *g, uint32_t n)
{
    uint64_t x = seed;
    uint32_t k;
    int i;
    for (k = 0; k < n; k++)
        for (i = 0; i < 4; i++)
            g[k].s[i] = sim_splitmix64(&x);
}
