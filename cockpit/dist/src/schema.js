// cockpit/src/schema.js: ballast-replay/1 loader rules, the A/B pairing rule and pure derivations.
// No DOM, no fetch: imported by the app and by test/smoke.mjs (node) / test/smoke.html (browser).

export const SCHEMA = "ballast-replay/1";
export const EVENT_TYPES = ["CHECK", "IMPORT", "STAGE", "START", "VALIDATE", "PROMOTE", "WATCH", "COMMITTED",
  "ROLLED_BACK", "REJECTED", "HEALTH", "FIRST_WARN", "FIRST_MISS", "DECISION", "CONTAIN", "STOP", "ROUTE", "JOURNAL",
  "CRASH", "RESTART", "RECOVER"];
export const EVIDENCE = ["E-Q", "SIM", "E-H", "E-BOTH"];
export const MAX_POINTS = 2000;
export const CHAIN = ["CHECK", "IMPORT", "STAGE", "START", "VALIDATE", "PROMOTE", "WATCH"];
export const TERMINALS = ["COMMITTED", "ROLLED_BACK", "REJECTED"];

const isNum = (v) => typeof v === "number" && Number.isFinite(v);
const isObj = (v) => v !== null && typeof v === "object" && !Array.isArray(v);

function checkSeries(name, s, errors, valueKeys) {
  if (!isObj(s)) { errors.push(`series.${name} is not an object`); return; }
  if (!Array.isArray(s.t_us)) { errors.push(`series.${name}.t_us missing`); return; }
  const n = s.t_us.length;
  if (n > MAX_POINTS) errors.push(`series.${name} has ${n} points (max ${MAX_POINTS})`);
  for (let i = 0; i < n; i++) {
    if (!isNum(s.t_us[i])) { errors.push(`series.${name}.t_us[${i}] is not a number`); break; }
    if (i && s.t_us[i] < s.t_us[i - 1]) { errors.push(`series.${name}.t_us not sorted at ${i}`); break; }
  }
  for (const k of valueKeys) {
    if (!Array.isArray(s[k])) { errors.push(`series.${name}.${k} missing`); continue; }
    if (s[k].length !== n) errors.push(`series.${name}.${k} has ${s[k].length} values for ${n} times`);
  }
  for (const [k, v] of Object.entries(s)) {
    if (Array.isArray(v) && v.length !== n) errors.push(`series.${name}.${k} length ${v.length} != ${n}`);
  }
}

/** Validate one replay document. Returns {ok, errors[]}. */
export function validateReplay(doc) {
  const errors = [];
  if (!isObj(doc)) return { ok: false, errors: ["not a JSON object"] };
  if (doc.schema !== SCHEMA) errors.push(`schema is ${JSON.stringify(doc.schema)}, expected ${SCHEMA}`);
  const r = doc.run;
  if (!isObj(r)) errors.push("run missing");
  else {
    for (const k of ["run_id", "scenario", "policy", "match_key", "evidence"]) {
      if (typeof r[k] !== "string" || !r[k]) errors.push(`run.${k} missing or empty`);
    }
    if (typeof r.evidence === "string" && !EVIDENCE.includes(r.evidence)) errors.push(`run.evidence ${r.evidence} unknown`);
    if (r.simulated !== undefined && !Array.isArray(r.simulated)) errors.push("run.simulated is not a list");
    if (r.policy && !["ballast", "readiness_only"].includes(r.policy)) errors.push(`run.policy ${r.policy} unknown`);
  }
  if (!Array.isArray(doc.events)) errors.push("events missing");
  else doc.events.forEach((e, i) => {
    if (!isObj(e) || !isNum(e.t_us)) errors.push(`events[${i}].t_us not a number`);
    else if (!EVENT_TYPES.includes(e.type)) errors.push(`events[${i}].type ${e.type} unknown`);
  });
  const s = doc.series;
  if (!isObj(s)) errors.push("series missing");
  else {
    checkSeries("lka", s.lka, errors, ["e2e_us"]);
    if (isObj(s.lka) && (!isNum(s.lka.warn_us) || !isNum(s.lka.deadline_us))) errors.push("series.lka warn_us/deadline_us missing");
    if (s.plant !== undefined) checkSeries("plant", s.plant, errors, ["e_y", "tlc_ms", "delta"]);
    if (s.mirror !== undefined) checkSeries("mirror", s.mirror, errors, ["e2e_us"]);
  }
  const c = doc.counts;
  if (!isObj(c) || !isNum(c.lka_cycles) || !isNum(c.lka_late) || !isNum(c.lka_warn)) errors.push("counts incomplete");
  if (doc.journal_tail !== undefined && !Array.isArray(doc.journal_tail)) errors.push("journal_tail is not a list");
  return { ok: errors.length === 0, errors };
}

