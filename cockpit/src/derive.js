// cockpit/src/derive.js: pure derivations for the presentation layer (labels, verdicts, captions, story program).
// No DOM. Every number shown comes from the replay document; the text here is wording only.
import { TERMINALS, CHAIN, fmtTime, rolloutState, crashUnrecovered, canPair, soFar, laneDeparted } from "./schema.js";

const D = (e) => (e && e.detail) || {};
export const polName = (doc) => (doc.run.policy === "ballast" ? "Ballast" : "readiness-only");

/** The D-live placement (a copy of config/functions.json "placement" and functions.lka_steer.period_ms, and of the
 *  supervisor placement in supervisor/ballastd.c). Configuration values, not measurements. */
export const LAYOUT = {
  guest_cpus: 4,
  lka_steer: { cpu: 1, policy: "FIFO", prio: 60, period_ms: 10 },
  actuator_gw: { cpu: 2, policy: "FIFO", prio: 64 },
  vehicle_plant: { cpu: 2, policy: "FIFO", prio: 20 },
  mirror_ctl: { cpu: 3, policy: "FIFO", prio: 50 },
  supervisor: { cpu: 2, policy: "FIFO", prio: 70 },
};
const fifo = (k) => `${LAYOUT[k].policy} ${LAYOUT[k].prio}`;
/** Default residents per guest core (the D-live layout); run.residents (pilot fixtures) overrides the cores it names. */
export function residents(doc) {
  const sup = (doc.journal_tail && doc.journal_tail.length) || doc.events.some((e) => e.type === "CHECK" || e.type === "DECISION");
  const res = { 0: [{ n: "system (QNX)", p: "", c: "" }], 1: [], 2: [], 3: [] };
  res[LAYOUT.lka_steer.cpu].push({ n: "lka_steer", p: fifo("lka_steer"), c: "crit", series: "lka" });
  res[LAYOUT.actuator_gw.cpu].push({ n: "actuator_gw", p: fifo("actuator_gw"), c: "crit" });
  res[LAYOUT.vehicle_plant.cpu].push({ n: "vehicle_plant", p: fifo("vehicle_plant"), c: "" });
  res[LAYOUT.supervisor.cpu].push({ n: "ballast supervisor", p: sup ? fifo("supervisor") : "not running", c: sup ? "sup" : "absent", sup: true });
  res[LAYOUT.mirror_ctl.cpu].push({ n: "mirror_ctl", p: fifo("mirror_ctl"), c: "crit", series: "mirror" });
  const rr = doc.run.residents;
  if (rr && typeof rr === "object") {
    for (const [name, line] of Object.entries(rr)) {
      const m = /cpu=(\d+).*?prio=(\d+)/.exec(String(line));
      if (!m) continue;
      for (const k of Object.keys(res)) res[k] = res[k].filter((x) => x.n !== name);
      res[+m[1]].unshift({ n: name, p: `FIFO ${m[2]}`, c: "crit", series: name === "lka_steer" ? "lka" : name === "mirror_ctl" ? "mirror" : undefined });
    }
  }
  return res;
}
export function coreOf(doc, name) {
  const r = residents(doc);
  for (const k of Object.keys(r)) if (r[k].some((x) => x.n === name)) return +k;
  return null;
}

export const candStart = (doc) => doc.events.find((e) => e.type === "START") || null;
export const decisionEv = (doc) => doc.events.find((e) => e.type === "DECISION" && ["rollback", "promote", "reject"].includes(D(e).name)) || null;
export const terminalEv = (doc) => doc.events.filter((e) => TERMINALS.includes(e.type)).pop() || null;

