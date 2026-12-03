# A8d Task 8 validity check V5: the generated doc text is present verbatim and every numeric token in it traces to
# results/qnx/a8d/summary.json, config/wake-a8d.json, results/logs/a8d-host-facts.txt or a8d-tickset-functional.txt.
# Run from the repo root.
import json, os, re, subprocess, sys
SP = os.path.dirname(os.path.abspath(__file__))


def run(s):
    return subprocess.run(['python3', f'{SP}/{s}'], capture_output=True, text=True, check=True).stdout


vh = open('docs/VEHICLE_HARNESS.md').read(); pf = open('docs/PLATFORM_FACTS.md').read(); pc = open('docs/PLAN_CHANGE_PROPOSALS.md').read()
r14 = run('render14.py'); rpf = run('renderpf.py'); A, B = run('renderpcp.py').split("\n@@SPLIT@@\n")
print("VEHICLE_HARNESS §14.2-14.9 == renderer output (file ends with it):", vh.endswith(r14))
print("PLATFORM_FACTS A8d rows present verbatim:", all(l in pf.split('\n') for l in rpf.strip().split('\n')))
print("PLAN_CHANGE_PROPOSALS P-A8-7 A8d block present verbatim:", A in pc, "| P-A8-8 note present verbatim:", B.strip() in pc)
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


for f in ('results/qnx/a8d/summary.json', 'config/wake-a8d.json'):
    walk(json.load(open(f)))
for f in ('results/logs/a8d-host-facts.txt', 'results/logs/a8d-tickset-functional.txt'):
    for t in re.findall(r'\d+(?:\.\d+)?', open(f).read()):
        pool.add(t)
S = json.load(open('results/qnx/a8d/summary.json'))
for parts in S['deviation_split_at_wrap']['runs'].values():  # render14.py prints inclusive wake-index ranges: end - 1
    for q in parts:
        pool.add(str(q['end'] - 1))
text = r14 + rpf + A + B
# strip identifiers that are not measurements: headings, code spans, run ids/timestamps, dates, paths, section refs, labels
clean = re.sub(r'^#+ .*$', '', text, flags=re.M)
clean = re.sub(r'`[^`]*`', '', clean)
clean = re.sub(r'a8d?-[A-Za-z0-9-]*\d{8}T\d{6}', '', clean)
clean = re.sub(r'\b\d{4}-\d{2}-\d{2}\b', '', clean)
clean = clean.replace('QNX 8.0.5', 'QNX')  # product version
clean = re.sub(r'§\d+(\.\d+)*', '', clean)
clean = re.sub(r'\b(P-A8-\d|A\d+[a-z]?|H-\d[ns]?|R-A|N0[ab]?|S1|K0|T1|Q1|P1|E-[QH]|C\d+|v13\.\d)\b', '', clean)
toks = re.findall(r'(?<![\w.])\d+(?:\.\d+)?(?![\w])', clean)
missing = sorted({t for t in toks if t not in pool}, key=lambda x: float(x))
print("numeric tokens in generated doc text:", len(toks), "distinct:", len(set(toks)))
print("tokens not found in summary.json / wake-a8d.json / host-facts / tickset log:", missing)
