// cockpit/src/app.js: Ballast Cockpit replay UI. Every frame is drawn from a replay document (ballast-replay/1);
// nothing is synthesised. Missing data is labelled as not recorded.
import {
  validateReplay, canPair, duration, soFar, rolloutState, supervisorPresent, lkaState, laneDeparted,
  candidateStatus, hmiMessage, fmtTime, lastAtOrBefore, journalTimes, crashUnrecovered, outcomeText, runLabel, CHAIN, TERMINALS,
} from "./schema.js";

const C = {
  bg: "#191919", panel: "#1f1f1f", grid: "#2a2a2a", axis: "#555", text: "#efefef", muted: "#9c9c9c",
  data: "#338ced", cand: "#9887ef", sup: "#00a888", good: "#0aac23", warning: "#fbb315", serious: "#f18a59",
  critical: "#dc3c3d", road: "#2b2b2b", roadEdge: "#d8d8d8",
};
const $ = (s, el = document) => el.querySelector(s);
const el = (tag, cls, text) => { const e = document.createElement(tag); if (cls) e.className = cls; if (text !== undefined) e.textContent = text; return e; };

const S = { runs: [], invalid: [], a: 0, b: -1, t: 0, playing: false, speed: 1, view: null, sel: null, cols: [], last: 0 };

// ------------------------------------------------------------------ loading
async function loadAll() {
  let entries = window.BALLAST_REPLAYS;
  if (!Array.isArray(entries)) {
    entries = [];
    try {
      const idx = await (await fetch("./data/index.json")).json();
      for (const it of idx.files || []) {
        try { entries.push({ file: it.file, source: it.source, doc: await (await fetch("./data/" + it.file)).json() }); }
        catch (e) { entries.push({ file: it.file, source: it.source, doc: null, err: String(e) }); }
      }
    } catch (e) { S.invalid.push({ file: "data/index.json", errors: [String(e)] }); }
  }
  for (const it of entries) {
    const v = it.doc ? validateReplay(it.doc) : { ok: false, errors: [it.err || "unreadable"] };
    if (v.ok) S.runs.push({ ...it, doc: it.doc, dur: duration(it.doc) });
    else S.invalid.push({ file: it.file, errors: v.errors });
  }
}

// ------------------------------------------------------------------ canvas helpers
function fit(cv) {
  const dpr = window.devicePixelRatio || 1;
  const w = Math.max(10, cv.clientWidth), h = Math.max(10, cv.clientHeight);
  if (cv.width !== Math.round(w * dpr) || cv.height !== Math.round(h * dpr)) { cv.width = Math.round(w * dpr); cv.height = Math.round(h * dpr); }
  const g = cv.getContext("2d");
  g.setTransform(dpr, 0, 0, dpr, 0, 0);
  g.clearRect(0, 0, w, h);
  return { g, w, h };
}
function txt(g, s, x, y, col = C.muted, font = "14px system-ui", align = "left", base = "alphabetic") {
  g.fillStyle = col; g.font = font; g.textAlign = align; g.textBaseline = base; g.fillText(s, x, y);
}
function interp(ts, vs, t) {
  const i = lastAtOrBefore(ts, t);
  if (i < 0) return null;
  if (i >= ts.length - 1 || ts[i + 1] === ts[i]) return vs[i];
  const f = (t - ts[i]) / (ts[i + 1] - ts[i]);
  return vs[i] + (vs[i + 1] - vs[i]) * f;
}

// ------------------------------------------------------------------ column (one run)
function badgeRow(doc) {
  const r = doc.run;
  const h = el("div", "colhead");
  h.append(el("div", "title", runLabel(doc)));
  h.append(el("span", "badge " + (r.evidence === "SIM" ? "sim" : "eq"), r.evidence === "SIM" ? "SIM · simulator" : `${r.evidence} · recorded on QNX (QEMU)`));
  h.append(el("span", "badge policy", r.policy === "ballast" ? "policy: Ballast" : "policy: readiness-only"));
  const ver = r.candidate ? (r.previous ? `${r.previous} → ${r.candidate}` : `candidate ${r.candidate}`) : "no candidate";
  h.append(el("span", "badge ver", ver));
  if (r.placement_cpu !== null && r.placement_cpu !== undefined) h.append(el("span", "badge ver", `CPU ${r.placement_cpu}`));
  h.append(el("span", "badge ver", "key " + r.match_key.slice(0, 8)));
  if ((r.simulated || []).length) h.append(el("span", "badge simitem", "simulated: " + r.simulated.join(", ")));
  if (r.note) h.append(el("div", "note", r.note));
  return h;
}

