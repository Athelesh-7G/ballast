#!/usr/bin/env python3
"""scripts/dlive-denominators.py: independent check of the 'n/2000'-style denominators (PROMPT 29, T4). For every live
run it reads the RAW actuator_gw.csv and the ballastd log (not the replay JSON): the candidate START mono_us, the rows
with ts_us in [START, START + 20 s), the cycle-number span of those rows (gaps) and the median row period.
  dlive-denominators.py [RAW_ROOT]    prints one line per run"""
import csv, glob, os, re, statistics, sys

root = sys.argv[1] if len(sys.argv) > 1 else "results/raw/dlive"
print("run_id rows_in_20s cycle_span gaps median_period_us rows_total")
for d in sorted(glob.glob(os.path.join(root, "dl-*"))):
    lg, gw = glob.glob(os.path.join(d, "*.ballastd.log")), glob.glob(os.path.join(d, "*_actuator_gw.csv"))
    if not lg or not gw:
        continue
    st = None
    for l in open(lg[0]):
        m = re.search(r"mono_us=(\d+) ev=START aid=", l)
        if m:
            st = int(m.group(1))
            break
    rows = list(csv.DictReader(open(gw[0])))
    if st is None:
        print(os.path.basename(d), "no_START", "-", "-", "-", len(rows))
        continue
    w = [r for r in rows if st <= int(r["ts_us"]) < st + 20_000_000]
    cyc = [int(r["cycle"]) for r in w]
    span = (max(cyc) - min(cyc) + 1) if cyc else 0
    per = statistics.median(int(b["ts_us"]) - int(a["ts_us"]) for a, b in zip(rows, rows[1:]))
    print(os.path.basename(d), len(w), span, span - len(w), per, len(rows))
