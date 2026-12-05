#!/usr/bin/env python3
"""Tests of scripts/lib/telerecv.py (A10 Task 5, host side): per-line contract validation (JSON object, required
fields, kind-specific fields), ts_monotonic_us non-decreasing per source, boot_id constant within the run, index
ordering and gap counting per source, drops-record bookkeeping, first violation example kept."""
import importlib.util, json, os, sys
HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("tr", os.path.join(HERE, "../../scripts/lib/telerecv.py"))
T = importlib.util.module_from_spec(spec); spec.loader.exec_module(T)
checks = fails = 0


def check(n, c):
    global checks, fails
    checks += 1; fails += 0 if c else 1
    print(("ok   " if c else "FAIL ") + n)


B = "0123456789abcdef0123456789abcdef"
def rec(src="lka", kind="function_cycle", ts=1000, idx=0, boot=B, **kw):
    d = {"src": src, "kind": kind, "boot_id": boot, "ts_monotonic_us": ts, "txid": "none", "candidate_version": "none", "placement_cpu": "none", "run_id": "r", "index": idx}
    extra = {"function_cycle": {"fn": "lka_steer", "cycle": idx, "release_us": ts - 100, "compute_us": 900, "cmd_seq": idx + 1},
             "gateway_verdict": {"fn": "lka_steer", "cycle": idx, "e2e_us": 1300, "fresh": 1, "late": 0, "warn": 0},
             "actuator": {"cycle": idx, "cmd_seq": idx + 1, "fresh": 1, "applied_delta": 0.1, "fn_state": 0},
             "plant": {"plant_ts_us": ts - 10, "plant_age_ms": 0.01, "plant_lag": 0, "e_y": 0.1, "e_psi": 0.0, "s": 1.0, "delta_applied": 0.0, "tlc_ms": 9.0},
             "vehicle_mode": {"mode": "DRIVE", "mode_seq": idx, "plant_ts_us": ts, "observed_us": ts + 50},
             "drops": {"sources": {"lka": {"emitted": 3, "dropped": 0, "lapped_events": 0, "torn": 0, "queue_drops": 0, "attached": 1}}, "reconnects": 0, "queue_drops_total": 0}}.get(kind, {})
    d.update(extra); d.update(kw)
    return json.dumps(d)


v = T.Validator()
for i in range(3):
    v.line(rec(idx=i, ts=1000 + 10 * i))
v.line(rec(src="gw", kind="gateway_verdict", idx=0, ts=1500)); v.line(rec(src="gw", kind="actuator", idx=0, ts=1500))
v.line(rec(src="plant", kind="plant", idx=5, ts=1600)); v.line(rec(src="telemetry", kind="drops", idx=0, ts=1700))
s = v.summary()
check("clean_stream_no_violations", s["violations_total"] == 0 and s["records"] == 7)
check("counts_per_src_kind", s["by_src"]["lka"]["function_cycle"] == 3 and s["by_src"]["gw"]["gateway_verdict"] == 1 and s["by_src"]["gw"]["actuator"] == 1)
check("boot_id_constant", s["boot_ids"] == [B])
check("last_drops_record_kept", s["last_drops"]["sources"]["lka"]["emitted"] == 3)
check("gw_two_kinds_same_index_not_a_gap", s["index"]["gw"]["gaps"] == 0)
v = T.Validator(); v.line(rec(idx=0, ts=1000)); v.line(rec(idx=1, ts=900))
check("ts_decrease_is_violation", v.summary()["violations"]["ts_not_monotonic"]["count"] == 1 and v.summary()["violations"]["ts_not_monotonic"]["first"])
v = T.Validator(); v.line(rec(idx=0)); v.line(rec(idx=1, ts=1001, boot="f" * 32))
check("boot_change_is_violation", v.summary()["violations"]["boot_id_changed"]["count"] == 1)
v = T.Validator(); d = json.loads(rec()); del d["txid"]; v.line(json.dumps(d))
check("missing_required_field", v.summary()["violations"]["missing_field"]["count"] == 1 and "txid" in v.summary()["violations"]["missing_field"]["first"])
v = T.Validator(); d = json.loads(rec(src="gw", kind="gateway_verdict")); del d["e2e_us"]; v.line(json.dumps(d))
check("missing_kind_field", v.summary()["violations"]["missing_field"]["count"] == 1)
v = T.Validator(); v.line("not json"); v.line("[1,2]")
check("bad_json_and_non_object", v.summary()["violations"]["bad_json"]["count"] == 2)
v = T.Validator(); v.line(rec(kind="weird"))
check("unknown_kind", v.summary()["violations"]["unknown_kind"]["count"] == 1)
v = T.Validator(); v.line(rec(idx=0)); v.line(rec(idx=4, ts=1001)); v.line(rec(idx=3, ts=1002))
x = v.summary()["index"]["lka"]
check("index_gaps_and_order", x["gaps"] == 3 and x["out_of_order"] == 1 and v.summary()["violations"]["index_not_increasing"]["count"] == 1)
v = T.Validator(); v.line(rec(ts_monotonic_us="12"))
check("ts_type_checked", v.summary()["violations"]["bad_type"]["count"] == 1)
# vehicle_mode (A12 Task 2; P-A11-1 (b))
v = T.Validator(); v.line(rec(src="mode", kind="vehicle_mode", idx=0, ts=1000)); v.line(rec(src="mode", kind="vehicle_mode", idx=1, ts=2000, mode="PARKED", mode_seq=1))
s = v.summary()
check("vehicle_mode_accepted", s["violations_total"] == 0 and s["by_src"]["mode"]["vehicle_mode"] == 2 and s["index"]["mode"]["gaps"] == 0)
v = T.Validator(); d = json.loads(rec(src="mode", kind="vehicle_mode")); del d["mode_seq"]; v.line(json.dumps(d))
check("vehicle_mode_missing_field", v.summary()["violations"]["missing_field"]["count"] == 1 and "mode_seq" in v.summary()["violations"]["missing_field"]["first"])
v = T.Validator(); v.line(rec(src="mode", kind="vehicle_mode", mode="?")); v.line(rec(src="mode", kind="vehicle_mode", idx=1, ts=1001, mode="REVERSE"))
check("vehicle_mode_bad_mode_value", v.summary()["violations"].get("bad_mode", {}).get("count") == 2)
v = T.Validator(); v.line(rec(src="mode", kind="vehicle_mode", mode_seq="3"))
check("vehicle_mode_seq_type_checked", v.summary()["violations"].get("bad_type", {}).get("count") == 1)
print(f"tests/scripts/test_telerecv.py: {checks} checks, {fails} failed")
sys.exit(1 if fails else 0)
