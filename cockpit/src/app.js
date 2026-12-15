// cockpit/src/app.js: Ballast Cockpit replay UI (cluster-style presentation of ballast-replay/1 documents).
// Every frame is drawn from the replay documents; nothing is synthesised. Derived values are labelled "derived".
import {
  validateReplay, canPair, duration, soFar, rolloutState, lkaState, laneDeparted, candidateStatus, hmiMessage,
  fmtTime, lastAtOrBefore, journalTimes, crashUnrecovered, runLabel, CHAIN, TERMINALS,
} from "./schema.js";
import {
  polName, residents, candStart, classify, caption, verdict, headline, interestingWindow, storySpeed, countLines,
  generations, journalTimesByAction, LAYOUT, identity, panelName, roadEdges, offRoad, offsetText, steerTip, steerDetails,
  candTip, provenance, runTitle, storyLine, RUN_INFO, slowWindows, slowAt,
} from "./derive.js";

const C = {
  bg: "#0b0f13", grid: "#222a34", text: "#eef2f6", muted: "#98a3b0", data: "#4aa3ff", cand: "#a796ff", sup: "#19c2a0",
  good: "#2fcf5a", warning: "#ffc233", serious: "#ff9a5c", critical: "#ff4d4f",
};
const $ = (s, root = document) => root.querySelector(s);
const el = (tag, cls, text) => { const e = document.createElement(tag); if (cls) e.className = cls; if (text !== undefined) e.textContent = text; return e; };
const setText = (e, s) => { if (e && e.textContent !== s) e.textContent = s; };
const setCls = (e, s) => { if (e && e.className !== s) e.className = s; };
const SPEEDS = [0.05, 0.1, 0.25, 0.5, 1, 2, 4];
const Q = new URLSearchParams(location.search);
// ------------------------------------------------------------------ full-window design stage
/** The Cockpit is laid out in design px and scaled as one picture: scale = min(innerWidth / DESIGN_W, innerHeight / DESIGN_H).
 *  The stage is not letterboxed: its design size is innerWidth / scale x innerHeight / scale (at least DESIGN_W x DESIGN_H), so it
 *  fills the window; the extra width and height (--xw, --xh) go to the A/B panels, the scope, the event rows and the pipeline.
 *  innerWidth/innerHeight are CSS px, so a browser zoom change (which fires resize) gives the same picture at any zoom level.
 *  The narrow-window line (D14), when shown, sits above the stage and takes its height from the window. */
export const DESIGN_W = 1600, DESIGN_H = 900;
let SCALE = 1, STAGE_W = DESIGN_W, STAGE_H = DESIGN_H;
const NARROW_W = 1100;
function fitStage() {
  const app = document.getElementById("app"), nar = document.getElementById("narrow");
  const touchOnly = !!(window.matchMedia && matchMedia("(hover: none) and (pointer: coarse)").matches);
  nar.hidden = !(innerWidth < NARROW_W || touchOnly);
  const top = nar.hidden ? 0 : nar.offsetHeight, H = Math.max(1, innerHeight - top);
  const s = Math.min(innerWidth / DESIGN_W, H / DESIGN_H);
  SCALE = s > 0 && Number.isFinite(s) ? s : 1;
  STAGE_W = Math.max(DESIGN_W, innerWidth / SCALE); STAGE_H = Math.max(DESIGN_H, H / SCALE);
  app.style.width = STAGE_W + "px"; app.style.height = STAGE_H + "px";
  app.style.setProperty("--xw", String(Math.round(STAGE_W - DESIGN_W))); app.style.setProperty("--xh", String(Math.round(STAGE_H - DESIGN_H)));
  const x = 0, y = top;
  app.style.transform = `translate(${x}px, ${y}px) scale(${SCALE})`;
}
/** Pointer position in the element's own (design px) coordinates, whatever the stage scale. */
function localXY(elm, ev) {
  const r = elm.getBoundingClientRect();
  const kx = elm.clientWidth ? r.width / elm.clientWidth : SCALE, ky = elm.clientHeight ? r.height / elm.clientHeight : SCALE;
  return { x: (ev.clientX - r.left) / kx, y: (ev.clientY - r.top) / ky };
}
/** A screen rectangle of an element converted to design px relative to #app (for the help overlay). */
function stageRect(elm) {
  const a = document.getElementById("app").getBoundingClientRect(), r = elm.getBoundingClientRect();
  return { left: (r.left - a.left) / SCALE, top: (r.top - a.top) / SCALE, width: r.width / SCALE, height: r.height / SCALE,
    right: (r.right - a.left) / SCALE, bottom: (r.bottom - a.top) / SCALE };
}

const S = {
  runs: [], invalid: [], a: -1, b: -1, t: 0, playing: false, speed: 1, last: 0, views: [], refuse: null,
  sel: null, tlMode: "fit", tab: null, story: null, present: false, coreSel: null, notice: null,
  auto: true, userPace: false, slow: [], keysAll: [], tour: null,
};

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
    if (v.ok) S.runs.push({ ...it, dur: duration(it.doc) });
    else S.invalid.push({ file: it.file, errors: v.errors });
  }
}

// ------------------------------------------------------------------ helpers
function fit(cv) {
  const dpr = (window.devicePixelRatio || 1) * SCALE; // backing store at the scaled size: crisp at any window size
  const w = Math.max(10, cv.clientWidth), h = Math.max(10, cv.clientHeight);
  if (cv.width !== Math.round(w * dpr) || cv.height !== Math.round(h * dpr)) { cv.width = Math.round(w * dpr); cv.height = Math.round(h * dpr); }
  const g = cv.getContext("2d");
  g.setTransform(dpr, 0, 0, dpr, 0, 0);
  g.clearRect(0, 0, w, h);
  return { g, w, h };
}
function txt(g, s, x, y, col = C.muted, font = "16px system-ui", align = "left", base = "alphabetic") {
  g.fillStyle = col; g.font = font; g.textAlign = align; g.textBaseline = base; g.fillText(s, x, y);
}
function rrect(g, x, y, w, h, r) { g.beginPath(); g.moveTo(x + r, y); g.arcTo(x + w, y, x + w, y + h, r); g.arcTo(x + w, y + h, x, y + h, r); g.arcTo(x, y + h, x, y, r); g.arcTo(x, y, x + w, y, r); g.closePath(); }
function interp(ts, vs, t) {
  const i = lastAtOrBefore(ts, t);
  if (i < 0) return vs.length ? vs[0] : null;
  if (i >= ts.length - 1 || ts[i + 1] === ts[i]) return vs[i];
  const f = (t - ts[i]) / (ts[i + 1] - ts[i]);
  return vs[i] + (vs[i + 1] - vs[i]) * f;
}
const colOf = (k) => C[k] || C.muted;
const Tmax = () => Math.max(1, ...S.views.map((v) => v.dur));
const tag = (doc) => { const p = String(doc.run.run_id).split("-"); return p.length >= 6 && p[0] === "dl" ? p[4] : ""; };
const shortLabel = (doc) => doc.run.label ? doc.run.label.replace(/\s*\(.*\)$/, "") : `${polName(doc)} CPU ${doc.run.placement_cpu}${tag(doc) ? " " + tag(doc) : ""}${(doc.run.tags || []).includes("resmgr_reader") ? " · resmgr reader" : ""}${crashUnrecovered(doc) ? " · failed attempt" : ""}`;
/** Max lka response (µs) of the recorded points in (t - win, t]; null censored counts as above the deadline. */
function recent(series, t, win = 200000, deadline = Infinity) {
  if (!series || !series.t_us || !series.t_us.length) return undefined;
  let i = lastAtOrBefore(series.t_us, t), m = null;
  for (; i >= 0 && series.t_us[i] > t - win; i--) { const e = series.e2e_us[i]; const val = e === null ? deadline + 1 : e; m = m === null ? val : Math.max(m, val); }
  return m;
}

// ------------------------------------------------------------------ view model
function makeView(idx, slot) {
  const run = S.runs[idx], doc = run.doc;
  const hasPlant = !!(doc.series.plant && doc.series.plant.t_us.length);
  const keys = doc.events.filter((e) => classify(doc, e).key).map((e) => e.t_us);
  return { idx, slot, run, doc, dur: run.dur, hasPlant, keys, win: interestingWindow(doc, run.dur) || [0, run.dur], jt: journalTimesByAction(doc, journalTimes(doc)), cache: {} };
}

function layout() {
  S.views = []; S.refuse = null;
  if (S.a >= 0 && S.runs[S.a]) {
    S.views.push(makeView(S.a, "A"));
    if (S.b >= 0 && S.runs[S.b]) {
      const p = canPair(S.runs[S.a].doc, S.runs[S.b].doc);
      if (p.ok) S.views.push(makeView(S.b, "B")); else S.refuse = { p, B: S.runs[S.b] };
    }
  }
  if (S.views.length < 2) S.views.forEach((v) => (v.slot = ""));
  $("#stage").className = S.views.length === 1 ? "single" : "";
  $("#app").classList.toggle("single", S.views.length === 1);
  S.slow = S.views.flatMap((v) => slowWindows(v.doc));
  S.keysAll = S.views.flatMap((v) => v.keys);
  buildEcu(); buildVehicles(); buildPipeline(); buildHeadline(); buildTabs();
  $("#selA").value = String(S.a); $("#selB").value = String(S.b);
  if (!$("#details").hidden) fillQnxInfo();
  if (S.sel && !S.views[S.sel.vi]) S.sel = null;
  showDetail();
  render();
}

// ------------------------------------------------------------------ headline, tabs
function scenarios() {
  const set = new Set(S.runs.filter((r) => r.source === "runs").map((r) => r.doc.run.scenario));
  for (let i = 1; i <= 6; i++) set.add("R" + i);
  return [...set].sort();
}
function runsOf(sc) {
  if (sc === "Pilot") return S.runs.map((r, i) => i).filter((i) => S.runs[i].source !== "runs");
  return S.runs.map((r, i) => i).filter((i) => S.runs[i].source === "runs" && S.runs[i].doc.run.scenario === sc);
}
/** Tab key "Pilot" (replay/fixtures: host simulator and pilot files) is shown as "Simulator (SIM)" at the right end. */
const SIM_TAB = "Pilot";
const SIM_TIP = "Host simulator: replays the decision logic; steering and car views come from the QNX runs R1 to R6";
const tabParam = (sc) => (sc === SIM_TAB ? "sim" : String(sc).toLowerCase());
const tabOfParam = (p) => (/^sim$|^pilot$/i.test(String(p)) ? SIM_TAB : "R" + String(p).replace(/^r/i, ""));
/** One-line description of a tab: the tab tooltip and the run line under the tab bar (same text). */
function runLineText(sc) {
  if (sc === SIM_TAB) return SIM_TIP;
  const info = RUN_INFO[sc];
  return info ? `${sc} ${info.name}: ${info.line}` : "";
}
/** Run line under the tab bar: the selected tab's description; the policy names carry their identity badges. */
function buildRunLine() {
  const box = $("#runText"); box.innerHTML = "";
  const sc = S.tab; if (!sc) return;
  const info = RUN_INFO[sc];
  box.title = runLineText(sc);
  if (!info) { box.append(el("b", null, sc === SIM_TAB ? "Simulator (SIM)" : sc), sc === SIM_TAB ? SIM_TIP.replace(/^Host simulator: /, "Host simulator: ") : ""); return; }
  box.append(el("b", null, `${sc} ${info.name}:`));
  // mark the policy names with their identity badge (text unchanged)
  const parts = info.line.split(/(Ballast|readiness-only)/);
  for (const part of parts) {
    if (part === "Ballast" || part === "readiness-only") {
      const pol = part === "Ballast" ? "ballast" : "readiness_only", w = el("span", "pol-" + pol);
      const b = el("span", "idb " + (pol === "ballast" ? "square" : "hollow")); b.setAttribute("aria-hidden", "true");
      w.append(b, el("span", "idw", part)); box.append(w);
    } else box.append(part);
  }
}
function buildTabs() {
  const nav = $("#tabs"); nav.innerHTML = "";
  for (const sc of [...scenarios(), SIM_TAB]) {
    const n = runsOf(sc).length;
    if (!n && sc === SIM_TAB) continue;
    const sim = sc === SIM_TAB, info = RUN_INFO[sc];
    const b = el("button", (sim ? "simtab" : "") + (n ? "" : " empty") + (S.tab === sc ? " on" : ""), sim ? "Simulator (SIM)" : "");
    if (!sim) { b.append(el("b", null, sc)); if (info) b.append(info.name); }
    b.title = runLineText(sc) || (n ? `${sc}: ${n} recorded QNX run(s)` : `no ${sc} run in replay/runs yet`);
    b.dataset.tab = tabParam(sc);
    b.onclick = () => { stopStory(); selectScenario(sc); };
    nav.append(b);
  }
  buildRunLine();
  const chips = $("#runchips"); chips.innerHTML = "";
  if (S.tab && runsOf(S.tab).length > 1) {
    for (const it of chipItems(S.tab)) {
      const b = el("button", it.ids.every((i) => S.views.some((v) => v.idx === i)) && S.views.length === it.ids.length ? "on" : "", it.label);
      b.title = it.title + (S.tab === SIM_TAB ? (it.pair ? " · a matched pair: same scenario and seed, the two policies" : S.runs[it.ids[0]].doc.run.evidence === "SIM" ? " · host simulator run, decision logic" : " · pilot run recorded on QNX (no supervisor), kept as a fixture") : "");
      b.onclick = () => { stopStory(); pickRun(it.ids[0]); };
      chips.append(b);
    }
  }
}
const isExtra = (d) => (d.run.tags || []).includes("resmgr_reader");
/** Chips of a scenario: matched A/B pairs ("pair N", Ballast vs readiness-only, from canPair) first, then single runs;
 *  opt-in variants (resmgr reader) are labelled "extra run". Labels come from the run records, never typed numbers. */
