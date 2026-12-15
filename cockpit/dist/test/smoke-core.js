// cockpit/test/smoke-core.js: the one smoke test (schema loader + match_key rule + presentation derivations), shared by
// smoke.mjs (node) and smoke.html (browser). run(entries, files) -> {pass, lines[]}; entries = [{file, doc}] as bundled by
// cockpit/build.py; files (optional) = {"index.html": text, "style.css": text, "src/app.js": text} for the static checks.
import { validateReplay, canPair, soFar, duration, TERMINALS } from "../src/schema.js";
import { IDENTITY, identity, panelName, roadEdges, offRoad, offsetText, storyLine, legendLine, runTitle, provenance,
  steerDetails, phaseOf, decisionEv, LAYOUT, verdict, RUN_INFO, slowWindows, slowAt, SLOWMO } from "../src/derive.js";

export function run(entries, files) {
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
  presentation(check, docs);
  if (files) staticChecks(check, files);
  lines.push(pass ? "SMOKE PASS" : "SMOKE FAIL");
  return { pass, lines };
}

/** Display-layer checks (PROMPT 32): A/B identity, off-road threshold, title, legend, story line, provenance. */
function presentation(check, docs) {
  const STATUS = ["#2fcf5a", "#ffc233", "#ff9a5c", "#ff4d4f"];
  const A = IDENTITY.ballast, B = IDENTITY.readiness_only;
  check(!STATUS.includes(A.color.toLowerCase()) && !STATUS.includes(B.color.toLowerCase()) && A.color !== B.color, "identity colours differ from each other and from the green/amber/red status colours");
  // PROMPT 33 D2: both outlines solid (no dotted or dashed chrome); A and B differ by colour, badge shape, name and plate
  check(A.badge !== B.badge && A.name !== B.name && A.plate === "BALLAST" && B.plate === "READINESS-ONLY", "A and B differ by badge shape, name and plate");
  check(A.line === "solid" && B.line === "solid", "A and B outlines are both solid (same weight and layout)");
  check(A.role === "Ballast: judges the update by steering-loop timing" && B.role === "readiness-only (baseline): judges the update by container readiness", "role lines as specified");
  const live = docs.filter((d) => d.run.evidence === "E-Q" && d.run.road && d.series.plant && d.series.plant.t_us.length);
  // off-road threshold comes from run.road.departure_m (+ display geometry), never a typed number
  for (const d of live.slice(0, 1)) {
    const e = roadEdges(d.run.road);
    check(!offRoad(d.run.road.departure_m, d.run.road) && !offRoad(-d.run.road.departure_m, d.run.road), `${d.run.run_id}: the lane line (±departure_m) is not "off the road"`);
    check(offRoad(e.left + 0.01, d.run.road) && offRoad(e.right - 0.01, d.run.road) && !offRoad(e.left - 0.01, d.run.road), `${d.run.run_id}: off the road exactly past the drawn road edges (${e.right.toFixed(2)}, ${e.left.toFixed(2)})`);
    check(offsetText(0.5, d.run.road) === "+0.50 m" && offsetText(e.right - 1, d.run.road) === "off the road", "offset text: metres on the road, \"off the road\" beyond it");
  }
  for (const d of live) {
    const big = d.series.plant.e_y.reduce((m, x) => Math.max(m, Math.abs(x)), 0);
    if (big > roadEdges(d.run.road).left) check(d.series.plant.e_y.some((x) => offsetText(x, d.run.road) === "off the road"), `${d.run.run_id}: large offsets (max ${big.toFixed(2)} m) are shown as "off the road"`);
  }
  check(offRoad(5, null) === false && offRoad(NaN, { departure_m: 0.85 }) === false, "offRoad refuses missing road data (negative)");
  // PROMPT 33 D5: slow motion is display pace only, derived from series.plant and run.road; runs that keep the lane get none
  for (const d of live) {
    const W = slowWindows(d), big = d.series.plant.e_y.some((x) => Math.abs(x) >= d.run.road.departure_m);
    if (!big) { check(W.length === 0, `${d.run.run_id}: no slow motion (the car keeps its lane)`); continue; }
    const dr = W[0], screen = dr ? (dr.t1 - dr.t0) / 1e6 / dr.pace : 0;
    check(!!dr && dr.what.includes("lane line") && dr.pace > 0 && dr.pace < 1 && screen >= 5 - 1e-6,
      `${d.run.run_id}: drift-to-lane-line slow motion ${dr ? (dr.t0 / 1e6).toFixed(2) + "-" + (dr.t1 / 1e6).toFixed(2) + " s at " + dr.pace.toFixed(3) + "x = " + screen.toFixed(1) + " s on screen" : "missing"}`);
    check(slowAt(W, dr.t0 - 1) === null && slowAt(W, dr.t0) === dr, `${d.run.run_id}: slow motion starts exactly at the first visible drift`);
  }
  check(slowWindows({ series: {}, run: {}, events: [] }).length === 0, "slow motion refuses a run without plant data (negative)");
  // PROMPT 33 D3: every tab R1-R6 has a short name and a one-line description; no typed numbers other than CPU ids
  for (const k of ["R1", "R2", "R3", "R4", "R5", "R6"]) {
    const it = RUN_INFO[k];
    check(!!it && it.name.split(" ").length <= 4 && it.line.length > 20 && !/\d/.test(it.line.replace(/CPU \d/g, "")) && !/\d/.test(it.name.replace(/CPU \d/g, "")), `${k} tab: "${it ? it.name : "missing"}"`);
  }
  const words = Object.values(RUN_INFO).map((x) => x.name + " " + x.line).concat(Object.values(IDENTITY).map((x) => x.role)).join(" ");
  check(!/\b(just|unfortunately|sorry|we could not|no hardware)\b/i.test(words) && !/\bonly\b/i.test(words.replace(/readiness-only/gi, "")), "run labels and role lines: no banned or apologetic words");
  // A/B pair (R1): title, legend, story line phases
  const r1 = docs.filter((d) => d.run.scenario === "R1" && d.run.evidence === "E-Q" && !(d.run.tags || []).length);
  const a = r1.find((d) => d.run.policy === "ballast"), b = a && r1.find((d) => d.run.policy === "readiness_only" && canPair(a, d).ok);
  if (a && b) {
    const pair = [a, b], slots = ["A", "B"];
    check(legendLine(pair) === "A and B run the same update on the same core. Only the update policy differs.", "R1 legend line");
    check(legendLine([a]) === "" , "no legend line for a single run (negative)");
    const t = runTitle(pair, slots);
    check(t.includes(a.run.candidate) && t.includes(verdict(a, Infinity).word) && t.includes(verdict(b, Infinity).word), `R1 title names the update and both outcomes: ${t}`);
    check(panelName(a, "A") === "A  Ballast" && panelName(b, "B") === "B  Readiness-only", "panel names \"A  Ballast\" and \"B  Readiness-only\"");
    const s0 = storyLine(pair, 0, slots);
    check(/^Steering loop lka_steer runs alone/.test(s0) && s0.includes(`${a.series.lka.deadline_us} µs`), `story line at t=0: ${s0}`);
    const dec = decisionEv(a);
    const sd = storyLine(pair, dec.t_us, slots);
    check(sd.includes("decides to roll back") && sd.includes(dec.detail.reason), `story line at the decision: ${sd}`);
    const end = Math.max(duration(a), duration(b)), se = storyLine(pair, end, slots);
    check(se.includes("ROLLED BACK") && se.includes("promoted the update with"), `story line at the end: ${se}`);
    check(storyLine(pair, dec.t_us, slots) === sd, "story line is deterministic");
    const ph = [0, dec.t_us, end].map((t) => phaseOf(a, t));
    check(ph[0] === "alone" && ph[1] === "decision" && ph[2] === "outcome", `phases of A: ${ph.join(" > ")}`);
    const all = [s0, sd, se, t].join(" ");
    check(!/\bnot\b[^.]*\b(it is|it's)\b/i.test(all) && !/prevention|sorry|unfortunately/i.test(all), "story wording: no \"not X, it is Y\", no apologetic phrases");
  } else check(false, "R1 matched pair (Ballast, readiness-only) present");
  for (const d of docs) {
    const p = provenance(d);
    check(d.run.evidence === "SIM" ? p.text === "Host simulator (SIM)" : p.text === "Recorded on QNX 8.0.5 (guest, QEMU)", `${d.run.run_id}: provenance chip "${p.text}" from run.evidence ${d.run.evidence}`);
  }
  const any = docs.find((d) => d.series.lka.t_us.length);
  if (any) { const st = steerDetails(any); check(st.runmask === "0x" + (1 << LAYOUT.lka_steer.cpu).toString(16) && st.deadline === `${any.series.lka.deadline_us} µs`, `steering details from LAYOUT and series.lka: ${st.task} ${st.policy} ${st.prio} CPU ${st.cpu} runmask ${st.runmask}`); }
}

/** Static checks of the shipped page: stage, controls, Details panel, fonts >= 14 px, no absolute URLs. */
function staticChecks(check, f) {
  const html = f["index.html"] || "", css = f["style.css"] || "", js = f["src/app.js"] || "";
  check(/export const DESIGN_W = (\d+), DESIGN_H = (\d+)/.test(js), `design stage constant present (${(js.match(/DESIGN_W = (\d+), DESIGN_H = (\d+)/) || []).slice(1).join("x")})`);
  // PROMPT 33 D1: scale = min(innerWidth/W, H/H0) (H = window height below the narrow-window line); the stage is innerWidth/scale x
  // H/scale design px (at least W x H0), so it fills the window without bars
  check(/transform = `translate\(\$\{x\}px, \$\{y\}px\) scale\(\$\{SCALE\}\)`/.test(js) && /Math\.min\(innerWidth \/ DESIGN_W, H \/ DESIGN_H\)/.test(js)
    && /STAGE_W = Math\.max\(DESIGN_W, innerWidth \/ SCALE\)/.test(js) && /STAGE_H = Math\.max\(DESIGN_H, H \/ SCALE\)/.test(js), "full-window stage: scale = min(innerWidth/W, H/H0), stage size = window / scale (at least the design size)");
  check(!/dashed|dotted/.test(css) && !/setLineDash\(id\.line/.test(js), "no dotted or dashed chrome (CSS, car plate and stripe)");
  const defaults = ["play", "speed", "scrub", "helpBtn", "sumBtn", "detBtn"];
  const tr = (html.match(/<div id="transport">([\s\S]*?)<\/div>\s*<div id="loaderr">/) || [])[1] || "";
  const trIds = [...tr.matchAll(/<(?:button|select|input)[^>]*id="([^"]+)"/g)].map((m) => m[1]);
  check(JSON.stringify(trIds) === JSON.stringify(defaults), `first-view transport controls: ${trIds.join(", ")}`);
  const det = (html.match(/<aside id="details" hidden[\s\S]*?<\/aside>/) || [""])[0];
  check(!!det, "Details panel present and hidden by default");
  for (const id of ["prev", "next", "storyBtn", "presentBtn", "runchips", "selA", "selB", "zFit", "zSame", "zFull", "qnxinfo"]) check(det.includes(`id="${id}"`), `Details panel holds #${id}`);
  const small = [...css.matchAll(/font(?:-size)?:[^;}]*?\b(\d+(?:\.\d+)?)px/g)].map((m) => +m[1]).filter((n) => n < 14);
  check(small.length === 0, `every CSS font is at least 14 px (design units)${small.length ? ": " + small.join(", ") : ""}`);
  const canv = [...js.matchAll(/"(?:\d+ )?(\d+)px system-ui"/g)].map((m) => +m[1]).filter((n) => n < 14);
  check(canv.length === 0, `every canvas font is at least 14 px${canv.length ? ": " + canv.join(", ") : ""}`);
  const abs = [html, css, js].join("\n").match(/https?:\/\/[^\s"')]+/g) || [];
  check(abs.length === 0, `no absolute URLs in the Cockpit code${abs.length ? ": " + abs.join(" ") : ""}`);
  check(!/no plant data in this run/.test(js), "Simulator view: plain description instead of \"no plant data\"");
  check(/Simulator \(SIM\)/.test(js) && /Host simulator: replays the decision logic; steering and car views come from the QNX runs R1 to R6/.test(js), "Simulator tab label and tooltip");
  // PROMPT 33 D6/D7: wording and controls
  check(/"Each row is zoomed to its own events\."/.test(js) && !/tracks use different time scales/.test(js), "events header: \"Each row is zoomed to its own events.\"");
  check(/time to lane crossing/.test(js) && !/"TLC"/.test(js) && /no steering command/.test(js) && !/"no cmd"/.test(js) && /steering angle/.test(js), "jargon: time to lane crossing, no steering command, steering angle");
  check(/Space = play/.test(html) && /"Replay"/.test(js), "Play hint and Replay label");
  check(/<div id="narrow" hidden>Best viewed in a laptop or desktop window<\/div>/.test(html) && /NARROW_W = 1100/.test(js), "narrow-window line (1100 px, touch-only)");
}
