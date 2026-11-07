// SPDX-License-Identifier: GPL-3.0-or-later
// Shows the published SHA-256 of each image, read from the .sha256 files that
// sit beside them, so there is one copy of each hash rather than a second one
// in the HTML to forget. Same origin only (the page's CSP allows nothing else).
// The installer itself does not check these: they let you compare what this
// page serves against the GitHub release, or against a file you downloaded.
const HEX64 = /^[0-9a-f]{64}$/;

async function show(file, id) {
  const el = document.getElementById(id);
  if (!el) return;
  try {
    const r = await fetch(`./${file}.sha256`, { cache: "no-store" });
    if (!r.ok) throw new Error(`HTTP ${r.status}`);
    const hash = (await r.text()).trim().split(/\s+/)[0];
    if (!HEX64.test(hash)) throw new Error("not a SHA-256");
    el.textContent = hash;
  } catch (e) {
    el.textContent = "unavailable - open the linked .sha256 file";
    console.warn(`hash for ${file}: ${e.message}`);
  }
}

show("airradar-merged.bin", "sha-merged");
show("airradar-ota.bin", "sha-ota");