function chipItems(sc) {
  const ids = runsOf(sc).slice().sort((x, y) => tag(S.runs[x].doc).localeCompare(tag(S.runs[y].doc)) || x - y);
  const used = new Set(), items = [];
  for (const i of ids) {
    const d = S.runs[i].doc;
    if (used.has(i) || d.run.policy !== "ballast" || isExtra(d)) continue;
    const j = ids.find((k) => !used.has(k) && k !== i && S.runs[k].doc.run.policy !== d.run.policy && !isExtra(S.runs[k].doc) && canPair(d, S.runs[k].doc).ok);
    if (j === undefined) continue;
    used.add(i); used.add(j);
    items.push({ ids: [i, j], pair: true, title: `${runLabel(d)}  vs  ${runLabel(S.runs[j].doc)}` });
  }
  items.forEach((it, n) => { it.label = `pair ${n + 1}`; it.title = `pair ${n + 1}: ${polName(S.runs[it.ids[0]].doc)} vs ${polName(S.runs[it.ids[1]].doc)} · ${it.title}`; });
  for (const i of ids) {
    if (used.has(i)) continue;
    const d = S.runs[i].doc;
    items.push({ ids: [i], label: isExtra(d) ? "extra run: resmgr reader" : shortLabel(d), title: (isExtra(d) ? "extra run (not a matched pair, never the default): " : "") + runLabel(d) });
  }
  return items;
}
const slots = () => S.views.map((v) => v.slot);
/** Identity badge element (filled square = Ballast, ring = readiness-only) in the policy colour. */
const idBadge = (doc) => { const b = el("span", "idb " + identity(doc).badge); b.setAttribute("aria-hidden", "true"); return b; };
const polCls = (doc) => "pol-" + (doc.run.policy === "readiness_only" ? "readiness_only" : "ballast");
const SIM_ITEM_TIP = {
  route_switch: "route_switch: no traffic proxy on the target; the route switch is recorded in the journal",
  remove_previous: "remove_previous: the removal of the previous version is recorded in the journal",
  host_simulator: "host_simulator: the run is the host simulator, not the QNX target",
  timing_model: "timing_model: response times come from the simulator's timing model (window counts)",
  containers: "containers: no containers run; their state is simulated",
  vehicle_mode: "vehicle_mode: the vehicle mode is simulated",
};
function buildHeadline() {
  const docs = S.views.map((v) => v.doc);
  let hl = S.notice || runTitle(docs, slots());
  if (S.refuse) hl = `${runTitle(docs, slots())} · A/B refused: ${S.refuse.p.reason.split(":")[0]}`;
  setText($("#hlText"), hl);
  const pv = $("#prov");
  if (docs.length) {
    const evs = [...new Set(docs.map((d) => d.run.evidence))];
    const P = docs.map(provenance).filter((x, i, a) => a.findIndex((y) => y.text === x.text) === i);
    pv.className = "prov " + (evs.length === 1 && evs[0] === "SIM" ? "sim" : P.length > 1 ? "sim" : "qnx");
    pv.textContent = P.map((x) => x.text).join(" + ");
    pv.title = docs.map((d) => provenance(d).tip).join("\n");
  } else { pv.textContent = ""; pv.title = ""; }
  const b = $("#hlBadges"); b.innerHTML = "";
  if (docs.some((d) => (d.run.tags || []).includes("resmgr_reader"))) { const x = el("span", "badge plat", "resmgr reader on target · opt-in, one run"); x.title = "This run also read /dev/ballast/status with ballastctl poll on the target (opt-in resource manager)"; b.append(x); }
  const sims = [...new Set(docs.flatMap((d) => d.run.simulated || []))];
  if (sims.length) { const x = el("span", "badge simitem", "simulated: " + sims.join(", ")); x.title = "Parts of this run that are simulated, as listed in run.simulated:\n" + sims.map((k) => SIM_ITEM_TIP[k] || k).join("\n"); b.append(x); }
  for (const d of docs) {
    const mo = d.run.manifest_override;
    if (mo) { const x = el("span", "badge demo", `demo values: hold-down ${mo.hold_down_s} s, rollback window ${mo.rollback_window_s} s`); x.title = (mo.note || "manifest override") + " (run.manifest_override; plan defaults in run.policy_values)"; b.append(x); break; }
  }
}

function pickRun(i) {
  const d = S.runs[i].doc;
  S.a = i; S.b = -1;
  // a matched partner with the other policy, same tag preferred (R1-style A/B)
  const partners = isExtra(d) ? [] : S.runs.map((r, j) => j).filter((j) => j !== i && S.runs[j].source === S.runs[i].source && S.runs[j].doc.run.scenario === d.run.scenario
    && S.runs[j].doc.run.policy !== d.run.policy && !isExtra(S.runs[j].doc) && canPair(d, S.runs[j].doc).ok);
  if (partners.length) {
    const same = partners.find((j) => tag(S.runs[j].doc) === tag(d)) ?? partners[0];
    if (d.run.policy === "ballast") S.b = same; else { S.b = i; S.a = same; }
  }
  S.t = 0; S.sel = null; S.notice = null; S.userPace = false; layout(); writeUrl(true);
}
function defaultRun(sc) {
  const ids = runsOf(sc);
  if (!ids.length) return null;
  const score = (i) => { const d = S.runs[i].doc; return (crashUnrecovered(d) ? 0 : 4) + (d.events.some((e) => TERMINALS.includes(e.type)) ? 2 : 0) + (d.run.policy === "ballast" ? 1 : 0) + (/-m1-/.test(d.run.run_id) ? 0.5 : 0) - (isExtra(d) ? 3 : 0); };
  return ids.slice().sort((x, y) => score(y) - score(x) || String(S.runs[y].doc.run.started_wall).localeCompare(String(S.runs[x].doc.run.started_wall)))[0];
}
function selectScenario(sc) {
  S.tab = sc;
  const i = defaultRun(sc);
  if (i === null) { S.a = -1; S.b = -1; S.notice = `No ${sc} run in replay/runs yet`; S.views = []; layout(); writeUrl(true); return; }
  if (sc === "R2") {
    const ids = runsOf(sc).sort((x, y) => S.runs[x].doc.run.placement_cpu - S.runs[y].doc.run.placement_cpu);
    S.a = ids[0]; S.b = -1;
    if (ids.length > 1 && canPair(S.runs[ids[0]].doc, S.runs[ids[1]].doc).ok) S.b = ids[1];
    S.t = 0; S.sel = null; S.notice = null; S.userPace = false; layout(); writeUrl(true); return;
  }
  pickRun(i);
}

// ------------------------------------------------------------------ ECU pane
function buildEcu() {
  const box = $("#ecu"); box.innerHTML = ""; box.className = "pane n" + S.views.length;
  if (!S.views.length) return;
  const h3 = el("h3", null, `ECU · ${LAYOUT.guest_cpus} QNX guest CPUs`); h3.title = "QNX 8.0.5 guest cores; click a core for its residents"; box.append(h3);
  S.views.forEach((v) => { v.ecu = { lanes: [], meters: [], sup: null, cand: [] }; });
  // A/B: the two runs have the same placement (same match_key), so the cores are drawn once and every per-run reading
  // (steering response, supervisor, candidate) carries the run's identity badge. A single run keeps one plain block.
  const merged = S.views.length === 2;
  const doc0 = S.views[0].doc, res = residents(doc0);
  const blk = el("div", "ecurun" + (merged ? " merged" : " " + polCls(doc0)));
  if (merged) {
    const hd = el("div", "ecuhead");
    S.views.forEach((v) => { const k = el("span", "lg " + polCls(v.doc)); k.append(idBadge(v.doc), el("span", "idname", panelName(v.doc, v.slot))); hd.append(k); });
    blk.append(hd);
  }
  const reading = (v, cls) => { const w = el("span", "mg " + polCls(v.doc) + (cls ? " " + cls : "")); w.append(idBadge(v.doc)); return w; };
  for (let cpu = 0; cpu < LAYOUT.guest_cpus; cpu++) {
    const lane = el("div", "lane"); lane.append(el("div", "cpu", "CPU " + cpu));
    const chips = el("div", "chips");
    for (const x of res[cpu]) {
      const ch = el("span", "chip " + x.c, x.n);
      if (x.p && !(merged && x.sup)) ch.append(el("i", null, x.p));
      ch.title = x.series === "lka" ? steerTip(doc0) : x.sup ? `ballast supervisor: SCHED_${LAYOUT.supervisor.policy} priority ${LAYOUT.supervisor.prio} on CPU ${LAYOUT.supervisor.cpu}` : x.p ? `${x.n}: ${x.p.replace("FIFO", "SCHED_FIFO priority")} on CPU ${cpu}` : x.n;
      S.views.forEach((v) => {
        const doc = v.doc, E = v.ecu;
        if (x.series && doc.series[x.series] && doc.series[x.series].t_us.length) {
          const wrap = merged ? reading(v) : ch, m = el("span", "meter"), fill = el("span"); m.append(fill); const val = el("b", null, "");
          wrap.append(m, val); if (merged) ch.append(wrap);
          E.meters.push({ ch: wrap, fill, val, series: x.series, base: wrap.className });
        }
        if (x.sup) {
          const rx = residents(doc)[cpu].find((y) => y.sup) || x;
          if (merged) { const wrap = reading(v); const i = el("i", null, rx.p); wrap.append(i); ch.append(wrap); E.sup = { ch: wrap, base: wrap.className + (rx.c === "absent" ? " absent" : ""), i }; }
          else E.sup = { ch, base: "chip " + x.c, i: ch.querySelector("i") };
        }
      });
      chips.append(ch);
    }
    const withCand = S.views.filter((v) => { const r = v.doc.run, pc = Array.isArray(r.placement_cpu) ? r.placement_cpu : [r.placement_cpu]; return r.candidate && pc.includes(cpu); });
    if (withCand.length) {
      const ch = el("span", "chip cand" + (merged ? " shared" : " pending"), `telematics ${withCand[0].doc.run.candidate}`); ch.title = candTip(withCand[0].doc);
      withCand.forEach((v) => {
        const wrap = merged ? reading(v, "cst") : ch, st = el("i", null, "not started"); wrap.append(st); if (merged) ch.append(wrap);
        v.ecu.cand.push({ ch: wrap, base: merged ? wrap.className : "chip cand", st, cpu, sameAsLka: res[cpu].some((y) => y.series === "lka") });
      });
      chips.append(ch);
    }
    lane.append(chips);
    lane.onclick = () => { S.coreSel = { vi: 0, cpu }; S.sel = null; showDetail(); updateEcu(); };
    S.views[0].ecu.lanes.push(lane); blk.append(lane);
  }
  box.append(blk);
}
function updateEcu() {
  S.views.forEach((v, vi) => {
    const doc = v.doc, t = S.t, E = v.ecu; if (!E) return;
    E.lanes.forEach((ln, cpu) => setCls(ln, "lane" + (S.coreSel && S.coreSel.cpu === cpu ? " sel" : "")));
    const lka = doc.series.lka, lkaNow = recent(lka, t, 200000, lka.deadline_us);
    for (const m of E.meters) {
      const s = doc.series[m.series];
      const dl = m.series === "lka" ? lka.deadline_us : ((doc.run.mirror_lines || {}).deadline_us ?? 40000);
      const wn = m.series === "lka" ? lka.warn_us : ((doc.run.mirror_lines || {}).warn_us ?? 30000);
      const val = recent(s, t, m.series === "lka" ? 200000 : 400000, dl);
      const frac = val === undefined || val === null ? 0 : Math.min(1, val / (dl * 1.2));
      m.fill.style.width = (frac * 100).toFixed(1) + "%";
      setCls(m.ch, m.base + (val > dl ? " lv-late" : val > wn ? " lv-warn" : ""));
      setText(m.val, val === null || val === undefined ? "–" : val > dl && m.series === "lka" && val === dl + 1 ? "no steering command" : fmtTime(val));
    }
    if (E.sup) {
      const crash = doc.events.filter((e) => e.type === "CRASH" && e.t_us <= t).pop();
      const rs = doc.events.filter((e) => e.type === "RESTART" && e.t_us <= t);
      const dead = crash && !(rs.length && rs[rs.length - 1].t_us >= crash.t_us);
      setCls(E.sup.ch, dead ? E.sup.base.replace(" sup", "") + " killed" : E.sup.base);
      if (E.sup.i) setText(E.sup.i, dead ? `killed (${(crash.detail || {}).signal || "crash"})` : rs.length ? `FIFO ${LAYOUT.supervisor.prio} · gen ${rs.length + 1}` : E.sup.base.includes("absent") ? "not running" : `FIFO ${LAYOUT.supervisor.prio}`);
    }
    const cs = candidateStatus(doc, t);
    for (const c of E.cand) {
      const pressure = c.sameAsLka && (cs === "running") && lkaNow !== undefined && lkaNow !== null && lkaNow > lka.warn_us;
      setCls(c.ch, c.base + " " + (cs || "") + (pressure ? " pressure" : ""));
      setText(c.st, cs === "rejected" ? "never started" : cs === "pending" ? "not started" : cs === "contained" ? "contained · prio 1"
        : cs === "stopped" ? "stopped" : cs === "stopping" ? "stopping" : pressure ? "running · steering late" : "running");
    }
  });
}

