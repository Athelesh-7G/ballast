# A8c Task 6 validity check V5: the generated doc text is present verbatim and every numeric token traces to
# summary.json / vcpu-map.json / config/wake.json / results/logs/a8c-task3-starts.txt. Run from the repo root.
import json,os,re,subprocess,sys
SP=os.path.dirname(os.path.abspath(__file__))
def run(s): return subprocess.run(['python3',f'{SP}/{s}'],capture_output=True,text=True,check=True).stdout
vh=open('docs/VEHICLE_HARNESS.md').read(); pf=open('docs/PLATFORM_FACTS.md').read(); pc=open('docs/PLAN_CHANGE_PROPOSALS.md').read()
r13=run('render13.py'); rpf=run('renderpf.py'); A,B=run('renderpcp.py').split("\n@@SPLIT@@\n")
print("VEHICLE_HARNESS §13.2-13.5 == renderer output (from summary.json, vcpu-map.json; contained verbatim):", r13 in vh)
print("PLATFORM_FACTS A8c rows present verbatim:", all(l in pf for l in rpf.strip().split('\n')))
print("PLAN_CHANGE_PROPOSALS P-A8-7 A8c block present verbatim:", A in pc, "| P-A8-8 note present verbatim:", B.strip() in pc)
pool=set()
def walk(o):
    if isinstance(o,dict):
        for k,v in o.items(): pool.add(str(k)); walk(v)
    elif isinstance(o,list):
        for v in o: walk(v)
    else:
        s=str(o); pool.add(s)
        for t in re.findall(r'\d+(?:\.\d+)?',s): pool.add(t)
        if isinstance(o,float):
            for d in (1,2,3,4): pool.add(f"{o:.{d}f}")
for f in ('results/qnx/a8c/summary.json','results/qnx/a8c/vcpu-map.json','config/wake.json'): walk(json.load(open(f)))
for t in re.findall(r'\d+(?:\.\d+)?',open('results/logs/a8c-task3-starts.txt').read()): pool.add(t)
V=json.load(open('results/qnx/a8c/vcpu-map.json'))
for t in V['trials']:  # ns -> s conversions used by renderpf.py
    for ns in [t['host_window_ns']]+list(t['run_time_delta_ns_by_tid'].values()):
        for d in (2,3): pool.add(f"{ns/1e9:.{d}f}")
text=r13+rpf+A+B
# strip identifiers that are not measurements: run ids/timestamps, file paths/line refs, section refs, code identifiers, hashes
clean=re.sub(r'^#+ .*$','',text,flags=re.M)
clean=re.sub(r'`[^`]*`','',clean)
clean=re.sub(r'a8c?-[A-Za-z0-9-]*\d{8}T\d{6}','',clean)
clean=re.sub(r'§\d+(\.\d+)*','',clean)
clean=re.sub(r'\b(P-A8-\d|A\d+[a-z]?|H-\d[ns]?|W-A\d[ns]?|R-A|V-A|CP-\d+|E-[QH]|C\d)\b','',clean)
toks=re.findall(r'(?<![\w.])\d+(?:\.\d+)?(?![\w])',clean)
missing=sorted({t for t in toks if t not in pool},key=lambda x:float(x))
print("numeric tokens in generated doc text:",len(toks),"distinct:",len(set(toks)))
print("tokens not found in summary.json / vcpu-map.json / wake.json / task3 log:",missing)