function buildColumn(run) {
  const doc = run.doc, r = doc.run;
  const col = el("div", "col");
  col.append(badgeRow(doc));
  const hmi = el("div", "hmi"); col.append(hmi);
  const panes = el("div", "panes" + ((doc.series.plant && doc.series.plant.t_us.length) ? "" : " noplant"));
  // Vehicle
  const veh = el("div", "pane vehicle");
  veh.append(el("h3", null, "Vehicle"));
  const hasPlant = !!(doc.series.plant && doc.series.plant.t_us.length);
  let road = null, ey = null, vstats = null;
  if (hasPlant) {
    road = el("canvas", "road"); ey = el("canvas", "ey"); vstats = el("div", "stats");
    veh.append(road, ey, vstats);
  } else {
    veh.append(el("div", "notrec", r.evidence === "SIM"
      ? "Vehicle twin not recorded: the simulator models decision logic only (no vehicle_plant)."
      : "Vehicle twin not recorded in this run."));
  }
  // ECU
  const ecu = el("div", "pane ecu");
  const eh = el("h3", null, "ECU · 4 guest cores"); eh.append(el("small", null, r.evidence === "SIM" ? "placement from the manifest" : "placement as recorded"));
  ecu.append(eh);
  const lanes = el("div", "lanes"); ecu.append(lanes);
  const sup = supervisorPresent(doc);
  const residents = {
    0: [["system", "", ""]],
    1: [["lka_steer", "FIFO 60", "crit"]],
    2: [["actuator_gw", "FIFO 64", "crit"], ["vehicle_plant", "FIFO 20", ""], ["ballast-telemetry", "FIFO 10", ""],
        ["ballast supervisor", sup ? "FIFO 70" : "not running", sup ? "sup" : "sup absent"]],
    3: [["mirror_ctl", "FIFO 50", "crit"]],
  };
  const candChips = [];
  for (let cpu = 0; cpu < 4; cpu++) {
    const lane = el("div", "lane"); lane.append(el("div", "cpu", "CPU " + cpu));
    const chips = el("div", "chips");
    for (const [n, p, c] of residents[cpu]) {
      const ch = el("span", "chip " + c, n);
      if (p) { ch.append(el("i", "long", p)); ch.append(el("i", "short", p.startsWith("FIFO ") ? p.slice(5) + "f" : p)); }
      chips.append(ch);
    }
    const pc = Array.isArray(r.placement_cpu) ? r.placement_cpu : [r.placement_cpu];
    if (r.candidate && pc.includes(cpu)) {
      const ch = el("span", "chip cand pending", `telematics-agent ${r.candidate}`);
      const w = ch.appendChild(el("i", null, "worker FIFO 60"));
      chips.append(ch); candChips.push({ ch, w });
    }
    lane.append(chips); lanes.append(lane);
  }
  const scope = el("canvas", "scope"); ecu.append(scope);
  const counts = el("div", "counts"); ecu.append(counts);
  panes.append(veh, ecu);
  col.append(panes);
  // Update
  const up = el("div", "pane update");
  const left = el("div", "left"), right = el("div", "right");
  const uh = el("h3", null, "Update"); uh.append(el("small", null, r.candidate ? (r.previous ? `${r.previous} → ${r.candidate}` : `candidate ${r.candidate}, previous not recorded`) : ""));
  left.append(uh);
  const chain = el("div", "chain"); const nodes = {};
  if (sup) {
    CHAIN.forEach((s, i) => { if (i) chain.append(el("span", "arrow", "→")); nodes[s] = chain.appendChild(el("span", "node", s)); });
    left.append(chain);
    const oc = el("div", "outcomes");
    for (const s of TERMINALS) nodes[s] = oc.appendChild(el("span", "node", s));
    left.append(oc);
  } else {
    left.append(el("div", "notrec", r.candidate
      ? "No supervisor in this run: the candidate was started by the test harness and nothing decides about it."
      : "No supervisor and no candidate in this run (baseline)."));
  }
  const outcome = el("div", "outcome"); left.append(outcome);
  const decision = el("div", "decision"); left.append(decision);
  const facts = el("div", "facts");
  facts.innerHTML = "";
  const f = [["scenario", r.scenario], ["placement", r.placement_cpu === null || r.placement_cpu === undefined ? "-" : "CPU " + r.placement_cpu],
    ["digest", r.candidate_digest ? r.candidate_digest.slice(0, 19) + "…" : "-"], ["match_key", r.match_key.slice(0, 12) + "…"]];
  facts.append(...f.map(([k, v]) => { const s = el("span", null, k + " "); s.append(el("b", null, v)); s.append("   "); return s; }));
  left.append(facts);
  right.append(el("h3", null, "Journal tail"));
  const jr = el("div", "journal"); right.append(jr);
  if (!doc.journal_tail || !doc.journal_tail.length) jr.append(el("div", "muted", "Nothing journaled (no supervisor)."));
  up.append(left, right);
  col.append(up);
  return { run, doc, col, hmi, road, ey, vstats, scope, counts, nodes, decision, outcome, jr, candChips, hasPlant, lastJ: -2 };
}

// ------------------------------------------------------------------ vehicle drawing
function roadPose(s, road) {
  const s0 = road.bend_start_m, k = road.bend_kappa_per_m;
  if (s <= s0 || !k) return { x: s, y: 0, psi: 0 };
  const psi = k * (s - s0);
  return { x: s0 + Math.sin(psi) / k, y: (1 - Math.cos(psi)) / k, psi };
}
function worldPos(s, eY, road) {
  const p = roadPose(s, road);
  return { x: p.x - eY * Math.sin(p.psi), y: p.y + eY * Math.cos(p.psi), psi: p.psi };
}