// ------------------------------------------------------------------ vehicles
function buildVehicles() {
  const box = $("#vehicles"); box.innerHTML = "";
  const n = S.views.length + (S.refuse ? 1 : 0);
  box.className = "n" + Math.max(1, n);
  if (!S.views.length) { box.append(el("div", "notice", S.notice || "No valid replay found. Run cockpit/build.py after adding JSON files to replay/runs.")); return; }
  for (const v of S.views) {
    const doc = v.doc, id = identity(doc);
    const w = el("div", "veh " + polCls(doc));
    const head = el("div", "idhead"); head.append(idBadge(doc), el("span", "pname", panelName(doc, v.slot)));
    if (doc.run.candidate && !v.slot) { const ver = el("span", "ver", `${doc.run.previous || "?"} → ${doc.run.candidate} · CPU ${doc.run.placement_cpu}`); ver.title = candTip(doc); head.append(ver); }
    const role = el("div", "idrole", id.role);
    const top = el("div"); top.append(head, role);
    const vd = el("div", "verdict idle"), word = el("div", "word"), sub = el("div", "sub");
    vd.append(word, sub);
    const cv = el("canvas"); const hmi = el("div", "hmi quiet");
    w.append(top, vd, cv, hmi); box.append(w);
    Object.assign(v, { vd, word, sub, cv, hmi });
  }
  if (S.refuse) {
    const r = el("div", "pane refuse");
    r.append(el("h2", null, "A/B refused: not a matched pair"));
    r.append(el("div", null, S.refuse.p.reason));
    const k = el("div"); k.append("A match_key ", el("code", null, S.refuse.p.keyA || "(none)")); r.append(k);
    const k2 = el("div"); k2.append("B match_key ", el("code", null, S.refuse.p.keyB || "(none)")); r.append(k2);
    r.append(el("div", "muted", `B = ${runLabel(S.refuse.B.doc)}. Runs are shown side by side when they share the match_key (same starting state, candidate digest, placement, interference, environment).`));
    box.append(r);
  }
}
function updateVerdicts() {
  for (const v of S.views) {
    const vd = verdict(v.doc, S.t);
    setCls(v.vd, "verdict " + vd.tone); setText(v.word, vd.word); setText(v.sub, vd.sub);
    const m = { ...hmiMessage(v.doc, S.t) };
    if (m.level === "quiet" && String(lkaState(v.doc, S.t) || "").startsWith("ACTIVE")) m.text = "Lane Keeping active";
    setCls(v.hmi, "hmi " + m.level); setText(v.hmi, m.text);
  }
}

function roadPose(s, road) {
  const s0 = road.bend_start_m, k = road.bend_kappa_per_m;
  if (s <= s0 || !k) return { x: s, y: 0, psi: 0 };
  const psi = k * (s - s0);
  return { x: s0 + Math.sin(psi) / k, y: (1 - Math.cos(psi)) / k, psi };
}
function worldPos(s, eY, road) { const p = roadPose(s, road); return { x: p.x - eY * Math.sin(p.psi), y: p.y + eY * Math.cos(p.psi), psi: p.psi }; }

function drawTelltale(g, doc, t, x, y, k = 1) {
  const st = lkaState(doc, t);
  const s = st === null ? null : st.replace("?", "");
  const col = s === "ACTIVE" ? C.good : s === "DEGRADED" ? C.warning : s === "UNAVAILABLE" ? C.critical : "#56616d";
  const bw = k < 1 ? 158 : 196, bh = 56 * k;
  rrect(g, x, y, bw, bh, 12 * k); g.fillStyle = "rgba(10,14,18,.85)"; g.fill(); g.strokeStyle = col; g.lineWidth = 2.5; g.stroke(); g.lineWidth = 1;
  // lane-keeping glyph: two lane lines and a wheel (fonts stay >= 14 px when compact)
  g.strokeStyle = col; g.lineWidth = 3;
  g.beginPath(); g.moveTo(x + 16 * k, y + 46 * k); g.lineTo(x + 24 * k, y + 12 * k); g.moveTo(x + 54 * k, y + 46 * k); g.lineTo(x + 46 * k, y + 12 * k); g.stroke();
  g.beginPath(); g.arc(x + 35 * k, y + 30 * k, 8 * k, 0, 7); g.stroke(); g.lineWidth = 1;
  txt(g, "LKA", x + 66 * k, y + 24 * k, col, `800 ${k < 1 ? 17 : 20}px system-ui`);
  txt(g, s === null ? "not recorded" : s, x + 66 * k, y + 46 * k, s === "ACTIVE" ? "#bff5cc" : col, `700 ${k < 1 ? 14 : 15}px system-ui`);
}

function drawVehicle(v, t) {
  const { g, w, h } = fit(v.cv);
  const doc = v.doc, road = doc.run.road, aux = doc.run.plant_aux || {}, p = doc.series.plant;
  const bgG = g.createLinearGradient(0, 0, 0, h); bgG.addColorStop(0, "#0c1218"); bgG.addColorStop(1, "#0a0d11");
  g.fillStyle = bgG; g.fillRect(0, 0, w, h);
  if (!v.hasPlant || !road || !aux.s) {
    const lines = doc.run.evidence === "SIM"
      ? ["Host simulator replay", "It shows the supervisor's decisions in order:", "check, start, first miss, decision, containment, stop, outcome.", "Car and steering views come from the QNX runs R1 to R6."]
      : ["Vehicle view not recorded in this run", "The car is drawn from the run's series.plant."];
    const compact = h < 320 || w < 520;
    drawTelltale(g, doc, t, compact ? 10 : 14, compact ? 10 : 14, compact ? 0.78 : 1);
    // wrap the description to the canvas width, centred in the space below the telltale
    const rows = [];
    lines.forEach((l, i) => {
      g.font = i ? "16px system-ui" : "700 21px system-ui";
      let cur = "";
      for (const wd of l.split(" ")) { const tryS = cur ? cur + " " + wd : wd; if (g.measureText(tryS).width > w - 28 && cur) { rows.push([cur, i]); cur = wd; } else cur = tryS; }
      rows.push([cur, i]);
    });
    const top = (compact ? 10 + 44 : 14 + 56) + 10, lh = 22, y0 = top + Math.max(18, (h - top - rows.length * lh) / 2);
    rows.forEach(([r, i], k) => txt(g, r, w / 2, y0 + k * lh + (i ? 6 : 0), i ? "#aab4bf" : C.text, i ? "16px system-ui" : "700 21px system-ui", "center"));
    return;
  }
  const s = interp(p.t_us, aux.s, t) ?? aux.s[0];
  const eY = interp(p.t_us, p.e_y, t) ?? 0;
  const ePsi = aux.e_psi ? (interp(p.t_us, aux.e_psi, t) ?? 0) : 0;
  const ref = roadPose(s, road);
  const RE = roadEdges(road), halfLane = RE.half; // lane half-width: departure offset + half car width (display geometry)
  const id = identity(doc);
  const compact = h < 320 || w < 520; // A/B panels: smaller overlays, same information
  const bh = compact ? 60 : 66; // bottom panel height
  const scale = Math.min(w / 11.5, h / 13); // px per metre
  const cx = w / 2, cy = compact ? (h - bh) * 0.56 : h * 0.58;
  const ahead = cy / scale + 6, behind = (h - cy) / scale + 6;
  const departed = laneDeparted(doc, t) || Math.abs(eY) >= road.departure_m;
  g.save();
  g.translate(cx, cy); g.scale(scale, -scale); g.rotate(Math.PI / 2 - ref.psi); g.translate(-ref.x, -ref.y);
  const q0 = Math.floor((s - behind) / 6) * 6;
  const strip = (off) => { const pts = []; for (let q = q0; q <= s + ahead; q += 1) { const P = roadPose(q, road); pts.push([P.x - off * Math.sin(P.psi), P.y + off * Math.cos(P.psi)]); } return pts; };
  const L = strip(RE.left), R = strip(RE.right);
  g.beginPath(); L.forEach(([x, y], i) => i ? g.lineTo(x, y) : g.moveTo(x, y)); R.slice().reverse().forEach(([x, y]) => g.lineTo(x, y)); g.closePath();
  g.fillStyle = "#252b32"; g.fill();
  const line = (pts, col, wd, dash) => { g.beginPath(); pts.forEach(([x, y], i) => i ? g.lineTo(x, y) : g.moveTo(x, y)); g.strokeStyle = col; g.lineWidth = wd; g.setLineDash(dash || []); g.stroke(); g.setLineDash([]); };
  // ego lane tint
  const EL = strip(halfLane), ER = strip(-halfLane);
  g.beginPath(); EL.forEach(([x, y], i) => i ? g.lineTo(x, y) : g.moveTo(x, y)); ER.slice().reverse().forEach(([x, y]) => g.lineTo(x, y)); g.closePath();
  g.fillStyle = departed ? "rgba(255,77,79,.10)" : "rgba(74,163,255,.07)"; g.fill();
  line(L, "#7d8792", 0.14);
  line(strip(RE.right), "#4a525b", 0.08);
  const leftBad = departed && eY > 0, rightBad = departed && eY <= 0;
  line(EL, leftBad ? C.critical : "#e9eef3", leftBad ? 0.3 : 0.15, [3, 3]);
  line(ER, rightBad ? C.critical : "#e9eef3", rightBad ? 0.3 : 0.17);
  // trail (last 2 s)
  const i1 = lastAtOrBefore(p.t_us, t), i0 = Math.max(0, lastAtOrBefore(p.t_us, t - 2e6));
  if (i1 > i0) {
    g.beginPath();
    for (let i = i0; i <= i1; i++) { const W = worldPos(aux.s[i], p.e_y[i], road); i === i0 ? g.moveTo(W.x, W.y) : g.lineTo(W.x, W.y); }
    const W = worldPos(s, eY, road); g.lineTo(W.x, W.y);
    g.strokeStyle = departed ? "rgba(255,77,79,.55)" : "rgba(74,163,255,.45)"; g.lineWidth = 0.35; g.stroke();
  }
  const W = worldPos(s, eY, road);
  const visHalf = (w / 2) / scale - 1;
  const visible = Math.abs(eY) < visHalf;          // car centre inside the panel: plate drawn
  const drawn = Math.abs(eY) < visHalf + 4;        // car body still partly inside: it slides out of the panel (canvas clips)
  if (drawn) {
    g.save(); g.translate(W.x, W.y); g.rotate(W.psi + ePsi);
    g.fillStyle = "rgba(0,0,0,.35)"; rrect(g, -2.2, -1.05, 4.6, 2.1, 0.5); g.fill();
    g.fillStyle = "#111"; for (const [wx, wy] of [[1.35, 0.86], [1.35, -0.86], [-1.35, 0.86], [-1.35, -0.86]]) g.fillRect(wx - 0.35, wy - 0.14, 0.7, 0.28);
    g.fillStyle = departed ? "#ffd0d0" : "#e6ecf2"; rrect(g, -2.3, -0.92, 4.6, 1.84, 0.55); g.fill();
    if (departed) { g.strokeStyle = C.critical; g.lineWidth = 0.14; g.stroke(); }
    g.fillStyle = "#2a3542"; rrect(g, 0.35, -0.75, 1.0, 1.5, 0.25); g.fill();
    g.fillStyle = "#3a4552"; rrect(g, -1.75, -0.7, 0.7, 1.4, 0.2); g.fill();
    // identity stripe along the roof line: policy colour, solid for both policies (the badge, name and plate tell them apart)
    g.strokeStyle = id.color; g.lineWidth = 0.34;
    g.beginPath(); g.moveTo(-2.2, 0); g.lineTo(2.2, 0); g.stroke();
    g.fillStyle = "#fff6c8"; g.fillRect(2.18, 0.5, 0.1, 0.3); g.fillRect(2.18, -0.8, 0.1, 0.3);
    g.restore();
  }
  g.restore();
  if (visible) {
    // plate: the policy name on a tag behind the car (screen coordinates; the car points up the screen)
    // the view maps the lane normal to screen -x, so the car centre is at (cx - eY * scale, cy); its rear is 2.3 m below
    const scr = { x: cx - eY * scale, y: cy };
    g.font = "800 14px system-ui"; const tw = g.measureText(id.plate).width + 14;
    // beside the car (right side, or left when there is no room), level with the rear axle
    // full panel: right of the car; A/B panels: left of the car (the steering readout is on the right)
    const right = compact ? scr.x - 1.1 * scale - 8 - tw < 8 : scr.x + 1.1 * scale + 8 + tw < w - 8;
    const px = right ? scr.x + 1.1 * scale + 8 : scr.x - 1.1 * scale - 8 - tw, py = scr.y + 0.6 * scale - 11;
    rrect(g, px, py, tw, 22, 5); g.fillStyle = "#f4f6f8"; g.fill(); g.lineWidth = 3; g.strokeStyle = id.color; g.stroke(); g.lineWidth = 1;
    txt(g, id.plate, px + tw / 2, py + 16, "#0d1116", "800 14px system-ui", "center");
  }
  if (!visible || offRoad(eY, road)) {
    // held on screen while the car is off the road: a boxed marker on the side where the car left
    const left = eY > 0, label = left ? "◀ car off the road" : "car off the road ▶", fs = compact ? 19 : 24;
    g.font = `800 ${fs}px system-ui`; const tw = g.measureText(label).width + 24, th = fs + 16;
    const bx0 = left ? 10 : w - 10 - tw, by0 = Math.max(70, (h - bh) * 0.5 - th / 2);
    rrect(g, bx0, by0, tw, th, 8); g.fillStyle = "rgba(42,19,22,.92)"; g.fill(); g.strokeStyle = C.critical; g.lineWidth = 2.5; g.stroke(); g.lineWidth = 1;
    txt(g, label, bx0 + tw / 2, by0 + th / 2 + 1, "#ffd0d0", `800 ${fs}px system-ui`, "center", "middle");
  }
  // overlays: telltale, steering gauge, offset + TLC
  drawTelltale(g, doc, t, compact ? 10 : 14, compact ? 10 : 14, compact ? 0.78 : 1);
  const delta = interp(p.t_us, p.delta, t) ?? 0;
  const k = compact ? 0.6 : 1;
  const gx = w - 92 * k - (compact ? 8 : 0), gy = 64 * k + (compact ? 6 : 0), R0 = 46 * k, FS = 0.02, sweep = Math.PI * 0.42;
  g.lineWidth = 6; g.strokeStyle = "#26303b"; g.beginPath(); g.arc(gx, gy, R0, -Math.PI / 2 - sweep, -Math.PI / 2 + sweep); g.stroke();
  const a = -Math.PI / 2 + Math.max(-1, Math.min(1, delta / FS)) * sweep;
  g.strokeStyle = C.data; g.beginPath(); g.arc(gx, gy, R0, Math.min(-Math.PI / 2, a), Math.max(-Math.PI / 2, a)); g.stroke(); g.lineWidth = 1;
  // wheel glyph rotated by the same gauge angle
  g.save(); g.translate(gx, gy); g.rotate(a + Math.PI / 2);
  const rw = 28 * k;
  g.strokeStyle = "#cfd8e2"; g.lineWidth = 4 * k; g.beginPath(); g.arc(0, 0, rw, 0, 7); g.stroke();
  g.beginPath(); g.moveTo(-rw, 0); g.lineTo(rw, 0); g.moveTo(0, 0); g.lineTo(0, rw); g.stroke();
  g.fillStyle = "#cfd8e2"; g.beginPath(); g.arc(0, 0, 6 * k, 0, 7); g.fill(); g.restore(); g.lineWidth = 1;
  if (compact) {
    // two short lines under the gauge (the plate sits left of the car in this layout)
    const l1 = "steering angle", l2 = `δ ${delta.toFixed(4)} rad`; g.font = "700 14px system-ui";
    const dw = Math.max(g.measureText(l1).width, g.measureText(l2).width) + 14, dx = w - 8 - dw, dy = gy + R0 * 0.35 + 4;
    g.fillStyle = "rgba(10,14,18,.82)"; rrect(g, dx, dy, dw, 40, 6); g.fill();
    txt(g, l1, dx + dw - 7, dy + 16, C.muted, "14px system-ui", "right");
    txt(g, l2, dx + dw - 7, dy + 34, C.text, "700 14px system-ui", "right");
  } else {
    g.fillStyle = "rgba(10,14,18,.82)"; rrect(g, w - 212, gy + 36, 202, 44, 8); g.fill();
    txt(g, `δ ${delta.toFixed(4)} rad`, w - 18, gy + 54, C.text, "700 17px system-ui", "right");
    txt(g, `steering angle (±${FS} rad)`, w - 18, gy + 74, C.muted, "14px system-ui", "right");
  }
  // bottom panel
  g.fillStyle = "rgba(9,13,17,.86)"; g.fillRect(0, h - bh, w, bh);
  const bend = s < road.bend_start_m ? `bend in ${(road.bend_start_m - s).toFixed(0)} m` : "in the bend";
  txt(g, compact ? `lateral offset · ${bend}` : "lateral offset", compact ? 12 : 16, h - bh + (compact ? 17 : 20), C.muted, compact ? "14px system-ui" : "15px system-ui");
  const offTxt = offsetText(eY, road);
  txt(g, offTxt, compact ? 12 : 16, h - (compact ? 9 : 12), departed ? "#ff7d7f" : C.text, `800 ${compact ? 26 : offRoad(eY, road) ? 28 : 34}px system-ui`);
  const tl = interp(p.t_us, p.tlc_ms, t);
  const bx = Math.max(w * (compact ? 0.5 : 0.48), compact ? 200 : 210), bw = w - bx - (compact ? 12 : 16);
  const tlTxt = tl === null ? "–" : tl < 0 ? "none predicted" : tl === 0 ? "crossed" : tl > 10000 ? "> 10 s" : `${(tl / 1000).toFixed(2)} s`;
  const tlCol = tl !== null && tl >= 0 && tl < 1000 ? "#ff7d7f" : C.text;
  if (compact) {
    // two rows: "time to lane crossing" over the value; the bar below
    txt(g, "time to lane crossing", bx, h - bh + 17, C.muted, "14px system-ui");
    txt(g, tlTxt, bx + bw, h - bh + 35, tlCol, "700 15px system-ui", "right");
  } else {
    g.font = "700 17px system-ui"; const vw = g.measureText(tlTxt).width;
    txt(g, "time to lane crossing", bx, h - bh + 20, C.muted, "15px system-ui");
    if (bx + 165 + vw > bx + bw) txt(g, tlTxt, bx + bw, h - bh + 38, tlCol, "700 17px system-ui", "right");
    else txt(g, tlTxt, bx + bw, h - bh + 20, tlCol, "700 17px system-ui", "right");
  }
  const frac = tl === null || tl < 0 ? 1 : Math.min(1, tl / 3000);
  const by = compact ? h - 18 : h - 32, bhh = compact ? 10 : 16;
  rrect(g, bx, by, bw, bhh, bhh / 2); g.fillStyle = "#1c242d"; g.fill();
  if (frac > 0) { rrect(g, bx, by, Math.max(10, bw * frac), bhh, bhh / 2); g.fillStyle = tl !== null && tl >= 0 && tl < 1000 ? C.critical : tl !== null && tl >= 0 && tl < 2000 ? C.warning : C.good; g.fill(); }
  if (!compact) txt(g, "3 s", bx + bw, h - 2, "#8a96a3", "14px system-ui", "right");
  if (!compact) txt(g, bend, 16, 96, C.muted, "600 16px system-ui");
}

