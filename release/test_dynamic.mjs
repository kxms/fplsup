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
  assert.equal(await page.getAttribute("#guide", "href"), "../../#zh/index");
  assert.deepEqual(await page.locator(".manual-links a[download]").evaluateAll(
    links => links.map(link => link.getAttribute("href"))), ["fpLSup-zh.pdf", "fpLSup-en.pdf"]);
  assert.equal(requests.length, 0);
  await page.click("#download");
  await page.waitForSelector('[role=status]:has-text("失败")');
  assert.equal(downloads.length, 0);
  await page.click('[data-lang=en]');
  assert.equal(await page.getAttribute("#guide", "href"), "../../#en/index");
  assert.equal(await page.textContent("#guide"), "Online guide");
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
  console.log("PASS 240 base package downloads and retry");
  const regular = ["crop", "eyefocus", "camerainfo"];
  const options = [...regular, "flicker", "autofocus", "grain", "monofilter", "halation", "doubleexp", "highlight", "trapfocus"];
  const choose = async names => page.evaluate(names => {
    for (const input of document.querySelectorAll("input[data-addon]"))
      if (input.checked !== names.includes(input.name)) input.click();
  }, names);
  await page.reload();
  assert.deepEqual(await page.locator("#regular-modules input").evaluateAll(nodes => nodes.map(n => n.name)), regular);
  assert.equal(await page.locator("#testing [name=trapfocus]").count(), 1);
  assert.equal(await page.locator("#testing input").count(), 8);
  assert.equal(await page.locator("[data-addon]:checked").count(), 0);
  assert.equal(await page.locator("#testing a").count(), 8);
  await page.click("[name=lut]");
  await choose(["crop"]);
  assert(await page.isChecked("[name=lut]"));
  await choose([]);
  assert(!await page.isChecked("[name=lut]"));
  await page.click("[name=lut]");
  const cases = [];
  async function modules(names, key) {
    await choose(names);
    const d = await download();
    assert.equal(d.suggestedFilename(), await page.textContent("#file-name"));
    const filename = d.suggestedFilename();
    assert.equal(filename.includes("-test-"), names.some(x => !regular.includes(x)));
    await d.saveAs(resolve(saved, filename));
    await d.delete();
    cases.push({filename, names, key});
  }
  await choose(["crop"]);
  corrupt = true;
  const before = downloads.length;
  await page.click("#download");
  await page.waitForSelector('[role=status]:has-text("失败")');
  assert.equal(downloads.length, before);
  for (const name of options) await modules([name], "both-lut-none");
  await page.click('[data-lang=en]');
  assert.equal(await page.textContent('#testing legend'), 'Testing');
  for (const name of ["lut_adjustments","hdr","hybrid","flip","zoom","desqueeze"])
    await page.click("[name=" + name + "]");
  await choose(options);
  const all = "photo-both-lut-adjustments-desqueeze-zoom-flip";
  assert(await page.isHidden("#capacity"));
  await modules(regular, all);
  await modules(options, all);
  // The public catalogue offers 16 modules. Exercise both limits with
  // temporary descriptors only, without downloading synthetic packages.
  const overflow = await page.evaluate(([key, names]) => {
    if (window.FPL_FEATURE_LIMIT !== 32) throw new Error("Unexpected module limit");
    const form = document.querySelector("#composer");
    const extra = [];
    for (let i = 0; i < 20; i++) {
      const el = document.createElement("input");
      el.type = "checkbox";
      el.name = "fixture" + i;
      el.dataset.addon = "";
      el.hidden = true;
      window.FPL_ADDONS[el.name] = {files: [[
        "SD/fpSup/" + el.name + ".BIN", "fixture", 0, 1, "fixture", 1
      ]]};
      form.append(el);
      extra.push(el);
    }
    const check = count => {
      extra.forEach((el, i) => el.checked = i < count);
      form.dispatchEvent(new Event("change", {bubbles: true}));
      let assembled = true;
      try {
        window.withModules(window.FPL_PACKAGES[key], names.concat(extra.slice(0,count).map(el=>el.name)));
      } catch (err) {
        if (err.message !== "Invalid module selection") throw err;
        assembled = false;
      }
      return [document.querySelector("#capacity").hidden,
              document.querySelector("#download").hasAttribute("href"), assembled];
    };
    const remaining = window.FPL_FEATURE_LIMIT - names.length - 5;
    const result = [check(remaining), check(remaining + 1)];
    for (const el of extra) { delete window.FPL_ADDONS[el.name]; el.remove(); }
    form.dispatchEvent(new Event("change", {bubbles: true}));
    return result;
  }, [all, options]);
  assert.deepEqual(overflow, [[true,true,true], [false,false,false]]);
  console.log("PASS 32/33 feature boundary in form and ZIP assembler");
  await modules(options.slice(0,-1), "photo-both-lut-adjustments-desqueeze-zoom-flip");
  await page.click("[name=desqueeze]");
  await modules(options, "photo-both-lut-adjustments-zoom-flip");
  await modules(["crop"], "photo-both-lut-adjustments-zoom-flip");
  await page.setViewportSize({width: 390, height: 844});
  assert(await page.evaluate(() => document.documentElement.scrollWidth <= innerWidth));
  execFileSync("python3", [resolve(process.argv[3] || "release/verify_downloads.py"), root, saved,
                            JSON.stringify(cases)], {stdio: "inherit"});
  assert.deepEqual(errors, []);
} finally {
  if (saved) await rm(saved, {recursive: true, force: true});
  await browser?.close();
  server.close();
}