function drawVehicle(c, t) {
  const p = c.doc.series.plant, road = c.doc.run.road, aux = c.doc.run.plant_aux || {};
  const { g, w, h } = fit(c.road);
  if (!road || !aux.s) {
    txt(g, "Road view not drawn: this run file has no", 12, 24, C.muted, "15px system-ui");
    txt(g, "road geometry (run.road) or arc length", 12, 44, C.muted, "15px system-ui");
    txt(g, "(run.plant_aux.s).", 12, 64, C.muted, "15px system-ui");
    txt(g, "Lateral offset below is recorded.", 12, 92, C.muted, "15px system-ui");
    drawEy(c, t); plantStats(c, t); return;
  }
  const s = interp(p.t_us, aux.s, t) ?? aux.s[0];
  const eY = interp(p.t_us, p.e_y, t) ?? 0;
  const ePsi = aux.e_psi ? (interp(p.t_us, aux.e_psi, t) ?? 0) : 0;
  const ref = roadPose(s, road);
  const scale = Math.min(w / 16, h / 34); // px per metre
  const cx = w / 2, cy = h * 0.72;
  const halfLane = road.departure_m + 0.9; // lane half-width: departure offset + half car width (visual only)
  g.save();
  g.fillStyle = "#151515"; g.fillRect(0, 0, w, h);
  g.translate(cx, cy); g.scale(scale, -scale); // world y (left of travel) up-right handed
  g.rotate(Math.PI / 2 - ref.psi);
  g.translate(-ref.x, -ref.y);
  // road surface and lines over s-25 .. s+45
  const strip = (off) => { const pts = []; for (let q = s - 25; q <= s + 45; q += 1) { const P = roadPose(q, road); pts.push([P.x - off * Math.sin(P.psi), P.y + off * Math.cos(P.psi)]); } return pts; };
  const L = strip(halfLane + 3.5), R = strip(-halfLane - 1.2);
  g.beginPath(); L.forEach(([x, y], i) => i ? g.lineTo(x, y) : g.moveTo(x, y)); R.slice().reverse().forEach(([x, y]) => g.lineTo(x, y)); g.closePath();
  g.fillStyle = C.road; g.fill();
  const line = (pts, col, wd, dash) => { g.beginPath(); pts.forEach(([x, y], i) => i ? g.lineTo(x, y) : g.moveTo(x, y)); g.strokeStyle = col; g.lineWidth = wd; g.setLineDash(dash || []); g.stroke(); g.setLineDash([]); };
  line(strip(halfLane), "#e6e6e6", 0.15, [3, 3]);
  line(strip(-halfLane), "#e6e6e6", 0.18);
  line(strip(halfLane + 3.5), "#7a7a7a", 0.12);
  // bend start marker
  if (Math.abs(road.bend_start_m - s) < 45) {
    const P = roadPose(road.bend_start_m, road);
    g.beginPath(); g.moveTo(P.x - (halfLane + 3.5) * Math.sin(P.psi), P.y + (halfLane + 3.5) * Math.cos(P.psi));
    g.lineTo(P.x + (halfLane + 1.2) * Math.sin(P.psi), P.y - (halfLane + 1.2) * Math.cos(P.psi));
    g.strokeStyle = "#5a5a5a"; g.lineWidth = 0.1; g.setLineDash([0.6, 0.6]); g.stroke(); g.setLineDash([]);
  }
  // trail over the last 4 s
  const i1 = lastAtOrBefore(p.t_us, t), i0 = Math.max(0, lastAtOrBefore(p.t_us, t - 4e6));
  g.beginPath();
  for (let i = i0; i <= i1; i++) { const W = worldPos(aux.s[i], p.e_y[i], road); i === i0 ? g.moveTo(W.x, W.y) : g.lineTo(W.x, W.y); }
  g.strokeStyle = laneDeparted(c.doc, t) ? C.critical : C.data; g.lineWidth = 0.25; g.stroke();
  // car
  const W = worldPos(s, eY, road);
  const visible = Math.abs(eY) < 9;
  if (visible) {
    g.save(); g.translate(W.x, W.y); g.rotate(W.psi + ePsi);
    g.fillStyle = "#e9e9e9"; g.fillRect(-2.2, -0.9, 4.4, 1.8);
    g.fillStyle = "#333"; g.fillRect(0.6, -0.75, 1.0, 1.5);
    g.fillStyle = C.data; g.fillRect(2.0, -0.9, 0.2, 1.8);
    g.restore();
  }
  g.restore();
  if (!visible) {
    const side = eY > 0 ? -1 : 1;
    txt(g, `${side < 0 ? "◀" : "▶"} car off road: e_y = ${eY.toFixed(1)} m`, side < 0 ? 12 : w - 12, cy, C.critical, "600 17px system-ui", side < 0 ? "left" : "right");
  }
  txt(g, `s = ${s.toFixed(0)} m`, 10, 20, C.muted, "14px system-ui");
  txt(g, s < road.bend_start_m ? `bend in ${(road.bend_start_m - s).toFixed(0)} m` : `in bend (κ ${road.bend_kappa_per_m} 1/m)`, 10, 38, C.muted, "14px system-ui");
  // lateral offset trace
  drawEy(c, t);
  plantStats(c, t);
}

function plantStats(c, t) {
  const p = c.doc.series.plant;
  const eY = interp(p.t_us, p.e_y, t) ?? 0;
  const tl = interp(p.t_us, p.tlc_ms, t);
  const delta = interp(p.t_us, p.delta, t);
  const lka = lkaState(c.doc, t);
  const tlcTxt = tl === null ? "-" : tl < 0 ? "none" : tl === 0 ? "crossed" : tl > 60000 ? "> 60 s" : `${(tl / 1000).toFixed(2)} s`;
  c.vstats.innerHTML = "";
  const tt = el("span", "telltale " + (lka ? lka.replace("?", "") : "none"), lka === null ? "LKA state not recorded" : lka.startsWith("ACTIVE") ? "LKA" : lka === "DEGRADED" ? "LKA limited" : "LKA unavailable");
  c.vstats.append(tt);
  for (const [k, v] of [["lateral offset", `${eY.toFixed(2)} m`], ["TLC", tlcTxt], ["δ applied", `${(delta ?? 0).toFixed(4)} rad`]]) {
    const sp = el("span", null, k + " "); sp.append(el("b", null, v)); c.vstats.append(sp);
  }
}