// ------------------------------------------------------------------ pipeline
function buildPipeline() {
  const box = $("#pipeline"); box.innerHTML = ""; box.className = "pane n" + S.views.length;
  if (!S.views.length) return;
  box.append(el("h3", null, "Update pipeline"));
  for (const v of S.views) {
    const doc = v.doc, r = doc.run;
    const P = v.pip = { nodes: {} };
    const blk = el("div", "piprun " + polCls(doc)); P.blk = blk;
    const info = el("div", "pipinfo");
    const add = (k, val) => { const s = el("span", null, k ? k + " " : ""); s.append(el("b", null, val)); info.append(s); };
    const nm = el("span"); nm.style.display = "inline-flex"; nm.style.alignItems = "center"; nm.style.gap = "6px";
    nm.append(idBadge(doc), el("span", "idname", panelName(doc, v.slot))); info.append(nm);
    if (r.candidate) add("version", `${r.previous || "?"} → ${r.candidate}`);
    if (r.placement_cpu !== null && r.placement_cpu !== undefined) add("placement", `CPU ${r.placement_cpu}`);
    blk.append(info);
    const sup = (doc.journal_tail && doc.journal_tail.length) || doc.events.some((e) => e.type === "CHECK");
    if (!sup) {
      blk.append(el("div", "muted", r.candidate ? "No supervisor in this run: the candidate was started by the test harness; nothing decides about it." : "No supervisor and no candidate (baseline)."));
      box.append(blk); continue;
    }
    const chain = el("div", "chain");
    [...CHAIN, "COMMITTED"].forEach((s, i) => { if (i) chain.append(el("span", "arrow", "›")); P.nodes[s] = chain.appendChild(el("span", nodeBase(s), s)); });
    blk.append(chain);
    const rb = el("div", "chain");
    rb.append(el("span", "clab", "rollback"));
    const steps = [...(doc.events.some((e) => e.type === "CRASH" || e.type === "RECOVER") ? ["RECOVER"] : []), ...RBSTEPS, "ROLLED_BACK"];
    steps.forEach((s, i) => { if (i) rb.append(el("span", "arrow", "›")); P.nodes[s] = rb.appendChild(el("span", nodeBase(s), s)); });
    rb.append(el("span", "clab", "·"));
    P.nodes.REJECTED = rb.appendChild(el("span", nodeBase("REJECTED"), "REJECTED"));
    blk.append(rb);
    if (doc.events.some((e) => e.type === "CRASH" || e.type === "RESTART")) { P.gens = el("div", "gens"); blk.append(P.gens); }
    P.prog = el("div", "prog"); blk.append(P.prog);
    P.prev = el("div", "prevline"); blk.append(P.prev);
    const j = el("div", "journal"); j.append(el("div", "jt", "journal on /data (fsync), newest last"));
    P.jr = el("div", "jr"); j.append(P.jr); blk.append(j);
    box.append(blk);
  }
}
const RBSTEPS = ["CONTAIN", "STOP"];
const nodeBase = (k) => "node" + (TERMINALS.includes(k) ? " term" + (k === "ROLLED_BACK" ? " rb" : k === "REJECTED" ? " rj" : "") : RBSTEPS.includes(k) || k === "RECOVER" ? " rbstep" : "");
/** Pipeline state at t from the events: the chain states, the rollback steps (CONTAIN, STOP), RECOVER after a restart and the
 *  terminal. The terminal freezes the pipeline: records after it (e.g. a post-commit "previous kept" note) do not move it. */
function pipeState(doc, t) {
  let st = null, term = false; const reached = new Set();
  for (const e of doc.events) {
    const k = e.type;
    if (term || e.t_us > t) continue;
    if (!(CHAIN.includes(k) || RBSTEPS.includes(k) || k === "RECOVER" || TERMINALS.includes(k))) continue;
    reached.add(k);
    if (k === "RECOVER" && RBSTEPS.includes(st)) continue;
    st = k; if (TERMINALS.includes(k)) term = true;
  }
  return { st, reached };
}
function updatePipeline() {
  for (const v of S.views) {
    const doc = v.doc, P = v.pip, t = S.t; if (!P || !P.jr) continue;
    const st = rolloutState(doc, t);
    const ps = pipeState(doc, t);
    for (const [k, n] of Object.entries(P.nodes)) setCls(n, nodeBase(k) + (k === ps.st ? " current" : k === "CHECK" && ps.st === "REJECTED" ? " fail" : ps.reached.has(k) ? " done" : ""));
    if (P.gens) {
      const gens = generations(doc);
      const key = gens.map((gn) => `${gn.gen}${gn.from <= t}${gn.endT !== null && gn.endT <= t}`).join("|") + st;
      if (P.gens.dataset.k !== key) {
        P.gens.dataset.k = key; P.gens.innerHTML = "";
        gens.forEach((gn, i) => {
          const started = gn.from <= t, ended = gn.endT !== null && gn.endT <= t;
          let line = `supervisor gen ${gn.gen}: `;
          if (!started) line += "not started yet";
          else if (ended) line += gn.end + ` at ${fmtTime(gn.endT)}`;
          else line += i ? `restarted by HAM ${gens[i - 1].endT !== null ? fmtTime(gn.from - gens[i - 1].endT) + " after the kill" : ""}, core_recover` : "running";
          P.gens.append(el("div", !started ? "future" : ended ? "killed" : "live", line));
        });
      }
    }
    // derived progress of the policy windows
    const pv = doc.run.policy_values || {};
    const val = doc.events.find((e) => e.type === "VALIDATE"), wat = doc.events.find((e) => e.type === "WATCH");
    let prog = "";
    if (ps.st === "VALIDATE" && val && pv.hold_down_s) prog = ["hold-down", (t - val.t_us) / 1e6, pv.hold_down_s];
    else if (ps.st === "WATCH" && wat && pv.rollback_window_s) prog = ["rollback window", (t - wat.t_us) / 1e6, pv.rollback_window_s];
    const pk = prog ? prog[0] + prog[1].toFixed(1) : "";
    if (P.prog.dataset.k !== pk) {
      P.prog.dataset.k = pk; P.prog.innerHTML = "";
      if (prog) {
        P.prog.append(`${prog[0]} ${Math.min(prog[1], prog[2]).toFixed(1)} of ${prog[2]} s (derived from policy_values${doc.run.manifest_override ? ", demo values" : ""})`);
        const bar = el("div", "bar"), f = el("span"); f.style.width = Math.min(100, 100 * prog[1] / prog[2]) + "%"; bar.append(f); P.prog.append(bar);
      }
    }
    const term = doc.events.filter((e) => TERMINALS.includes(e.type) && e.t_us <= t).pop();
    const prevTxt = !doc.run.previous ? "" : term && term.type === "COMMITTED" ? `previous ${doc.run.previous}: kept as fallback until removal (removal ${((doc.run.simulated || []).includes("remove_previous") ? "simulated" : "recorded")})`
      : term && term.type === "ROLLED_BACK" ? `previous ${doc.run.previous}: running${doc.run.previous_container_unchanged ? (S.views.length > 1 ? ", same container" : ", same container (not re-created)") : ""}`
      : `previous ${doc.run.previous}: running`;
    setText(P.prev, prevTxt);
    const vis = (doc.journal_tail || []).filter((j) => v.jt[String(j.seq)] <= t);
    const jk = String(vis.length);
    if (P.jr.dataset.k !== jk) {
      P.jr.dataset.k = jk; P.jr.innerHTML = "";
      vis.forEach((j, i, a) => { const d = el("div", i === a.length - 1 ? "newest" : ""); d.append(el("span", "seq", "#" + j.seq), `${j.type} ${j.text}`); P.jr.append(d); });
      if (!vis.length) P.jr.append(el("div", "muted", "(no record yet)"));
      // the journal scrolls inside its box and sticks to the newest record
      P.jr.scrollTop = P.jr.scrollHeight;
    }
  }
}

