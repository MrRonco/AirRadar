// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// flasher.test.mjs -- the install page, headless, against a local static server.
//
// What it proves: the page loads, ESP Web Tools registers and renders its
// button, the CSP is never violated (page, button, and the dialogs ESP Web
// Tools opens), no request leaves the origin, the manifest is served, and the
// hashes the page shows are the hashes of the files it serves.
//
// What it cannot prove: anything about Web Serial. Headless Chromium has no
// serial device, so the install dialog is driven by a fake port that opens and
// then never answers. Whether a real board flashes and boots is HIL item 1 in
// docs/TESTING.md.
//
//   cd tests/web && npm ci && npx playwright install chromium-headless-shell
//   npm test
import { chromium } from "playwright";
import { createServer } from "node:http";
import { readFile } from "node:fs/promises";
import { createHash } from "node:crypto";
import { extname, join, normalize, resolve, sep } from "node:path";
import { fileURLToPath } from "node:url";

const ROOT = resolve(fileURLToPath(new URL("../..", import.meta.url)));
const TYPES = { ".html": "text/html", ".js": "text/javascript", ".css": "text/css",
  ".json": "application/json", ".bin": "application/octet-stream",
  ".sha256": "text/plain", ".svg": "image/svg+xml" };

// Pages serves the repo root, so the page lives at /flasher/ here too.
function serve() {
  const srv = createServer(async (req, res) => {
    const path = normalize(decodeURIComponent(new URL(req.url, "http://x").pathname));
    let file = join(ROOT, path.endsWith("/") ? path + "index.html" : path);
    if (!file.startsWith(ROOT + sep)) { res.writeHead(403).end(); return; }
    try {
      const body = await readFile(file);
      res.writeHead(200, { "Content-Type": TYPES[extname(file)] || "application/octet-stream" });
      res.end(body);
    } catch { res.writeHead(404).end(); }
  });
  return new Promise(ok => srv.listen(0, "127.0.0.1", () => ok(srv)));
}

const failures = [];
const check = (ok, what) => { console.log(`${ok ? "PASS" : "FAIL"}  ${what}`); if (!ok) failures.push(what); };

// A port that opens and then stays silent: enough for ESP Web Tools to build
// and show its install dialog, which is the part with the most styling.
const FAKE_SERIAL = `
  const silentPort = {
    open: async () => {}, close: async () => {}, setSignals: async () => {},
    getInfo: () => ({ usbVendorId: 0x303a, usbProductId: 0x1001 }),
    readable: new ReadableStream({ start() {} }),
    writable: new WritableStream({ write() {} }),
    addEventListener() {}, removeEventListener() {},
  };
  let pick = 0;
  Object.defineProperty(navigator, "serial", { configurable: true, value: {
    requestPort: async () => {
      if (pick++ === 0) throw new DOMException("No port selected", "NotFoundError");
      return silentPort;
    },
    getPorts: async () => [], addEventListener() {}, removeEventListener() {},
  }});
`;

async function main() {
  const srv = await serve();
  const origin = `http://127.0.0.1:${srv.address().port}`;
  const browser = await chromium.launch();
  const page = await browser.newPage();
  const offOrigin = [], errors = [], failed = [];
  page.on("request", r => { if (!r.url().startsWith(origin) && !r.url().startsWith("data:")) offOrigin.push(r.url()); });
  page.on("requestfailed", r => failed.push(r.url()));
  page.on("pageerror", e => errors.push(String(e)));
  // The fake port never answers, so ESP Web Tools logging that Improv was not
  // detected is the expected outcome, not a fault; anything else is.
  const EXPECTED = /^Improv initialization failed\. Error: Improv Wi-Fi Serial not detected/;
  page.on("console", m => { if (m.type() === "error" && !EXPECTED.test(m.text())) errors.push(m.text()); });
  await page.addInitScript(`window.__csp = [];
    document.addEventListener("securitypolicyviolation",
      e => window.__csp.push(e.violatedDirective + " " + e.blockedURI));
    ${FAKE_SERIAL}`);
  // Off-origin requests are recorded and then refused, so a regression shows
  // up as a failure here rather than as a silent fetch from the internet.
  await page.route(u => !u.href.startsWith(origin), r => r.abort());

  const manifest = page.waitForResponse(r => r.url().endsWith("/manifest.json"), { timeout: 5000 }).catch(() => null);
  await page.goto(`${origin}/flasher/`);
  const defined = await page.waitForFunction(() => customElements.get("esp-web-install-button"), null, { timeout: 5000 }).then(() => true, () => false);
  check(defined, "esp-web-install-button is defined");
  if (!defined) {
    check(offOrigin.length === 0, `no request leaves the origin${offOrigin.length ? ": " + offOrigin.join(", ") : ""}`);
    await browser.close(); srv.close();
    console.log(`\n${failures.length} FAILED`);
    process.exit(1);
  }
  const btn = page.locator("esp-web-install-button button[slot=activate]");
  check(await btn.isVisible(), "the Connect & Install button renders");
  check(await page.locator(".wipe").isVisible(), "the erase warning is on the page");

  for (const [file, id] of [["airradar-merged.bin", "sha-merged"], ["airradar-ota.bin", "sha-ota"]]) {
    const want = createHash("sha256").update(await readFile(join(ROOT, "flasher", file))).digest("hex");
    await page.waitForFunction(i => /^[0-9a-f]{64}$/.test(document.getElementById(i).textContent), id, { timeout: 5000 }).catch(() => {});
    check((await page.locator(`#${id}`).textContent()) === want, `the page shows the SHA-256 of ${file}`);
  }

  // First click: the user cancels the port picker -> "no port picked" dialog.
  await btn.click();
  const noPort = await page.waitForFunction(() => document.querySelector("ewt-no-port-picked-dialog"), null, { timeout: 5000 }).then(() => true, () => false);
  check(noPort, "cancelling the port picker opens ESP Web Tools' help dialog");
  await page.evaluate(() => document.querySelector("ewt-no-port-picked-dialog")?.remove());

  // Second click: a (silent) port -> the install dialog, which fetches the manifest.
  await btn.click();
  const dialog = await page.waitForFunction(() => document.querySelector("ewt-install-dialog"), null, { timeout: 5000 }).then(() => true, () => false);
  check(dialog, "picking a port opens the install dialog");
  const m = await manifest;
  check(m !== null && m.status() === 200, "manifest.json is fetched from the page's origin with 200");
  await page.waitForTimeout(1500);       // let the dialog finish rendering its first state

  const csp = await page.evaluate(() => window.__csp);
  check(csp.length === 0, `no CSP violations${csp.length ? ": " + csp.join("; ") : ""}`);
  check(offOrigin.length === 0, `no request leaves the origin${offOrigin.length ? ": " + offOrigin.join(", ") : ""}`);
  const realFailed = failed.filter(u => u.startsWith(origin));
  check(realFailed.length === 0, `no same-origin request failed${realFailed.length ? ": " + realFailed.join(", ") : ""}`);
  check(errors.length === 0, `no console or page errors${errors.length ? ": " + errors.join(" | ") : ""}`);

  await browser.close();
  srv.close();
  console.log(failures.length ? `\n${failures.length} FAILED` : "\nall passed");
  process.exit(failures.length ? 1 : 0);
}

main().catch(e => { console.error(e); process.exit(2); });
