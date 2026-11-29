// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// flasher_states.test.mjs -- the install page in the states flasher.test.mjs
// does not reach: a browser with no Web Serial, a page that is not a secure
// context, and the page loaded inside a frame.
//
// ESP Web Tools picks the slot itself (vendor install-button.js:
// `isSupported = "serial" in navigator`, `isAllowed = window.isSecureContext`),
// so the test sets up those two facts and checks what a visitor can SEE.
import { chromium } from "playwright";
import { readFile } from "node:fs/promises";
import { ROOT, serve, reporter } from "./harness.mjs";

const { failures, check } = reporter();

const NO_SERIAL = `delete Navigator.prototype.serial; try { delete navigator.serial; } catch {}`;
const NOT_SECURE = `Object.defineProperty(window, "isSecureContext", { value: false, configurable: true });`;

async function visibleMessage(browser, origin, init, slot, width) {
  const ctx = await browser.newContext({ viewport: { width, height: 800 } });
  const page = await ctx.newPage();
  await page.addInitScript(init);
  await page.goto(`${origin}/flasher/`);
  await page.waitForFunction(() => customElements.get("esp-web-install-button"), null, { timeout: 5000 });
  const loc = page.locator(`esp-web-install-button [slot=${slot}]`);
  await page.waitForTimeout(300);
  const box = await loc.boundingBox();
  const visible = await loc.isVisible();
  const text = ((await loc.textContent()) || "").trim();
  await ctx.close();
  return { visible, text, box };
}

// X9: the page's own CSP cannot carry frame-ancestors (a meta tag cannot), so
// the page checks for itself. A framed load must leave nothing to click.
async function framed(browser, origin) {
  const ctx = await browser.newContext();
  const page = await ctx.newPage();
  await page.goto(`${origin}/__frame.html`);
  const frame = page.frames().find(f => f.url().endsWith("/flasher/"));
  await frame.waitForLoadState("load");
  await page.waitForTimeout(500);
  const state = await frame.evaluate(() => ({
    button: document.querySelectorAll("esp-web-install-button, button").length,
    text: document.body ? document.body.innerText.trim() : "",
  }));
  await ctx.close();
  return state;
}

// X9: a request from the page carries no Referer.
async function referers(browser, origin) {
  const ctx = await browser.newContext();
  const page = await ctx.newPage();
  const seen = [];
  page.on("request", r => { if (r.url().startsWith(origin)) seen.push([r.url(), r.headers()["referer"]]); });
  await page.goto(`${origin}/flasher/`);
  await page.waitForFunction(() => /^[0-9a-f]{64}$/.test(document.getElementById("sha-ota").textContent), null, { timeout: 5000 });
  await ctx.close();
  return seen.filter(([, ref]) => ref);
}

// L1: before the element is upgraded (script off, or not yet run) the slots
// must not show, or both red messages sit beside a dead button.
async function beforeUpgrade(browser, origin, jsOn) {
  const ctx = await browser.newContext({ javaScriptEnabled: jsOn });
  const page = await ctx.newPage();
  if (jsOn) await page.route(/install-button\.js/, r => r.abort());
  await page.goto(`${origin}/flasher/`);
  await page.waitForTimeout(500);
  const shown = await page.locator("esp-web-install-button .unsupported").evaluateAll(els => els.filter(e => e.offsetHeight > 0).length);
  await ctx.close();
  return shown;
}

// L2: the frame check relies on hashes.js running before the install button's
// script, so the button element is gone before it is defined. The probe counts
// attachShadow calls on esp-web-install-button, which ESP Web Tools makes the
// moment an element in the document is upgraded. A copy with the two script
// tags swapped proves the probe can see it.
const PROBE = `window.__shadow = 0; const o = Element.prototype.attachShadow;
  Element.prototype.attachShadow = function (i) { if (this.localName === "esp-web-install-button") window.__shadow++; return o.call(this, i); };`;