/** Track label on a canvas: identity badge (filled square or ring) + the panel name in the policy colour. */
function idLabel(g, doc, slot, x, y) {
  const id = identity(doc);
  g.fillStyle = id.color; g.strokeStyle = id.color;
  if (id.badge === "square") g.fillRect(x, y - 13, 14, 14);
  else { g.lineWidth = 3; g.beginPath(); g.arc(x + 7, y - 6, 6, 0, 7); g.stroke(); g.lineWidth = 1; }
  txt(g, panelName(doc, slot).replace("  ", " "), x + 22, y, id.color, "800 18px system-ui");
}
// ------------------------------------------------------------------ scope strip (lka_steer response time)
let scopeMap = null;
function drawScope() {
  const cv = $("#scope"); const { g, w, h } = fit(cv);
  const n = S.views.length; if (!n) { scopeMap = null; return; }
  const pl = 224, pr = 150, T = Tmax(), axisH = 18, trackH = (h - axisH) / n;
  const X = (tt) => pl + (w - pl - pr) * tt / T;
  scopeMap = { pl, pr, w, T, trackH, X };
  S.views.forEach((v, vi) => {
    const doc = v.doc, s = doc.series.lka, y0 = vi * trackH, pt = y0 + 8, pb = y0 + trackH - 4;
    const yMax = 7000, Y = (val) => pb - (pb - pt) * Math.min(val, yMax) / yMax;
    if (vi) { g.strokeStyle = "#2a323d"; g.beginPath(); g.moveTo(0, y0); g.lineTo(w, y0); g.stroke(); }
    const sf = soFar(doc, S.t);
    idLabel(g, doc, v.slot, 14, y0 + 24);
    const tight = trackH < 74;
    if (!tight) txt(g, "lka_steer response", 14, y0 + 44, C.muted, "15px system-ui");
    txt(g, `misses so far ${sf.late}`, 14, y0 + (tight ? 46 : 64), sf.late ? "#ff7d7f" : C.muted, "700 16px system-ui");
    // the timeline's detail window, shaded
    const win = tlWindow(vi);
    g.fillStyle = "rgba(74,163,255,.07)"; g.fillRect(X(win[0]), pt, Math.max(2, X(win[1]) - X(win[0])), pb - pt);
    g.strokeStyle = "rgba(74,163,255,.35)"; g.strokeRect(X(win[0]) + .5, pt + .5, Math.max(2, X(win[1]) - X(win[0])), pb - pt);
    if (!s.t_us.length) {
      txt(g, doc.run.windows ? "simulator: no per-cycle response times (window counts)" : "no lka_steer series in this run", pl + 10, (pt + pb) / 2 + 6, C.muted, "16px system-ui");
    } else {
      // reference lines (deadline solid, warning dashed: unchanged); their labels stay inside the track, 16 px apart
      const yD = Math.max(y0 + 15, Math.min(Y(s.deadline_us) + 5, pb - 17)), yW = Math.min(pb, Math.max(yD + 17, Y(s.warn_us) + 5));
      for (const [val, col, wd, lab, ly] of [[s.warn_us, C.warning, 2, `warning ${s.warn_us} µs`, yW], [s.deadline_us, C.critical, 2.5, `deadline ${s.deadline_us} µs`, yD]]) {
        g.strokeStyle = col; g.lineWidth = wd; g.setLineDash(val === s.warn_us ? [8, 5] : []); g.beginPath(); g.moveTo(pl, Y(val)); g.lineTo(w - pr, Y(val)); g.stroke(); g.setLineDash([]); g.lineWidth = 1;
        txt(g, lab, w - pr + 8, ly, col, "700 15px system-ui");
      }
      const i1 = lastAtOrBefore(s.t_us, S.t);
      for (let i = 0; i <= i1; i++) {
        const e = s.e2e_us[i], x = X(s.t_us[i]);
        if (e === null) { g.fillStyle = C.critical; g.fillRect(x - 1, pt, 2, 8); continue; }
        g.fillStyle = e > s.deadline_us ? C.critical : e > s.warn_us ? C.warning : C.data;
        g.fillRect(x - 1.2, Y(e) - 1.2, 2.6, 2.6);
      }
    }
  });
  // time axis in its own row below the tracks; the scrub hint sits at the right end of that row, clear of the reference labels
  g.font = "14px system-ui"; const hintW = g.measureText("drag to scrub · full run").width;
  const stepT = T > 40e6 ? 10e6 : T > 4e6 ? 5e6 : 1e6;
  for (let tt = 0; tt <= T; tt += stepT) { if (X(tt) + 30 < w - 16 - hintW) txt(g, fmtTime(tt).replace(".00", ""), X(tt), h - 3, "#8a96a3", "14px system-ui", "center"); }
  const x = X(S.t); g.strokeStyle = "#fff"; g.lineWidth = 2; g.beginPath(); g.moveTo(x, 0); g.lineTo(x, h - axisH); g.stroke(); g.lineWidth = 1;
  txt(g, "drag to scrub · full run", w - 10, h - 3, "#8a96a3", "14px system-ui", "right");
}

// ------------------------------------------------------------------ timeline
function tlWindow(vi) {
  const v = S.views[vi]; if (!v) return [0, 1];
  if (S.tlMode === "full") return [0, Tmax()];
  if (S.tlMode === "same") return [Math.min(...S.views.map((x) => x.win[0])), Math.max(...S.views.map((x) => x.win[1]))];
  return v.win;
}
let hits = [];
/** Key events of "What happened when" (full contrast and weight); every other label is drawn dimmer. */
function isKeyEvent(doc, e) {
  const d = e.detail || {}, t = e.type;
  if (t === "DECISION") return ["rollback", "promote", "reject"].includes(d.name);
  if (t === "HEALTH") return d.what === "lane departure";
  if (t === "START") return !(d.phase || d.pid);
  if (t === "STOP") return classify(doc, e).prio === 0 || (d.deadline_ms !== undefined && d.running_after === undefined && d.running === undefined);
  if (t === "PROMOTE") return !d.note;
  return ["CONTAIN", "ROLLED_BACK", "COMMITTED", "REJECTED", "CRASH", "RESTART"].includes(t);
}
function niceStep(span) { const st = [1e2, 2e2, 5e2, 1e3, 2e3, 5e3, 1e4, 2e4, 5e4, 1e5, 2e5, 5e5, 1e6, 2e6, 5e6, 1e7]; return st.find((s) => span / s <= 8) || 1e7; }
function drawTimeline() {
  const cv = $("#timeline"); const { g, w, h } = fit(cv);
  hits = [];
  const n = S.views.length; if (!n) return;
  const pl = 224, pr = 14, trackH = h / n, rowH = 22, GAP = 16;
  const scales = [];
  S.views.forEach((v, vi) => {
    const doc = v.doc, [v0, v1] = tlWindow(vi), y0 = vi * trackH, ym = y0 + 32;
    const X = (tt) => pl + (w - pl - pr) * (tt - v0) / (v1 - v0);
    scales.push(v1 - v0);
    if (vi) { g.strokeStyle = "#2a323d"; g.beginPath(); g.moveTo(0, y0); g.lineTo(w, y0); g.stroke(); }
    idLabel(g, doc, v.slot, 14, y0 + 26);
    txt(g, `scale ${fmtTime(v0)} – ${fmtTime(v1)}`, 14, y0 + 48, C.muted, "600 15px system-ui");
    const step = niceStep(v1 - v0);
    const outside = S.t < v0 || S.t > v1, mk = S.t > v1 ? [w - pr - 150, w] : [0, pl + 150];
    for (let tt = Math.ceil(v0 / step) * step; tt <= v1; tt += step) {
      const x = X(tt); g.strokeStyle = C.grid; g.beginPath(); g.moveTo(x, y0 + 18); g.lineTo(x, y0 + trackH); g.stroke();
      if (!(outside && x + 30 > mk[0] && x - 30 < mk[1])) txt(g, fmtTime(tt), x, y0 + 15, "#8a96a3", "14px system-ui", "center");
    }
    g.strokeStyle = "#4a5562"; g.lineWidth = 2; g.beginPath(); g.moveTo(pl, ym); g.lineTo(w - pr, ym); g.stroke(); g.lineWidth = 1;
    // clusters of events closer than 5 px
    const evs = doc.events.map((e, i) => ({ e, i, c: classify(doc, e) })).filter(({ e }) => e.type !== "JOURNAL" && e.t_us >= v0 && e.t_us <= v1);
    const clusters = [];
    for (const it of evs) {
      const x = X(it.e.t_us), last = clusters[clusters.length - 1];
      if (last && x - last.x0 < 5) { last.items.push(it); last.x1 = x; } else clusters.push({ x0: x, x1: x, items: [it] });
    }
    for (const cl of clusters) {
      cl.prio = Math.min(...cl.items.map((x) => x.c.prio));
      const named = cl.items.filter((x) => x.c.prio <= 3).sort((a, b) => a.c.prio - b.c.prio || a.e.t_us - b.e.t_us);
      const seen = new Set(); const labels = [];
      for (const x of named) if (!seen.has(x.c.label)) { seen.add(x.c.label); labels.push(x.c.label); }
      cl.label = labels.slice(0, 3).join(" · ") + (labels.length > 3 ? ` +${labels.length - 3}` : "");
      cl.col = colOf((named[0] || cl.items[0]).c.col);
      cl.x = (cl.x0 + cl.x1) / 2; cl.t = cl.items[0].e.t_us;
      cl.key = cl.items.some((x) => isKeyEvent(doc, x.e));
      g.font = (cl.key ? "800" : "600") + " 16px system-ui"; cl.lw = cl.label ? g.measureText(cl.label).width + 10 : 0;
    }
    // label rows below the axis line: the last row ends 6 px above the track's bottom edge (no overlap with the next track)
    const maxRows = Math.max(1, Math.floor((trackH - 32 - 20 - 16) / rowH) + 1);
    const occ = []; let hidden = 0;
    clusters.filter((c) => c.label).sort((a, b) => (b.key - a.key) || a.prio - b.prio || a.x - b.x).forEach((cl) => {
      const right = cl.x + cl.lw <= w - pr;
      if (!right && cl.x - cl.lw < pl - 6) { cl.r = -1; hidden++; return; } // fits neither side: dot only (never over the track label)
      const x0 = right ? cl.x : cl.x - cl.lw, x1 = x0 + cl.lw;
      for (let r = 0; r < maxRows; r++) {
        const row = occ[r] || (occ[r] = []);
        if (row.every(([a0, a1]) => x1 < a0 - GAP || x0 > a1 + GAP)) { row.push([x0, x1]); cl.r = r; cl.right = right; return; }
      }
      cl.r = -1; hidden++;
    });
    const labs = [];
    for (const cl of clusters) {
      const past = cl.t <= S.t;
      const selected = S.sel && S.sel.vi === vi && cl.items.some((x) => S.sel.idxs.includes(x.i));
      g.globalAlpha = past ? 1 : 0.4;
      if (!cl.label || cl.r < 0) {
        g.fillStyle = cl.label ? cl.col : "#6f7b88"; g.beginPath(); g.arc(cl.x, ym, cl.label ? 5 : 3, 0, 7); g.fill();
        hits.push({ x0: cl.x - 6, x1: cl.x + 6, y0: ym - 9, y1: ym + 9, vi, idxs: cl.items.map((x) => x.i) });
      } else {
        const ly = ym + 20 + cl.r * rowH;
        g.strokeStyle = cl.key ? cl.col : "#4a5562"; g.lineWidth = cl.key ? 1.5 : 1; g.beginPath(); g.moveTo(cl.x, ym); g.lineTo(cl.x, ly - 10); g.stroke(); g.lineWidth = 1;
        g.fillStyle = cl.col; g.beginPath(); g.arc(cl.x, ym, cl.key ? 6.5 : 4.5, 0, 7); g.fill();
        labs.push({ cl, ly, past });
        hits.push({ x0: cl.right ? cl.x - 6 : cl.x - cl.lw, x1: cl.right ? cl.x + cl.lw : cl.x + 6, y0: ym - 9, y1: ly + 10, vi, idxs: cl.items.map((x) => x.i) });
      }
      if (selected) { g.strokeStyle = "#fff"; g.lineWidth = 2; g.beginPath(); g.arc(cl.x, ym, 10, 0, 7); g.stroke(); g.lineWidth = 1; }
      g.globalAlpha = 1;
    }
    if (S.t >= v0 && S.t <= v1) { g.strokeStyle = "#fff"; g.lineWidth = 2; g.beginPath(); g.moveTo(X(S.t), y0 + 18); g.lineTo(X(S.t), y0 + trackH); g.stroke(); g.lineWidth = 1; }
    // labels last, on a backing box, so no leader line or dot runs through a label
    for (const { cl, ly, past } of labs) {
      const x0 = cl.right ? cl.x + 1 : cl.x - cl.lw + 1;
      g.fillStyle = "#171d25"; g.fillRect(x0, ly - 10, cl.lw - 2, 20);
      // key events: full contrast and weight; other labels dimmer
      g.globalAlpha = past ? 1 : cl.key ? 0.6 : 0.45;
      txt(g, cl.label, cl.right ? cl.x + 5 : cl.x - 5, ly + 1, cl.key ? (past ? "#ffffff" : C.text) : "#8f9aa6", (cl.key ? "800" : "600") + " 16px system-ui", cl.right ? "left" : "right", "middle");
      g.globalAlpha = 1;
    }
    if (hidden && trackH >= 80) txt(g, `${hidden} minor label(s) hidden`, 14, y0 + 68, "#7d8792", "14px system-ui");
    // playhead (or an edge marker when outside this track's window)
    if (S.t >= v0 && S.t <= v1) { /* playhead drawn before the labels */ }
    else {
      const s = S.t > v1 ? `t = ${fmtTime(S.t)} ▶` : `◀ t = ${fmtTime(S.t)}`; g.font = "700 14px system-ui"; const tw = g.measureText(s).width + 10;
      const ex = S.t > v1 ? w - pr - tw : pl; g.fillStyle = "#171d25"; g.fillRect(ex, y0 + 2, tw, ym - y0 - 4);
      txt(g, s, S.t > v1 ? w - pr - 5 : pl + 5, ym - 9, "#cfd8e2", "700 14px system-ui", S.t > v1 ? "right" : "left");
    }
    v.tlX = { X, v0, v1, pl, pr, w, y0, trackH };
  });
  const differ = scales.length > 1 && Math.max(...scales) / Math.min(...scales) > 1.5;
  setText($("#tlScale"), differ ? "Each row is zoomed to its own events." : S.tlMode === "full" ? "full run, shared scale" : "");
}