/** Classify one event for the timeline: {label, col, prio (0 = most important, 5 = minor), key (story/caption)}. */
export function classify(doc, e) {
  const d = D(e), t = e.type;
  const C = { sup: "sup", crit: "critical", warn: "warning", ser: "serious", cand: "cand", mut: "muted", good: "good", text: "text" };
  if (t === "DECISION") {
    if (d.name === "rollback") return { label: `DECISION rollback (${d.reason})`, col: C.sup, prio: 0, key: true };
    if (d.name === "promote") return { label: "DECISION promote", col: doc.run.policy === "ballast" ? C.sup : C.ser, prio: 0, key: true };
    if (d.name === "reject") return { label: `DECISION reject (${d.reason})`, col: C.sup, prio: 0, key: true };
    if (d.name === "commit") return { label: "DECISION commit", col: C.sup, prio: 1, key: false };
    if (d.name === "terminal") return { label: `outcome ${d.outcome}`, col: C.mut, prio: 5, key: false };
    if (d.name) return { label: `decision ${d.name}`, col: C.mut, prio: 5, key: false };
    return { label: `→ ${d.to}`, col: C.mut, prio: 5, key: false };
  }
  if (t === "CONTAIN") return { label: `CONTAIN: priority 1 in ${d.op_us} µs`, col: C.sup, prio: 0, key: true };
  if (t === "STOP") {
    const after = d.running_after !== undefined ? String(d.running_after) : d.running !== undefined ? String(d.running) : null;
    if (d.deadline_ms !== undefined && after === null) return { label: `STOP requested (${d.mode}, ${d.deadline_ms} ms)`, col: C.sup, prio: 1, key: false };
    if (after === "1") return { label: `${d.mode || "graceful"} stop: still running`, col: C.ser, prio: 3, key: false };
    return { label: `STOP: candidate gone (${d.mode || "stop"})`, col: C.sup, prio: 0, key: true };
  }
  if (t === "ROUTE") return { label: `ROUTE ${d.op || "switch"}${String(d.simulated) === "1" ? " (simulated)" : ""}`, col: C.sup, prio: 1, key: true };
  if (t === "ROLLED_BACK") return { label: "ROLLED_BACK", col: C.good, prio: 0, key: true };
  if (t === "COMMITTED") return { label: "COMMITTED", col: C.good, prio: 0, key: true };
  if (t === "REJECTED") return { label: "REJECTED", col: C.good, prio: 0, key: true };
  if (t === "CRASH") return { label: `supervisor killed (${d.signal || "crash"})`, col: C.crit, prio: 0, key: true };
  if (t === "RESTART") return { label: "HAM restart", col: C.sup, prio: 0, key: true };
  if (t === "RECOVER") {
    if (d.journal !== undefined) return { label: `core_recover (last ${d.last_state})`, col: C.sup, prio: 0, key: true };
    if (d.candidate_pid !== undefined) return { label: `candidate ${String(d.alive) === "1" ? "alive" : "gone"}`, col: C.sup, prio: 3, key: false };
    return { label: "recovery done", col: C.sup, prio: 3, key: false };
  }
  if (t === "HEALTH") {
    if (d.what === "lane departure") return { label: "lane departure", col: C.crit, prio: 0, key: true };
    if (d.to !== undefined) return d.from === null || d.from === undefined
      ? { label: `LKA ${d.to}`, col: C.good, prio: 5, key: false }
      : { label: `LKA ${d.to}`, col: d.to === "UNAVAILABLE" ? C.crit : d.to === "DEGRADED" ? C.ser : C.good, prio: 1, key: true };
    if (d.ready !== undefined) return { label: String(d.ready) === "1" ? `ready (http ${d.http || "?"})` : "not ready", col: C.cand, prio: 4, key: false };
    return { label: d.what || d.signal || "health", col: C.mut, prio: 5, key: false };
  }
  if (t === "FIRST_MISS") return { label: d.censored || +d.e2e_us < 0 || d.e2e_us === undefined ? "first miss (no command)" : `first miss ${d.e2e_us} µs`, col: C.crit, prio: 1, key: true };
  if (t === "FIRST_WARN") return { label: `first warning ${d.e2e_us || ""} µs`.replace("  ", " "), col: C.warn, prio: 2, key: true };
  if (t === "START") return d.phase || d.pid ? { label: "container running", col: C.cand, prio: 4, key: false } : { label: "candidate START", col: C.cand, prio: 1, key: true };
  if (t === "CHECK") {
    if (d.digest_ok !== undefined) return String(d.digest_ok) === "1" && String(d.target_ok) !== "0" && String(d.version_ok) !== "0"
      ? { label: "CHECK passed", col: C.mut, prio: 4, key: false }
      : { label: `CHECK failed${String(d.digest_ok) === "0" ? ": digest mismatch" : ""}`, col: C.crit, prio: 0, key: true };
    return { label: "CHECK", col: C.mut, prio: 5, key: false };
  }
  if (t === "PROMOTE") return d.note ? { label: `previous kept${String(d.simulated) === "1" ? " (simulated removal)" : ""}`, col: C.mut, prio: 4, key: false }
    : { label: "PROMOTE", col: doc.run.policy === "ballast" ? C.sup : C.ser, prio: 1, key: true };
  if (t === "WATCH") return { label: "WATCH", col: C.sup, prio: 2, key: true };
  if (t === "VALIDATE") return { label: "VALIDATE", col: C.mut, prio: 3, key: false };
  return { label: t, col: C.mut, prio: 5, key: false };
}

