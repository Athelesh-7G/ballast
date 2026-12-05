/* sim/include/sim_prng.h: the simulator PRNG (docs/SIM_SPEC.md S-2, S-3): xoshiro256** with 64-bit outputs, seeded
 * by splitmix64, one stream per component. Pure C11 (no clock, I/O, allocation or static state). Also used by the
 * fuzz harness (tests/fuzz/), so a fuzz seed reproduces the same inputs on every host. */
#ifndef BALLAST_SIM_PRNG_H
#define BALLAST_SIM_PRNG_H

#include <stdint.h>

/* S-3 components, in seeding order */
enum {
    SIM_C_RUNTIME = 0, SIM_C_PROXY, SIM_C_EVIDENCE, SIM_C_JOURNAL, SIM_C_FAULTS, SIM_C_CAMPAIGN, SIM_C_BOOT, SIM_NCOMP
};

typedef struct {
    uint64_t s[4];
} sim_rng_t;

/* splitmix64: advances *x and returns the next output */
uint64_t sim_splitmix64(uint64_t *x);
/* xoshiro256**: the next output */
uint64_t sim_rng_next(sim_rng_t *g);
/* S-2: lo + next() mod (hi − lo + 1); the full range [0, 2^64 − 1] returns next(); lo > hi returns lo (no draw) */
uint64_t sim_uniform(sim_rng_t *g, uint64_t lo, uint64_t hi);
/* S-2: splitmix64 state = seed; stream k (k = 0 … n − 1, S-3 order) takes the next four splitmix64 outputs */
void sim_rng_streams(uint64_t seed, sim_rng_t *g, uint32_t n);

#endif
