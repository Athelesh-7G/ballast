#!/usr/bin/env python3
"""Tests of scripts/lib/include-closure.py (A11): the repo-relative closure of a C source and its quoted local
includes (#include "..."), used by build-container-image.sh for source_commit / the uncommitted-source check and by
build-candidates.sh for the stale check. System includes (<...>) are ignored; cycles terminate; a missing local
include is an error (exit 1)."""
import os, subprocess, sys, tempfile
HERE = os.path.dirname(os.path.abspath(__file__))
TOOL = os.path.join(HERE, "../../scripts/lib/include-closure.py")
checks = fails = 0


def check(n, c):
    global checks, fails
    checks += 1; fails += 0 if c else 1
    print(("ok   " if c else "FAIL ") + n)


def run(root, src):
    r = subprocess.run([sys.executable, TOOL, "--root", root, src], capture_output=True, text=True)
    return r.returncode, r.stdout.split(), r.stderr


with tempfile.TemporaryDirectory() as d:
    os.makedirs(os.path.join(d, "w/v")); os.makedirs(os.path.join(d, "w/t"))
    open(os.path.join(d, "w/v/a.c"), "w").write('#include <stdio.h>\n#include "../agent.c"\n  #  include "x.h" /* spaced */\n')
    open(os.path.join(d, "w/v/x.h"), "w").write("/* leaf */\n")
    open(os.path.join(d, "w/agent.c"), "w").write('#include "logic.c"\n#include <sys/neutrino.h>\n')
    open(os.path.join(d, "w/logic.c"), "w").write('#include "logic.h"\n')
    open(os.path.join(d, "w/logic.h"), "w").write('#include "logic.c" /* cycle */\n')
    rc, out, _ = run(d, "w/v/a.c")
    check("closure_follows_relative_includes", rc == 0 and out == sorted(["w/v/a.c", "w/agent.c", "w/logic.c", "w/logic.h", "w/v/x.h"]))
    check("system_includes_ignored", not any("stdio" in o or "neutrino" in o for o in out))
    rc, out, _ = run(d, "w/v/x.h")
    check("leaf_is_itself", rc == 0 and out == ["w/v/x.h"])
    open(os.path.join(d, "w/t/bad.c"), "w").write('#include "missing.h"\n')
    rc, out, err = run(d, "w/t/bad.c")
    check("missing_include_is_error", rc == 1 and "missing.h" in err)
    rc, out, err = run(d, "w/t/none.c")
    check("missing_source_is_error", rc == 1)
    open(os.path.join(d, "w/t/esc.c"), "w").write('#include "../../../outside.h"\n')
    rc, out, err = run(d, "w/t/esc.c")
    check("include_outside_root_is_error", rc == 1 and "outside" in err)
rc, out, _ = run(os.path.join(HERE, "../.."), "workloads/telematics-agent/variants/v200.c")
check("repo_v200_closure", rc == 0 and out == ["workloads/telematics-agent/agent.c", "workloads/telematics-agent/ta_logic.c", "workloads/telematics-agent/ta_logic.h", "workloads/telematics-agent/variants/v200.c"])
print(f"tests/scripts/test_include_closure.py: {checks} checks, {fails} failed")
sys.exit(1 if fails else 0)