function drawEy(c, t) {
  const p = c.doc.series.plant, dep = c.doc.run.road ? c.doc.run.road.departure_m : null;
  const { g, w, h } = fit(c.ey);
  const T = c.run.dur || 1, lim = 3;
  const X = (tt) => 44 + (w - 52) * tt / T, Y = (v) => h / 2 - (Math.max(-lim, Math.min(lim, v)) / lim) * (h / 2 - 8);
  g.strokeStyle = C.grid; g.beginPath(); g.moveTo(44, Y(0)); g.lineTo(w - 8, Y(0)); g.stroke();
  if (dep) for (const v of [dep, -dep]) { g.strokeStyle = C.critical; g.setLineDash([4, 4]); g.beginPath(); g.moveTo(44, Y(v)); g.lineTo(w - 8, Y(v)); g.stroke(); g.setLineDash([]); }
  txt(g, "e_y", 4, 14, C.muted, "13px system-ui"); txt(g, `±${lim} m`, 4, h - 4, C.muted, "12px system-ui");
  g.beginPath();
  for (let i = 0; i < p.t_us.length && p.t_us[i] <= t; i++) { const x = X(p.t_us[i]), y = Y(p.e_y[i]); i ? g.lineTo(x, y) : g.moveTo(x, y); }
  g.strokeStyle = C.data; g.lineWidth = 2; g.stroke(); g.lineWidth = 1;
  g.strokeStyle = "#fff"; g.beginPath(); g.moveTo(X(t), 2); g.lineTo(X(t), h - 2); g.stroke();
  if (dep) txt(g, `lane line ±${dep} m (clipped at ±${lim} m)`, w - 10, 14, C.muted, "12px system-ui", "right");
}

// ------------------------------------------------------------------ ECU scope
function drawScope(c, t) {
  const doc = c.doc, s = doc.series.lka;
  if (!s.t_us.length && doc.run.windows) { drawWindows(c, t); drawCounts(c, t); return; }
  const { g, w, h } = fit(c.scope);
  const span = Math.min(3e6, Math.max(c.run.dur, 1));
  const t1 = Math.max(t, span), t0 = t1 - span;
  const yMax = 6500, pl = 56, pr = 10, pt = 22, pb = 20;
  const X = (tt) => pl + (w - pl - pr) * (tt - t0) / span, Y = (v) => pt + (h - pt - pb) * (1 - Math.min(v, yMax) / yMax);
  g.fillStyle = "#171717"; g.fillRect(pl, pt, w - pl - pr, h - pt - pb);
  for (const v of [1000, 2000, 3000, 4000, 5000, 6000]) { g.strokeStyle = C.grid; g.beginPath(); g.moveTo(pl, Y(v)); g.lineTo(w - pr, Y(v)); g.stroke(); txt(g, (v / 1000) + " ms", pl - 6, Y(v) + 4, C.muted, "12px system-ui", "right"); }
  g.strokeStyle = C.warning; g.setLineDash([6, 4]); g.beginPath(); g.moveTo(pl, Y(s.warn_us)); g.lineTo(w - pr, Y(s.warn_us)); g.stroke(); g.setLineDash([]);
  g.strokeStyle = C.critical; g.lineWidth = 1.5; g.beginPath(); g.moveTo(pl, Y(s.deadline_us)); g.lineTo(w - pr, Y(s.deadline_us)); g.stroke(); g.lineWidth = 1;
  txt(g, `warning ${s.warn_us} µs`, w - pr - 4, Y(s.warn_us) - 4, C.warning, "600 12px system-ui", "right");
  txt(g, `deadline ${s.deadline_us} µs`, w - pr - 4, Y(s.deadline_us) - 4, "#ff8a8a", "600 12px system-ui", "right");
  txt(g, "lka_steer response time (e2e)", pl, 15, C.text, "600 13px system-ui");
  txt(g, `${fmtTime(t0)} … ${fmtTime(t1)}`, w - pr, 15, C.muted, "12px system-ui", "right");
  if (s.t_us.length) {
    const i0 = Math.max(0, lastAtOrBefore(s.t_us, t0)), i1 = lastAtOrBefore(s.t_us, t);
    for (let i = i0; i <= i1; i++) {
      if (s.t_us[i] < t0) continue;
      const e = s.e2e_us[i], x = X(s.t_us[i]);
      if (e === null) { g.fillStyle = C.critical; g.fillRect(x - 1, pt, 2, 9); continue; }
      g.fillStyle = e > s.deadline_us ? C.critical : e > s.warn_us ? C.warning : C.data;
      g.fillRect(x - 1, Y(e) - 1, 2.5, 2.5);
    }
    txt(g, "▮ top band = no command by the deadline (censored)", pl + 4, h - 5, C.muted, "12px system-ui");
  }
  g.strokeStyle = "#fff"; g.beginPath(); g.moveTo(X(t), pt); g.lineTo(X(t), h - pb); g.stroke();
  drawCounts(c, t);
}

function drawWindows(c, t) {
  const doc = c.doc;
  const { g, w, h } = fit(c.scope);
  const span = Math.max(1, ...S.cols.map((k) => k.run.dur)), t0 = 0, t1 = span;
  const wins = doc.run.windows.filter((x) => x.fn === 0);
  const yMax = Math.max(2, ...wins.map((x) => Math.max(x.late, x.warn)));
  const pl = 56, pr = 10, pt = 22, pb = 20;
  const X = (tt) => pl + (w - pl - pr) * (tt - t0) / span, Y = (v) => pt + (h - pt - pb) * (1 - v / yMax);
  g.fillStyle = "#171717"; g.fillRect(pl, pt, w - pl - pr, h - pt - pb);
  for (let v = 0; v <= yMax; v += Math.max(1, Math.ceil(yMax / 4))) { g.strokeStyle = C.grid; g.beginPath(); g.moveTo(pl, Y(v)); g.lineTo(w - pr, Y(v)); g.stroke(); txt(g, String(v), pl - 6, Y(v) + 4, C.muted, "12px system-ui", "right"); }
  txt(g, "lka_steer per-window counts (simulator, 100-sample windows)", pl, 15, C.text, "600 13px system-ui");
  txt(g, `0 … ${fmtTime(t1)}`, w - pr, 15, C.muted, "12px system-ui", "right");
  const bw = Math.max(2, Math.min(10, (w - pl - pr) / Math.max(wins.length, 1) * 0.4));
  for (const x of wins) {
    if (x.t_us > t) continue;
    const xx = X(x.t_us);
    g.fillStyle = C.data; g.fillRect(xx - 1, Y(0) - 2, 2, 2);
    if (x.warn) { g.fillStyle = C.warning; g.fillRect(xx - bw - 1, Y(x.warn), bw, Y(0) - Y(x.warn)); }
    if (x.late) { g.fillStyle = C.critical; g.fillRect(xx + 1, Y(x.late), bw, Y(0) - Y(x.late)); }
  }
  txt(g, "no per-cycle response times in the simulator · bars: warnings (amber), misses (red) per window", pl + 4, h - 5, C.muted, "12px system-ui");
  g.strokeStyle = "#fff"; g.beginPath(); g.moveTo(X(t), pt); g.lineTo(X(t), h - pb); g.stroke();
}

