#!/usr/bin/env python3
"""scripts/a13-phase-proxy.py: PROMPT 22 W1(c)/W3 phase analysis of lka_steer per-cycle data (read-only).

  a13-phase-proxy.py proxy --c0 TRIALDIR... --trial TRIALDIR...
      W1(c) PROXY (SUPPORTED INFERENCE, not direct phase data: the worker exports no per-cycle timestamps).
      Per measured cycle (200..6199): e2e (actuator_gw e2e_us; +inf = no command by the deadline) and lka wake delay
      (lka ts_us - release_us). A cycle is OVERLAPPED when its e2e > the max e2e of the --c0 trials (data-derived),
      separately when its wake delay > the max wake delay of the --c0 trials. Prints per trial: the regime fractions,
      the distribution of e2e and wake delay over overlapped cycles, lag-1 differences, and the slope (us/cycle, least
      squares) of wake delay (always finite) and of finite e2e versus cycle index within runs of >= 20 consecutive
      overlapped cycles. Constant phase predicts: overlapped fraction near 0 or 1, a narrow overlapped delay
      distribution, small lag-1 differences and slopes near 0; a drifting phase predicts ramps (slope = phase advance).
  a13-phase-proxy.py sweep --trial TRIALDIR --lka-period-us P --worker-period-us W
      W3: predicted sweep period in cycles = P / |W - P| (the per-cycle phase advance is |W - P| us); the sweep period
      ESTIMATED from the wake-delay series by AUTOCORRELATION: the first local maximum above 0.3 AFTER the first zero
      crossing of the ACF (fixed before the W3 data were analysed; the strongest peak in lags 20..2000 is printed too);
      actual lka period (release_us and ts_us differences) and, with --health FILE, the worker's own readback
      (period_us, periods, uptime_s; no per-cycle worker timestamps exist); miss fraction; late cycles per 100-cycle bin.
Uses scripts/summarize.py loaders (same window and CSV reading)."""
import argparse, importlib.util, math, os, statistics, sys

HERE = os.path.dirname(os.path.abspath(__file__))
_s = importlib.util.spec_from_file_location("summ", os.path.join(HERE, "summarize.py"))
S = importlib.util.module_from_spec(_s); _s.loader.exec_module(S)
LO, HI = 200, 6200


def series(d):
    t = S.load_trial(d)
    e2e = S.window_e2e(t, 200, 6000)
    lka = sorted((r for r in t["lka"] if LO <= int(r["cycle"]) < HI), key=lambda r: int(r["cycle"]))
    wake = [int(r["ts_us"]) - int(r["release_us"]) for r in lka]
    cyc = [int(r["cycle"]) for r in lka]
    return t["meta"]["trial_id"], cyc, e2e, wake


def slope(xs, ys):
    n = len(xs); mx = sum(xs) / n; my = sum(ys) / n
    sxx = sum((x - mx) ** 2 for x in xs)
    return sum((x - mx) * (y - my) for x, y in zip(xs, ys)) / sxx if sxx else 0.0


def runs(flags):
    out, start = [], None
    for i, f in enumerate(flags + [False]):
        if f and start is None:
            start = i
        elif not f and start is not None:
            out.append((start, i)); start = None
    return out


def pct(v, p):
    s = sorted(v); return S.nearest_rank(s, p) if s else None


def describe(name, vals):
    fin = [v for v in vals if v != math.inf]
    if not vals:
        return f"{name}: none"
    return (f"{name}: n {len(vals)} (censored {len(vals) - len(fin)}) min {min(fin) if fin else '-'} p5 {pct(fin, .05)} p50 {pct(fin, .5)} "
            f"p95 {pct(fin, .95)} max {max(fin) if fin else '-'}" + (f" IQR {pct(fin, .75) - pct(fin, .25)}" if fin else ""))


