// cockpit/test/smoke-core.js: the one smoke test (schema loader + match_key rule), shared by smoke.mjs (node) and
// smoke.html (browser). run(entries) -> {pass, lines[]}; entries = [{file, doc}] as bundled by cockpit/build.py.
import { validateReplay, canPair, soFar, duration } from "../src/schema.js";

export function run(entries) {
  const lines = [];
  let pass = true;
  const check = (cond, msg) => { lines.push((cond ? "PASS " : "FAIL ") + msg); if (!cond) pass = false; };
  check(entries.length >= 1, `at least one replay bundled (${entries.length})`);
  const byId = {};
  for (const { file, doc } of entries) {
    const v = validateReplay(doc);
    check(v.ok, `${file} validates${v.ok ? "" : ": " + v.errors.join("; ")}`);
    if (!v.ok) continue;
    byId[doc.run.run_id] = doc;
    // every late and warn cycle is kept: the counts over the series equal doc.counts
    const sf = soFar(doc, duration(doc));
    if (doc.series.lka.t_us.length) {
      check(sf.late === doc.counts.lka_late && sf.warn === doc.counts.lka_warn,
        `${file}: series late/warn ${sf.late}/${sf.warn} == counts ${doc.counts.lka_late}/${doc.counts.lka_warn}`);
    }
  }
  // negative: broken documents are refused
  const any = entries.find((e) => validateReplay(e.doc).ok);
  if (any) {
    const bad1 = JSON.parse(JSON.stringify(any.doc)); delete bad1.run.match_key;
    check(!validateReplay(bad1).ok, "a run without match_key is refused");
    const bad2 = JSON.parse(JSON.stringify(any.doc)); bad2.series.lka.t_us = Array.from({ length: 2001 }, (_, i) => i); bad2.series.lka.e2e_us = bad2.series.lka.t_us.slice();
    check(!validateReplay(bad2).ok, "a series with 2001 points is refused");
    const bad3 = JSON.parse(JSON.stringify(any.doc)); bad3.events.push({ t_us: 1, type: "MAGIC", detail: {} });
    check(!validateReplay(bad3).ok, "an unknown event type is refused");
    const bad4 = JSON.parse(JSON.stringify(any.doc)); bad4.schema = "ballast-replay/0";
    check(!validateReplay(bad4).ok, "a wrong schema string is refused");
  }
  // match_key rule
  const docs = Object.values(byId);
  for (let i = 0; i < docs.length; i++) for (let j = i + 1; j < docs.length; j++) {
    const a = docs[i], b = docs[j], p = canPair(a, b);
    check(p.ok === (a.run.match_key === b.run.match_key), `pair ${a.run.run_id} / ${b.run.run_id}: ${p.ok ? "paired" : "refused"} (${p.reason.split(":")[0]})`);
  }
  const c0 = docs.find((d) => d.run.condition === "C0"), c2 = docs.find((d) => d.run.condition === "C2");
  if (c0 && c2) check(!canPair(c0, c2).ok, "pilot C0 and C2 are refused (not a matched pair)");
  const sf = docs.find((d) => d.run.evidence === "SIM" && d.run.policy === "ballast");
  const sr = docs.find((d) => d.run.evidence === "SIM" && d.run.policy === "readiness_only" && sf && d.run.match_key === sf.run.match_key);
  if (sf) check(!!sr && canPair(sf, sr).ok, "simulator Ballast / readiness-only of one scenario and seed are paired");
  if (docs[0]) check(!canPair(docs[0], docs[0]).ok, "a run is not paired with itself");
  const tamper = docs[0] && JSON.parse(JSON.stringify(docs[0]));
  if (tamper) { tamper.run.run_id += "-copy"; tamper.run.match_key = "0".repeat(64); check(!canPair(docs[0], tamper).ok, "a different match_key is refused"); }
  lines.push(pass ? "SMOKE PASS" : "SMOKE FAIL");
  return { pass, lines };
}
