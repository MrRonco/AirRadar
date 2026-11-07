// SPDX-License-Identifier: GPL-3.0-or-later
// Pulls the web console's script out of svc/web.cpp, exactly as the firmware
// serves it, so the browser tests exercise the shipped code rather than a copy.
//
// The script is assembled from C string literals inside htmlAppendFooter().
// Everything from the literal that starts "var $=function" to "</script>" is
// static; the three values before it (FLT, DK, DU) come from firmware state
// and are supplied by the test.
'use strict';
const fs = require('fs');
const path = require('path');

const WEB_CPP = path.join(__dirname, '../../firmware/AirRadar/src/svc/web.cpp');

function unescapeC(lit) {
  return lit.replace(/\\(x[0-9a-fA-F]{1,2}|.)/g, (m, e) => {
    if (e[0] === 'x' && e.length > 1) return String.fromCharCode(parseInt(e.slice(1), 16));
    return { n: '\n', t: '\t', r: '\r', '"': '"', "'": "'", '\\': '\\' }[e] ?? e;
  });
}

// Concatenate every C string literal in `src` (comments and code between the
// literals are skipped, just as the compiler joins adjacent literals).
function joinLiterals(src) {
  const out = [];
  const re = /\/\/[^\n]*|\/\*[\s\S]*?\*\/|"((?:[^"\\\n]|\\.)*)"/g;
  let m;
  while ((m = re.exec(src))) if (m[1] !== undefined) out.push(unescapeC(m[1]));
  return out.join('');
}

function consoleScript() {
  const src = fs.readFileSync(WEB_CPP, 'utf8');
  const fn = src.indexOf('static void htmlAppendFooter(');
  if (fn < 0) throw new Error('htmlAppendFooter not found');
  const start = src.indexOf('"var $=function', fn);
  const end = src.indexOf('</script>', start);
  if (start < 0 || end < 0) throw new Error('console script literals not found');
  const js = joinLiterals(src.slice(start, src.indexOf('\n', end)));
  return js.slice(0, js.indexOf('</script>'));
}

module.exports = { consoleScript, joinLiterals };
