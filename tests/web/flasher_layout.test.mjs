// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// flasher_layout.test.mjs -- what a visitor sees and what assistive
// technology is told: the button is on the first screen, the order of the
// page, contrast, landmarks, names, the links the page promises, the footer's
// licence notices, the preview tags, and an axe scan (WCAG 2.2 A and AA).
import { chromium } from "playwright";
import { readFile } from "node:fs/promises";
import { fileURLToPath } from "node:url";
import { serve, reporter } from "./harness.mjs";

const { failures, check } = reporter();
const AXE = await readFile(fileURLToPath(new URL("./node_modules/axe-core/axe.min.js", import.meta.url)), "utf8");

// A serial object is enough for ESP Web Tools to draw its button.
const SERIAL = `Object.defineProperty(navigator, "serial", { configurable: true, value: {
  requestPort: async () => { throw new DOMException("x", "NotFoundError"); },
  getPorts: async () => [], addEventListener() {}, removeEventListener() {} }});`;

const lum = ([r, g, b]) => {
  const f = c => { c /= 255; return c <= 0.03928 ? c / 12.92 : ((c + 0.055) / 1.055) ** 2.4; };
  return 0.2126 * f(r) + 0.7152 * f(g) + 0.0722 * f(b);
};
const ratio = (a, b) => { const [x, y] = [lum(a), lum(b)].sort((p, q) => q - p); return (x + 0.05) / (y + 0.05); };
const rgb = s => s.match(/\d+(\.\d+)?/g).slice(0, 3).map(Number);
// The page background is a gradient from #0c1119 (top) to #05080d; the lighter
// end is the worst case for light text.
const WORST_BG = [0x0c, 0x11, 0x19];

async function open(browser, origin, width, height) {
  const ctx = await browser.newContext({ viewport: { width, height } });
  const page = await ctx.newPage();
  await page.addInitScript(SERIAL);
  await page.goto(`${origin}/flasher/`);
  await page.waitForFunction(() => customElements.get("esp-web-install-button"), null, { timeout: 5000 });
  await page.waitForFunction(() => /^[0-9a-f]{64}$/.test(document.getElementById("sha-ota").textContent), null, { timeout: 5000 });
  return { ctx, page };
}

