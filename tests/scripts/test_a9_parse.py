#!/usr/bin/env python3
"""Tests of scripts/lib/a9_parse.py (A9 Task 9): parsing of captured target outputs (pidin thread listing with
runmask lines, pidin uid line, curl output with http_code trailer, pid-after-stop listing)."""
import importlib.util, os, sys
HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("ap", os.path.join(HERE, "../../scripts/lib/a9_parse.py"))
P = importlib.util.module_from_spec(spec); spec.loader.exec_module(P)
checks = fails = 0


def check(n, c):
    global checks, fails
    checks += 1; fails += 0 if c else 1
    print(("ok   " if c else "FAIL ") + n)


th = """     pid tid name               prio STATE          
42274842   1 telematics_agent    10r REPLY          
\tRunmask     : 0x00000002
\tInherit Mask: 0x00000002
42274842   2 telematics_agent    60f NANOSLEEP      
\tRunmask     : 0x00000002
\tInherit Mask: 0x00000002
"""
t = P.threads(th)
check("two_threads", len(t) == 2)
check("thread_fields", t[1] == {"pid": 42274842, "tid": 2, "name": "telematics_agent", "prio": 60, "policy": "FIFO", "state": "NANOSLEEP", "runmask": "0x2", "inherit_mask": "0x2"})
check("rr_policy", t[0]["policy"] == "RR" and t[0]["prio"] == 10)
check("no_threads_on_empty", P.threads("     pid tid name prio STATE\n") == [])
u = P.uid("     pid name                      uid        gid\n38748186 telematics_agent           10         10\n")
check("uid_gid", u == {"pid": 38748186, "uid": 10, "gid": 10})
check("uid_missing_none", P.uid("     pid name uid gid\n") is None)
body, code = P.curl('{"a":1}\nhttp_code=200\n')
check("curl_body_and_code", body == '{"a":1}' and code == 200)
check("curl_failure_code_zero", P.curl("http_code=000\n") == ("", 0))
check("curl_no_trailer", P.curl("curl: (7) failed\n")[1] is None)
check("pid_gone_true", P.pid_gone("     pid name               \npidin_exit=0\n", 38748186) is True)
check("pid_gone_false", P.pid_gone("     pid name\n38748186 telematics_agent\npidin_exit=0\n", 38748186) is False)
check("mask_normalise", P.mask("0x00000008") == "0x8" and P.mask("0x8") == "0x8")
print(f"tests/scripts/test_a9_parse.py: {checks} checks, {fails} failed")
sys.exit(1 if fails else 0)
