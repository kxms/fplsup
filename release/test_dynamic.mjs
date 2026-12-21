// Run with playwright-core available. Use a temporary localhost origin for Web Crypto.
import assert from "node:assert/strict";
import {createServer} from "node:http";
import {execFileSync} from "node:child_process";
import {tmpdir} from "node:os";
import {readFile, mkdtemp, rm} from "node:fs/promises";
import {resolve, sep} from "node:path";
import {chromium} from "playwright-core";

const root = resolve(process.argv[2]);
const manifest = JSON.parse((await readFile(root + "/packages.js", "utf8"))
  .split("\n")[0].split(" = ")[1].replace(/;$/, ""));
assert.equal(Object.keys(manifest).length, 240);
assert.equal(new Set(Object.values(manifest).map(p => p.file)).size, 240);
const saved = await mkdtemp(resolve(tmpdir(), "card-downloads-"));
const requests = [];
let corrupt = true;
const server = createServer(async (req, res) => {
  const path = resolve(root, "." + req.url.split("?")[0]);
  if (!path.startsWith(root + sep)) return res.writeHead(403).end();
  try {
    const bytes = await readFile(path);
    if (path.endsWith(".deflate")) {
      requests.push(path);
      if (corrupt) { bytes[0] ^= 1; corrupt = false; }
    }
    const type = path.endsWith(".js") ? "text/javascript" : path.endsWith(".html") ?
      "text/html" : path.endsWith(".css") ? "text/css" : "application/octet-stream";
    res.writeHead(200, {"Content-Type": type}).end(bytes);
  } catch { res.writeHead(404).end(); }
});
await new Promise(done => server.listen(0, "127.0.0.1", done));
let browser;
try {
  browser = await chromium.launch({channel: "chrome"});
  const page = await browser.newPage({acceptDownloads: true});
  page.setDefaultTimeout(5000);
  const errors = [];
  const downloads = [];
  page.on("pageerror", e => errors.push(e.message));
  page.on("download", d => downloads.push(d.suggestedFilename()));
  await page.goto("http://127.0.0.1:" + server.address().port + "/index.html");
  assert.equal(requests.length, 0);
  await page.click("#download");
  await page.waitForSelector('[role=status]:has-text("失败")');
  assert.equal(downloads.length, 0);
  await page.click('[data-lang=en]');
  const download = async () => {
    // Stay below Chromium’s burst limit of ten downloads per second.
    await page.waitForTimeout(125);
    const result = page.waitForEvent("download");
    await page.click("#download");
    return await result;
  };
  await (await download()).delete();
  await page.evaluate(() => {
    document.querySelector("#download").click();
    document.querySelector("[name=flip]").click();
  });
  await page.waitForTimeout(150);
  assert.equal(downloads.length, 1);
  await page.evaluate(() => {
    document.querySelector("[name=instant]").click();
    document.querySelector("[name=fast]").click();
  });
  assert.equal(await page.getAttribute("#download", "href"), null);
  for (const [key, pkg] of Object.entries(manifest)) {
    await page.evaluate(key => {
      const fields = document.querySelector("#composer").elements;
      function set(name, value) {
        if (fields[name].checked !== value) fields[name].click();
      }
      set("hdr", false); set("hybrid", false);
      const photo = key.startsWith("photo-");
      const mode = key.split("-")[photo ? 1 : 0];
      set("instant", mode !== "fast"); set("fast", mode !== "instant");
      set("lut", key.includes("-lut-") && !key.includes("adjustments"));
      set("lut_adjustments", key.includes("adjustments"));
      for (const name of ["desqueeze", "zoom", "flip"]) set(name, key.split("-").includes(name));
      set("developer", key.endsWith("-dev"));
      set("hdr", photo && mode !== "hybrid");
      set("hybrid", photo && mode !== "hdr");
    }, key);
    assert.equal(await page.textContent("#file-name"), pkg.file, key);
    const d = await download();
    assert.equal(d.suggestedFilename(), pkg.file);
    await d.saveAs(resolve(saved, pkg.file));
    await d.delete();
  }
  assert.equal(downloads.length, Object.keys(manifest).length + 1);
  assert.equal(requests.length, new Set(requests).size + 1);
  assert.deepEqual(errors, []);
  execFileSync("python3", [resolve(process.argv[3] || "release/verify_downloads.py"), root, saved],
               {stdio: "inherit"});
  console.log("PASS", downloads.length - 1, "browser downloads", requests.length,
              "component requests including one retry");
} finally {
  if (saved) await rm(saved, {recursive: true, force: true});
  await browser?.close();
  server.close();
}