/** Story caption for a key event (one line, generated from the event and the run's own fields). */
export function caption(doc, e) {
  const d = D(e), r = doc.run, P = polName(doc), s = doc.series.lka || {};
  const st = candStart(doc);
  const since = st && e.t_us >= st.t_us ? ` ${fmtTime(e.t_us - st.t_us)} after candidate start` : "";
  const lkaCore = coreOf(doc, "lka_steer");
  switch (e.type) {
    case "START": return `${P}: candidate ${r.candidate} starts on CPU ${r.placement_cpu}${r.placement_cpu === lkaCore ? ", the steering core" : ""}`;
    case "FIRST_WARN": return `${P}: lka_steer took ${d.e2e_us} µs, above the ${s.warn_us} µs warning line`;
    case "FIRST_MISS": return `${P}: lka_steer misses its ${s.deadline_us} µs deadline${+d.e2e_us > 0 ? " (" + d.e2e_us + " µs)" : " (no command)"}`;
    case "DECISION":
      if (d.name === "rollback") return `${P}: DECISION rollback, reason ${d.reason},${since}`;
      if (d.name === "promote") return `${P}: DECISION promote, ${d.late_since_start} deadline misses since candidate start`;
      if (d.name === "reject") return `${P}: DECISION reject, reason ${d.reason}`;
      return `${P}: decision ${d.name}`;
    case "CONTAIN": return `${P}: candidate contained (SchedSet priority 1, ${d.threads} threads, ${d.op_us} µs)`;
    case "STOP": return `${P}: candidate stopped (${d.mode}${d.op_us ? ", " + d.op_us + " µs" : ""})${since}`;
    case "ROLLED_BACK": return `${P}: ROLLED BACK${since}; previous ${r.previous} kept running${r.previous_container_unchanged ? " in the same container" : ""}`;
    case "COMMITTED": { const pv = r.policy_values || {}; return `${P}: COMMITTED after hold-down ${pv.hold_down_s} s and rollback window ${pv.rollback_window_s} s${r.manifest_override ? " (demo values)" : ""}`; }
    case "REJECTED": return `${P}: REJECTED at CHECK, nothing imported`;
    case "CHECK": return `${P}: package CHECK failed (digest_ok ${d.digest_ok}, version_ok ${d.version_ok}, target_ok ${d.target_ok})`;
    case "CRASH": {
      const tr = doc.events.filter((x) => x.type === "DECISION" && D(x).to && x.t_us <= e.t_us).pop();
      const k = d.kill !== undefined ? ` (kill ${d.kill})` : "";
      return `${P}: supervisor killed by ${d.signal}${k} during ${tr ? D(tr).to : rolloutState(doc, e.t_us) || "the update"}`;
    }
    case "RESTART": { const c = doc.events.filter((x) => x.type === "CRASH" && x.t_us <= e.t_us).pop(); return `HAM restarted the supervisor${c ? " " + fmtTime(e.t_us - c.t_us) + " after the kill" : ""}`; }
    case "RECOVER": return `new supervisor runs core_recover: journal ${d.valid_len} bytes valid, last state ${d.last_state}`;
    case "HEALTH":
      if (d.what === "lane departure") return `${P}: the car crosses the lane line (lateral offset ${Number(d.e_y_m).toFixed(2)} m)`;
      return `${P}: Lane Keeping ${d.to}`;
    case "ROUTE": return `${P}: traffic routed to the candidate${String(d.simulated) === "1" ? " (simulated, no proxy)" : ""}`;
    case "PROMOTE": return `${P}: PROMOTE ${r.candidate}`;
    case "WATCH": return `${P}: watching; rollback window ${(r.policy_values || {}).rollback_window_s} s`;
    default: return `${P}: ${e.type}`;
  }
}

