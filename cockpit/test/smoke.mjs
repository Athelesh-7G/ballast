// node cockpit/test/smoke.mjs [REPO]: run the smoke test on replay/fixtures and replay/runs (exit 0 pass, 1 fail).
import { readFileSync, readdirSync, existsSync } from "node:fs";
import { join, dirname, resolve } from "node:path";
import { fileURLToPath } from "node:url";
import { run } from "./smoke-core.js";

const repo = resolve(process.argv[2] || join(dirname(fileURLToPath(import.meta.url)), "..", ".."));
const entries = [];
for (const src of ["fixtures", "runs"]) {
  const d = join(repo, "replay", src);
  if (!existsSync(d)) continue;
  for (const f of readdirSync(d).filter((x) => x.endsWith(".json")).sort()) entries.push({ file: `${src}/${f}`, doc: JSON.parse(readFileSync(join(d, f), "utf8")) });
}
const files = {};
for (const f of ["index.html", "style.css", "src/app.js"]) files[f] = readFileSync(join(repo, "cockpit", f), "utf8");
const r = run(entries, files);
console.log(r.lines.join("\n"));
process.exit(r.pass ? 0 : 1);
