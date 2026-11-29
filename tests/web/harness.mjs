// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Franco Raso
// harness.mjs -- what the browser tests here share: a static server over the
// repo root (Pages serves the same tree, so /flasher/ is at the same path) and
// the PASS/FAIL reporter.
import { createServer } from "node:http";
import { readFile } from "node:fs/promises";
import { extname, join, normalize, resolve, sep } from "node:path";
import { fileURLToPath } from "node:url";

export const ROOT = resolve(fileURLToPath(new URL("../..", import.meta.url)));
const TYPES = { ".html": "text/html", ".js": "text/javascript", ".css": "text/css",
  ".json": "application/json", ".bin": "application/octet-stream",
  ".sha256": "text/plain", ".svg": "image/svg+xml", ".png": "image/png" };

// Pages serves the repo root, so the page lives at /flasher/ here too.
export function serve(extra = {}) {
  const srv = createServer(async (req, res) => {
    const url = new URL(req.url, "http://x");
    if (extra[url.pathname]) { res.writeHead(200, { "Content-Type": "text/html" }).end(extra[url.pathname]); return; }
    const path = normalize(decodeURIComponent(url.pathname));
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

export function reporter() {
  const failures = [];
  const check = (ok, what) => { console.log(`${ok ? "PASS" : "FAIL"}  ${what}`); if (!ok) failures.push(what); };
  return { failures, check };
}