def proxy(a):
    c0e, c0w = [], []
    for d in a.c0:
        _, _, e, w = series(d); c0e += [v for v in e if v != math.inf]; c0w += w
    the, thw = max(c0e), max(c0w)
    print(f"thresholds from {len(a.c0)} C0 trials: e2e max {the} us (n {len(c0e)}), wake-delay max {thw} us (n {len(c0w)})")
    for d in a.trial:
        tid, cyc, e2e, wake = series(d)
        n = len(cyc)
        oe = [v > the for v in e2e]; ow = [v > thw for v in wake]
        print(f"\n== {tid} ({os.path.basename(d)}): {n} cycles")
        print(f"regime by e2e > {the}: overlapped {sum(oe)} / {n} = {sum(oe) / n:.4f}; by wake delay > {thw}: overlapped {sum(ow)} / {n} = {sum(ow) / n:.4f}")
        print("  " + describe("e2e of e2e-overlapped cycles", [v for v, f in zip(e2e, oe) if f]))
        print("  " + describe("wake delay of wake-overlapped cycles", [v for v, f in zip(wake, ow) if f]))
        print("  " + describe("wake delay, all cycles", wake))
        d1 = [abs(wake[i] - wake[i - 1]) for i in range(1, n)]
        de = [abs(e2e[i] - e2e[i - 1]) for i in range(1, n) if e2e[i] != math.inf and e2e[i - 1] != math.inf]
        print(f"  lag-1 |diff| wake delay: p50 {pct(d1, .5)} p95 {pct(d1, .95)} max {max(d1)}; e2e (finite pairs {len(de)}): "
              + (f"p50 {pct(de, .5)} p95 {pct(de, .95)} max {max(de)}" if de else "none"))
        for lab, fl, val in (("wake", ow, wake), ("e2e", oe, e2e)):
            R = [r for r in runs(fl) if r[1] - r[0] >= 20]
            sl = []
            for s0, s1 in R:
                xs = [cyc[i] for i in range(s0, s1) if val[i] != math.inf]; ys = [val[i] for i in range(s0, s1) if val[i] != math.inf]
                if len(xs) >= 20:
                    sl.append(slope(xs, ys))
            allr = runs(fl)
            print(f"  runs of {lab}-overlapped cycles: {len(allr)} (longest {max((b - c for c, b in allr), default=0)}); runs >= 20: {len(R)}; "
                  + (f"slope us/cycle within them: median {statistics.median(sl):.3f} min {min(sl):.3f} max {max(sl):.3f}" if sl else "no slope (no run >= 20 with >= 20 finite values)"))


def acf(x, lag):
    n = len(x); m = sum(x) / n; v = sum((a - m) ** 2 for a in x)
    return sum((x[i] - m) * (x[i + lag] - m) for i in range(n - lag)) / v if v else 0.0


def sweep(a):
    tid, cyc, e2e, wake = series(a.trial)
    t = S.load_trial(a.trial)
    lka = sorted((r for r in t["lka"] if LO <= int(r["cycle"]) < HI), key=lambda r: int(r["cycle"]))
    rel = [int(r["release_us"]) for r in lka]; ts = [int(r["ts_us"]) for r in lka]
    drel = [b - c for c, b in zip(rel, rel[1:])]; dts = [b - c for c, b in zip(ts, ts[1:])]
    print(f"actual lka period over cycles {cyc[0]}..{cyc[-1]}: release_us diff min {min(drel)} p50 {pct(drel, .5)} max {max(drel)}, "
          f"mean {(rel[-1] - rel[0]) / (len(rel) - 1):.3f} us; wake ts_us diff p50 {pct(dts, .5)}, mean {(ts[-1] - ts[0]) / (len(ts) - 1):.3f} us")
    if a.health:
        import json
        w = json.load(open(a.health))["worker"]
        print(f"worker readback ({a.health}): period_us {w['period_us']} busy_us {w['busy_us']} periods {w['periods']} overruns {w['overruns']} "
              f"(self-reported, start of trial; no per-cycle worker timestamps)")
    adv = abs(a.worker_period_us - a.lka_period_us)
    pred = a.lka_period_us / adv if adv else math.inf
    print(f"trial {tid}: lka period {a.lka_period_us} us, worker period {a.worker_period_us} us, per-cycle phase advance {adv} us, "
          f"predicted sweep period {pred:.1f} cycles")
    lags = range(2, min(2001, len(wake) // 2))
    ac = {k: acf(wake, k) for k in lags}
    zero = next((k for k in lags if ac[k] < 0), None)
    first = next((k for k in lags if zero and k > zero and ac[k] > 0.3 and ac[k] >= ac[k - 1] and ac[k] >= ac.get(k + 1, -2)), None)
    strong = max((k for k in lags if k >= 20), key=lambda k: ac[k])
    print(f"autocorrelation of the wake-delay series: first zero crossing at lag {zero}; first local max above 0.3 after it at lag {first}"
          + (f" (r {ac[first]:.3f})" if first else "") + f"; strongest peak in 20..{max(lags)} at lag {strong} (r {ac[strong]:.3f})")
    est = first
    if est:
        print(f"estimated sweep period {est} cycles; relative difference to the prediction {abs(est - pred) / pred * 100:.1f} %")
    else:
        print("estimated sweep period: none (no periodic structure found)")
    late = [v == math.inf or v > 5000 for v in e2e]
    print(f"miss fraction (e2e > 5000 or no command): {sum(late)} / {len(late)} = {sum(late) / len(late):.4f}")
    print("late cycles per 100-cycle bin: " + " ".join(str(sum(late[i:i + 100])) for i in range(0, len(late), 100)))
    print("wake-delay p50 per 100-cycle bin: " + " ".join(str(pct(wake[i:i + 100], .5)) for i in range(0, len(wake), 100)))


def main(argv):
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("proxy"); p.add_argument("--c0", nargs="+", required=True); p.add_argument("--trial", nargs="+", required=True)
    w = sub.add_parser("sweep"); w.add_argument("--trial", required=True); w.add_argument("--lka-period-us", type=int, required=True)
    w.add_argument("--worker-period-us", type=int, required=True); w.add_argument("--health")
    a = ap.parse_args(argv)
    (proxy if a.cmd == "proxy" else sweep)(a)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
