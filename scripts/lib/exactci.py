#!/usr/bin/env python3
"""Exact intervals with the standard library only (A8c Amendment 1). Tests: tests/scripts/test_exactci.py.

poisson_exact(k): Garwood exact two-sided interval for a Poisson mean, found by bisection on the Poisson CDF
  (via the regularized incomplete gamma function): lo solves P(X >= k; lo) = a/2, hi solves P(X <= k; hi) = a/2.
clopper_pearson(k, n): exact binomial interval by bisection on the binomial CDF (via the regularized incomplete beta).
rate_ratio(k1, n1, k2, n2): r1/r2 with p = k1/(k1+k2), CP interval on p, ratio = p/(1-p) * n2/n1.
"""
import math

ALPHA = 0.05


def _gser(a, x):
    s = term = 1.0 / a
    ap = a
    for _ in range(100000):
        ap += 1
        term *= x / ap
        s += term
        if abs(term) < abs(s) * 1e-15:
            break
    return s * math.exp(-x + a * math.log(x) - math.lgamma(a))


def _gcf(a, x):
    tiny = 1e-300
    b = x + 1 - a; c = 1 / tiny; d = 1 / b; h = d
    for i in range(1, 100000):
        an = -i * (i - a); b += 2
        d = an * d + b; d = tiny if abs(d) < tiny else d
        c = b + an / c; c = tiny if abs(c) < tiny else c
        d = 1 / d; delta = d * c; h *= delta
        if abs(delta - 1) < 1e-15:
            break
    return math.exp(-x + a * math.log(x) - math.lgamma(a)) * h


def gammp(a, x):
    """Regularized lower incomplete gamma P(a, x)."""
    if x <= 0:
        return 0.0
    return _gser(a, x) if x < a + 1 else 1.0 - _gcf(a, x)


def poisson_cdf(k, lam):
    """P(X <= k) = 1 - P(k+1, lam)."""
    return 1.0 if lam <= 0 else 1.0 - gammp(k + 1, lam)


def _betacf(a, b, x):
    tiny = 1e-300
    qab, qap, qam = a + b, a + 1, a - 1
    c = 1.0; d = 1 - qab * x / qap; d = tiny if abs(d) < tiny else d; d = 1 / d; h = d
    for m in range(1, 100000):
        m2 = 2 * m
        aa = m * (b - m) * x / ((qam + m2) * (a + m2))
        d = 1 + aa * d; d = tiny if abs(d) < tiny else d
        c = 1 + aa / c; c = tiny if abs(c) < tiny else c
        d = 1 / d; h *= d * c
        aa = -(a + m) * (qab + m) * x / ((a + m2) * (qap + m2))
        d = 1 + aa * d; d = tiny if abs(d) < tiny else d
        c = 1 + aa / c; c = tiny if abs(c) < tiny else c
        d = 1 / d; delta = d * c; h *= delta
        if abs(delta - 1) < 1e-15:
            break
    return h


def betai(a, b, x):
    """Regularized incomplete beta I_x(a, b)."""
    if x <= 0:
        return 0.0
    if x >= 1:
        return 1.0
    bt = math.exp(math.lgamma(a + b) - math.lgamma(a) - math.lgamma(b) + a * math.log(x) + b * math.log(1 - x))
    if x < (a + 1) / (a + b + 2):
        return bt * _betacf(a, b, x) / a
    return 1 - bt * _betacf(b, a, 1 - x) / b


def _bisect(f, lo, hi, it=200):
    """f increasing in [lo, hi]; returns the root of f = 0."""
    for _ in range(it):
        mid = (lo + hi) / 2
        if f(mid) < 0:
            lo = mid
        else:
            hi = mid
    return (lo + hi) / 2


def poisson_exact(k, alpha=ALPHA):
    if k < 0:
        return None
    big = k + 50 * math.sqrt(k + 1) + 50
    lo = 0.0 if k == 0 else _bisect(lambda lam: (1 - poisson_cdf(k - 1, lam)) - alpha / 2, 0.0, big)
    hi = _bisect(lambda lam: alpha / 2 - poisson_cdf(k, lam), 0.0, big)
    return lo, hi


def binom_cdf(k, n, p):
    """P(X <= k) for Binomial(n, p) = I_{1-p}(n-k, k+1)."""
    if k < 0:
        return 0.0
    if k >= n:
        return 1.0
    return betai(n - k, k + 1, 1 - p)


def clopper_pearson(k, n, alpha=ALPHA):
    if n <= 0 or k < 0 or k > n:
        return None
    lo = 0.0 if k == 0 else _bisect(lambda p: (1 - binom_cdf(k - 1, n, p)) - alpha / 2, 0.0, 1.0)
    hi = 1.0 if k == n else _bisect(lambda p: alpha / 2 - binom_cdf(k, n, p), 0.0, 1.0)
    return lo, hi


def rate_per(k, n, per=100000, alpha=ALPHA):
    if n <= 0:
        return {"k": k, "n": n, "rate": None, "lo": None, "hi": None}
    lo, hi = poisson_exact(k, alpha)
    return {"k": k, "n": n, "rate": k * per / n, "lo": lo * per / n, "hi": hi * per / n}


def rate_ratio(k1, n1, k2, n2, alpha=ALPHA):
    out = {"k1": k1, "n1": n1, "k2": k2, "n2": n2, "estimable": False, "ratio": None, "lo": None, "hi": None, "note": ""}
    if k1 + k2 == 0:
        out["note"] = "not estimable: no events in either dataset; the data allow no bound"
        return out
    pl, ph = clopper_pearson(k1, k1 + k2, alpha)
    f = n2 / n1
    conv = lambda p: None if p >= 1 else p / (1 - p) * f
    if k2 == 0:
        out["lo"] = conv(pl)
        out["note"] = "not estimable (k2 = 0); the data allow only the lower bound"
        return out
    out.update(estimable=True, ratio=k1 / k2 * f, lo=conv(pl), hi=conv(ph))
    return out


def relation(a, b):
    """Interval a relative to interval b: 'below' (a.hi < b.lo), 'above' (a.lo > b.hi) or 'overlap'."""
    if a[1] < b[0]:
        return "below"
    if a[0] > b[1]:
        return "above"
    return "overlap"