function drawCounts(c, t) {
  const doc = c.doc;
  const k = doc.counts, sf = soFar(doc, t);
  c.counts.innerHTML = "";
  const add = (cls, label, v) => { const sp = el("span", cls, label + " "); sp.append(el("b", null, v)); c.counts.append(sp); };
  add("late", "misses", `${k.lka_late} / ${k.lka_cycles}`);
  add("warn", "warnings", `${k.lka_warn} / ${k.lka_cycles}`);
  add("", "so far", `${sf.late} misses, ${sf.warn} warnings`);
  const sw = doc.run.series_window_us;
  if (Array.isArray(sw) && k.full_run) add("mir", "whole run", `${k.full_run.late} misses, ${k.full_run.warn} warnings / ${k.full_run.cycles}`);
  else if (Array.isArray(sw)) add("mir", "window", `${fmtTime(sw[0])} … ${fmtTime(sw[1])}`);
  const m = doc.series.mirror;
  if (m && m.t_us.length) {
    let late = 0, n = 0; for (let i = 0; i < m.t_us.length && m.t_us[i] <= t; i++) { n++; if (m.e2e_us[i] > ((doc.run.mirror_lines || {}).deadline_us ?? Infinity)) late++; }
    add("mir", "mirror_ctl misses", `${late} / ${n} so far`);
  }
}

// ------------------------------------------------------------------ update pane, HMI, chips
function updateColumn(c, t) {
  const doc = c.doc;
  const st = rolloutState(doc, t);
  const reached = new Set(doc.events.filter((e) => e.t_us <= t).map((e) => e.type));
  for (const [k, n] of Object.entries(c.nodes)) n.className = "node" + (k === st ? " current" : reached.has(k) ? " done" : "");
  const crash = crashUnrecovered(doc);
  if (crash && crash.t_us <= t) { c.outcome.className = "outcome bad"; c.outcome.textContent = `Supervisor killed (${(crash.detail || {}).signal || "CRASH"}) at ${fmtTime(crash.t_us)} during ${rolloutState(doc, crash.t_us) || "?"}; not restarted in this run: failed attempt, candidate left running`; }
  else if (t >= c.run.dur && !TERMINALS.includes(st || "")) { c.outcome.className = "outcome"; c.outcome.textContent = "Run ended: " + outcomeText(doc); }
  else if (st === "WATCH" || st === "PROMOTE") { c.outcome.className = "outcome"; c.outcome.textContent = doc.run.policy === "readiness_only" ? "promoted (readiness only): never aborted" : "promoted, watching (rollback window open)"; }
  else { c.outcome.className = "outcome"; c.outcome.textContent = ""; }
  const dec = doc.events.filter((e) => e.type === "DECISION" && e.t_us <= t).pop();
  c.decision.textContent = dec ? "DECISION " + Object.entries(dec.detail).filter(([k]) => !["record", "tx"].includes(k)).map(([k, v]) => `${k}=${v}`).join(" ") : "";
  // journal
  const jt = c.jt || (c.jt = journalTimes(doc));
  const vis = (doc.journal_tail || []).filter((j) => jt[String(j.seq)] <= t);
  if (vis.length !== c.lastJ && doc.journal_tail && doc.journal_tail.length) {
    c.jr.innerHTML = "";
    vis.slice(document.getElementById("cols").classList.contains("two") ? -4 : -6).forEach((j, i, a) => { const d = el("div", i === a.length - 1 ? "newest" : ""); d.append(el("span", "seq", "#" + j.seq)); d.append(j.text); c.jr.append(d); });
    if (!vis.length) c.jr.append(el("div", "muted", "(no record yet)"));
    c.lastJ = vis.length;
  }
  const m = hmiMessage(doc, t);
  c.hmi.className = "hmi " + m.level; c.hmi.textContent = m.text;
  const cs = candidateStatus(doc, t);
  for (const { ch, w } of c.candChips) {
    ch.className = "chip cand " + (cs || "");
    w.textContent = cs === "rejected" ? "rejected, never started" : cs === "pending" ? "not started" : cs === "contained" ? "contained" : cs === "stopped" ? "stopped" : cs === "stopping" ? "stopping" : "worker FIFO 60";
  }
  if (c.hasPlant) drawVehicle(c, t);
  drawScope(c, t);
}