// ------------------------------------------------------------------ detail aside
function showDetail() {
  const d = $("#detail"); d.innerHTML = "";
  if (S.sel && S.views[S.sel.vi]) {
    const v = S.views[S.sel.vi];
    if (S.sel.point) {
      const p = S.sel.point, s = v.doc.series.lka;
      d.append(el("h4", null, `lka_steer cycle at ${fmtTime(p.t)}`));
      d.append(el("div", null, p.e === null ? "no command by the deadline (censored, counted late)" : `response ${p.e} µs · warning ${s.warn_us} µs · deadline ${s.deadline_us} µs`));
      d.append(el("div", "muted", `${v.doc.run.run_id} · ${v.doc.run.evidence}`));
      return;
    }
    const evs = S.sel.idxs.map((i) => v.doc.events[i]);
    d.append(el("h4", null, evs.map((e) => e.type).join(" · ") + ` at ${fmtTime(evs[0].t_us)}`));
    d.append(el("div", "muted", `${v.doc.run.run_id} · ${v.doc.run.evidence}${evs[0].seq !== null && evs[0].seq !== undefined ? " · journal seq " + evs[0].seq : ""}`));
    d.append(el("pre", null, evs.map((e) => `${e.type} t_us=${e.t_us} ${JSON.stringify(e.detail)}`).join("\n")));
    return;
  }
  if (S.coreSel && S.views[S.coreSel.vi]) {
    const v = S.views[S.coreSel.vi], cpu = S.coreSel.cpu, res = residents(v.doc)[cpu];
    d.append(el("h4", null, `CPU ${cpu} · ${S.views.length > 1 ? "A and B (same placement)" : polName(v.doc)}`));
    d.append(el("div", null, res.map((x) => `${x.n}${x.p ? " (" + x.p + ")" : ""}`).join(", ") + (v.doc.run.candidate && v.doc.run.placement_cpu === cpu ? ` + candidate ${v.doc.run.candidate}` : "")));
    const lines = [];
    if (res.some((x) => x.series === "lka")) { const sf = soFar(v.doc, S.t); lines.push(`lka_steer so far: ${sf.late} misses, ${sf.warn} warnings in ${sf.points} recorded points`); }
    if (v.doc.run.placement_cpu === cpu) lines.push(`placement from run.placement_cpu (${v.doc.run.evidence}); residents: ${v.doc.run.residents ? "run.residents" : "D-live layout"}`);
    for (const l of lines) d.append(el("div", "muted", l));
    return;
  }
  d.append(el("div", "muted", "Click an event, a scope point or a core to see its record. Keys: space play, ← → events, + − speed, ? help."));
}

// ------------------------------------------------------------------ render loop
function render() {
  S.t = Math.max(0, Math.min(S.t, Tmax()));
  updateVerdicts();
  for (const v of S.views) drawVehicle(v, S.t);
  updateEcu(); updatePipeline(); drawScope(); drawTimeline();
  setText($("#clock"), "t = " + fmtTime(S.t));
  setText($("#play"), S.playing ? "Pause" : atEnd() ? "Replay" : "Play");
  const sl = slowNow(), pc = $("#pace");
  if (sl) { pc.hidden = false; setText(pc, `Slow motion ${sl.pace.toFixed(2)}×: ${sl.what}`); }
  else pc.hidden = true;
  const sc = $("#scrub"), T = Tmax(); if (document.activeElement !== sc || !scrubbing) sc.value = String(Math.round(1000 * S.t / T));
  setText($("#storyLine"), S.views.length ? storyLine(S.views.map((v) => v.doc), S.t, slots()) : "");
  updateCaption();
}
let scrubbing = false;
const endT = () => (S.story ? S.story.endT : Tmax());
const atEnd = () => S.views.length > 0 && S.t >= endT() - 1;
/** Slow motion (display clock only): active inside a run's drift / exit window unless the user picked a speed or scrubbed. */
const slowNow = () => (!S.userPace && S.views.length ? slowAt(S.slow, S.t) : null);
/** The user takes the pace: slow motion off (picked a speed, scrubbed, stepped, clicked a time). */
function userPace() { S.userPace = true; }
function frame(now) {
  if (S.playing && S.story && S.story.holdUntil) {
    if (now < S.story.holdUntil) { S.last = now; requestAnimationFrame(frame); return; }
    S.story.holdUntil = 0;
  }
  if (S.playing) {
    const dt = S.last ? Math.min(100, now - S.last) : 0;
    S.last = now;
    // pace: the story ramp, the auto pace (slow at events, faster between them) or the picked speed; slow motion caps it
    let sp = S.story ? storySpeed(S.story.keys, S.t) * S.story.mult : S.auto ? storySpeed(S.keysAll, S.t) : S.speed;
    const sl = slowNow(); if (sl) sp = Math.min(sp, sl.pace);
    S.t += dt * 1000 * sp;
    const hd = S.story && S.story.holds[S.story.hi];
    if (hd && S.t >= hd.t) { S.t = hd.t; S.story.hi++; S.story.holdUntil = now + hd.ms / S.story.mult; render(); requestAnimationFrame(frame); return; }
    const end = S.story ? S.story.endT : Tmax();
    if (S.t >= end) { S.t = end; if (S.story) storyNext(); else S.playing = false; }
    render();
    if (!S.story) writeHash();
  }
  if (S.playing) requestAnimationFrame(frame); else S.last = 0;
}
function play(on) {
  S.playing = on; S.last = 0;
  if (on) { if (!S.story && S.t >= Tmax()) S.t = 0; requestAnimationFrame(frame); }
  render();
}
function seek(t) { S.t = t; userPace(); render(); writeHash(); }
function keyTimes() {
  const ts = new Set();
  S.views.forEach((v) => { const [v0, v1] = tlWindow(S.views.indexOf(v)); v.doc.events.forEach((e) => { if (classify(v.doc, e).prio <= 3 && e.t_us >= v0 && e.t_us <= v1) ts.add(e.t_us); }); });
  return [...ts].sort((a, b) => a - b);
}
function stepEvent(dir) {
  const ks = keyTimes();
  const nx = dir > 0 ? ks.find((k) => k > S.t + 1) : ks.slice().reverse().find((k) => k < S.t - 1);
  if (nx !== undefined) { S.playing = false; seek(nx); }
}

// ------------------------------------------------------------------ story mode
function storyProgram(name) {
  const sc = "R" + String(name).replace(/^r/i, "");
  const ids = runsOf(sc);
  if (!ids.length) return { sc, segs: [] };
  if (sc === "R2") {
    const sorted = ids.slice().sort((x, y) => S.runs[x].doc.run.placement_cpu - S.runs[y].doc.run.placement_cpu);
    if (sorted.length > 1 && canPair(S.runs[sorted[0]].doc, S.runs[sorted[1]].doc).ok) return { sc, segs: [{ a: sorted[0], b: sorted[1] }] };
    const segs = []; const seenCpu = new Set();
    for (const i of sorted) { const c = S.runs[i].doc.run.placement_cpu; if (!seenCpu.has(c)) { seenCpu.add(c); segs.push({ a: i, b: -1 }); } }
    return { sc, segs, note: sorted.length > 1 ? `not paired: ${canPair(S.runs[sorted[0]].doc, S.runs[sorted[1]].doc).reason.split(":")[0]}; shown one after the other` : "" };
  }
  const i = defaultRun(sc);
  S.tab = sc; S.a = i; S.b = -1; pickRun(i);
  return { sc, segs: [{ a: S.a, b: S.b }] };
}
function startStory(name) {
  stopStory(true);
  const prog = storyProgram(name);
  document.body.classList.add("present"); S.present = true;
  if (!prog.segs.length) {
    S.tab = prog.sc; S.a = -1; S.b = -1; S.notice = `No ${prog.sc} run in replay/runs yet: the ${prog.sc} story appears when its replay file is added`;
    layout(); return;
  }
  S.story = { name, prog, seg: -1, mult: 1, keys: [], endT: 0, holds: [], hi: 0, holdUntil: 0 };
  storyNext();
}
function storyNext() {
  const st = S.story; if (!st) return;
  st.seg++;
  if (st.seg >= st.prog.segs.length) { S.playing = false; showSummary(); return; }
  const sg = st.prog.segs[st.seg];
  S.tab = st.prog.sc; S.a = sg.a; S.b = sg.b; S.t = 0; S.sel = null; S.notice = null; S.userPace = false; layout(); writeUrl(true);
  if (st.prog.note) setText($("#hlText"), `${$("#hlText").textContent} · ${st.prog.note} (${st.seg + 1} of ${st.prog.segs.length})`);
  st.keys = S.views.flatMap((v) => v.keys);
  st.holds = S.views.length === 1 ? storyHolds(S.views[0].doc) : []; st.hi = 0; st.holdUntil = 0;
  const lastKey = Math.max(0, ...st.keys);
  st.endT = Math.min(Tmax(), lastKey + 1.5e6);
  st.segStart = performance.now();
  $("#summary").hidden = true;
  S.playing = true; S.last = 0; requestAnimationFrame(frame);
}
function stopStory(quiet) {
  if (!S.story) return;
  S.story = null; S.playing = false; $("#caption").hidden = true; $("#summary").hidden = true;
  if (!quiet) render();
}
/** Story beats that pause playback with a caption, all derived from the run's events. A rejected update (R3) gets
 *  CHECK result, reject reason, "nothing imported or staged" (only if no IMPORT/STAGE/START event exists) and the outcome. */