/** Big verdict at t: {word, sub, tone}. tone: idle | busy | warn | bad | good. */
export function verdict(doc, t) {
  const r = doc.run, evs = doc.events.filter((e) => e.t_us <= t);
  const has = (ty, f) => evs.some((e) => e.type === ty && (!f || f(e)));
  const st = candStart(doc), dec = decisionEv(doc);
  const sup = (doc.journal_tail && doc.journal_tail.length) || doc.events.some((e) => e.type === "CHECK");
  const lastCrash = evs.filter((e) => e.type === "CRASH").pop();
  const lastRestart = evs.filter((e) => e.type === "RESTART").pop();
  const term = evs.filter((e) => TERMINALS.includes(e.type)).pop();
  const recovered = has("RECOVER");
  if (!sup) {
    if (!r.candidate) return { word: "BASELINE", sub: "no update, no supervisor", tone: "idle" };
    return { word: has("START") ? "UNSUPERVISED" : "NO SUPERVISOR", sub: `${r.candidate} started by the test harness; nothing decides about it`, tone: has("FIRST_MISS") ? "bad" : "idle" };
  }
  if (term) {
    const dt = st ? term.t_us - st.t_us : null;
    if (term.type === "ROLLED_BACK") {
      const parts = [];
      if (dec && st) parts.push(`decided ${fmtTime(dec.t_us - st.t_us)}`);
      const ct = doc.events.find((e) => e.type === "CONTAIN"); if (ct) parts.push(`contained in ${D(ct).op_us} µs`);
      if (dt !== null) parts.push(`done ${fmtTime(dt)} after candidate start`);
      // the driver lost LKA during the run (HEALTH event to UNAVAILABLE): rolled back, but not a clean outcome
      const lkaLost = doc.events.some((e) => e.type === "HEALTH" && e.t_us <= t && /UNAVAILABLE/.test(String(D(e).to || "")));
      return { word: recovered ? "RECOVERED · ROLLED BACK" : "ROLLED BACK", sub: parts.join(" · ") + (lkaLost ? " · LKA was unavailable" : ""), tone: lkaLost ? "warn" : "good" };
    }
    if (term.type === "COMMITTED") {
      const sim = (r.simulated || []).map((x) => x === "route_switch" ? "route switch" : x === "remove_previous" ? "previous-version removal" : x.replace(/_/g, " "));
      return { word: "COMMITTED", sub: `${r.candidate} installed${r.manifest_override ? " · demo windows" : ""}${sim.length ? " · simulated: " + sim.join(", ") : ""}`, tone: "good" };
    }
    const rej = doc.events.find((e) => e.type === "DECISION" && D(e).name === "reject");
    return { word: "REJECTED", sub: `at CHECK${rej ? ": " + D(rej).reason : ""} · nothing imported`, tone: "good" };
  }
  if (lastCrash && (!lastRestart || lastRestart.t_us < lastCrash.t_us)) {
    return { word: "SUPERVISOR KILLED", sub: crashUnrecovered(doc) ? "not restarted in this run (failed attempt)" : "waiting for the HAM restart", tone: "bad" };
  }
  if (lastRestart && !term) {
    const rb = evs.find((e) => e.type === "DECISION" && D(e).name === "rollback" && e.t_us >= lastRestart.t_us);
    return { word: "RECOVERING", sub: rb ? `rollback, reason ${D(rb).reason}` : "core_recover reads the journal", tone: "warn" };
  }
  const state = rolloutState(doc, t);
  if (dec && dec.t_us <= t && D(dec).name === "rollback") return { word: "ROLLING BACK", sub: `reason ${D(dec).reason}${st ? " · decided " + fmtTime(dec.t_us - st.t_us) + " after start" : ""}`, tone: "warn" };
  if (state === "PROMOTE" || state === "WATCH") {
    const pd = evs.find((e) => e.type === "DECISION" && D(e).name === "promote");
    const late = pd ? +D(pd).late_since_start : 0;
    if (r.policy === "readiness_only" || late > 0) return { word: "PROMOTED", sub: `despite ${late} deadline misses since candidate start`, tone: "bad" };
    return { word: "PROMOTED", sub: "watching: rollback window open", tone: "busy" };
  }
  if (state) return { word: `UPDATING · ${state}`, sub: `${r.previous || "previous"} → ${r.candidate}`, tone: "busy" };
  return { word: `${r.previous || "PREVIOUS"} RUNNING`, sub: `update ${r.candidate} arriving`, tone: "idle" };
}

/** Headline for the current view (1 or 2 docs, or a refusal). */
export function headline(docs) {
  const a = docs[0]; if (!a) return "";
  const r = a.run;
  if (docs.length === 2) {
    const b = docs[1];
    const samePol = a.run.policy === b.run.policy;
    const sameCpu = a.run.placement_cpu === b.run.placement_cpu;
    return `Same update (${r.candidate}) · ${samePol ? "same policy" : "two policies"} · ${sameCpu ? `same QNX core (CPU ${r.placement_cpu})` : `CPU ${a.run.placement_cpu} vs CPU ${b.run.placement_cpu}`}`;
  }
  const evs = a.events;
  if (evs.some((e) => e.type === "REJECTED")) return `Update ${r.candidate} · package CHECK fails · nothing is installed`;
  if (evs.some((e) => e.type === "CRASH")) {
    const n = evs.filter((e) => e.type === "CRASH").length;
    return `Update ${r.candidate} on CPU ${r.placement_cpu} · supervisor killed ${n > 1 ? n + " times" : ""} mid-update · ${crashUnrecovered(a) ? "not restarted (failed attempt)" : "HAM restart and recovery"}`.replace("  ", " ");
  }
  if (evs.some((e) => e.type === "COMMITTED")) {
    const lka = coreOf(a, "lka_steer"), w = (a.counts || {}).from_candidate_start_20s;
    return `Update ${r.candidate} placed on CPU ${r.placement_cpu}${lka !== null && lka !== undefined && lka !== r.placement_cpu ? ", away from steering" : ""} · COMMITTED${w ? ` (lka_steer ${w.late} late; mirror_ctl not judged live)` : " (mirror_ctl not judged live)"}`;
  }
  if (!r.candidate) return "Baseline · steering alone · no update";
  return `Update ${r.candidate} on CPU ${r.placement_cpu} · policy ${polName(a)}`;
}

