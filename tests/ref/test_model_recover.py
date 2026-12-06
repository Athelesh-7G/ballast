#!/usr/bin/env python3
"""tests/ref/test_model_recover.py: the reference model's own recovery tests (C-17; SPEC §12.8 RV-2, RV-4, RV-7, RV-8,
RV-10; Q-57 (b)). Written from the SPEC text, before the core change and without reading core/src/recover.c.

Each check runs one ref-events sequence (tests/ref/EVENTS.md) through refmodel.run and checks the trace lines. Exit 0 =
all checks pass. Python 3 standard library only."""
import os, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import refmodel as R  # noqa: E402

CFG = ("CFG txid=7 init_now=0 policy=full journal_timeout_ms=100 check_timeout_ms=1000 import_timeout_ms=5000 "
       "stage_timeout_ms=5000 start_timeout_ms=5000 route_switch_timeout_ms=100 remove_timeout_ms=5000 "
       "contain_timeout_ms=50 route_restore_timeout_ms=100 stop_grace_ms=200 stop_forced_timeout_ms=50 "
       "ready_max_age_ms=1000 ignored_note_cap=16 act_cap=16 mode_max_age_ms=3000")
PROF = ("PROF cpu=3 period_us=50000 deadline_us=40000 warn_us=30000 safety=0 window_ms=1000 budget_samples=20 "
        "max_misses=2 has_warn_budget=0 max_warnings=0 max_age_ms=150 unknown_reaction_ms=500 allowed_cpu_mask=10")
ALL4 = "import,stage,start,route_switch"
FAILS = 0
N = 0


def rec(intents=ALL4, last=15, aid=4, terminal=0, recovery=1, rr="-", sg="-", sf="-", tx="7"):
    return (f"EV 1 1000000 RECOVER tx={tx} last={last} aid={aid} intents={intents} terminal={terminal} "
            f"recovery={recovery} route_restore={rr} stop_graceful={sg} stop_forced={sf}")


def trace(*evs):
    out = []
    R.run([CFG, "PROFS", PROF, "SEQ t"] + list(evs) + ["END"], out.append)
    return out


def step(lines, n):
    return [l for l in lines if l.split()[:2] in (["ST", str(n)], ["AC", str(n)])]


def effs(lines, n):
    return [(l.split()[4][5:], int(l.split()[6][4:])) for l in step(lines, n) if l.split()[3] == "EFF"]


def js(lines, n):
    return [" ".join(x for x in l.split()[4:] if not x.startswith("rec=")) for l in step(lines, n) if l.split()[3] == "J"]


def ck(name, ok, detail=""):
    global FAILS, N
    N += 1
    if not ok:
        FAILS += 1
    print(("ok   " if ok else "FAIL ") + name + ("" if ok else f": {detail}"))


def terminal_fields(lines):
    t = [l for l in lines if "name=terminal" in l]
    return " ".join(x for x in t[-1].split()[6:] if not x.startswith(("rec=", "ignored=", "suppressed="))) if t else None