function storyHolds(doc) {
  const ev = doc.events, rejT = ev.find((e) => e.type === "REJECTED");
  if (!rejT) return [];
  const D = (e) => e.detail || {}, holds = [];
  const chk = ev.filter((e) => e.type === "CHECK" && e.t_us <= rejT.t_us && D(e).digest_ok !== undefined).pop();
  const ok = (x) => (x === undefined ? "not recorded" : String(x) === "1" ? "ok" : "FAILED");
  if (chk) holds.push({ t: chk.t_us, ms: 2400, text: `CHECK of package ${doc.run.candidate}: target ${ok(D(chk).target_ok)} · version ${ok(D(chk).version_ok)} · digest ${ok(D(chk).digest_ok)}` });
  const rej = ev.find((e) => e.type === "DECISION" && D(e).name === "reject");
  const t1 = Math.max(rejT.t_us, rej ? rej.t_us : 0);
  holds.push({ t: t1, ms: 2400, text: `DECISION reject · reason ${rej ? D(rej).reason : "not recorded"} · outcome REJECTED` });
  if (!ev.some((e) => ["IMPORT", "STAGE", "START"].includes(e.type))) holds.push({ t: t1 + 1, ms: 2600, text: `Nothing imported or staged: no IMPORT, STAGE or START event in this run · ${doc.run.previous || "previous"} keeps running` });
  holds.push({ t: t1 + 2, ms: 1800, text: `REJECTED · candidate ${doc.run.candidate} never started` });
  return holds.sort((a, b) => a.t - b.t);
}
/** Story length in seconds of wall time for the current program (integrates the speed ramp). */
function storyLength(name) {
  const prog = storyProgramNoLayout(name);
  let total = 0;
  for (const sg of prog.segs) {
    const docs = [sg.a, sg.b].filter((i) => i >= 0).map((i) => S.runs[i]);
    const keys = docs.flatMap((r) => r.doc.events.filter((e) => classify(r.doc, e).key).map((e) => e.t_us));
    const end = Math.min(Math.max(...docs.map((r) => r.dur)), Math.max(0, ...keys) + 1.5e6);
    for (let t = 0; t < end;) { const sp = storySpeed(keys, t); const dt = 1000 / 60 * 1000 * sp; t += dt; total += 1 / 60; }
    if (sg.b < 0) total += storyHolds(S.runs[sg.a].doc).reduce((x, h) => x + h.ms / 1000, 0);
  }
  return total;
}
function storyProgramNoLayout(name) {
  const sv = { a: S.a, b: S.b };
  const sc = "R" + String(name).replace(/^r/i, "");
  const ids = runsOf(sc);
  if (!ids.length) return { segs: [] };
  if (sc === "R2") {
    const sorted = ids.slice().sort((x, y) => S.runs[x].doc.run.placement_cpu - S.runs[y].doc.run.placement_cpu);
    if (sorted.length > 1 && canPair(S.runs[sorted[0]].doc, S.runs[sorted[1]].doc).ok) return { segs: [{ a: sorted[0], b: sorted[1] }] };
    const seen = new Set(); return { segs: sorted.filter((i) => { const c = S.runs[i].doc.run.placement_cpu; if (seen.has(c)) return false; seen.add(c); return true; }).map((i) => ({ a: i, b: -1 })) };
  }
  const i = defaultRun(sc), d = S.runs[i].doc;
  const partner = S.runs.map((r, j) => j).find((j) => j !== i && S.runs[j].source === "runs" && S.runs[j].doc.run.scenario === sc && S.runs[j].doc.run.policy !== d.run.policy && !isExtra(S.runs[j].doc) && canPair(d, S.runs[j].doc).ok && tag(S.runs[j].doc) === tag(d));
  Object.assign(S, sv);
  return { segs: [{ a: i, b: partner === undefined ? -1 : partner }] };
}
function updateCaption() {
  const cap = $("#caption");
  if (!S.story || S.views.length !== 1) { cap.hidden = true; return; } // A/B: the story line carries the phase
  cap.hidden = false;
  let best = null;
  for (const v of S.views) for (const e of v.doc.events) if (e.t_us <= S.t && classify(v.doc, e).key && (!best || e.t_us >= best.e.t_us)) best = { v, e };
  let line, sub;
  const lh = S.story.hi > 0 ? S.story.holds[S.story.hi - 1] : null;
  if (lh && S.t - lh.t < 300000 && S.t >= lh.t) { line = lh.text; sub = `t = ${fmtTime(lh.t)} · ${S.views[0].doc.run.evidence}`; }
  else if (best) { line = caption(best.v.doc, best.e); sub = `t = ${fmtTime(best.e.t_us)} · ${best.v.doc.run.evidence}`; }
  else { const d = S.views[0].doc, s = d.series.lka; line = `${d.run.previous || "Previous version"} running · update ${d.run.candidate} arriving`; sub = `watching lka_steer: warning ${s.warn_us} µs, deadline ${s.deadline_us} µs`; }
  const sp = storySpeed(S.story.keys, S.t);
  const k = line + sub + sp;
  if (cap.dataset.k !== k) { cap.dataset.k = k; cap.innerHTML = ""; cap.append("Story: ", el("b", null, line), ` · ${sub} · playback ${sp < 1 ? "slowed to " + sp + "×" : sp + "×"}`); }
}
function showSummary() {
  const box = $("#summary"); box.innerHTML = ""; box.hidden = false;
  const st = S.story;
  const segs = st ? st.prog.segs : [{ a: S.a, b: S.b }];
  const ids = segs.flatMap((sg) => [sg.a, sg.b]).filter((i) => i >= 0);
  const card = el("div", "card");
  card.append(el("h2", null, st ? `${st.prog.sc} · summary` : "Summary"));
  card.append(el("div", "muted", headline(ids.length === 2 && segs.length === 1 ? ids.map((i) => S.runs[i].doc) : [S.runs[ids[0]].doc])));
  const runs = el("div", "runs n" + Math.min(2, ids.length));
  ids.forEach((i, n) => {
    const d = S.runs[i].doc, vd = verdict(d, Infinity);
    const col = el("div", polCls(d));
    const hd = el("div"); hd.style.cssText = "display:flex;align-items:center;gap:8px;font-size:20px";
    hd.append(idBadge(d), el("span", "idname", panelName(d, ids.length === 2 && segs.length === 1 ? ["A", "B"][n] : "")), el("span", "muted", `· ${d.run.candidate || "no candidate"} · CPU ${d.run.placement_cpu}`));
    col.append(hd, el("div", "muted", identity(d).role));
    col.append(el("div", "rv " + vd.tone, vd.word));
    col.append(el("div", null, vd.sub));
    const tb = el("table");
    for (const l of countLines(d)) { const tr = el("tr"); tr.append(el("td", null, l.label), el("td", "v " + (l.bad ? "bad" : "ok"), l.v)); tb.append(tr); }
    if (d.run.ham && d.run.ham.supervisor_process_starts) { const tr = el("tr"); tr.append(el("td", null, `supervisor process starts (HAM ${d.run.ham.condition})`), el("td", "v ok", String(d.run.ham.supervisor_process_starts))); tb.append(tr); }
    if (d.run.previous) { const tr = el("tr"); tr.append(el("td", null, `previous ${d.run.previous} container unchanged`), el("td", "v ok", d.run.previous_container_unchanged ? "yes" : "not recorded")); tb.append(tr); }
    col.append(tb);
    const ft = el("div", "foot");
    ft.append(el("span", "badge " + (d.run.evidence === "SIM" ? "sim" : "eq"), d.run.evidence));
    if ((d.run.simulated || []).length) ft.append(el("span", "badge simitem", "simulated: " + d.run.simulated.join(", ")));
    if (d.run.manifest_override) ft.append(el("span", "badge demo", `demo values: hold-down ${d.run.manifest_override.hold_down_s} s, rollback window ${d.run.manifest_override.rollback_window_s} s`));
    ft.append(el("span", null, d.run.run_id));
    col.append(ft);
    runs.append(col);
  });
  card.append(runs);
  card.append(el("div", "foot", "Counts are lka_steer cycles from the run's actuator_gw record, as stored in the replay file (counts.*). Recorded on QNX 8.0.5 in QEMU x86_64 (emulated) on a PC host."));
  const btns = el("div", "btns");
  const again = el("button", null, "Replay story"); again.onclick = () => startStory(st ? st.name : "r1");
  const close = el("button", null, "Explore"); close.onclick = () => { stopStory(); };
  btns.append(again, close); card.append(btns);
  box.append(card);
}

// ------------------------------------------------------------------ tour engine (first-visit tour and "How to read this")
/** One step at a time: a ring on the real control, an animated cursor, Next and Skip tour. Esc skips the whole tour; Enter or
 *  the right arrow is Next. Positions are design px from stageRect, so they hold under any stage scale. */
const TOUR_KEY = "ballast.cockpit.tour.v1";
const MEM = {};
const store = {
  get(k) { try { const v = localStorage.getItem(k); return v === null ? (MEM[k] ?? null) : v; } catch (e) { return MEM[k] ?? null; } },
  set(k, v) { MEM[k] = v; try { localStorage.setItem(k, v); } catch (e) { /* in-memory fallback */ } },
};
const AB_STEP = "A and B run the same update on the same core. Only the update policy differs. Watch the two cars.";
const twoPolicy = () => S.views.length === 2 && S.views[0].doc.run.policy !== S.views[1].doc.run.policy;
function firstTourSteps() {
  const st = [{ sel: "#tabs", point: "#tabs button.on", below: "#runline", text: "Pick a run; each has a one-line description." }];
  if (twoPolicy()) st.push({ sel: "#vehicles", text: AB_STEP });
  st.push({ sel: "#play", point: "#play", text: "Press Play to replay the recorded run. Space also plays and pauses." },
    { sel: "#detBtn", point: "#detBtn", text: "Details holds more controls and the exact QNX settings of this run." },
    { sel: "#sumBtn", point: "#sumBtn", text: "Summary shows the outcome and the counts of each run." },
    { sel: "#helpBtn", point: "#helpBtn", text: "How to read this explains every panel." });
  return st;
}
function helpTourSteps() {
  return [
    { sel: "#vehicles", text: twoPolicy() ? "The cars: A and B side by side, replayed from each run's vehicle model. Watch the lane position."
      : "The car: lane position, steering and the driver display, replayed from the run's vehicle model." },
    { sel: "#ecu", text: "The cores: the QNX guest cores, the steering loop and the core where the update runs." },
    { sel: "#pipeline", text: "The update pipeline: each step the supervisor took, the rollback steps and the journal on /data." },
    { sel: "#scopebox", text: "Steering response time of every cycle against the warning and deadline lines. Drag here to scrub." },
    { sel: "#tlbox", text: "What happened when: decisions, containment, stop and the outcome. Click an event for its record." },
    { sel: "#storyLine", text: "The story line says what is happening at this moment of the replay." },
  ];
}
function tourShow(steps, kind) {
  if (!steps.length) return;
  showDetails(false); $("#summary").hidden = true;
  S.playing = false; S.tour = { steps, i: 0, kind }; render(); tourStep(true);
}
function tourEnd() { S.tour = null; const b = $("#tour"); b.hidden = true; b.innerHTML = ""; }
function tourNext() { const T = S.tour; if (!T) return; if (T.i + 1 >= T.steps.length) tourEnd(); else { T.i++; tourStep(false); } }
function tourStep(first) {
  const box = $("#tour"), T = S.tour; if (!T) { box.hidden = true; return; }
  box.hidden = false;
  if (!box.querySelector(".tcard")) {
    box.innerHTML = "";
    const ring = el("div", "tring"), card = el("div", "tcard"), cur = el("div", "tcursor");
    cur.innerHTML = '<svg viewBox="0 0 34 40" width="34" height="40" aria-hidden="true"><path d="M2 2 L2 32 L10 25 L16 38 L22 35 L16 23 L27 23 Z" fill="#fff" stroke="#071422" stroke-width="2" stroke-linejoin="round"/></svg>';
    const stepL = el("div", "tstep"), text = el("div", "ttext"), btns = el("div", "tbtns");
    const keys = el("span", "tkeys", "Enter = next · Esc = skip");
    const skip = el("button", "tskip", "Skip tour"), next = el("button", "tnext", "Next");
    skip.onclick = (e) => { e.stopPropagation(); tourEnd(); }; next.onclick = (e) => { e.stopPropagation(); tourNext(); };
    btns.append(keys, skip, next); card.append(stepL, text, btns); box.append(ring, card, cur);
    cur.style.left = STAGE_W / 2 + "px"; cur.style.top = STAGE_H / 2 + "px";
  }
  const st = T.steps[T.i], tgt = $(st.sel);
  if (!tgt) { tourNext(); return; }
  const r = stageRect(tgt), ring = box.querySelector(".tring"), card = box.querySelector(".tcard"), cur = box.querySelector(".tcursor");
  Object.assign(ring.style, { left: r.left - 6 + "px", top: r.top - 6 + "px", width: r.width + 12 + "px", height: r.height + 12 + "px" });
  setText(card.querySelector(".tstep"), `${T.kind === "help" ? "How to read this" : "Quick tour"} · step ${T.i + 1} of ${T.steps.length}`);
  setText(card.querySelector(".ttext"), st.text);
  setText(card.querySelector(".tnext"), T.i + 1 >= T.steps.length ? "Done" : "Next");
  // the card goes below the target, else above, else inside its top edge; always inside the stage
  const cw = card.offsetWidth || 440, ch = card.offsetHeight || 150, M = 16;
  let top = (st.below && $(st.below) ? stageRect($(st.below)).bottom : r.bottom) + 18;
  if (top + ch > STAGE_H - M) top = r.top - 18 - ch;
  if (top < M) top = Math.min(STAGE_H - ch - M, r.top + 60);
  const left = Math.max(M, Math.min(STAGE_W - cw - M, r.left + r.width / 2 - cw / 2));
  Object.assign(card.style, { left: left + "px", top: top + "px" });
  // the cursor tip points at the control (or the middle of a large target)
  const pt = st.point && $(st.point) ? stageRect($(st.point)) : r;
  const px = pt.left + Math.min(pt.width * 0.5, pt.width - 6), py = pt.top + pt.height * (st.point ? 0.6 : 0.45);
  const go = () => { cur.style.left = px + "px"; cur.style.top = py + "px"; cur.classList.remove("tap"); void cur.offsetWidth; if (st.point) cur.classList.add("tap"); };
  if (first) requestAnimationFrame(() => requestAnimationFrame(go)); else go();
  box.querySelector(".tnext").focus({ preventScroll: true });
}
/** "How to read this": the same engine, its own steps. */
function showHelp(on) { if (on) tourShow(helpTourSteps(), "help"); else if (S.tour) tourEnd(); }

// ------------------------------------------------------------------ URL state
/** URL state: ?story= follows the selected tab and #a=..&b=..&t=..&speed=.. the runs on screen. A selection change writes the
 *  URL at once (no timer); time updates during playback and scrubbing are throttled to one write per second, so the address
 *  bar never trails the selected tab (the earlier 250 ms debounce was reset by every playback frame and never fired while
 *  playing) and browsers that limit history.replaceState calls are not flooded. */
let urlLast = 0, urlTimer = 0;
function urlNow() {
  const A = S.runs[S.a], B = S.runs[S.b];
  const p = new URLSearchParams();
  if (A) p.set("a", A.doc.run.run_id);
  if (B) p.set("b", B.doc.run.run_id);
  p.set("t", (S.t / 1e6).toFixed(3)); p.set("speed", S.auto ? "auto" : String(S.speed));
  return searchFor(S.tab) + "#" + p.toString();
}
function writeUrl(now) {
  clearTimeout(urlTimer);
  const doIt = () => { urlLast = performance.now(); try { history.replaceState(null, "", urlNow()); } catch (e) { /* history rate limit: next write retries */ } };
  if (now || performance.now() - urlLast > 1000) doIt();
  else urlTimer = setTimeout(doIt, 1000);
}
const writeHash = () => writeUrl(false);
/** Query string for a tab: ?story= follows the tab (r1..r6, sim); one-shot screenshot params (t, beat, summary) are dropped. */
function searchFor(tab) {
  const q = new URLSearchParams(location.search);
  if (tab) q.set("story", tabParam(tab));
  for (const k of ["t", "beat", "summary", "scenario"]) q.delete(k);
  const s = q.toString();
  return s ? "?" + s : location.pathname;
}
function readHash() {
  const p = new URLSearchParams(location.hash.slice(1));
  const find = (id) => S.runs.findIndex((r) => r.doc.run.run_id === id);
  if (p.get("a") && find(p.get("a")) >= 0) { S.a = find(p.get("a")); S.b = -1; S.tab = S.runs[S.a].source === "runs" ? S.runs[S.a].doc.run.scenario : SIM_TAB; }
  if (p.get("b") && find(p.get("b")) >= 0) S.b = find(p.get("b"));
  if (p.get("t")) S.t = parseFloat(p.get("t")) * 1e6 || 0;
  if (p.get("speed")) { const v = p.get("speed"); S.auto = v === "auto" || !(parseFloat(v) > 0); S.speed = S.auto ? 1 : parseFloat(v); $("#speed").value = S.auto ? "auto" : String(S.speed); }
  return p;
}