/** Interesting window of a run: [first key event, last key event] padded; null if none. */
export function interestingWindow(doc, dur) {
  const term = doc.events.find((e) => TERMINALS.includes(e.type));
  const ks = doc.events.filter((e) => classify(doc, e).prio <= 2 && (!term || e.t_us <= term.t_us || e.type === "HEALTH")).map((e) => e.t_us);
  if (!ks.length) return null;
  let lo = Math.min(...ks), hi = Math.max(...ks);
  if (hi - lo < 150000) { const c = (lo + hi) / 2; lo = c - 75000; hi = c + 75000; }
  const span = hi - lo;
  return [Math.max(0, lo - span * 0.06), Math.min(Math.max(dur, hi), hi + span * 0.1)];
}

/** Story playback speed at t for the runs on screen: slow near key events, fast in long gaps. */
export function storySpeed(keys, t) {
  let sp = 6;
  for (const k of keys) {
    const d = t - k;
    if (d >= -25000 && d <= 70000) sp = Math.min(sp, 0.05);
    else if (d >= -120000 && d <= 350000) sp = Math.min(sp, 0.25);
    else if (d >= -400000 && d <= 1200000) sp = Math.min(sp, 1);
  }
  return sp;
}

/** Count lines for the summary card, all from doc.counts. */
export function countLines(doc) {
  const k = doc.counts || {}, out = [];
  const w = k.from_candidate_start_20s;
  if (w) out.push({ label: "deadline misses, first " + w.window_s + " s after candidate start", v: `${w.late} of ${w.cycles} cycles`, bad: w.late > 0 },
    { label: "warnings in the same window", v: `${w.warn} of ${w.cycles} cycles`, bad: false });
  else out.push({ label: "deadline misses in the recorded window", v: `${k.lka_late} of ${k.lka_cycles} cycles`, bad: k.lka_late > 0 });
  const sd = k.candidate_start_to_decision;
  if (sd) out.push({ label: `candidate start → decision (${sd.window_s} s)`, v: `${sd.late} misses of ${sd.cycles} cycles`, bad: sd.late > 0 });
  const ac = k.after_contain_2s;
  if (ac) out.push({ label: `first ${ac.window_s} s after containment`, v: `${ac.late} misses of ${ac.cycles} cycles`, bad: ac.late > 0 });
  return out;
}

/** Supervisor generations (R4/R6): [{gen, from, to, end: "killed"|"running"|terminal}] from CRASH/RESTART events. */
export function generations(doc) {
  const gens = [{ gen: 1, from: 0, end: null, endT: null }];
  for (const e of doc.events) {
    if (e.type === "CRASH") { const g = gens[gens.length - 1]; g.end = `killed (${D(e).signal || "crash"})`; g.endT = e.t_us; }
    if (e.type === "RESTART") gens.push({ gen: gens.length + 1, from: e.t_us, end: null, endT: null, restart: e });
  }
  return gens;
}

/** Journal record visibility times. A record naming an action (INTENT/DONE name=X) is placed at the recorded event of
 *  that action when the run has one; otherwise the schema rule applies (journal_times, the event with that seq, or the
 *  record before it). Times never decrease along the journal. */
export function journalTimesByAction(doc, base) {
  const evs = doc.events || [];
  const find = (pred) => evs.find(pred);
  const isStopReq = (e, mode) => e.type === "STOP" && D(e).deadline_ms !== undefined && (D(e).running_after === undefined) && (!mode || D(e).mode === mode);
  const after = (e, mode) => e.type === "STOP" && D(e).running_after !== undefined && D(e).mode === mode;
  const map = {
    INTENT: { import: (e) => e.type === "IMPORT", stage: (e) => e.type === "STAGE", start: (e) => e.type === "START" && !D(e).pid,
      contain: (e) => e.type === "CONTAIN", stop_graceful: (e) => isStopReq(e, "graceful"), stop_forced: (e) => e.type === "STOP" && D(e).mode === "forced",
      route_switch: (e) => e.type === "ROUTE" },
    DONE: { import: (e) => e.type === "STAGE", stage: (e) => e.type === "START" && !D(e).pid, start: (e) => e.type === "START" && !!D(e).pid,
      contain: (e) => e.type === "CONTAIN", stop_graceful: (e) => after(e, "graceful"), stop_forced: (e) => after(e, "forced"),
      route_switch: (e) => e.type === "ROUTE", remove_previous: (e) => e.type === "PROMOTE" && !!D(e).note },
  };
  const out = {}; let prev = 0;
  for (const j of doc.journal_tail || []) {
    const k = String(j.seq);
    const m = /name=([a-z_]+)/.exec(j.text || "");
    const f = m && map[j.type] && map[j.type][m[1]];
    const ev = f ? find(f) : null;
    let t = ev ? ev.t_us : base[k];
    if (t === undefined) t = prev;
    out[k] = Math.max(t, prev); prev = out[k];
  }
  return out;
}