def main():
    # RV-10, nothing resolved: contain, route_restore, stop_graceful; no J record
    t = trace(rec())
    ck("RV10_pos_in_progress_reissues_all", effs(t, 1) == [("contain", 5), ("route_restore", 6), ("stop_graceful", 7)]
       and js(t, 1) == [] and "ST 1 IDLE ROLLBACK" in t, t)
    # RV-10, route resolved ok: route_restore not re-issued, contain still re-issued
    t = trace(rec(rr="ok:-"))
    ck("RV10_pos_route_done_not_reissued", effs(t, 1) == [("contain", 5), ("stop_graceful", 6)] and js(t, 1) == [], t)
    # RV-10, graceful stop timed out, no forced DONE: stop_forced resumed, no new stop_graceful
    t = trace(rec(rr="ok:-", sg="timeout:timeout"))
    ck("RV10_pos_failed_graceful_resumes_forced", effs(t, 1) == [("contain", 5), ("stop_forced", 6)], t)
    # RV-10, stop resolved by stop_graceful ok and route done: only contain
    t = trace(rec(rr="failed:mismatch", sg="ok:-"))
    ck("RV10_pos_only_contain_when_route_and_stop_done", effs(t, 1) == [("contain", 5)] and js(t, 1) == [], t)
    # after contain completes: terminal with the resolutions read from the journal
    t = trace(rec(rr="failed:mismatch", sg="ok:-"), "EV 2 1001000 CMP tx=7 kind=contain aid=5 out=1")
    ck("RV10_pos_terminal_carries_journal_resolutions",
       terminal_fields(t) == "type=DECISION name=terminal outcome=ATTENTION contain=done route=failed stop=graceful_done "
                             "shortfall=route_not_restored:mismatch left=image,container", t)
    # start only: contain and stop_graceful, no route
    t = trace(rec(intents="import,stage,start"))
    ck("RV10_pos_start_only", effs(t, 1) == [("contain", 5), ("stop_graceful", 6)], t)
    # no start INTENT: nothing pending, DECISION terminal is the only record
    t = trace(rec(intents="import,stage"))
    ck("RV10_pos_nothing_pending_terminal_only", effs(t, 1) == [] and len(js(t, 1)) == 1
       and js(t, 1)[0].startswith("tx=7 type=DECISION name=terminal outcome=ROLLED_BACK")
       and "ST 1 ROLLBACK ROLLED_BACK" in t, t)
    # negative: never a NOTE recovery or a DECISION rollback in a recovery in progress, never a forward effect
    for kw in ({}, {"rr": "ok:-"}, {"sg": "failed:error"}, {"intents": "import,stage,start,route_switch,remove_previous"}):
        t = trace(rec(**kw))
        ck(f"RV10_neg_no_note_no_decision_no_forward {kw}", not any("name=recovery" in l or "name=rollback" in l
           for l in t) and not any(k in ("import", "stage", "start", "remove_previous") for k, _ in effs(t, 1)), t)
    # RV-2 (b): a completed recovery (terminal record) yields nothing
    t = trace(rec(terminal=1))
    ck("RV2_pos_completed_recovery_nothing", step(t, 1) == [], t)
    # RV-4 unchanged without a recovery in progress
    t = trace(rec(recovery=0))
    ck("RV4_pos_first_recovery_unchanged", js(t, 1)[0] == "tx=7 type=NOTE name=recovery ref=15"
       and effs(t, 1) == [("contain", 5), ("route_restore", 6), ("stop_graceful", 7)], t)
    # RV-7 convergence on one example: uninterrupted recovery with completions vs. a crash after the first two DONEs
    full = trace(rec(recovery=0), "EV 2 1001000 CMP tx=7 kind=contain aid=5 out=1",
                 "EV 3 1002000 CMP tx=7 kind=route_restore aid=6 out=1 backend=1",
                 "EV 4 1003000 CMP tx=7 kind=stop_graceful aid=7 out=1 running=0")
    resumed = trace(rec(last=19, aid=6, rr="ok:-"), "EV 2 2001000 CMP tx=7 kind=contain aid=7 out=1",
                    "EV 3 2002000 CMP tx=7 kind=stop_graceful aid=8 out=1 running=0")
    ck("RV7_pos_converges_result_identical", terminal_fields(full) is not None
       and terminal_fields(full) == terminal_fields(resumed)
       and "outcome=ROLLED_BACK" in terminal_fields(full), (terminal_fields(full), terminal_fields(resumed)))
    # RV-8: an invalid DONE value is refused
    try:
        trace(rec(rr="restored:-"))
        ck("RV8_neg_bad_done_value_refused", False, "accepted")
    except ValueError:
        ck("RV8_neg_bad_done_value_refused", True)
    # §14.1 rendering: the RECOVER line is echoed with the C-16 fields
    t = trace(rec(sg="timeout:timeout"))
    ck("TRACE_pos_recover_line_echo", t[2] == rec(sg="timeout:timeout"), t[2])
    t = trace(rec(tx="-", last=0, aid=0, intents="-", recovery=0))
    ck("TRACE_pos_no_tx_dashes", t[2].endswith("route_restore=- stop_graceful=- stop_forced=-") and step(t, 1) == [], t)
    print(f"test_model_recover: {N} checks, {FAILS} failed")
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
