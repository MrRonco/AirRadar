// SPDX-License-Identifier: GPL-3.0-or-later
// A2 / review S3: feeder, route and operator strings reach the console's
// traffic table through /api/state. They used to be concatenated into
// innerHTML, so a forged feed or adsbdb reply ran script in the owner's
// authenticated console -- from where /update is one fetch away.
//
// Loads the console script exactly as web.cpp ships it into Chromium, serves
// a hostile /api/state, then checks that nothing executed and that every
// hostile string is shown as text.
//
// Run: tests/web/run.sh   (needs the global playwright package + chromium)
'use strict';
const { chromium } = require('playwright');
const { consoleScript } = require('./console_extract.cjs');

const ORIGIN = 'http://airradar.test';
const HOSTILE = {
  hex: 'abc123" onmouseover="window.__x=1',
  flight: '<img src=x onerror=window.__x=2>',
  type: '<svg onload=window.__x=3>',
  op: '" onmouseover="window.__x=4" x="',
  origin: '<svg onload=window.__x=5>',
  dest: '<b>Z</b>',
  squawk: '7700<img src=x onerror=window.__x=6>',
  alt_ft: 1200,
  dist_km: 3.5,
};
const HOSTILE2 = { hex: 'def456', flight: 'OK1', type: 'A320',
                   op: '<svg onload=window.__x=7>', origin: 'AAA', dest: 'BBB',
                   squawk: '1200', alt_ft: 36000, dist_km: 12 };

function page() {
  const ids = ['host', 'src', 'up', 'mR', 'mH', 'mM', 'mS', 'mW', 'mF', 'mN', 'mT', 'mirh'];
  return '<!doctype html><html><head><meta charset=utf-8></head><body>' +
    ids.map((i) => `<span id=${i}></span>`).join('') +
    '<img id=mir style=display:none><table><tbody id=tb></tbody></table>' +
    `<script>var FLT=10000,DK=1,DU='km';${consoleScript()}</script></body></html>`;
}

async function main() {
  const browser = await chromium.launch();
  const ctx = await browser.newContext();
  const pg = await ctx.newPage();
  const errors = [];
  pg.on('pageerror', (e) => errors.push(String(e)));
  await pg.route('**/*', async (route) => {
    const url = new URL(route.request().url());
    if (url.pathname === '/') return route.fulfill({ contentType: 'text/html', body: page() });
    if (url.pathname === '/api/state')
      return route.fulfill({ contentType: 'application/json',
                             body: JSON.stringify({ flights: [HOSTILE, HOSTILE2] }) });
    if (url.pathname === '/metrics')
      return route.fulfill({ contentType: 'text/plain', body: 'airradar_in_range 2\n' });
    return route.fulfill({ status: 404, body: '' });
  });
  await pg.goto(ORIGIN + '/');
  await pg.waitForFunction(() => document.querySelectorAll('#tb tr').length >= 2,
                           null, { timeout: 5000 });
  // Hover every cell: the attribute break-outs only fire on mouseover.
  const cells = await pg.$$('#tb td, #tb tr');
  for (const c of cells) await c.hover().catch(() => {});
  await pg.waitForTimeout(300);

  const fired = await pg.evaluate(() => window.__x);
  const injected = await pg.evaluate(() =>
    document.querySelectorAll('#tb svg, #tb img, #tb b:not(.sq)').length);
  const text = await pg.evaluate(() => document.getElementById('tb').textContent);
  const hexAttr = await pg.evaluate(() =>
    document.querySelector('#tb tr').getAttribute('data-h'));
  await browser.close();

  const fails = [];
  if (fired !== undefined) fails.push(`hostile string executed (window.__x=${fired})`);
  if (injected) fails.push(`${injected} injected element(s) in the table`);
  for (const k of ['flight', 'type', 'origin', 'dest'])
    if (!text.includes(HOSTILE[k])) fails.push(`${k} not shown as text`);
  if (!text.includes(HOSTILE2.op)) fails.push('operator not shown as text');
  if (hexAttr !== HOSTILE.hex) fails.push(`data-h altered: ${hexAttr}`);
  if (errors.length) fails.push('page errors: ' + errors.join('; '));
  if (fails.length) {
    console.log('FAIL console_xss\n  ' + fails.join('\n  '));
    process.exit(1);
  }
  console.log('ok   console_xss: hostile /api/state rendered as text, nothing executed');
}

main().catch((e) => { console.error(e); process.exit(2); });