async function framedUpgrades(browser, origin, path) {
  const ctx = await browser.newContext();
  await ctx.addInitScript(PROBE);
  const page = await ctx.newPage();
  await page.goto(`${origin}/__frame.html?src=${path}`);
  const frame = page.frames().find(f => f !== page.mainFrame() && f.url().includes(path));
  await frame.waitForLoadState("load");
  await page.waitForTimeout(700);
  const n = await frame.evaluate(() => window.__shadow);
  await ctx.close();
  return n;
}
const SCRIPTS = /(<script type="module" src="\.\/hashes\.js"><\/script>)\s*(<script type="module" src="\.\/vendor\/[^"]*install-button\.js"><\/script>)/;

async function main() {
  const real = await readFile(new URL("../../flasher/index.html", import.meta.url), "utf8");
  check(SCRIPTS.test(real), "index.html lists hashes.js directly before the install button's script");
  const swapped = real.replace(SCRIPTS, "$2\n$1");
  const srv = await serve({
    "/__frame.html": `<!doctype html><iframe id=f width="800" height="900"></iframe><script>f.src = new URLSearchParams(location.search).get("src") || "/flasher/"</script>`,
    "/flasher/swapped.html": swapped });
  const origin = `http://127.0.0.1:${srv.address().port}`;
  const browser = await chromium.launch();

  // W1: a browser without Web Serial used to get an empty gap, because the
  // slot's class said display:none.
  for (const width of [1280, 390]) {
    const u = await visibleMessage(browser, origin, NO_SERIAL, "unsupported", width);
    check(u.visible && u.box && u.box.height > 0, `no Web Serial (${width}px): the message is visible`);
    check(/Chrome or Edge/.test(u.text) && /computer/.test(u.text), `no Web Serial (${width}px): the message names the next step: "${u.text}"`);
  }

  // The other slot is shown when the page is not a secure context; ESP Web
  // Tools' own default for it says "HTTPS websites or on the localhost".
  const n = await visibleMessage(browser, origin, NOT_SECURE, "not-allowed", 1280);
  check(n.visible && n.box && n.box.height > 0, "not a secure context: the message is visible");
  check(/https/i.test(n.text), `not a secure context: the message says why (HTTPS): "${n.text}"`);

  const fr = await framed(browser, origin);
  check(fr.button === 0 && fr.text === "", `a framed load is blank (buttons ${fr.button}, text "${fr.text.slice(0, 40)}")`);
  const sw = await framedUpgrades(browser, origin, "/flasher/swapped.html");
  check(sw > 0, `probe: with the scripts swapped a framed load upgrades the button (${sw} attachShadow calls)`);
  const rl = await framedUpgrades(browser, origin, "/flasher/");
  check(rl === 0, `a framed load never upgrades the button (${rl} attachShadow calls)`);
  for (const jsOn of [false, true]) {
    const n = await beforeUpgrade(browser, origin, jsOn);
    check(n === 0, `before the button is upgraded (${jsOn ? "vendor script blocked" : "scripts off"}) no fallback message shows (${n})`);
  }
  // With scripts off the visitor must be told why the button does nothing.
  const ctxJs = await browser.newContext({ javaScriptEnabled: false });
  const pj = await ctxJs.newPage();
  await pj.goto(`${origin}/flasher/`);
  const txt = (await pj.locator(".btnwrap").innerText()).replace(/\s+/g, " ");
  check(/needs JavaScript/i.test(txt), `scripts off: the button area says the page needs JavaScript ("${txt.slice(0, 80)}")`);
  await ctxJs.close();
  const top = await visibleMessage(browser, origin, NO_SERIAL, "unsupported", 1280);
  check(top.visible, "an unframed load is not blanked");

  const refs = await referers(browser, origin);
  check(refs.length === 0, `no request from the page carries a Referer${refs.length ? ": " + refs.map(r => r[0]).join(", ") : ""}`);

  await browser.close();
  srv.close();
  console.log(failures.length ? `\n${failures.length} FAILED` : "\nall passed");
  process.exit(failures.length ? 1 : 0);
}
main().catch(e => { console.error(e); process.exit(2); });