// ------------------------------------------------------------------ causal timeline (spine)
const SPINE_TYPES = {
  START: ["candidate start", C.cand], FIRST_WARN: ["first warning", C.warning], FIRST_MISS: ["first miss", C.critical],
  DECISION: ["DECISION", C.sup], CONTAIN: ["contain", C.sup], STOP: ["candidate stopped", C.sup], ROUTE: ["route", C.sup],
  ROLLED_BACK: ["ROLLED_BACK", C.text], COMMITTED: ["COMMITTED", C.text], REJECTED: ["REJECTED", C.text],
  PROMOTE: ["PROMOTE", C.muted], CHECK: ["CHECK", C.muted], VALIDATE: ["VALIDATE", C.muted], WATCH: ["WATCH", C.muted],
  CRASH: ["supervisor crash", C.critical], RESTART: ["restart", C.sup], RECOVER: ["recover", C.sup],
};
function evLabel(e) {
  if (e.type === "HEALTH") {
    const d = e.detail || {};
    if (d.what === "lane departure") return ["lane departure", C.critical];
    if (d.to !== undefined) return [`LKA ${d.to}`, d.to === "UNAVAILABLE" ? C.critical : d.to === "DEGRADED" ? C.serious : C.good];
    if (d.ready !== undefined) return [String(d.ready) === "1" ? `candidate ready${d.http ? " (http " + d.http + ")" : ""}` : "candidate not ready", C.cand];
    return [d.what || d.signal || "health", C.muted];
  }
  if (e.type === "STOP") {
    const d = e.detail || {};
    const after = d.running_after !== undefined ? String(d.running_after) : d.running !== undefined ? String(d.running) : null;
    if (d.deadline_ms !== undefined && after === null) return [`stop requested (${d.mode || "stop"})`, C.sup];
    if (after === "1") return [`${d.mode || "stop"} stop: still running`, C.serious];
    return [`candidate stopped${d.mode ? " (" + d.mode + ")" : ""}`, C.sup];
  }
  const d = SPINE_TYPES[e.type] || [e.type, C.muted];
  if (e.type === "DECISION" && e.detail.name) return [`DECISION ${e.detail.name}`, d[1]];
  if (e.type === "DECISION" && e.detail.to) return [`DECISION → ${e.detail.to}`, d[1]];
  if (e.type === "FIRST_WARN" && e.detail.e2e_us) return [`first warning ${e.detail.e2e_us} µs`, d[1]];
  if (e.type === "FIRST_MISS") return [e.detail.censored ? "first miss (no cmd)" : e.detail.e2e_us ? `first miss ${e.detail.e2e_us} µs` : "first miss", d[1]];
  return d;
}
function spineEvents(doc) {
  return doc.events.map((e, i) => ({ e, i })).filter(({ e }) => e.type !== "JOURNAL" && !["IMPORT", "STAGE"].includes(e.type));
}
function viewRange() {
  const T = Math.max(1, ...S.cols.map((c) => c.run.dur));
  if (!S.view) S.view = [0, T];
  return S.view;
}
let hits = [];
function drawSpine() {
  const cv = $("#spineCanvas");
  const { g, w, h } = fit(cv);
  const [v0, v1] = viewRange();
  const pl = 210, pr = 16, top = 22;
  const X = (t) => pl + (w - pl - pr) * (t - v0) / (v1 - v0);
  // axis
  const span = v1 - v0, steps = [1e2, 2e2, 5e2, 1e3, 2e3, 5e3, 1e4, 2e4, 5e4, 1e5, 2e5, 5e5, 1e6, 2e6, 5e6, 1e7];
  const step = steps.find((s) => span / s <= 10) || 1e7;
  for (let tt = Math.ceil(v0 / step) * step; tt <= v1; tt += step) {
    const x = X(tt); g.strokeStyle = C.grid; g.beginPath(); g.moveTo(x, top); g.lineTo(x, h); g.stroke();
    txt(g, fmtTime(tt), x, 14, C.muted, "12px system-ui", "center");
  }
  hits = [];
  const n = S.cols.length, trackH = (h - top) / n;
  S.cols.forEach((c, ci) => {
    const y0 = top + ci * trackH, ym = y0 + 16;
    txt(g, (n > 1 ? (ci ? "B  " : "A  ") : "") + (c.doc.run.policy === "ballast" ? "Ballast" : "readiness-only"), 10, y0 + 22, C.text, "600 15px system-ui");
    txt(g, c.doc.run.evidence + " · " + c.doc.run.run_id.slice(0, 22), 10, y0 + 42, C.muted, "12px system-ui");
    g.strokeStyle = "#444"; g.beginPath(); g.moveTo(pl, ym); g.lineTo(w - pr, ym); g.stroke();
    if (ci) { g.strokeStyle = C.line || "#333"; g.beginPath(); g.moveTo(0, y0); g.lineTo(w, y0); g.stroke(); }
    const occ = [];
    let hidden = 0;
    const rowH = 17, maxRows = Math.max(1, Math.floor((trackH - 30) / rowH));
    const PRIO = { DECISION: 0, FIRST_MISS: 1, HEALTH: 1, CONTAIN: 2, STOP: 2, ROUTE: 2, ROLLED_BACK: 2, COMMITTED: 2, REJECTED: 2, START: 3, FIRST_WARN: 3, CRASH: 0, RESTART: 2, RECOVER: 2 };
    const items = spineEvents(c.doc).filter(({ e }) => e.t_us >= v0 && e.t_us <= v1).map(({ e, i }) => {
      const [label, col] = evLabel(e); g.font = "600 13px system-ui";
      const routine = e.type === "DECISION" && ["update_request", "check_passed"].includes(e.detail && e.detail.name);
      return { e, i, x: X(e.t_us), label, col, lw: g.measureText(label).width + 8, p: routine ? 4 : (PRIO[e.type] ?? 5) };
    });
    items.slice().sort((a, b) => a.p - b.p || a.x - b.x).forEach((it) => {
      for (let r = 0; r < maxRows; r++) {
        const row = occ[r] || (occ[r] = []);
        const x0 = it.x + it.lw > w - pr ? it.x - it.lw : it.x, x1 = x0 + it.lw;
        if (row.every(([a0, a1]) => x1 < a0 - 2 || x0 > a1 + 2)) { row.push([x0, x1]); it.r = r; return; }
      }
      it.r = -1; hidden++;
    });
    for (const { e, i, x, label, col, lw, r } of items) {
      const labelled = r >= 0;
      const ly = ym + 15 + Math.max(r, 0) * rowH;
      const past = e.t_us <= S.t;
      const selected = S.sel && S.sel.col === ci && S.sel.idx === i;
      g.globalAlpha = past ? 1 : 0.38;
      if (labelled) { g.strokeStyle = col; g.beginPath(); g.moveTo(x, ym - 7); g.lineTo(x, ly - 10); g.stroke(); }
      g.fillStyle = col; g.beginPath(); g.arc(x, ym, selected ? 7 : 5, 0, 7); g.fill();
      if (selected) { g.strokeStyle = "#fff"; g.lineWidth = 2; g.beginPath(); g.arc(x, ym, 9, 0, 7); g.stroke(); g.lineWidth = 1; }
      const flip = x + lw > w - pr;
      if (labelled) { txt(g, label, flip ? x - 3 : x + 3, ly, past ? C.text : C.muted, "600 13px system-ui", flip ? "right" : "left"); g.fillStyle = col; g.fillRect(x, ly - 11, 2, 13); }
      g.globalAlpha = 1;
      hits.push(labelled ? { x0: x - 6, x1: x + lw, y0: ym - 10, y1: ly + 4, col: ci, idx: i } : { x0: x - 6, x1: x + 6, y0: ym - 10, y1: ym + 10, col: ci, idx: i });
    }
    if (hidden) txt(g, `${hidden} label(s) hidden: zoom (wheel)`, 10, y0 + 60, C.warning, "12px system-ui");
  });
  // playhead
  if (S.t >= v0 && S.t <= v1) { g.strokeStyle = "#fff"; g.lineWidth = 2; g.beginPath(); g.moveTo(X(S.t), top - 4); g.lineTo(X(S.t), h); g.stroke(); g.lineWidth = 1; }
  cv._map = { X, pl, pr, w, v0, v1 };
}