// ------------------------------------------------------------------ main
// ------------------------------------------------------------------ Details panel (secondary controls + QNX details)
function showDetails(on) {
  const d = $("#details"); d.hidden = !on;
  $("#detBtn").classList.toggle("on", on); $("#detBtn").setAttribute("aria-expanded", String(on));
  if (on) fillQnxInfo();
}
function fillQnxInfo() {
  const box = $("#qnxinfo"); box.innerHTML = "";
  for (const v of S.views) {
    const d = v.doc, r = d.run, st = steerDetails(d), pv = provenance(d);
    const hd = el("div", polCls(d)); hd.style.display = "flex"; hd.style.gap = "8px"; hd.style.alignItems = "center";
    hd.append(idBadge(d), el("span", "idname", panelName(d, v.slot)));
    box.append(hd);
    const tb = el("table");
    const row = (k, val) => { const tr = el("tr"); const td = el("td"); td.append(el("code", null, val)); tr.append(el("td", null, k), td); tb.append(tr); };
    row("data", pv.text);
    row("run", r.run_id);
    row("steering task", `${st.task}, ${st.policy} priority ${st.prio}`);
    row("steering CPU", `CPU ${st.cpu}, runmask ${st.runmask}`);
    row("cycle / deadline", `${st.cycle} / ${st.deadline} (warning ${st.warn})`);
    if (r.candidate) row("candidate", candTip(d));
    row("supervisor", `ballast supervisor, SCHED_${LAYOUT.supervisor.policy} priority ${LAYOUT.supervisor.prio} on CPU ${LAYOUT.supervisor.cpu}`);
    if (r.policy_values) row("policy windows", `hold-down ${r.policy_values.hold_down_s} s, rollback window ${r.policy_values.rollback_window_s} s`);
    if (r.boot_id) row("boot id", r.boot_id);
    if (r.started_wall) row("started", r.started_wall);
    box.append(tb);
  }
  if (!S.views.length) box.append(el("div", "muted", "no run on screen"));
}

async function main() {
  fitStage();
  window.addEventListener("resize", () => { fitStage(); render(); if (S.tour) tourStep(false); });
  await loadAll();
  if (S.invalid.length) $("#loaderr").textContent = "Not loaded (failed schema check): " + S.invalid.map((x) => `${x.file}: ${x.errors.slice(0, 3).join("; ")}`).join(" | ");
  const selA = $("#selA"), selB = $("#selB");
  const optText = (r) => `[${r.doc.run.evidence}] ${runLabel(r.doc)}`;
  S.runs.forEach((r, i) => selA.append(new Option(optText(r), i)));
  selB.append(new Option("(none: single run)", -1));
  S.runs.forEach((r, i) => selB.append(new Option(optText(r), i)));
  selA.onchange = () => { stopStory(); S.a = +selA.value; S.tab = S.runs[S.a].source === "runs" ? S.runs[S.a].doc.run.scenario : SIM_TAB; S.notice = null; layout(); writeUrl(true); };
  selB.onchange = () => { stopStory(); S.b = +selB.value; layout(); writeUrl(true); };
  // picking a speed takes the pace: the story ramp and slow motion switch off ("auto" restores both)
  const setSpeed = (v) => {
    if (v === "auto") { S.auto = true; S.userPace = false; }
    else { S.auto = false; S.speed = v; userPace(); if (S.story) { S.story = null; $("#caption").hidden = true; } }
    $("#speed").value = S.auto ? "auto" : String(S.speed); render(); writeUrl(true);
  };
  $("#speed").onchange = (e) => setSpeed(e.target.value === "auto" ? "auto" : parseFloat(e.target.value));
  $("#play").onclick = () => {
    if (S.tour) return;
    if (!S.playing && atEnd()) { if (S.story) { startStory(S.story.name); return; } S.t = 0; play(true); return; } // Replay
    if (S.story && !S.playing) { $("#summary").hidden = true; S.playing = true; S.last = 0; requestAnimationFrame(frame); render(); } else play(!S.playing);
  };
  $("#prev").onclick = () => stepEvent(-1); $("#next").onclick = () => stepEvent(1);
  $("#storyBtn").onclick = () => { tourEnd(); showDetails(false); startStory((S.tab && /^R\d+$/.test(S.tab) ? S.tab : "R1").toLowerCase()); };
  $("#presentBtn").onclick = () => { S.present = !S.present; document.body.classList.toggle("present", S.present); $("#presentBtn").classList.toggle("on", S.present); render(); };
  $("#helpBtn").onclick = () => showHelp(!S.tour);
  $("#sumBtn").onclick = () => { if ($("#summary").hidden && S.views.length) { S.playing = false; render(); showSummary(); } else $("#summary").hidden = true; };
  $("#detBtn").onclick = () => showDetails($("#details").hidden);
  $("#detClose").onclick = () => showDetails(false);
  const scrub = $("#scrub");
  scrub.addEventListener("input", () => { scrubbing = true; S.playing = false; seek(Tmax() * (+scrub.value) / 1000); });
  scrub.addEventListener("keydown", (ev) => { if (ev.code === "Space") { ev.preventDefault(); } });
  scrub.addEventListener("change", () => { scrubbing = false; });
  const modeBtns = { fit: $("#zFit"), same: $("#zSame"), full: $("#zFull") };
  for (const [m, b] of Object.entries(modeBtns)) b.onclick = () => { S.tlMode = m; for (const [k, x] of Object.entries(modeBtns)) x.classList.toggle("on", k === m); render(); };
  const tl = $("#timeline");
  tl.addEventListener("click", (ev) => {
    const { x, y } = localXY(tl, ev);
    const hit = hits.slice().reverse().find((hh) => x >= hh.x0 && x <= hh.x1 && y >= hh.y0 && y <= hh.y1);
    userPace();
    if (hit) { S.sel = { vi: hit.vi, idxs: hit.idxs }; S.coreSel = null; S.t = S.views[hit.vi].doc.events[hit.idxs[0]].t_us; }
    else {
      const v = S.views.find((vv) => vv.tlX && y >= vv.tlX.y0 && y < vv.tlX.y0 + vv.tlX.trackH);
      if (v && x >= v.tlX.pl) { const m = v.tlX; S.t = m.v0 + (m.v1 - m.v0) * (x - m.pl) / (m.w - m.pl - m.pr); }
    }
    S.playing = false; showDetail(); render(); writeHash();
  });
  const sc = $("#scope");
  let drag = null;
  const scopeT = (ev) => { const { x } = localXY(sc, ev); const m = scopeMap; return m ? Math.max(0, Math.min(m.T, (x - m.pl) / (m.w - m.pl - m.pr) * m.T)) : 0; };
  sc.addEventListener("pointerdown", (ev) => { sc.setPointerCapture(ev.pointerId); drag = { x: ev.clientX, moved: false }; S.playing = false; seek(scopeT(ev)); });
  sc.addEventListener("pointermove", (ev) => { if (!drag) return; if (Math.abs(ev.clientX - drag.x) > 3) drag.moved = true; seek(scopeT(ev)); });
  sc.addEventListener("pointerup", (ev) => {
    if (drag && !drag.moved && scopeMap) {
      const { y } = localXY(sc, ev), vi = Math.min(S.views.length - 1, Math.floor(y / scopeMap.trackH));
      const v = S.views[vi], s = v && v.doc.series.lka, t = scopeT(ev);
      if (s && s.t_us.length) {
        const i = lastAtOrBefore(s.t_us, t), j = Math.min(s.t_us.length - 1, i + 1);
        const k = i < 0 ? j : Math.abs(s.t_us[i] - t) <= Math.abs(s.t_us[j] - t) ? i : j;
        if (Math.abs(scopeMap.X(s.t_us[k]) - scopeMap.X(t)) < 8) { S.sel = { vi, idxs: [], point: { t: s.t_us[k], e: s.e2e_us[k] } }; S.coreSel = null; seek(s.t_us[k]); showDetail(); }
      }
    }
    drag = null;
  });
  window.addEventListener("keydown", (ev) => {
    if (S.tour) { // the tour owns the keyboard: Esc skips it, Enter or the right arrow is Next
      if (ev.key === "Escape") { ev.preventDefault(); tourEnd(); }
      else if (ev.key === "Enter" || ev.code === "ArrowRight") { ev.preventDefault(); tourNext(); }
      else if (ev.code === "Space") ev.preventDefault();
      return;
    }
    if (ev.target.tagName === "SELECT" || (ev.target.tagName === "INPUT" && ev.code !== "Space")) return;
    if (ev.code === "Space") { ev.preventDefault(); $("#play").click(); }
    else if (ev.code === "ArrowRight") { ev.preventDefault(); stepEvent(1); }
    else if (ev.code === "ArrowLeft") { ev.preventDefault(); stepEvent(-1); }
    else if (ev.key === "+" || ev.key === "=") { const i = S.auto ? 4 : SPEEDS.indexOf(S.speed); setSpeed(SPEEDS[Math.min(SPEEDS.length - 1, (i < 0 ? 4 : i) + 1)]); }
    else if (ev.key === "-") { const i = S.auto ? 4 : SPEEDS.indexOf(S.speed); setSpeed(SPEEDS[Math.max(0, (i < 0 ? 4 : i) - 1)]); }
    else if (ev.key === "?") showHelp(!S.tour);
    else if (ev.key === "Escape") { $("#summary").hidden = true; showDetails(false); }
  });

  // on load nothing opens by itself: ?present=1 (and a bare URL, as before) only switch to the presentation layout
  const bare = !location.search && !location.hash;
  if (Q.get("present") === "1" || bare) { S.present = true; document.body.classList.add("present"); $("#presentBtn").classList.add("on"); }
  const p = readHash();
  const storyQ = Q.get("story");
  const storyTab = storyQ ? tabOfParam(storyQ) : null;
  // ?story=X with a hash run of that tab (a reload or a shared link after switching tabs): reopen that run, paused
  const reopen = storyTab && S.a >= 0 && S.tab === storyTab;
  if (storyTab === SIM_TAB && !reopen) { S.a = -1; selectScenario(SIM_TAB); }
  else if (S.a < 0 || (storyTab && !reopen)) { if (!storyTab) selectScenario(Q.get("scenario") || "R1"); }
  else layout();
  if (p.get("view") === "events" || p.get("view") === "fit") $("#zFit").click();
  if (p.get("view") === "full") $("#zFull").click();
  const handsFree = Q.get("present") === "1" || p.get("play") === "1" || Q.get("play") === "1";
  if (storyTab && storyTab !== SIM_TAB && !reopen) {
    startStory(storyQ);
    if (!handsFree) { S.playing = false; render(); } // opens paused at the start: Play starts the story
    // deterministic seek for screenshots: ?t=SECONDS (run time) or ?beat=N (story beat), paused; ?summary=1 shows the end card
    const st = S.story;
    if (st && Q.get("beat") !== null && st.holds[+Q.get("beat")]) { const k = +Q.get("beat"); st.hi = k + 1; S.playing = false; S.t = st.holds[k].t; render(); }
    else if (st && Q.get("t") !== null) { S.playing = false; S.t = parseFloat(Q.get("t")) * 1e6 || 0; while (st.hi < st.holds.length && st.holds[st.hi].t <= S.t) st.hi++; render(); }
    if (st && Q.get("summary") === "1") { S.playing = false; S.t = st.endT; render(); showSummary(); }
  } else if (reopen) { S.t = p.get("t") ? parseFloat(p.get("t")) * 1e6 || 0 : 0; render(); }
  selA.value = String(S.a); selB.value = String(S.b);
  if (p.get("play") === "1" && !S.playing) play(true);
  writeUrl(true);
  // first-visit tour: once per browser (localStorage, in-memory fallback); ?tour=1 forces it; ?tour=0 and ?present=1 suppress it
  const tq = Q.get("tour");
  const wantTour = tq === "1" ? true : tq === "0" || Q.get("present") === "1" ? false : !store.get(TOUR_KEY);
  if (wantTour) { store.set(TOUR_KEY, "1"); tourShow(firstTourSteps(), "first"); }
  // test hooks (headless screenshots): seek, story length, summary, stage scale
  window.cockpit = { S, seek: (t) => { S.playing = false; seek(t); }, storyLength, showSummary, startStory, render, keyTimes, showHelp, showDetails,
    scale: () => SCALE, design: [DESIGN_W, DESIGN_H], stage: () => [STAGE_W, STAGE_H],
    tour: () => (S.tour ? { kind: S.tour.kind, i: S.tour.i, n: S.tour.steps.length, text: S.tour.steps[S.tour.i].text } : null), tourNext, tourEnd,
    firstTourSteps, helpTourSteps, slowNow, setSpeed };
  document.body.dataset.ready = "1";
}
main();