/** The A/B rule (plan 4A.5): only runs with the same match_key may be paired. */
export function canPair(a, b) {
  if (!a || !b) return { ok: false, reason: "two runs are needed" };
  const ka = a.run && a.run.match_key, kb = b.run && b.run.match_key;
  if (a.run.run_id === b.run.run_id) return { ok: false, reason: "the same run cannot be paired with itself", keyA: ka, keyB: kb };
  if (!ka || !kb) return { ok: false, reason: "a run has no match_key", keyA: ka, keyB: kb };
  if (ka !== kb) return { ok: false, reason: "match_key differs: the runs are not matched (different starting state, seed, candidate digest, placement, interference or environment)", keyA: ka, keyB: kb };
  return { ok: true, reason: "match_key equal", keyA: ka, keyB: kb };
}

/** Last index i with arr[i] <= t, or -1. */
export function lastAtOrBefore(arr, t) {
  let lo = 0, hi = arr.length - 1, ans = -1;
  while (lo <= hi) {
    const m = (lo + hi) >> 1;
    if (arr[m] <= t) { ans = m; lo = m + 1; } else hi = m - 1;
  }
  return ans;
}

export function duration(doc) {
  let d = 0;
  for (const s of Object.values(doc.series || {})) if (s && s.t_us && s.t_us.length) d = Math.max(d, s.t_us[s.t_us.length - 1]);
  for (const e of doc.events || []) d = Math.max(d, e.t_us);
  for (const w of (doc.run && doc.run.windows) || []) d = Math.max(d, w.t_us);
  return d;
}

/** lka late / warn among the recorded points up to t (every late and warn cycle is kept by the generator). */
export function soFar(doc, t) {
  const s = doc.series.lka;
  let late = 0, warn = 0, n = 0;
  for (let i = 0; i < s.t_us.length && s.t_us[i] <= t; i++) {
    n++;
    const e = s.e2e_us[i];
    if (e === null || e > s.deadline_us) late++;
    else if (e > s.warn_us) warn++;
  }
  if (!s.t_us.length && doc.run.windows) {
    for (const w of doc.run.windows) if (w.fn === 0 && w.t_us <= t) { late += w.late; warn += w.warn; n += w.budget; }
  }
  return { late, warn, points: n };
}

/** Rollout state at t: the last state event (chain or terminal) at or before t. */
export function rolloutState(doc, t) {
  let st = null;
  for (const e of doc.events) if (e.t_us <= t && (CHAIN.includes(e.type) || TERMINALS.includes(e.type))) st = e.type;
  return st;
}

export function supervisorPresent(doc) {
  return (doc.journal_tail && doc.journal_tail.length > 0) || doc.events.some((e) => e.type === "CHECK" || e.type === "DECISION");
}

/** LKA function state from HEALTH events of the actuator gateway. */
export function lkaState(doc, t) {
  let st = null, any = false;
  for (const e of doc.events) {
    if (e.type === "HEALTH" && e.detail && typeof e.detail.signal === "string" && e.detail.signal.startsWith("actuator_gw fn_state")) {
      any = true;
      if (e.t_us <= t) st = e.detail.to;
    }
  }
  return any ? (st || "ACTIVE?") : null;
}

export function laneDeparted(doc, t) {
  return doc.events.some((e) => e.type === "HEALTH" && e.detail && e.detail.what === "lane departure" && e.t_us <= t);
}

/** Candidate container status at t: null (no candidate), "pending", "running", "contained", "stopped". */
export function candidateStatus(doc, t) {
  if (!doc.run.candidate) return null;
  let st = "pending";
  for (const e of doc.events) {
    if (e.t_us > t) continue;
    if (e.type === "START") st = "running";
    if (e.type === "CONTAIN" && st === "running") st = "contained";
    if (e.type === "REJECTED") st = st === "pending" ? "rejected" : "stopped";
    if (e.type === "STOP") {
      const d = e.detail || {};
      const after = d.running_after !== undefined ? String(d.running_after) : d.running !== undefined ? String(d.running) : null;
      if (after === "0") st = "stopped";
      else if (after === null && d.deadline_ms === undefined) st = "stopped"; // a completion record without a flag
      else if (st !== "stopped" && d.deadline_ms !== undefined) st = st === "contained" ? "contained" : "stopping";
    }
  }
  return st;
}

