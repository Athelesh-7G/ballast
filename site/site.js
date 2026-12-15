// site/site.js: state chain drawing and the evidence table, computed from the Cockpit's bundled replay files.
(function () {
  var chain = ["CHECK", "IMPORT", "STAGE", "START", "VALIDATE", "PROMOTE", "WATCH", "COMMITTED"];
  var g = document.getElementById("chain"), ns = "http://www.w3.org/2000/svg", x = 10;
  function mk(tag, attrs, text) { var e = document.createElementNS(ns, tag); for (var k in attrs) e.setAttribute(k, attrs[k]); if (text) e.textContent = text; g.appendChild(e); return e; }
  chain.forEach(function (s, i) {
    var w = s.length * 10 + 22;
    mk("rect", { x: x, y: 20, width: w, height: 34, rx: 6, "class": "n" }); mk("text", { x: x + w / 2, y: 42, "class": "nt" }, s);
    if (i < chain.length - 1) mk("line", { x1: x + w + 2, y1: 37, x2: x + w + 18, y2: 37, "class": "a" });
    if (i >= 1 && i <= 6) mk("line", { x1: x + w / 2, y1: 56, x2: x + w / 2, y2: 92, "class": "a", opacity: 0.5 });
    x += w + 20;
  });
  mk("rect", { x: 120, y: 96, width: 680, height: 34, rx: 6, "class": "o" }); mk("text", { x: 460, y: 118, "class": "nt" }, "ROLLBACK → ROLLED_BACK (contain, stop candidate; route restore simulated)");
  mk("rect", { x: 815, y: 96, width: 180, height: 34, rx: 6, "class": "o" }); mk("text", { x: 905, y: 118, "class": "nt" }, "REJECTED (at CHECK)");

  var tb = document.querySelector("#evidence tbody");
  var runs = window.BALLAST_REPLAYS;
  if (!Array.isArray(runs)) { tb.innerHTML = '<tr><td colspan="8" class="fine">Replay bundle not found: build the Cockpit with python3 -I cockpit/build.py.</td></tr>'; return; }
  tb.innerHTML = "";
  runs.forEach(function (it) {
    var d = it.doc, r = d.run || {}, c = d.counts || {};
    var evs = d.events || [], out = null, st = null, crash = null, restarted = false, sup = false;
    evs.forEach(function (e) {
      if (["COMMITTED", "ROLLED_BACK", "REJECTED"].indexOf(e.type) >= 0) out = e.type;
      if (["CHECK", "IMPORT", "STAGE", "START", "VALIDATE", "PROMOTE", "WATCH"].indexOf(e.type) >= 0) st = e.type;
      if (e.type === "CRASH") crash = e; if ((e.type === "RESTART" || e.type === "RECOVER") && crash) restarted = true;
      if (e.type === "CHECK" || e.type === "DECISION") sup = true;
    });
    if (!out) out = crash && !restarted ? "supervisor killed, not restarted (failed attempt)" :
      (st === "WATCH" || st === "PROMOTE") ? (r.policy === "readiness_only" ? "promoted, never aborted" : "promoted, watching (window open at run end)") :
      sup ? (st ? "ended in " + st : "no rollout state") : "no supervisor";
    // the denominator is the real cycle count of the replay window; its length in seconds when the file states it
    var sw = r.series_window_us, win = (sw && sw[1] !== null && sw[1] !== undefined) ? " in " + ((sw[1] - sw[0]) / 1e6).toFixed(1) + " s" : "";
    var w20 = c.from_candidate_start_20s;
    var tr = document.createElement("tr");
    var cells = [
      '<a href="../cockpit/dist/index.html#a=' + encodeURIComponent(r.run_id) + '">' + (r.label || (r.scenario + " " + (r.policy === "ballast" ? "Ballast" : "readiness-only") + " · " + r.run_id)) + "</a>",
      '<span class="badge ' + (r.evidence === "SIM" ? "sim" : "eq") + '">' + r.evidence + "</span>",
      r.policy === "ballast" ? "Ballast" : "readiness-only",
      r.candidate ? r.candidate + (r.placement_cpu !== null && r.placement_cpu !== undefined ? " on CPU " + r.placement_cpu : "") : "none",
      out,
      w20 ? w20.late + " of " + w20.cycles + " in " + w20.window_s + " s" : c.lka_late + " of " + c.lka_cycles + win + " (whole replay)",
      w20 ? w20.warn + " of " + w20.cycles + " in " + w20.window_s + " s" : c.lka_warn + " of " + c.lka_cycles + win + " (whole replay)",
      (r.simulated || []).join(", ") + (r.manifest_override ? ((r.simulated || []).length ? "; " : "") + "demo windows: hold-down " + r.manifest_override.hold_down_s + " s, rollback window " + r.manifest_override.rollback_window_s + " s" : "")
    ];
    tr.innerHTML = cells.map(function (x) { return "<td>" + x + "</td>"; }).join("");
    tb.appendChild(tr);
  });
})();