function showDetail() {
  const d = $("#detail");
  d.innerHTML = "";
  if (!S.sel) { d.append(el("div", "muted", "Click an event on the timeline to see its record.")); return; }
  const c = S.cols[S.sel.col]; if (!c) return;
  const e = c.doc.events[S.sel.idx];
  d.append(el("h4", null, `${e.type} at ${fmtTime(e.t_us)} (t_us ${e.t_us})`));
  d.append(el("div", "muted", `run ${c.doc.run.run_id} · ${c.doc.run.evidence}${e.seq !== null && e.seq !== undefined ? " · journal seq " + e.seq : ""}`));
  d.append(el("pre", null, JSON.stringify(e.detail, null, 1)));
}

// ------------------------------------------------------------------ layout and state
function layout() {
  const cols = $("#cols");
  cols.innerHTML = "";
  S.cols = [];
  const A = S.runs[S.a];
  if (!A) { cols.append(el("div", "notrec", "No valid replay found. Run cockpit/build.py after adding JSON files to replay/fixtures or replay/runs.")); return; }
  S.cols.push(buildColumn(A));
  let refuse = null;
  if (S.b >= 0) {
    const B = S.runs[S.b];
    const p = canPair(A.doc, B.doc);
    if (p.ok) S.cols.push(buildColumn(B));
    else refuse = { p, B };
  }
  cols.className = S.cols.length > 1 || refuse ? "two" : "one";
  for (const c of S.cols) cols.append(c.col);
  if (refuse) {
    const r = el("div", "refuse");
    r.append(el("h2", null, "A/B refused: these runs are not a matched pair"));
    r.append(el("div", null, refuse.p.reason));
    const k = el("div"); k.append("A match_key "); k.append(el("code", null, refuse.p.keyA || "(none)")); r.append(k);
    const k2 = el("div"); k2.append("B match_key "); k2.append(el("code", null, refuse.p.keyB || "(none)")); r.append(k2);
    r.append(el("div", "muted", `B = ${runLabel(refuse.B.doc)} (${refuse.B.doc.run.evidence}). Matched runs share the starting vehicle state, seed, candidate image digest and placement, interference pattern and environment; only the policy differs (plan 4A.5).`));
    const wrap = el("div", "col"); wrap.append(r); cols.append(wrap);
  }
  S.view = null;
  if (S.sel && !S.cols[S.sel.col]) S.sel = null;
  render();
}

function render() {
  const T = Math.max(1, ...S.cols.map((c) => c.run.dur));
  S.t = Math.max(0, Math.min(S.t, T));
  for (const c of S.cols) updateColumn(c, S.t);
  drawSpine();
  $("#clock").textContent = "t = " + fmtTime(S.t);
  $("#scrub").value = String(Math.round(1000 * S.t / T));
  $("#play").textContent = S.playing ? "Pause" : "Play";
}

function frame(now) {
  if (S.playing) {
    const dt = S.last ? (now - S.last) : 0;
    S.last = now;
    const T = Math.max(1, ...S.cols.map((c) => c.run.dur));
    S.t += dt * 1000 * S.speed;
    if (S.t >= T) { S.t = T; S.playing = false; }
    render();
    writeHash();
  }
  if (S.playing) requestAnimationFrame(frame); else S.last = 0;
}

function play(on) { S.playing = on; S.last = 0; if (on) { const T = Math.max(1, ...S.cols.map((c) => c.run.dur)); if (S.t >= T) S.t = 0; requestAnimationFrame(frame); } render(); }

function fitEvents() {
  let lo = Infinity, hi = -Infinity;
  for (const c of S.cols) for (const { e } of spineEvents(c.doc)) { lo = Math.min(lo, e.t_us); hi = Math.max(hi, e.t_us); }
  if (!Number.isFinite(lo)) return;
  const pad = Math.max((hi - lo) * 0.08, 2000);
  S.view = [Math.max(0, lo - pad), hi + pad * 2];
  render();
}

