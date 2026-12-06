#!/usr/bin/env python3
"""tests/ref/pd_probes.py OUT: black-box probes of the PENDING readings PD-3 ... PD-6 (docs/REFMODEL_SCOPE.md).

Writes a ref-events file; run it through tests/ref/compare.py to see the core's and the model's output on each
silence of the SPEC (decision request DR-C3 in docs/SPEC_QUESTIONS.md). Evidence for the decision request only."""
import os, sys; sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import refmodel as R, drive as D, spec_examples as SX
out=[]
def seq(name, pol, start, build):
    cfg=R.parse_kv(SX.CFG.format(p=pol).split()[1:],R.CFG_KEYS,"CFG"); profs=[R.parse_kv(SX.MIRROR.split()[1:],R.PROF_KEYS,"PROF")]
    m=R.Model(cfg,profs); L=[start]; m.step(R.parse_ev(start)); build(m,L)
    out.extend([SX.CFG.format(p=pol),"PROFS",SX.MIRROR,f"SEQ {name}"]+L+["END"])
def send(m,L,e): m.step(R.parse_ev(e)); L.append(e)
ST="EV 1 1000 START update=1 from=1 to=2 running=1 modes={modes} cpu=3 cap=60 recheck={rc} window_ms=1000 pre_s=120 hold_s={hs} rbw_s=1 ev_s=30 wev_s=5 probe_ms=2000 ready_s=30"
# PD-3: CHECK with future ts / invalid mode / older seq
for tag,kw in (("future",dict(mode=1,seq=2,ts=99999999)),("invalid",dict(mode=3,seq=2,ts=1500)),("older",dict(mode=2,seq=1,ts=1500))):
    def b(m,L,kw=kw):
        send(m,L,"EV 0 1200 MODE mode=1 seq=1 ts=1200"); send(m,L,"EV 0 1300 JD rec=1")
        send(m,L,D.ev("CHECK",2000,target=1,version=1,digest=1,**kw))
        for k in range(4): send(m,L,D.ev("TICK",2000+(k+1)*1000000))
    seq("pd3-"+tag,"full",ST.format(modes=2,rc=3,hs=1),b)
# PD-5: route UNAVAILABLE during PROMOTE EFFECT_WAIT, then let route_switch time out? just observe
def b5(m,L):
    now=D.drive(m,L,1000,stop=lambda m: m.state=="PROMOTE" and m.phase=="EFFECT_WAIT")
    send(m,L,D.ev("SMP",now,sig=R.ROUTE,ts=now,a=3)); now+=1000
    for k in range(3): send(m,L,D.ev("TICK",now+k*50000))
seq("pd5","full",ST.format(modes=6,rc=0,hs=1),b5)
# PD-4: VALIDATE, hold_s=0, recheck PROMOTE, pre-hold via T-31, then UNKNOWN hold, then U + all pass at once
def b4(m,L):
    now=D.drive(m,L,1000,stop=lambda m: m.state=="VALIDATE")
    now+=100000; send(m,L,D.ev("MODE",now,mode=2,seq=m.mode_seq+1,ts=now))
    for e in D.samples(m,now): send(m,L,e)
    send(m,L,D.ev("TICK",now))
    now+=100000; send(m,L,D.ev("SMP",now,sig=R.READY,ts=now,a=2)); send(m,L,D.ev("TICK",now))
    now+=100000; send(m,L,D.ev("MODE",now,mode=1,seq=m.mode_seq+1,ts=now))
    for e in D.samples(m,now): send(m,L,e)
    send(m,L,D.ev("TICK",now))
    print("pd4 pending:",m.pending, file=sys.stderr)
seq("pd4","full",ST.format(modes=2,rc=2,hs=0),b4)
# PD-6: CUNAV in WATCH, then again after COMMITTED (repeated and terminal)
def b6(m,L):
    now=D.drive(m,L,1000,stop=lambda m: m.state=="WATCH")
    send(m,L,D.ev("CUNAV",now))
    now=D.drive(m,L,now)
    send(m,L,D.ev("CUNAV",now+1000))
    print("pd6 pending:",m.pending, m.state, file=sys.stderr)
seq("pd6","full",ST.format(modes=6,rc=0,hs=1),b6)
open(sys.argv[1],"w").write("\n".join(out)+"\n")