/* ------------------------------------------------------------------ presentation identity (A/B), display only */
/** Policy identity: a colour outside the green/amber/red status set, a shape badge (filled square or hollow ring), a solid line, the display name,
 *  the role line and the car plate. Keyed by run.policy; the data and ids are unchanged. */
export const IDENTITY = {
  ballast: { color: "#5b8dff", badge: "square", line: "solid", name: "Ballast", plate: "BALLAST",
    role: "Ballast: judges the update by steering-loop timing" },
  readiness_only: { color: "#e7a8ff", badge: "hollow", line: "solid", name: "Readiness-only", plate: "READINESS-ONLY",
    role: "readiness-only (baseline): judges the update by container readiness" },
};
export const identity = (doc) => IDENTITY[doc.run.policy] || IDENTITY.ballast;
/** Panel name: "A  Ballast" in the A/B view, "Ballast" alone. */
export const panelName = (doc, slot) => (slot ? `${slot}  ` : "") + identity(doc).name;

/* ------------------------------------------------------------------ road display geometry */
/** Display geometry of the car view (metres). The lane half-width is the recorded departure threshold
 *  (run.road.departure_m: the car centre offset at which a wheel touches the line) plus half the drawn car width;
 *  the road surface adds one neighbouring lane on the left and a shoulder on the right. */
export const CAR_HALF_WIDTH_M = 0.9;
export const NEIGHBOUR_LANE_M = 3.6;
export const SHOULDER_M = 1.0;
export function roadEdges(road) {
  const half = road.departure_m + CAR_HALF_WIDTH_M;
  return { half, left: half + NEIGHBOUR_LANE_M, right: -(half + SHOULDER_M) };
}
/** The car centre is beyond the drawn road surface (left edge or right shoulder). */
export function offRoad(eY, road) {
  if (!road || !Number.isFinite(eY) || !Number.isFinite(road.departure_m)) return false;
  const e = roadEdges(road);
  return eY > e.left || eY < e.right;
}
/** Lateral offset text: "off the road" past the road edge, else the signed offset in metres. */
export function offsetText(eY, road) {
  if (offRoad(eY, road)) return "off the road";
  return `${eY >= 0 ? "+" : "−"}${Math.abs(eY).toFixed(2)} m`;
}

/* ------------------------------------------------------------------ QNX vocabulary and provenance */
const hex = (cpu) => "0x" + (1 << cpu).toString(16);
/** Steering task details: placement from LAYOUT (config/functions.json), warn/deadline from series.lka. */
export function steerDetails(doc) {
  const L = LAYOUT.lka_steer, s = doc.series.lka || {};
  return { task: "lka_steer", policy: `SCHED_${L.policy}`, prio: L.prio, cpu: L.cpu, runmask: hex(L.cpu),
    cycle: `${L.period_ms} ms`, deadline: `${s.deadline_us} µs`, warn: `${s.warn_us} µs` };
}
export function steerTip(doc) {
  const d = steerDetails(doc);
  return `${d.task}: ${d.policy} priority ${d.prio} on CPU ${d.cpu} (runmask ${d.runmask}); cycle ${d.cycle}, deadline ${d.deadline}, warning ${d.warn}`;
}
/** Candidate placement as recorded (run.placement_cpu) and the runmask that placement means. */
export function candTip(doc) {
  const r = doc.run, pc = r.placement_cpu;
  if (!r.candidate) return "no candidate in this run";
  return `candidate telematics ${r.candidate} (previous ${r.previous || "?"}) placed on CPU ${pc}` + (Number.isInteger(pc) ? ` (runmask ${hex(pc)})` : "") +
    (pc === LAYOUT.lka_steer.cpu ? ", the steering core" : "");
}
/** Provenance chip from run.evidence. */
export function provenance(doc) {
  const ev = doc.run.evidence;
  if (ev === "SIM") return { text: "Host simulator (SIM)", cls: "sim",
    tip: `Host simulator: replays the decision logic; ${doc.run.note || ""}`.replace(/; $/, "") };
  return { text: "Recorded on QNX 8.0.5 (guest, QEMU)", cls: "qnx",
    tip: `Evidence ${ev}: recorded on the QNX 8.0.5 guest (QEMU x86_64, emulated), ${LAYOUT.guest_cpus} guest CPUs. ` +
      `run ${doc.run.run_id}${doc.run.started_wall ? ", started " + doc.run.started_wall : ""}${doc.run.boot_id ? ", boot " + doc.run.boot_id : ""}` };
}

