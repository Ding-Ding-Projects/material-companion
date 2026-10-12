import { readFile, readdir } from "node:fs/promises";
import path from "node:path";
import { fileURLToPath } from "node:url";
import assert from "node:assert/strict";
import { createHash } from "node:crypto";
const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");
const data = JSON.parse(
  await readFile(path.join(root, "website/src/generated/content.json"), "utf8"),
);
const paths = [];
async function walk(p) {
  for (const e of await readdir(path.join(root, p), { withFileTypes: true })) {
    const f = p + "/" + e.name;
    if (e.isDirectory()) await walk(f);
    else if (f.endsWith(".md")) paths.push(f);
  }
}
await walk("docs");
assert.deepEqual(
  data.articles.map((a) => a.source).sort(),
  paths.sort(),
  "Article inventory must match every current Markdown article.",
);
for (const a of data.articles) {
  const raw = await readFile(path.join(root, a.source), "utf8");
  assert.equal(a.markdown, raw);
  assert.equal(a.sha256, createHash("sha256").update(raw).digest("hex"));
}
const index = await readFile(
  path.join(root, "website/dist/index.html"),
  "utf8",
);
assert(!/https?:\/\//.test(index), "No remote bootstrap dependency.");
assert(index.includes("companion-docs"));
assert.equal(data.wiki.state, "inventory-unverified");
const assets = await readdir(path.join(root, "website/dist/assets"));
assert(assets.some((a) => a.endsWith(".js")));
assert(assets.some((a) => a.endsWith(".css")));
console.log(
  `PASS website inventory: ${paths.length} complete articles; offline bootstrap assets; explicit unverified wiki.`,
);
