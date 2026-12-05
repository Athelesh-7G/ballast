#!/usr/bin/env python3
"""B2 Task 6/7: independent known-answer vectors for the simulator PRNG (docs/SIM_SPEC.md S-2, S-3), checked by
sim/tests/test_prng.c. splitmix64 and xoshiro256** are implemented here from the algorithm descriptions (Vigna;
Blackman and Vigna), separately from sim/src/prng.c. Usage: tests/scripts/prng_kat.py (no arguments).

Upstream cross-check [UNVERIFIED]: the reference C code was not run here; the first two lines below are the values
usually quoted for it (splitmix64 seed 0, xoshiro256** state {1, 2, 3, 4}) and are printed for comparison only."""
M = (1 << 64) - 1


def splitmix64(x):
    """returns (new state, output)"""
    x = (x + 0x9E3779B97F4A7C15) & M
    z = x
    z = ((z ^ (z >> 30)) * 0xBF58476D1CE4E5B9) & M
    z = ((z ^ (z >> 27)) * 0x94D049BB133111EB) & M
    return x, z ^ (z >> 31)


def rotl(v, k):
    return ((v << k) | (v >> (64 - k))) & M


def xnext(s):
    r = (rotl((s[1] * 5) & M, 7) * 9) & M
    t = (s[1] << 17) & M
    s[2] ^= s[0]
    s[3] ^= s[1]
    s[1] ^= s[2]
    s[0] ^= s[3]
    s[2] ^= t
    s[3] = rotl(s[3], 45)
    return r


def streams(seed, n):
    """S-2: splitmix64 state x = seed; component k gets the next four splitmix64 outputs"""
    x, out = seed & M, []
    for _ in range(n):
        st = []
        for _ in range(4):
            x, z = splitmix64(x)
            st.append(z)
        out.append(st)
    return out


def uniform(s, lo, hi):
    span = (hi - lo + 1) & M
    v = xnext(s)
    return lo + (v % span if span else v)


def h(v):
    return f"0x{v:016x}"


x, outs = 0, []
for _ in range(4):
    x, z = splitmix64(x)
    outs.append(z)
print("splitmix64 seed 0:", " ".join(h(v) for v in outs))
s = [1, 2, 3, 4]
print("xoshiro256** state {1,2,3,4}:", " ".join(h(xnext(s)) for _ in range(4)))
x, outs = 0x0123456789ABCDEF, []
for _ in range(4):
    x, z = splitmix64(x)
    outs.append(z)
print("splitmix64 seed 0x0123456789abcdef:", " ".join(h(v) for v in outs))
for seed in (1, 42):
    for k, st in enumerate(streams(seed, 7)):
        print(f"streams seed {seed} component {k}: first draws", " ".join(h(xnext(st)) for _ in range(2)))
st = streams(42, 1)[0]
print("uniform(50000, 200000) seed 42 component 0:", " ".join(str(uniform(st, 50000, 200000)) for _ in range(5)))
st = streams(42, 1)[0]
print("uniform(0, 2^64-1) seed 42 component 0:", h(uniform(st, 0, M)))
st = streams(7, 5)[4]
print("uniform(1, 9) seed 7 component 4:", " ".join(str(uniform(st, 1, 9)) for _ in range(10)))
