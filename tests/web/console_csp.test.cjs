// SPDX-License-Identifier: GPL-3.0-or-later
// A8 / review S13: the console runs under a nonce-based Content-Security-
// Policy. That only works if the page itself has no inline handlers
// (onclick=, onsubmit=, onchange=) and no style attributes: CSP blocks those
// along with any injected ones, so a forgotten handler is a dead button.
//
// Assembles the console's markup from the literals web.cpp ships (head
// through footer), serves it under the exact policy logic/web_headers.cpp
// builds, and checks that nothing is blocked and that every control the
// handlers drove still works.
'use strict';
const fs = require('fs');
const path = require('path');
const { chromium } = require('playwright');
const { joinLiterals } = require('./console_extract.cjs');

const ORIGIN = 'http://airradar.test';
const NONCE = '0001abff102030405060708090a0b0c0';
// Pinned in tests/host/test_web_headers.cpp as well.
const CSP = `default-src 'none'; script-src 'nonce-${NONCE}'; style-src 'nonce-${NONCE}'; ` +
            "img-src 'self' data:; connect-src 'self'; form-action 'self'; " +
            "frame-ancestors 'none'; base-uri 'none'";

function consolePage() {
  const src = fs.readFileSync(path.join(__dirname, '../../firmware/AirRadar/src/svc/web.cpp'), 'utf8');
  const a = src.indexOf('static void htmlAppendHead(');
  const b = src.indexOf('static void handleRoot(');
  if (a < 0 || b < 0) throw new Error('console builders not found');
  let html = joinLiterals(src.slice(a, b));
  // Firmware values the literals leave gaps for.
  const fill = [['var FLT=,DK=', 'var FLT=10000,DK='], ['DK=0.6213711,', 'DK=1,']];
  for (const [from, to] of fill) {
    if (!html.includes(from)) throw new Error(`expected gap not found: ${from}`);
    html = html.replace(from, to);
  }
  const slots = (html.match(/<(script|style) nonce=>/g) || []).length;
  // Without slots, nonce the bare tags anyway, so the run still shows what
  // the policy would break rather than stopping at the first missing piece.
  if (!slots) html = html.replace(/<(script|style)>/g, '<$1 nonce=>');
  return { html: html.replace(/<(script|style) nonce=>/g, `<$1 nonce=${NONCE}>`), slots };
}

async function main() {
  const { html, slots } = consolePage();
  const fails = [];
  if (slots !== 2) fails.push(`expected a nonce slot on <style> and <script>, found ${slots}`);
  // Static check first: it names the offender, where the browser only counts.
  const inline = html.match(/<[^>]*\s(on[a-z]+|style)=[^>]*>/gi) || [];
  for (const t of inline) fails.push(`inline handler/style in markup: ${t.slice(0, 90)}`);

  const browser = await chromium.launch();
  const pg = await browser.newPage();
  const errors = [];
  pg.on('pageerror', (e) => errors.push(String(e)));
  pg.on('console', (m) => { if (/Content Security Policy/i.test(m.text())) errors.push(m.text()); });
  await pg.addInitScript(() => {
    window.__csp = [];
    document.addEventListener('securitypolicyviolation',
      (e) => window.__csp.push(`${e.violatedDirective} ${e.blockedURI || 'inline'}`));
  });
  let screenFetched = 0, posted = 0;
  await pg.route('**/*', async (route) => {
    const req = route.request();
    const url = new URL(req.url());
    if (req.method() === 'POST') { posted++; return route.fulfill({ status: 204, body: '' }); }
    if (url.pathname === '/') {
      return route.fulfill({ contentType: 'text/html', body: html,
                             headers: { 'Content-Security-Policy': CSP } });
    }
    if (url.pathname === '/api/state')
      return route.fulfill({ contentType: 'application/json', body: '{"flights":[]}' });
    if (url.pathname === '/metrics')
      return route.fulfill({ contentType: 'text/plain', body: 'airradar_in_range 0\n' });
    if (url.pathname === '/screen.bmp') {
      screenFetched++;
      return route.fulfill({ status: 404, body: '' });
    }
    return route.fulfill({ status: 404, body: '' });
  });
  await pg.goto(ORIGIN + '/');
  await pg.waitForTimeout(300);

  // Styles applied: the stylesheet is nonce'd, so the body font must be set.
  const font = await pg.evaluate(() => getComputedStyle(document.body).fontSize);
  if (font !== '15px') fails.push(`stylesheet not applied (body font ${font})`);
  // The mirror starts hidden and is revealed and loaded by its button.
  const mirHidden = await pg.evaluate(() => getComputedStyle(document.getElementById('mir')).display);
  if (mirHidden !== 'none') fails.push(`mirror visible before it was asked for (${mirHidden})`);
  await pg.click('#mirb', { timeout: 1000 }).catch(() => fails.push('no #mirb mirror button'));
  await pg.waitForTimeout(200);
  const mirShown = await pg.evaluate(() => getComputedStyle(document.getElementById('mir')).display);
  if (mirShown === 'none') fails.push('mirror button did nothing');
  if (!screenFetched) fails.push('mirror button did not fetch /screen.bmp');
  // Time-zone select toggles the custom field.
  await pg.selectOption('#tzsel', 'custom', { timeout: 1000 }).catch(() => fails.push('no #tzsel'));
  const tzc = await pg.evaluate(() => getComputedStyle(document.getElementById('tzc')).display);
  if (tzc === 'none') fails.push('choosing a custom time zone did not show its field');
  // Every confirm-guarded form still asks, and a dismissed confirm posts nothing.
  const guarded = ['/net', '/wifi', '/update', '/forget'];
  for (const action of guarded) {
    let asked = '';
    const onDialog = async (d) => { asked = d.message(); await d.dismiss(); };
    pg.on('dialog', onDialog);
    await pg.evaluate((a) => document.querySelector(`form[action="${a}"]`).requestSubmit(), action);
    await pg.waitForTimeout(150);
    pg.off('dialog', onDialog);
    if (!asked) fails.push(`${action}: submitted without asking for confirmation`);
  }
  if (posted) fails.push(`${posted} form(s) posted although the confirm was dismissed`);

  const violations = await pg.evaluate(() => window.__csp);
  await browser.close();
  for (const v of violations) fails.push(`CSP violation: ${v}`);
  for (const e of errors) fails.push(`page error: ${e}`);
  if (fails.length) {
    console.log('FAIL console_csp\n  ' + [...new Set(fails)].join('\n  '));
    process.exit(1);
  }
  console.log('ok   console_csp: console runs under its CSP, no violations, every control works');
}

main().catch((e) => { console.error(e); process.exit(2); });