let hashTimer = 0;
function writeHash() {
  clearTimeout(hashTimer);
  hashTimer = setTimeout(() => {
    const A = S.runs[S.a], B = S.runs[S.b];
    const p = new URLSearchParams();
    if (A) p.set("a", A.doc.run.run_id);
    if (B) p.set("b", B.doc.run.run_id);
    p.set("t", (S.t / 1e6).toFixed(3)); p.set("speed", String(S.speed));
    history.replaceState(null, "", "#" + p.toString());
  }, 250);
}
function readHash() {
  const p = new URLSearchParams(location.hash.slice(1));
  const find = (id) => S.runs.findIndex((r) => r.doc.run.run_id === id);
  if (p.get("a") && find(p.get("a")) >= 0) S.a = find(p.get("a"));
  if (p.get("b") && find(p.get("b")) >= 0) S.b = find(p.get("b"));
  if (p.get("t")) S.t = parseFloat(p.get("t")) * 1e6 || 0;
  if (p.get("speed")) { S.speed = parseFloat(p.get("speed")) || 1; $("#speed").value = String(S.speed); }
  return p;
}

async function main() {
  await loadAll();
  if (S.invalid.length) $("#loaderr").textContent = "Not loaded (failed schema check): " + S.invalid.map((x) => `${x.file}: ${x.errors.slice(0, 3).join("; ")}`).join(" | ");
  const selA = $("#selA"), selB = $("#selB");
  const optText = (r) => `[${r.doc.run.evidence}] ${runLabel(r.doc)}`;
  S.runs.forEach((r, i) => { selA.append(new Option(optText(r), i)); });
  selB.append(new Option("(none: single run)", -1));
  S.runs.forEach((r, i) => { selB.append(new Option(optText(r), i)); });
  if (!location.hash) {
    const pick = (pol) => S.runs.map((r, i) => [r, i]).filter(([r]) => r.doc.run.scenario === "R1" && r.doc.run.policy === pol && r.doc.run.evidence === "E-Q")
      .sort((x, y) => (/-m1-/.test(y[0].doc.run.run_id) ? 1 : 0) - (/-m1-/.test(x[0].doc.run.run_id) ? 1 : 0));
    for (const [rb, ib] of pick("ballast")) {
      const m = pick("readiness_only").find(([rr]) => rr.doc.run.match_key === rb.doc.run.match_key);
      if (m) { S.a = ib; S.b = m[1]; break; }
    }
  }
  const p = readHash();
  selA.value = String(S.a); selB.value = String(S.b);
  selA.onchange = () => { S.a = +selA.value; layout(); writeHash(); };
  selB.onchange = () => { S.b = +selB.value; layout(); writeHash(); };
  $("#speed").onchange = (e) => { S.speed = parseFloat(e.target.value); writeHash(); };
  $("#play").onclick = () => play(!S.playing);
  $("#scrub").oninput = (e) => { const T = Math.max(1, ...S.cols.map((c) => c.run.dur)); S.t = T * (+e.target.value) / 1000; render(); writeHash(); };
  $("#zFit").onclick = fitEvents;
  $("#zFull").onclick = () => { S.view = null; render(); };
  const cv = $("#spineCanvas");
  cv.addEventListener("click", (ev) => {
    const r = cv.getBoundingClientRect(), x = ev.clientX - r.left, y = ev.clientY - r.top;
    const hit = hits.slice().reverse().find((hh) => x >= hh.x0 && x <= hh.x1 && y >= hh.y0 && y <= hh.y1);
    if (hit) { S.sel = { col: hit.col, idx: hit.idx }; S.t = S.cols[hit.col].doc.events[hit.idx].t_us; showDetail(); }
    else if (cv._map && x >= cv._map.pl) { const m = cv._map; S.t = m.v0 + (m.v1 - m.v0) * (x - m.pl) / (m.w - m.pl - m.pr); }
    render(); writeHash();
  });
  cv.addEventListener("wheel", (ev) => {
    ev.preventDefault();
    const m = cv._map; if (!m) return;
    const r = cv.getBoundingClientRect(), x = ev.clientX - r.left;
    const at = m.v0 + (m.v1 - m.v0) * Math.max(0, (x - m.pl)) / (m.w - m.pl - m.pr);
    const f = ev.deltaY > 0 ? 1.25 : 0.8;
    const T = Math.max(1, ...S.cols.map((c) => c.run.dur));
    S.view = [Math.max(0, at - (at - m.v0) * f), Math.min(T, at + (m.v1 - at) * f)];
    if (S.view[1] - S.view[0] < 500) S.view = [at - 250, at + 250];
    render();
  }, { passive: false });
  window.addEventListener("keydown", (ev) => {
    if (ev.target.tagName === "SELECT") return;
    if (ev.code === "Space") { ev.preventDefault(); play(!S.playing); }
    if (ev.code === "ArrowRight" || ev.code === "ArrowLeft") { const T = Math.max(1, ...S.cols.map((c) => c.run.dur)); S.t += (ev.code === "ArrowRight" ? 1 : -1) * T / 200; render(); writeHash(); }
  });
  window.addEventListener("resize", render);
  layout();
  if (p.get("view") === "events") fitEvents();
  else if (p.get("view")) { const [v0, v1] = p.get("view").split(",").map((x) => parseFloat(x) * 1e6); if (v1 > v0) { S.view = [v0, v1]; render(); } }
  if (p.get("sel")) { const [c, i] = p.get("sel").split(":").map(Number); if (S.cols[c] && S.cols[c].doc.events[i]) { S.sel = { col: c, idx: i }; showDetail(); render(); } }
  if (p.get("play") === "1") play(true);
  document.body.dataset.ready = "1";
}
main();
