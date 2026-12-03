#!/usr/bin/env python3
"""scripts/lib/a8b-facts.py: ranges cited in docs (PLATFORM_FACTS A8b rows, VEHICLE_HARNESS "Known baseline noise", P-A8-7/P-A8-8),
computed from results/qnx/a8b/summary.json over the VALID runs only. Usage: python3 scripts/lib/a8b-facts.py > results/logs/a8b-facts-ranges.txt"""
import json
o=json.load(open('results/qnx/a8b/summary.json'))
R=[r for r in o['runs'] if r['validity']['valid']]
def rng(xs): xs=[x for x in xs if x is not None]; return (min(xs),max(xs)) if xs else None
hic=[(r['scenario'],h) for r in R for h in r['hiccup']]
print("detector files", len(hic), "by sc", {s:sum(1 for x,_ in hic if x==s) for s in ('H1','H2','CAL')})
for s in ('H1','H2','CAL'):
  hs=[h for x,h in hic if x==s]
  print(s,"gaps",rng([h['gaps'] for h in hs]),">500",rng([h['gaps_gt_500us'] for h in hs]),">1000",sum(h['gaps_gt_1000us'] for h in hs),"max",rng([h['max_gap_us'] for h in hs]),"p99",rng([h['p99_gap_us'] for h in hs]))
print("all max gap", max(h['max_gap_us'] for _,h in hic), "gt1000 total", sum(h['gaps_gt_1000us'] for _,h in hic))
print("iter min ns",rng([h['iter_min_ns'] for _,h in hic]),"median",rng([h['iter_median_ns'] for _,h in hic]))
print("timebase |rel err| max", max(abs(h['timebase_rel_err']) for _,h in hic), "anchor e", rng([h['anchor_err_ns'] for _,h in hic]))
hosts=[(r['run_id'],r['scenario'],r['host']) for r in R if r['host']]
print("sampler own ms/s", rng([float(h['meta']['own_cpu_ms_per_s']) for _,_,h in hosts]), "interval max ms", rng([h['interval_ms']['max'] for _,_,h in hosts]), "coverage", rng([float(h['meta']['coverage']) for _,_,h in hosts]), "missed", sum(int(h['meta']['missed_intervals']) for _,_,h in hosts), "read_errors", sum(int(h['meta']['read_errors']) for _,_,h in hosts))
fmin=min(x['freq_khz_min'] for _,_,h in hosts for x in h['per_cpu'].values() if x['freq_khz_min']); fmax=max(x['freq_khz_max'] for _,_,h in hosts for x in h['per_cpu'].values() if x['freq_khz_max'])
print("freq kHz range all runs", fmin, fmax)
for sc in ('H0','H1','H2','H3s','CAL'):
  hs=[h for _,s,h in hosts if s==sc]
  v=[t for h in hs for t in h['threads'] if t['likely_vcpu_thread']]
  print(sc,"vcpu rd ms/s",rng([round(t['run_delay_ms_per_s'],3) for t in v]),"rd max per100ms",rng([round(t['run_delay_ms_per_100ms_sample']['max'],3) for t in v]),"nv/s",rng([round(t['nonvol_cs_per_s'],1) for t in v]),"mig",rng([t['migrations_between_samples'] for t in v]),
        "nonQEMU per watched core", rng([round(x['non_qemu_busy_s_per_s_approx'],3) for h in hs for c,x in h['per_cpu'].items() if c in ('0','2','4','6')]),
        "irq",rng([round(x['irq_ticks_per_s'],2) for h in hs for x in h['per_cpu'].values()]),"softirq",rng([round(x['softirq_ticks_per_s'],2) for h in hs for x in h['per_cpu'].values()]),"steal",rng([round(x['steal_ticks_per_s'],2) for h in hs for x in h['per_cpu'].values()]))
  for h in hs:
    for t in h['threads']:
      if t['tid']==6140 and sc=='H3s': print("   6140 H3s rd ms/s", round(t['run_delay_ms_per_s'],3), "max/100ms", round(t['run_delay_ms_per_100ms_sample']['max'],3))
  print("  ",sc,"SMT siblings 1,3,5,7 busy s/s",rng([round(x['busy_s_per_s'],4) for h in hs for c,x in h['per_cpu'].items() if c in ('1','3','5','7')]))
  if sc=='H3s': print("   H3s other vcpu threads rd ms/s", rng([round(t['run_delay_ms_per_s'],3) for t in v if t['tid']!=6140]))
ev=[(r['run_id'],e['event'],e['tid']) for r in R if r['host'] for e in r['host']['event_list'] if e['event']!='appeared']
print("non-appeared events", len(ev), set(x[1] for x in ev))