/* ------------------------------------------------------------------ title, legend, story line (fixed templates) */
/** Run title from the run records: what ran and the outcome per policy (verdict at the end of the run). */
export function runTitle(docs, slots) {
  const a = docs[0]; if (!a) return "";
  const r = a.run, lka = LAYOUT.lka_steer.cpu;
  const where = (d) => d.run.placement_cpu === lka ? `CPU ${d.run.placement_cpu}, the steering core` : `CPU ${d.run.placement_cpu}`;
  const what = r.candidate ? `Telematics update ${r.previous || "?"} → ${r.candidate}` : "Steering loop alone, no update";
  const out = docs.map((d, i) => `${slots[i] ? slots[i] + " " : ""}${identity(d).name} ${verdict(d, Infinity).word}`);
  if (docs.length === 2) {
    const same = a.run.placement_cpu === docs[1].run.placement_cpu;
    return `${what} on ${same ? where(a) : `CPU ${a.run.placement_cpu} (A) and CPU ${docs[1].run.placement_cpu} (B)`} · Outcome: ${out.join(", ")}`;
  }
  return r.candidate ? `${what} on ${where(a)} · Outcome: ${out[0]}` : what;
}
/** Legend line of the A/B view, from what the two runs share (match_key: same update, same start state). */
export function legendLine(docs) {
  if (docs.length !== 2) return "";
  const [a, b] = docs, samePol = a.run.policy === b.run.policy, sameCpu = a.run.placement_cpu === b.run.placement_cpu;
  if (!samePol && sameCpu) return "A and B run the same update on the same core. Only the update policy differs.";
  if (samePol && !sameCpu) return "A and B run the same update with the same policy. The core differs.";
  if (samePol && sameCpu) return "A and B run the same update with the same policy on the same core.";
  return "A and B run the same update. The update policy and the core differ.";
}
const STEP_WORD = { rollback: "roll back", promote: "promote", reject: "reject" };
/** Phase of one run at t: alone | update | miss | crash | decision | outcome (from the recorded events only). */
export function phaseOf(doc, t) {
  const ev = doc.events.filter((e) => e.t_us <= t);
  if (ev.some((e) => TERMINALS.includes(e.type))) return "outcome";
  if (ev.some((e) => e.type === "WATCH") && doc.run.policy === "readiness_only") return "outcome";
  const dec = decisionEv(doc);
  if (dec && dec.t_us <= t) return "decision";
  if (ev.some((e) => e.type === "CRASH" || e.type === "RESTART")) return "crash";
  if (ev.some((e) => e.type === "FIRST_MISS")) return "miss";
  if (ev.some((e) => e.type === "START" || e.type === "CHECK" && D(e).digest_ok !== undefined)) return "update";
  return "alone";
}
const PHASES = ["alone", "update", "miss", "crash", "decision", "outcome"];
/** One-line story at t for the runs on screen (1 or 2), filled from the events and fields of the replay files. */
export function storyLine(docs, t, slots = []) {
  if (!docs.length) return "";
  const who = (i) => `${slots[i] ? slots[i] + " " : ""}${identity(docs[i]).name}`;
  const ph = docs.map((d) => phaseOf(d, t));
  const top = PHASES[Math.max(...ph.map((p) => PHASES.indexOf(p)))];
  const a = docs[0], r = a.run, s = steerDetails(a);
  const since = (d, e) => { const st = candStart(d); return st && e.t_us >= st.t_us ? ` ${fmtTime(e.t_us - st.t_us)} after the update started` : ""; };
  if (top === "alone") return `Steering loop ${s.task} runs alone on CPU ${s.cpu} (${s.policy} ${s.prio}, deadline ${s.deadline}); ${r.previous || "the previous version"} is running.`;
  if (top === "update") {
    if (!docs.some((d) => candStart(d) && candStart(d).t_us <= t)) return `Update ${r.candidate} arrives; the supervisor checks the package.`;
    const pc = r.placement_cpu;
    return `Update ${r.candidate} starts on CPU ${pc}${pc === s.cpu ? ", the steering core" : ""}${docs.length === 2 ? " in both runs" : ""}; ${s.task} keeps its ${s.deadline} deadline so far.`;
  }
  if (top === "miss") {
    const firsts = docs.map((d, i) => ({ i, e: d.events.find((e) => e.type === "FIRST_MISS" && e.t_us <= t) })).filter((x) => x.e).sort((x, y) => x.e.t_us - y.e.t_us);
    const f = firsts[0];
    return `First ${s.task} deadline miss (${s.deadline}): ${who(f.i)},${since(docs[f.i], f.e)}.`;
  }
  const clause = (i) => {
    const d = docs[i], p = ph[i], term = d.events.filter((e) => TERMINALS.includes(e.type) && e.t_us <= t).pop();
    const dec = decisionEv(d), sf = soFar(d, t);
    if (p === "outcome" && term) {
      const prev = term.type === "ROLLED_BACK" && d.run.previous ? `, ${d.run.previous} kept` : term.type === "COMMITTED" ? `, ${d.run.candidate} installed` : "";
      return `${who(i)} ${term.type.replace("_", " ")}${since(d, term)}${prev}`;
    }
    if (p === "outcome" || (dec && dec.t_us <= t && D(dec).name === "promote")) {
      const late = dec && D(dec).name === "promote" ? D(dec).late_since_start : sf.late;
      return `${who(i)} promoted the update with ${late} deadline misses since it started`;
    }
    if (p === "decision") return `${who(i)} decides to ${STEP_WORD[D(dec).name] || D(dec).name} (reason ${D(dec).reason})${since(d, dec)}`;
    if (p === "crash") { const c = d.events.filter((e) => e.type === "CRASH" && e.t_us <= t).pop(), rs = d.events.filter((e) => e.type === "RESTART" && e.t_us <= t).pop();
      return rs && (!c || rs.t_us >= c.t_us) ? `${who(i)}: supervisor restarted by HAM, recovering from the journal` : `${who(i)}: supervisor killed${c && D(c).signal ? " (" + D(c).signal + ")" : ""} during the update`; }
    if (!d.run.candidate) return `${who(i)}: no update`;
    return `${who(i)} still deciding, ${sf.late} deadline misses so far${laneDeparted(d, t) ? ", the car has crossed the lane line" : ""}`;
  };
  return docs.map((d, i) => clause(i)).join(" · ") + ".";
}