async function main() {
  const srv = await serve();
  const origin = `http://127.0.0.1:${srv.address().port}`;
  const browser = await chromium.launch();
  const { ctx, page } = await open(browser, origin, 1280, 800);

  // W3: the button is on the first screen, and the order is the brief's.
  const top = await page.locator("esp-web-install-button button[slot=activate]").boundingBox();
  check(top && top.y + top.height <= 800, `the button is inside the first 800 px (top ${top && Math.round(top.y)}, bottom ${top && Math.round(top.y + top.height)})`);
  const order = await page.evaluate(() => {
    const sel = ["h1", ".sub", ".steps", ".wipe", ".btnwrap", ".next", "details.beta", ".hash", "footer"];
    const els = sel.map(s => document.querySelector(s));
    return { missing: sel.filter((s, i) => !els[i]),
      inOrder: els.every((e, i) => !i || !e || !els[i - 1] || (els[i - 1].compareDocumentPosition(e) & Node.DOCUMENT_POSITION_FOLLOWING) !== 0),
      wipeBeforeButton: document.querySelector(".wipe")?.nextElementSibling?.classList.contains("btnwrap"),
      note: document.querySelector(".wipe")?.getAttribute("role") };
  });
  check(order.missing.length === 0, `every block is there${order.missing.length ? ", missing: " + order.missing.join(" ") : ""}`);
  check(order.inOrder, "order: title, requirement, steps, erase warning, button, what next, what's new, hashes, footer");
  check(order.wipeBeforeButton && order.note === "note", "the erase warning (role=note) is directly before the button");
  const det = await page.evaluate(() => { const d = document.querySelector("details.beta"); return d && { open: d.open, summary: d.querySelector("summary")?.textContent, words: d.innerText.split(/\s+/).length }; });
  check(det && !det.open && /What.s new in v7\.3\.0/.test(det.summary), "the v7.3.0 notes are a collapsed details");

  // Accessibility.
  const colours = await page.evaluate(() => [".sub", ".hash dt", ".hash", "footer", "footer a", ".beta summary"].map(s => {
    const e = document.querySelector(s); return [s, e && getComputedStyle(e).color]; }));
  for (const [s, c] of colours) {
    const r = c ? ratio(rgb(c), WORST_BG) : 0;
    check(r >= 4.5, `contrast of ${s} is ${r.toFixed(2)}:1 (needs 4.5)`);
  }
  const a11y = await page.evaluate(() => ({
    main: document.querySelectorAll("main").length, footer: document.querySelectorAll("footer").length,
    h2: [...document.querySelectorAll("h2")].map(h => h.textContent.trim()),
    logo: document.querySelector(".logo svg")?.getAttribute("aria-hidden"),
    emoji: document.querySelector("button[slot=activate] [aria-hidden=true]")?.textContent,
    underline: getComputedStyle(document.querySelector("footer a")).textDecorationLine,
  }));
  check(a11y.main === 1 && a11y.footer === 1, "one <main> and one <footer>");
  check(a11y.h2.some(t => /Installing erases this board/.test(t)), `the erase warning's title is an h2 (${a11y.h2.join(" | ")})`);
  check(a11y.logo === "true", "the logo svg is aria-hidden");
  check(/⚡/.test(a11y.emoji || ""), "the emoji in the button is aria-hidden");
  check(a11y.underline.includes("underline"), "the footer links are underlined");

  // Words and links.
  const text = await page.evaluate(() => document.body.innerText);
  check(!/drivers? to fight/i.test(text), "the page makes no claim about drivers");
  check(!/Esri/i.test(await page.locator("details.beta").innerHTML()) , "the v7.3.0 notes do not mention the map provider");
  const href = t => page.locator(`a:has-text("${t}")`).first().getAttribute("href");
  check((await href("airradar-ota.bin")) === "https://github.com/MrRonco/AirRadar/releases/latest", "airradar-ota.bin links to the latest release");
  check((await href("Update over the network")) === "https://github.com/MrRonco/AirRadar/blob/main/docs/INSTALL.md#updating-an-installed-device", "Update over the network links to INSTALL.md");
  const foot = await page.evaluate(() => ({ text: document.querySelector("footer").innerText,
    links: [...document.querySelectorAll("footer a")].map(a => [a.textContent.trim(), a.href]) }));
  const L = n => (foot.links.find(([t]) => t.includes(n)) || [])[1];
  check(/GPL/.test(foot.text) && L("GPL") === "https://github.com/MrRonco/AirRadar/blob/v7.3.0/LICENSE", "footer: the licence, linked at the tag");
  check(/no warranty/i.test(foot.text), "footer: no warranty");
  check(L("Source") === "https://github.com/MrRonco/AirRadar/tree/v7.3.0", "footer: the source of this build is the v7.3.0 tree");
  check(L("Third-party") === "https://github.com/MrRonco/AirRadar/blob/main/THIRD-PARTY-NOTICES.md", "footer: third-party licences on main");
  check(!!L("github.com/MrRonco/AirRadar"), "footer: the repository link is kept");

  // Preview tags (inert: they load nothing).
  const meta = await page.evaluate(() => {
    const m = n => document.querySelector(`meta[name="${n}"],meta[property="${n}"]`)?.content;
    return { desc: m("description"), og: ["og:title", "og:description", "og:image", "og:url", "og:type"].map(m), tw: ["twitter:card", "twitter:image"].map(m),
      canon: document.querySelector('link[rel=canonical]')?.href, title: document.title };
  });
  check(meta.desc && meta.desc.length >= 70 && meta.desc.length <= 160, `meta description, ${meta.desc && meta.desc.length} characters`);
  check(meta.canon === "https://mrronco.github.io/AirRadar/flasher/", "canonical link");
  check(meta.og.every(Boolean) && meta.og[2] === "https://mrronco.github.io/AirRadar/flasher/social-preview.png", "Open Graph tags, image is the social preview");
  check(meta.tw[0] === "summary_large_image" && meta.tw[1] === meta.og[2], "Twitter card tags");

  // axe, WCAG 2.2 A and AA, and no sideways scroll.
  await ctx.close();
  for (const w of [1280, 390, 360, 320]) {
    const o = await open(browser, origin, w, 800);
    await o.page.evaluate(AXE);
    const res = await o.page.evaluate(() => axe.run(document, { runOnly: { type: "tag", values: ["wcag2a", "wcag2aa", "wcag21a", "wcag21aa", "wcag22aa", "best-practice"] } }));
    const bad = res.violations.map(v => `${v.id} (${v.nodes.length})`);
    check(bad.length === 0, `axe at ${w}px: no violations${bad.length ? ": " + bad.join(", ") : ""}`);
    const scroll = await o.page.evaluate(() => document.documentElement.scrollWidth - document.documentElement.clientWidth);
    check(scroll <= 0, `no horizontal scroll at ${w}px`);
    await o.ctx.close();
  }

  await browser.close();
  srv.close();
  console.log(failures.length ? `\n${failures.length} FAILED` : "\nall passed");
  process.exit(failures.length ? 1 : 0);
}
main().catch(e => { console.error(e); process.exit(2); });
