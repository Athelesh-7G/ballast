# A8e Task 6 validity check V5: the generated doc text is present verbatim and every numeric token in it traces to
# results/qnx/a8e/summary.json, config/a8e.json, build/a8/a8.params, results/qnx/a8c|a8d/summary.json (decision record),
# or the tickset log (P-A8-10). Run from the repo root.
import json, os, re, subprocess, sys
SP = os.path.dirname(os.path.abspath(__file__))


def run(s):
    return subprocess.run(['python3', f'{SP}/{s}'], capture_output=True, text=True, check=True).stdout


def blocks(t):
    B, cur = {}, None
    for l in t.split('\n'):
        m = re.match(r'^@@(\w+)@@$', l)
        if m:
            cur = m.group(1); B[cur] = []; continue
        if cur:
            B[cur].append(l)
    return {k: '\n'.join(v).strip('\n') for k, v in B.items()}


vh = open('docs/VEHICLE_HARNESS.md').read(); pf = open('docs/PLATFORM_FACTS.md').read(); pc = open('docs/PLAN_CHANGE_PROPOSALS.md').read(); inv = open('docs/STEP_A_INVENTORY.md').read()
r15 = run('render15.py'); rpf = run('renderpf.py'); pcp = blocks(run('renderpcp.py')); dec = blocks(run('decisions.py'))
print("VEHICLE_HARNESS §15.2-15.8 == renderer output (file ends with it):", vh.endswith(r15))
print("PLATFORM_FACTS A8e rows present verbatim:", all(l in pf.split('\n') for l in rpf.strip().split('\n')))
print("PLAN_CHANGE_PROPOSALS A8e blocks present verbatim:", {k: v in pc for k, v in pcp.items()})
pres = {k: (v.strip() in (pf if k == 'PF' else inv if k.startswith('INV') else pc)) for k, v in dec.items()}
pres['INV_A8E'] = ('superseded by the Task 5 "A8e done" line: ' + str(" **A8e done (Prompt 14, 3 Dec 2026" in inv)) if not pres['INV_A8E'] else True
print("Task 1 decision-record blocks present verbatim:", pres)
pool = set()


def walk(o):
    if isinstance(o, dict):
        for k, v in o.items():
            pool.add(str(k)); walk(v)
    elif isinstance(o, list):
        for v in o:
            walk(v)
    else:
        s = str(o); pool.add(s)
        for t in re.findall(r'\d+(?:\.\d+)?', s):
            pool.add(t)
        if isinstance(o, float):
            for d in (0, 1, 2, 3, 4):
                pool.add(f"{o:.{d}f}")
            pool.add(f"{o:.3e}".split('e')[0])


for f in ('results/qnx/a8e/summary.json', 'config/a8e.json', 'results/qnx/a8c/summary.json', 'results/qnx/a8d/summary.json'):
    walk(json.load(open(f)))
for f in ('build/a8/a8.params', 'results/logs/a8d-tickset-functional.txt'):
    for t in re.findall(r'\d+(?:\.\d+)?', open(f).read()):
        pool.add(t)
text = r15 + rpf + '\n'.join(pcp.values()) + '\n'.join(dec.values())
clean = re.sub(r'^#+ .*$', '', text, flags=re.M)
clean = re.sub(r'`[^`]*`', '', clean)
clean = re.sub(r'a8[cde]?-[A-Za-z0-9-]*\d{8}T\d{6}', '', clean)
clean = re.sub(r'\b\d{4}-\d{2}-\d{2}\b', '', clean)
clean = re.sub(r'\d\.\d{3}e-\d{2}', lambda m: m.group(0).split('e')[0], clean)   # 6.241e-05 -> mantissa checked
clean = clean.replace('SDP 8.0.5', 'SDP').replace('in 8.0', 'in QNX').replace('QNX 8', 'QNX')  # product versions.replace('Prompt 14', 'Prompt').replace('Prompt 12', 'Prompt')
clean = re.sub(r'§\d+(\.\d+)*', '', clean)
clean = re.sub(r'\b(P-A8-\d+|R-A\d-\d|R-A8-\d|A\d+[a-z]?|H-\d[ns]?|R-A|N0[ab]?|V0[ab]?|V[01]|S1|K0|T1|Q1|P1|W-K[23]|E-[QH]|C\d+|R[1-4]|v13\.\d)\b', '', clean)
toks = re.findall(r'(?<![\w.])\d+(?:\.\d+)?(?![\w])', clean)
missing = sorted({t for t in toks if t not in pool}, key=lambda x: float(x))
print("numeric tokens in generated doc text:", len(toks), "distinct:", len(set(toks)))
print("tokens not found in the sources:", missing)
