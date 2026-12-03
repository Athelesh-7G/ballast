"""scripts/lib/a9_parse.py: A9 pure parsing of captured target outputs (no I/O)."""
import re

POL = {"f": "FIFO", "r": "RR", "o": "OTHER", "s": "SPORADIC"}


def mask(s):
    return hex(int(s, 16))


def threads(text):
    """pidin -p PID -F '%a %b %N %p %J %i': a thread line 'pid tid name prioPOL STATE' followed by Runmask and
    Inherit Mask lines."""
    out = []
    for line in text.splitlines():
        m = re.match(r"^\s*(\d+)\s+(\d+)\s+(\S+)\s+(\d+)([a-z])\s+(\S+)", line)
        if m:
            out.append({"pid": int(m.group(1)), "tid": int(m.group(2)), "name": m.group(3), "prio": int(m.group(4)),
                        "policy": POL.get(m.group(5), m.group(5)), "state": m.group(6), "runmask": None, "inherit_mask": None})
            continue
        m = re.match(r"^\s*(Runmask|Inherit Mask)\s*:\s*(0x[0-9a-fA-F]+)", line)
        if m and out:
            out[-1]["runmask" if m.group(1) == "Runmask" else "inherit_mask"] = mask(m.group(2))
    return out


def uid(text):
    for line in text.splitlines():
        m = re.match(r"^\s*(\d+)\s+\S+\s+(\d+)\s+(\d+)\s*$", line)
        if m:
            return {"pid": int(m.group(1)), "uid": int(m.group(2)), "gid": int(m.group(3))}
    return None


def curl(text):
    """curl -s -w '\\nhttp_code=%{http_code}\\n' output -> (body, code); code None when the trailer is missing."""
    m = re.search(r"(?:^|\n)http_code=(\d+)\s*$", text)
    if not m:
        return text.strip(), None
    return text[:m.start()].strip(), int(m.group(1))


def pid_gone(text, pid):
    return not any(re.match(rf"^\s*{pid}\s", l) for l in text.splitlines())
