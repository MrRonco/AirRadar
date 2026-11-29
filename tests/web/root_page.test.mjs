// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// root_page.test.mjs -- the hand-written page at the Pages root (/index.html).
// Pages serves the installer and this page and nothing else; this page has no
// script at all, so what the test proves is the absence: no script element, no
// inline handler, no request to another origin, no CSP violation. It also runs
// axe over it, and checks the links the page exists for.
import { chromium } from "playwright";
import { readFile } from "node:fs/promises";
import { fileURLToPath } from "node:url";
import { serve, reporter } from "./harness.mjs";

const { failures, check } = reporter();
const AXE = await readFile(fileURLToPath(new URL("./node_modules/axe-core/axe.min.js", import.meta.url)), "utf8");

async function main() {
  const srv = await serve();
  const origin = `http://127.0.0.1:${srv.address().port}`;
  const browser = await chromium.launch();
  const page = await browser.newPage({ viewport: { width: 1280, height: 800 } });
  const seen = [], errors = [], failed = [];
  page.on("request", r => { if (!r.url().startsWith(origin) && !r.url().startsWith("data:")) seen.push(r.url()); });
  page.on("requestfailed", r => failed.push(r.url()));
  page.on("pageerror", e => errors.push(String(e)));
  page.on("console", m => { if (m.type() === "error") errors.push(m.text()); });
  await page.addInitScript(`window.__csp = []; document.addEventListener("securitypolicyviolation",
    e => window.__csp.push(e.violatedDirective + " " + e.blockedURI));`);
  await page.route(u => !u.href.startsWith(origin), r => r.abort());

  const resp = await page.goto(`${origin}/`);
  check(resp.status() === 200, "the root page is served");
  await page.waitForTimeout(500);

  const dom = await page.evaluate(() => ({
    scripts: document.querySelectorAll("script").length,
    handlers: [...document.querySelectorAll("*")].filter(e => [...e.attributes].some(a => /^on/i.test(a.name))).length,
    styleEls: document.querySelectorAll("style, [style]").length,
    csp: document.querySelector('meta[http-equiv="Content-Security-Policy"]')?.content,
    title: document.title,
    desc: document.querySelector('meta[name=description]')?.content,
    canon: document.querySelector("link[rel=canonical]")?.href,
    ogimg: document.querySelector('meta[property="og:image"]')?.content,
    twcard: document.querySelector('meta[name="twitter:card"]')?.content,
    referrer: document.querySelector('meta[name=referrer]')?.content,
    h1: document.querySelectorAll("h1").length, main: document.querySelectorAll("main").length,
    links: [...document.querySelectorAll("a")].map(a => [a.textContent.trim(), a.href]),
    bg: getComputedStyle(document.body).backgroundImage,
  }));
  check(dom.scripts === 0, "no script element");
  check(dom.handlers === 0 && dom.styleEls === 0, "no inline handler, <style> or style attribute");
  const cspTokens = (dom.csp || "").split(";").map(s => s.trim()).filter(Boolean);
  check(cspTokens.includes("default-src 'none'") && !/unsafe|script-src|connect-src/.test(dom.csp || ""), `the CSP starts from default-src 'none' and allows no script: ${dom.csp}`);
  check(/style-src 'self'/.test(dom.csp || "") && /img-src 'self'/.test(dom.csp || "") && /base-uri 'none'/.test(dom.csp || "") && /form-action 'none'/.test(dom.csp || ""), "the CSP names style-src, img-src, base-uri and form-action");
  check(dom.title.length > 0 && dom.title.length < 60, `title is ${dom.title.length} characters: ${dom.title}`);
  check(dom.desc && dom.desc.length >= 70 && dom.desc.length <= 160, `meta description, ${dom.desc && dom.desc.length} characters`);
  check(dom.canon === "https://mrronco.github.io/AirRadar/", "canonical link");
  check(dom.ogimg === "https://mrronco.github.io/AirRadar/flasher/social-preview.png" && dom.twcard === "summary_large_image", "preview tags");
  check(dom.referrer === "no-referrer", "no-referrer");
  check(dom.h1 === 1 && dom.main === 1, "one h1 and one main");
  check(/gradient/.test(dom.bg), "the installer's stylesheet is applied");
  const L = n => (dom.links.find(([t]) => t.includes(n)) || [])[1];
  check(L("Install") === `${origin}/flasher/`, "a link to the installer");
  check(L("Source") === "https://github.com/MrRonco/AirRadar" || L("GitHub") === "https://github.com/MrRonco/AirRadar", "a link to the repository");
  check(L("Releases") === "https://github.com/MrRonco/AirRadar/releases", "a link to Releases");

  await page.evaluate(AXE);
  const res = await page.evaluate(() => axe.run(document, { runOnly: { type: "tag", values: ["wcag2a", "wcag2aa", "wcag21a", "wcag21aa", "wcag22aa", "best-practice"] } }));
  const bad = res.violations.map(v => `${v.id} (${v.nodes.length})`);
  check(bad.length === 0, `axe: no violations${bad.length ? ": " + bad.join(", ") : ""}`);

  const csp = await page.evaluate(() => window.__csp);
  check(csp.length === 0, `no CSP violations${csp.length ? ": " + csp.join("; ") : ""}`);
  check(seen.length === 0, `no request leaves the origin${seen.length ? ": " + seen.join(", ") : ""}`);
  const same = failed.filter(u => u.startsWith(origin));
  check(same.length === 0, `no same-origin request failed${same.length ? ": " + same.join(", ") : ""}`);
  check(errors.length === 0, `no console or page errors${errors.length ? ": " + errors.join(" | ") : ""}`);

  await browser.close(); srv.close();
  console.log(failures.length ? `\n${failures.length} FAILED` : "\nall passed");
  process.exit(failures.length ? 1 : 0);
}
main().catch(e => { console.error(e); process.exit(2); });
