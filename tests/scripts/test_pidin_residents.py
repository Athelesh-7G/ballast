#!/usr/bin/env python3
"""Tests of scripts/lib/pidin_residents.py (PROMPT 24 E2: the CPU 2 residents snapshot of a P0 trial), written before
the module: parse `pidin -F '%a %b %N %p %J %i'` (one thread line, then Runmask / Inherit Mask lines), and select the
threads whose runmask includes a CPU (pinned = runmask exactly that CPU; shared = that CPU among others)."""
import importlib.util, os, sys
HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("pr", os.path.join(HERE, "../../scripts/lib/pidin_residents.py"))
R = importlib.util.module_from_spec(spec); spec.loader.exec_module(R)
checks = fails = 0


def check(n, c):
    global checks, fails
    checks += 1; fails += 0 if c else 1
    print(("ok   " if c else "FAIL ") + n)


TXT = """     pid tid name               prio STATE          
       1   1 /proc/boot/procnto-smp-instr   0f READY          
	Runmask     : 0x00000001
	Inherit Mask: 0xffffffff
       1   3 /proc/boot/procnto-smp-instr   0f RUNNING        
	Runmask     : 0x00000004
	Inherit Mask: 0xffffffff
17281050   1 telematics_agent    10r REPLY          
	Runmask     : 0x00000002
	Inherit Mask: 0x00000002
4100   1 actuator_gw          64f RECEIVE        
	Runmask     : 0x00000004
	Inherit Mask: 0x00000004
4200   2 io-sock             21r SIGWAITINFO    
	Runmask     : 0xffffffff
	Inherit Mask: 0xffffffff
"""
th = R.parse(TXT)
check("parse_count", len(th) == 5)
check("parse_fields", th[3] == {"pid": 4100, "tid": 1, "name": "actuator_gw", "prio": 64, "policy": "f", "state": "RECEIVE",
                                "runmask": "0x00000004", "inherit": "0x00000004"})
check("parse_name_with_path", th[0]["name"] == "/proc/boot/procnto-smp-instr" and th[0]["prio"] == 0)
s = R.residents(th, 2)
check("pinned_cpu2", [(x["pid"], x["tid"]) for x in s["pinned"]] == [(1, 3), (4100, 1)])
check("shared_cpu2", s["shared_count"] == 1 and s["shared"][0]["name"] == "io-sock")
check("not_cpu2_excluded", all(x["name"] != "telematics_agent" for x in s["pinned"] + s["shared"]))
check("cpu_bit", R.residents(th, 1)["pinned"][0]["name"] == "telematics_agent")
check("thread_without_mask_kept_unknown", R.parse("  9  1 x  10r READY\n")[0]["runmask"] is None)
check("empty_input", R.parse("") == [])
print(f"tests/scripts/test_pidin_residents.py: {checks} checks, {fails} failed")
sys.exit(1 if fails else 0)
