"""scripts/lib/telerecv.py: host-side validation of the ballast-telemetry stream (A10 Task 5; plan §4A.6). No I/O.

Each line must be a JSON object with the contract fields (src, kind, boot_id, ts_monotonic_us, txid, candidate_version,
placement_cpu, run_id, index) and the fields of its kind. Per source: ts_monotonic_us non-decreasing; record indexes
increasing (the gateway's two kinds share one index); gaps between indexes are counted (records the reader dropped).
boot_id must stay constant within a run.
vehicle_mode (A12, P-A11-1 (b)): mode is PARKED or DRIVE (else bad_mode), mode_seq/plant_ts_us/observed_us integers. Violations are counted per type with the first example kept."""
import json

REQ = ("src", "kind", "boot_id", "ts_monotonic_us", "txid", "candidate_version", "placement_cpu", "run_id", "index")
KIND = {"function_cycle": ("fn", "cycle", "release_us", "compute_us", "cmd_seq"),
        "gateway_verdict": ("fn", "cycle", "e2e_us", "fresh", "late", "warn"),
        "actuator": ("cmd_seq", "fresh", "applied_delta", "fn_state"),
        "plant": ("plant_ts_us", "plant_age_ms", "plant_lag", "e_y", "e_psi", "s", "delta_applied", "tlc_ms"),
        "vehicle_mode": ("mode", "mode_seq", "plant_ts_us", "observed_us"),
        "drops": ("sources", "reconnects", "queue_drops_total")}
MODES = ("PARKED", "DRIVE")  # vehicle_mode values (vehicle/common/bv_mode.c bv_mode_name; "?" = unknown is a violation)


class Validator:
    def __init__(self):
        self.n = 0; self.by_src = {}; self.viol = {}; self.boot = []; self.last_ts = {}; self.idx = {}; self.last_drops = None

    def _v(self, kind, ex):
        e = self.viol.setdefault(kind, {"count": 0, "first": None})
        e["count"] += 1
        if e["first"] is None:
            e["first"] = ex[:300]

    def line(self, text):
        try:
            d = json.loads(text)
        except ValueError:
            self._v("bad_json", text); return
        if not isinstance(d, dict):
            self._v("bad_json", text); return
        self.n += 1
        miss = [k for k in REQ if k not in d]
        k = d.get("kind")
        if k not in KIND and "kind" in d:
            self._v("unknown_kind", text)
        miss += [f for f in KIND.get(k, ()) if f not in d]
        if miss:
            self._v("missing_field", f"{miss}: {text}"); return
        if not isinstance(d["ts_monotonic_us"], int) or not isinstance(d["index"], int):
            self._v("bad_type", text); return
        if k == "vehicle_mode":
            if not all(isinstance(d[f], int) for f in ("mode_seq", "plant_ts_us", "observed_us")):
                self._v("bad_type", text); return
            if d["mode"] not in MODES:
                self._v("bad_mode", text)
        src = d["src"]
        self.by_src.setdefault(src, {}).setdefault(k, 0)
        self.by_src[src][k] += 1
        if d["boot_id"] not in self.boot:
            if self.boot:
                self._v("boot_id_changed", text)
            self.boot.append(d["boot_id"])
        if k == "drops":
            self.last_drops = d
            return
        lt = self.last_ts.get(src)
        if lt is not None and d["ts_monotonic_us"] < lt:
            self._v("ts_not_monotonic", text)
        self.last_ts[src] = d["ts_monotonic_us"] if lt is None else max(lt, d["ts_monotonic_us"])
        x = self.idx.setdefault(src, {"first": d["index"], "last": None, "gaps": 0, "out_of_order": 0, "distinct": 0})
        if x["last"] is None:
            x["distinct"] = 1
        elif d["index"] == x["last"]:
            pass
        elif d["index"] > x["last"]:
            x["gaps"] += d["index"] - x["last"] - 1; x["distinct"] += 1
        else:
            x["out_of_order"] += 1; self._v("index_not_increasing", text); return
        x["last"] = d["index"]

    def summary(self):
        return {"records": self.n, "by_src": self.by_src, "boot_ids": self.boot, "index": self.idx, "last_drops": self.last_drops,
                "violations": self.viol, "violations_total": sum(v["count"] for v in self.viol.values())}
