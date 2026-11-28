// SPDX-License-Identifier: GPL-3.0-or-later
// R3-S3, owner decision 2026-11-07: with no Web & API password the device
// serves no aircraft list, and /api/state says so. The console must then show
// the note -- as text, since it is the device's string in an HTML table --
// and never "no aircraft in range", which would be a false reading of an
// empty sky. No row exists to click, so nothing is ever POSTed to
// /api/select either.
//
// Run: tests/web/run.sh   (needs the global playwright package + chromium)
'use strict';
const { chromium } = require('playwright');
const { consoleScript } = require('./console_extract.cjs');

const ORIGIN = 'http://airradar.test';
const NOTE = 'Set a <b>Web & API password</b> to see traffic.';

function page() {
  const ids = ['host', 'src', 'up', 'mR', 'mH', 'mM', 'mS', 'mW', 'mF', 'mN', 'mT', 'mirh'];
  return '<!doctype html><html><head><meta charset=utf-8></head><body>' +
    ids.map((i) => `<span id=${i}></span>`).join('') +
    '<img id=mir style=display:none><table><tbody id=tb></tbody></table>' +
    `<script>var FLT=10000,DK=1,DU='km';${consoleScript()}</script></body></html>`;
}

async function main() {
  const browser = await chromium.launch();
  const pg = await (await browser.newContext()).newPage();
  const errors = [];
  const selects = [];
  pg.on('pageerror', (e) => errors.push(String(e)));
  await pg.route('**/*', async (route) => {
    const url = new URL(route.request().url());
    if (url.pathname === '/') return route.fulfill({ contentType: 'text/html', body: page() });
    if (url.pathname === '/api/state')
      return route.fulfill({ contentType: 'application/json',
                             body: JSON.stringify({ in_range: 7, traffic_hidden: true,
                                                    traffic_note: NOTE }) });
    if (url.pathname === '/metrics')
      return route.fulfill({ contentType: 'text/plain', body: 'airradar_in_range 7\n' });
    if (url.pathname === '/api/select') selects.push(url.search);
    return route.fulfill({ status: 404, body: '' });
  });
  await pg.goto(ORIGIN + '/');
  await pg.waitForFunction(() => !/loading/.test(document.getElementById('tb').textContent) &&
                           document.getElementById('tb').textContent.length > 0,
                           null, { timeout: 5000 });
  const text = await pg.evaluate(() => document.getElementById('tb').textContent);
  const rows = await pg.evaluate(() => document.querySelectorAll('#tb tr.rw').length);
  const bold = await pg.evaluate(() => document.querySelectorAll('#tb b').length);
  await browser.close();

  const fails = [];
  if (!text.includes(NOTE)) fails.push(`note not shown as text: "${text}"`);
  if (/no aircraft in range/.test(text)) fails.push('claims an empty sky');
  if (rows) fails.push(`${rows} clickable row(s)`);
  if (bold) fails.push('note rendered as HTML');
  if (selects.length) fails.push('POSTed /api/select');
  if (errors.length) fails.push('page errors: ' + errors.join('; '));
  if (fails.length) {
    console.log('FAIL console_traffic_hidden\n  ' + fails.join('\n  '));
    process.exit(1);
  }
  console.log('ok   console_traffic_hidden: the note, as text, and no rows');
}

main().catch((e) => { console.error(e); process.exit(2); });