/** Driver HMI message at t, derived only from events: {text, level}. */
export function hmiMessage(doc, t) {
  const st = rolloutState(doc, t);
  const lka = lkaState(doc, t);
  const cand = candidateStatus(doc, t);
  if (st === "ROLLED_BACK") return { text: `Update reverted, previous version ${doc.run.previous || ""} restored`.replace("  ", " "), level: "info" };
  if (st === "REJECTED") return { text: "Update rejected, nothing installed", level: "info" };
  if (laneDeparted(doc, t)) return { text: "Lane departure. Lane Keeping unavailable, take over", level: "critical" };
  if (lka === "UNAVAILABLE") return { text: "Lane Keeping unavailable, take over", level: "critical" };
  if (lka === "DEGRADED") return { text: "Lane Keeping limited", level: "serious" };
  if (st === "COMMITTED") return { text: `Update installed: ${doc.run.candidate}`, level: "info" };
  if (st === "PROMOTE" || st === "WATCH") return { text: `Telematics ${doc.run.candidate} active, previous version kept for rollback`, level: "info" };
  if (cand === "running" || cand === "contained" || (st && !TERMINALS.includes(st))) return { text: "Telematics update installing in background", level: "info" };
  return { text: doc.run.candidate ? "No message" : "No update in this run", level: "quiet" };
}

export function fmtTime(us) {
  if (us === null || us === undefined || !Number.isFinite(us)) return "-";
  const a = Math.abs(us);
  if (a < 1000) return `${Math.round(us)} µs`;
  if (a < 1e6) return `${(us / 1000).toFixed(1)} ms`;
  return `${(us / 1e6).toFixed(2)} s`;
}

/** Time at which each journal record became visible: run.journal_times if present, else the first event carrying that
 *  seq; a record with neither inherits the time of the record before it (records are in order). */
export function journalTimes(doc) {
  const out = {};
  const jt = (doc.run && doc.run.journal_times) || {};
  const bySeq = {};
  for (const e of doc.events || []) if (e.seq !== null && e.seq !== undefined) { const k = String(e.seq); if (bySeq[k] === undefined || e.t_us < bySeq[k]) bySeq[k] = e.t_us; }
  let prev = 0;
  for (const j of doc.journal_tail || []) {
    const k = String(j.seq);
    const t = jt[k] !== undefined ? jt[k] : bySeq[k] !== undefined ? bySeq[k] : prev;
    out[k] = Math.max(t, prev); prev = out[k];
  }
  return out;
}

/** A crash of the supervisor with no RESTART after it (a failed restart attempt). */
export function crashUnrecovered(doc) {
  const c = (doc.events || []).filter((e) => e.type === "CRASH").pop();
  if (!c) return null;
  const restarted = (doc.events || []).some((e) => (e.type === "RESTART" || e.type === "RECOVER") && e.t_us >= c.t_us);
  return restarted ? null : c;
}

/** Outcome as recorded at the end of the run (never inferred beyond the events). */
export function outcomeText(doc) {
  const evs = doc.events || [];
  const term = evs.filter((e) => TERMINALS.includes(e.type)).pop();
  if (term) return term.type;
  if (crashUnrecovered(doc)) return "supervisor killed, not restarted (failed attempt)";
  const st = rolloutState(doc, Infinity);
  if (st === "WATCH" || st === "PROMOTE") return doc.run.policy === "readiness_only" ? "promoted, never aborted (ended in WATCH)" : "promoted, watching (rollback window open at run end)";
  if (!supervisorPresent(doc)) return "no supervisor";
  return st ? `ended in ${st}` : "no rollout state";
}

/** Display label: run.label, else derived from the recorded fields. */
export function runLabel(doc) {
  const r = doc.run;
  if (r.label) return r.label;
  const pol = r.policy === "ballast" ? "Ballast" : "readiness-only";
  const cpu = r.placement_cpu !== null && r.placement_cpu !== undefined ? ` · rc on CPU ${r.placement_cpu}` : "";
  const fail = crashUnrecovered(doc) ? " · FAILED attempt" : "";
  return `${r.scenario} ${pol}${cpu}${fail} · ${r.run_id}`;
}
