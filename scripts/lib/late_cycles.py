"""scripts/lib/late_cycles.py: A8f Task 2.1 pure logic (no I/O). For every gw row judged LATE, join the lka_steer row
of the same cycle and derive: lka wake lateness (ts_us - release_us), the lka-side e2e (visible_us - release_us, the
A8 e2e definition), the absolute deadline D_c = release_us + deadline_us and whether the command became visible after
it. Definitions: docs/VEHICLE_HARNESS.md "gw decision rule" (LATE = no entry with visible_us <= D_c by a handling at
or after D_c) and "Timing values recorded" (e2e_us = visible_us - release_us; reported over FRESH rows)."""


def late_cycles(gw_rows, lka_rows, deadline_us):
    lk = {r["cycle"]: r for r in lka_rows}
    out = []
    for g in gw_rows:
        if g["late"] != "1":
            continue
        l = lk.get(g["cycle"])
        o = {"cycle": int(g["cycle"]), "gw_fresh": g["fresh"], "gw_e2e_us": g["e2e_us"], "gw_visible_us": g["visible_us"], "gw_ts_us": g["ts_us"], "lka_row": l is not None}
        for k in ("fn_state", "gw_late_handling", "discarded", "race_discarded", "rx_delay_us", "cmd_seq"):
            if k in g:
                o["gw_" + k] = g[k]
        if l is not None:
            rel = int(l["release_us"]); vis = int(l["visible_us"])
            o.update({"lka_release_us": rel, "lka_wake_lateness_us": int(l["ts_us"]) - rel, "lka_compute_us": int(l["compute_us"]),
                      "lka_visible_minus_release_us": vis - rel, "deadline_us_abs": rel + deadline_us, "visible_after_deadline": vis > rel + deadline_us,
                      "lka_work_part_us": int(l["compute_us"]) - (int(l["ts_us"]) - rel)})
        out.append(o)
    return out


def fresh_e2e_max(gw_rows):
    v = [int(g["e2e_us"]) for g in gw_rows if g["fresh"] == "1"]
    return max(v) if v else None
