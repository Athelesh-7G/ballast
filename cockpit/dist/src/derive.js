// cockpit/src/derive.js: pure derivations for the presentation layer (labels, verdicts, captions, story program).
// No DOM. Every number shown comes from the replay document; the text here is wording only.
import { TERMINALS, CHAIN, fmtTime, rolloutState, crashUnrecovered, canPair } from "./schema.js";

const D = (e) => (e && e.detail) || {};
export const polName = (doc) => (doc.run.policy === "ballast" ? "Ballast" : "readiness-only");

/** Default residents per guest core (the D-live layout); run.residents (pilot fixtures) overrides the cores it names. */
export function residents(doc) {
  const sup = (doc.journal_tail && doc.journal_tail.length) || doc.events.some((e) => e.type === "CHECK" || e.type === "DECISION");
  const res = {
    0: [{ n: "system (QNX)", p: "", c: "" }],
    1: [{ n: "lka_steer", p: "FIFO 60", c: "crit", series: "lka" }],
    2: [{ n: "actuator_gw", p: "FIFO 64", c: "crit" }, { n: "vehicle_plant", p: "FIFO 20", c: "" },
        { n: "ballast supervisor", p: sup ? "FIFO 70" : "not running", c: sup ? "sup" : "absent", sup: true }],
    3: [{ n: "mirror_ctl", p: "FIFO 50", c: "crit", series: "mirror" }],
  };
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

export { CHAIN, TERMINALS, canPair };