/* ------------------------------------------------------------------ run tabs: short name and one-line description */
/** Tab name and one-line description per scenario (display wording; the replay files carry no title field). The same text is
 *  the tab tooltip and the run line under the tab bar. */
export const RUN_INFO = {
  R1: { name: "Matched pair", line: "Same update on the steering core under two policies: Ballast (judges by steering-loop timing) and readiness-only (judges by container readiness)" },
  R2: { name: "Core placement", line: "The same update on CPU 1 (steering core) and on CPU 3" },
  R3: { name: "Tampered package", line: "A modified package is rejected at the first check, before anything starts" },
  R4: { name: "Crash mid-update", line: "The supervisor is killed during the update; HAM restarts it and Ballast recovers and rolls back" },
  R5: { name: "Update on CPU 3", line: "The same update placed away from the steering core is committed" },
  R6: { name: "Double crash", line: "A second crash during recovery still ends in one rollback decision and one outcome" },
};

/* ------------------------------------------------------------------ slow motion (display clock only) */
/** Display constants of the slow-motion pace (screen time, not data): the drift is "visible" from DRIFT_FRAC x departure_m,
 *  the drift-to-lane-line part takes about DRIFT_SCREEN_S of screen time, the lane-line-to-road-edge part EXIT_SCREEN_S. */
export const SLOWMO = { DRIFT_FRAC: 0.1, DRIFT_SCREEN_S: 5.5, EXIT_SCREEN_S: 3, MIN_PACE: 0.02 };
/** Slow-motion windows of one run from its series.plant and run.road: [{t0, t1, pace, what}] in run time (µs), or [].
 *  drift: first visible drift -> lane crossing (the HEALTH "lane departure" event if recorded, else |e_y| >= departure_m);
 *  exit: lane crossing -> the car is past the drawn road edge (offRoad). Pace = run seconds / screen seconds, capped at 1. */
export function slowWindows(doc) {
  const p = doc.series && doc.series.plant, road = doc.run.road;
  if (!p || !p.t_us || !p.t_us.length || !road || !Number.isFinite(road.departure_m)) return [];
  const first = (f) => { for (let i = 0; i < p.t_us.length; i++) if (f(p.e_y[i])) return p.t_us[i]; return null; };
  const tDrift = first((y) => Math.abs(y) >= road.departure_m * SLOWMO.DRIFT_FRAC);
  if (tDrift === null) return [];
  const dep = doc.events.find((e) => e.type === "HEALTH" && D(e).what === "lane departure");
  const tCross = dep ? dep.t_us : first((y) => Math.abs(y) >= road.departure_m);
  if (tCross === null || tCross <= tDrift) return [];
  const tOff = first((y) => offRoad(y, road));
  const pace = (a, b, screen) => Math.max(SLOWMO.MIN_PACE, Math.min(1, (b - a) / 1e6 / screen));
  const out = [{ t0: tDrift, t1: tCross, pace: pace(tDrift, tCross, SLOWMO.DRIFT_SCREEN_S), what: "the car drifts to the lane line" }];
  if (tOff !== null && tOff > tCross) out.push({ t0: tCross, t1: tOff, pace: pace(tCross, tOff, SLOWMO.EXIT_SCREEN_S), what: "the car leaves the road" });
  return out.filter((w) => w.pace < 1);
}
/** Slow-motion pace at t over the runs on screen: the slowest active window, or null. */
export function slowAt(wins, t) {
  let best = null;
  for (const w of wins) if (t >= w.t0 && t < w.t1 && (!best || w.pace < best.pace)) best = w;
  return best;
}

export { CHAIN, TERMINALS, canPair };
