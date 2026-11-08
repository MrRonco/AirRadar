#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Franco Raso
"""Render the base map as the device would, from the real provider's tiles.

Why this exists
---------------
The desktop harness draws a SYNTHETIC ground, because the point of the harness
is layout and typography and it must run with no network. That is fine until
the question is "is the map too bright", at which point the synthetic ground is
the one thing you cannot ask -- its base luminance is chosen, not measured.

This closes that gap without touching the panel: it fetches the same tiles from
the same host at the same zoom the firmware would pick, then runs the identical
arithmetic from maptiles.cpp: RGB565 quantisation, the provider's tone remap
(logic/tile_provider, C integer division), the tint and the coverage lens.

The provider -- host, URL template, format and tone constants -- is READ from
firmware/AirRadar/src/config.h, never restated here, so the preview cannot
drift from the firmware. For a PNG provider the output is the device's
framebuffer pixel for pixel. For a JPEG provider (Esri, today) Pillow's
libjpeg and the device's TJpgDec round the YCbCr conversion slightly
differently, so expect a level or two of difference per channel; the bezel
ticks are not drawn either.

It still is NOT the panel. The IPS renders these numbers differently from a
Mac display, and that difference is exactly what the original x1.6 calibration
was measuring. Use this to compare two values honestly; use the panel to pick
between them.

    ./tintpreview.py --lat 51.4700 --lon -0.4543 --range 250 --tint 16 11
    ./tintpreview.py --lat 51.4700 --lon -0.4543 --stats
    ./tintpreview.py --lat 51.4700 --lon -0.4543 --rgb565   # for desktop --map
    ./tintpreview.py --selftest        # tone and luma against hand values, offline

A tile the firmware would take for the provider's "no data" stand-in
(AR_TILE_NODATA_LUMA, logic/tile_guard) stops the preview with a message,
because the device refuses that whole mosaic and shows the scope's axes.

The example pair is desktop/demo_home.h (London Heathrow), the location every
published image is rendered at. Anything you render at your OWN coordinates is
your home on a map: keep it out of the repo.

Requires Pillow. Tiles are cached in .tilecache/ (per host, format and zoom) so
repeat runs are offline; nothing it fetches or writes belongs in the repo.
"""
import argparse
import hashlib
import math
import os
import re
import statistics
import sys
import urllib.request

try:
    from PIL import Image
except ImportError:
    sys.exit("needs Pillow:  pip3 install pillow")

CONFIG_H = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                        "..", "AirRadar", "src", "config.h")


def strip_comment(text):
    """text up to a // that is outside double quotes (a URL path may hold //)."""
    quoted = False
    for i, ch in enumerate(text):
        if ch == '"' and (i == 0 or text[i - 1] != "\\"):
            quoted = not quoted
        elif not quoted and text.startswith("//", i):
            return text[:i]
    return text


def parse_provider(lines):
    """Every AR_TILE_* and AR_MAP_RECIPE define in lines: comments outside
    quotes dropped, backslash continuations joined, strings unquoted (C
    escapes kept as written), integers parsed, names resolved."""
    raw = {}
    pat = re.compile(r'^\s*#define\s+(AR_TILE_\w+|AR_MAP_RECIPE)\s+(.+)$')
    joined, pending = [], ""
    for line in lines:
        line = line.rstrip("\n")
        if line.rstrip().endswith("\\"):
            pending += line.rstrip()[:-1] + " "
            continue
        joined.append(pending + line)
        pending = ""
    for line in joined:
        m = pat.match(strip_comment(line))
        if m:
            raw[m.group(1)] = m.group(2).strip()

    def value(v):
        if v.startswith('"') and v.endswith('"'):
            return v[1:-1]
        if v in raw:
            return value(raw[v])
        try:
            return int(v, 0)
        except ValueError:
            return v
    return {k: value(v) for k, v in raw.items()}


def read_provider(path=CONFIG_H):
    """The provider block of config.h, every name the preview needs present."""
    with open(path, encoding="utf-8") as fh:
        cfg = parse_provider(fh.readlines())
    need = ("AR_TILE_HOST", "AR_TILE_PATH", "AR_TILE_FORMAT", "AR_TILE_FMT_JPEG",
            "AR_TILE_TONE_BASE", "AR_TILE_TONE_PIVOT", "AR_TILE_TONE_NUM",
            "AR_TILE_TONE_DEN", "AR_MAP_RECIPE", "AR_TILE_NODATA_LUMA")
    missing = [k for k in need if k not in cfg]
    if missing:
        sys.exit(f"config.h is missing {', '.join(missing)}")
    return cfg


PROVIDER = read_provider()

# ---- constants, mirrored from config.h and maptiles.cpp ----------------------
TILE_PX = 256
GRID_W, GRID_H = 5, 3                 # the firmware's mosaic
MAP_W, MAP_H = 800, 480
SCOPE_R = 212
MAP_SIZE = SCOPE_R * 2
MAP_DIM_PCT = 30
MAP_DIM_FEATHER = 10
TINT_R_PCT, TINT_R_ADD = 32, 7
TINT_G_PCT, TINT_G_ADD = 62, 14
TINT_B_PCT, TINT_B_ADD = 105, 26
VIGNETTE_STRENGTH = 0.55
TINT_LUM_DEN = 10
MERC_MPP_Z0 = 156543.03
ZOOM_MIN, ZOOM_MAX = 3, 12

CACHE = os.path.join(os.path.dirname(os.path.abspath(__file__)), ".tilecache")


def deg2num(lat, lon, z):
    n = 2 ** z
    r = math.radians(lat)
    return ((lon + 180.0) / 360.0 * n,
            (1.0 - math.asinh(math.tan(r)) / math.pi) / 2.0 * n)


def choose_zoom(lat, range_km):
    """Byte-for-byte the firmware's chooseZoom(): the zoom whose metres-per-pixel
    is CLOSEST to one output pixel, not the largest that fits. Guessing this
    differently is how you end up previewing a resample the device never does --
    the step ratio is what aliases the road network."""
    target = (2.0 * range_km * 1000.0) / MAP_SIZE
    cos_lat = math.cos(math.radians(lat))
    best, best_err = ZOOM_MIN, 1e30
    for z in range(ZOOM_MIN, ZOOM_MAX + 1):
        mpp = MERC_MPP_Z0 * cos_lat / (1 << z)
        if abs(mpp - target) < best_err:
            best, best_err = z, abs(mpp - target)
    return best


def tile_url(z, x, y):
    """logic/tile_provider's tileUrlFormat(): {z} {x} {y} into the template."""
    path = PROVIDER["AR_TILE_PATH"]
    if re.search(r"[{}]", re.sub(r"\{[zxy]\}", "", path)):
        sys.exit(f"AR_TILE_PATH has a brace that is not {{z}}, {{x}} or {{y}}: {path}")
    path = path.replace("{z}", str(z)).replace("{x}", str(x)).replace("{y}", str(y))
    return f"https://{PROVIDER['AR_TILE_HOST']}{path}"


def fetch(z, x, y):
    os.makedirs(CACHE, exist_ok=True)
    jpeg = PROVIDER["AR_TILE_FORMAT"] == PROVIDER["AR_TILE_FMT_JPEG"]
    tag = hashlib.sha1((PROVIDER["AR_TILE_HOST"] + PROVIDER["AR_TILE_PATH"])
                       .encode()).hexdigest()[:8]
    path = os.path.join(CACHE, f"{tag}_{z}_{x}_{y}.{'jpg' if jpeg else 'png'}")
    if not os.path.exists(path):
        req = urllib.request.Request(tile_url(z, x, y),
                                     headers={"User-Agent": "AirRadar-dev/1.0"})
        with urllib.request.urlopen(req, timeout=20) as fh:
            open(path, "wb").write(fh.read())
    return Image.open(path).convert("RGB")


def c_div(a, b):
    """C integer division: truncates toward zero, where Python's // floors."""
    q = abs(a) // abs(b)
    return q if (a >= 0) == (b > 0) else -q


def tone_lut():
    """logic/tile_provider's tileToneLut(): clamp(BASE + (PIVOT - L) * NUM / DEN)."""
    base, pivot = PROVIDER["AR_TILE_TONE_BASE"], PROVIDER["AR_TILE_TONE_PIVOT"]
    num, den = PROVIDER["AR_TILE_TONE_NUM"], PROVIDER["AR_TILE_TONE_DEN"]
    if den == 0:
        return list(range(256))
    return [min(max(base + c_div((pivot - lum) * num, den), 0), 255) for lum in range(256)]


def luma565(r8, g8, b8):
    """swap565Luma(): the tile pixel as the mosaic holds it (RGB565, channels
    truncated), widened back by shifting, then the resampler's weights."""
    return ((r8 & 0xF8) * 77 + (g8 & 0xFC) * 150 + (b8 & 0xF8) * 29) >> 8


def tile_mean_luma(tile):
    """logic/tile_guard's tileSlotStats() mean: swap565 luma per pixel,
    integer mean."""
    px = tile.convert("RGB").getdata()
    return sum(luma565(*p) for p in px) // len(px)


def is_no_data(tile, threshold):
    """The provider's "no data" stand-in, by the firmware's rule: mean luma at
    or above AR_TILE_NODATA_LUMA (above 255 turns the rule off)."""
    return threshold <= 255 and tile_mean_luma(tile) >= threshold


def build_mosaic(lat, lon, z):
    cx, cy = deg2num(lat, lon, z)
    x0, y0 = int(cx) - GRID_W // 2, int(cy) - GRID_H // 2
    mos = Image.new("RGB", (TILE_PX * GRID_W, TILE_PX * GRID_H))
    for dy in range(GRID_H):
        for dx in range(GRID_W):
            tile = fetch(z, x0 + dx, y0 + dy)
            # The device refuses the whole mosaic here and shows its axes;
            # previewing the stand-in as if it were a map would mislead.
            if is_no_data(tile, PROVIDER["AR_TILE_NODATA_LUMA"]):
                sys.exit(f"tile {z}/{x0 + dx}/{y0 + dy} is the provider's no-data "
                         f"stand-in (mean luma {tile_mean_luma(tile)} >= "
                         f"{PROVIDER['AR_TILE_NODATA_LUMA']}): the device would refuse "
                         "this mosaic and show the scope's axes")
            mos.paste(tile, (dx * TILE_PX, dy * TILE_PX))
    return mos, (cx - x0) * TILE_PX, (cy - y0) * TILE_PX


def lens(d):
    r_in, r_out = SCOPE_R - MAP_DIM_FEATHER, SCOPE_R + MAP_DIM_FEATHER
    if d <= r_in:
        return 1.0 - VIGNETTE_STRENGTH * (d * d) / float(SCOPE_R * SCOPE_R)
    if d >= r_out:
        return MAP_DIM_PCT / 100.0
    t = (d - r_in) / (r_out - r_in)
    inner = 1.0 - VIGNETTE_STRENGTH
    return inner + (MAP_DIM_PCT / 100.0 - inner) * t


def render(mos, cx_px, cy_px, step, lum_num):
    tone = tone_lut()
    src = mos.load()
    mw, mh = mos.size
    out = Image.new("RGB", (MAP_W, MAP_H))
    dst = out.load()
    ocx, ocy = MAP_W // 2, MAP_H // 2
    for oy in range(MAP_H):
        my = cy_px + (oy + 0.5 - ocy) * step
        syi = min(max(int(my), 0), mh - 1)
        dy = oy - ocy
        for ox in range(MAP_W):
            mx = cx_px + (ox + 0.5 - ocx) * step
            sxi = min(max(int(mx), 0), mw - 1)
            r8, g8, b8 = src[sxi, syi]
            lum = min(tone[luma565(r8, g8, b8)] * lum_num // TINT_LUM_DEN, 255)
            r = lum * TINT_R_PCT // 100 + TINT_R_ADD
            g = lum * TINT_G_PCT // 100 + TINT_G_ADD
            b = min(lum * TINT_B_PCT // 100 + TINT_B_ADD, 255)
            k = lens(math.hypot(ox - ocx, dy))
            dst[ox, oy] = (int(r * k), int(g * k), int(b * k))
    return out


def write_rgb565(img, path):
    """The framebuffer format, truncated the way maptiles.cpp packs a pixel, so
    the harness shows the same quantisation the device does."""
    px = img.load()
    out = bytearray()
    for y in range(MAP_H):
        for x in range(MAP_W):
            r, g, b = px[x, y]
            v = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)
            out += v.to_bytes(2, "little")
    with open(path, "wb") as fh:
        fh.write(out)


def disc_stats(img):
    px = img.convert("RGB").load()
    ocx, ocy = MAP_W // 2, MAP_H // 2
    v = sorted(sum(px[x, y]) / 3.0
               for x in range(ocx - 150, ocx + 150, 3)
               for y in range(ocy - 150, ocy + 150, 3))
    return statistics.mean(v), v[len(v) // 2], v[-1]


def selftest():
    """The same hand-worked values tests/host/test_tile_provider.cpp checks in
    C, so a careless port (// for C's /) shows up here and not on the panel.
    Valid for the Esri tone 12/68/26/28 only."""
    tone = tone_lut()
    want = {0: 75, 34: 43, 68: 12, 75: 6, 80: 1, 81: 0, 255: 0}
    got = {lum: tone[lum] for lum in want}
    assert got == want, f"tone {got} != {want}"
    assert luma565(35, 34, 39) == 32 and luma565(255, 255, 255) == 250
    assert tile_url(7, 63, 42).endswith("/tile/7/42/63"), tile_url(7, 63, 42)
    # C-L9 (a): a // inside a quoted value is the value, not a comment, and a
    # define continued with a backslash is read whole.
    cfg = parse_provider([
        '#define AR_TILE_HOST "h"  // the host\n',
        '#define AR_TILE_PATH "/a//b/{z}"   // comment // with slashes\n',
        '#define AR_TILE_ATTRIB_FULL \\\n',
        '  "x\\ny"\n',
        '#define AR_TILE_TONE_NUM 26 // twenty-six\n',
        '#define AR_TILE_FORMAT AR_TILE_TONE_NUM\n',
    ])
    assert cfg["AR_TILE_PATH"] == "/a//b/{z}", cfg["AR_TILE_PATH"]
    assert cfg["AR_TILE_HOST"] == "h", cfg["AR_TILE_HOST"]
    assert cfg["AR_TILE_ATTRIB_FULL"] == "x\\ny", cfg["AR_TILE_ATTRIB_FULL"]
    assert cfg["AR_TILE_TONE_NUM"] == 26 and cfg["AR_TILE_FORMAT"] == 26, cfg
    # C-L9 (b): the no-data guard, logic/tile_guard's rule: a tile whose mean
    # swap565 luma (integer mean) is at least AR_TILE_NODATA_LUMA is the
    # provider's stand-in. 200 is a multiple of 8, so RGB565 keeps it exactly
    # and the luma is (77 + 150 + 29) * 200 >> 8 = 200.
    stand_in = Image.new("RGB", (TILE_PX, TILE_PX), (200, 200, 200))
    water = Image.new("RGB", (TILE_PX, TILE_PX), (35, 34, 39))
    assert tile_mean_luma(stand_in) == 200 and tile_mean_luma(water) == 32
    assert is_no_data(stand_in, 160) and not is_no_data(water, 160)
    assert is_no_data(stand_in, 200) and not is_no_data(stand_in, 201)
    assert not is_no_data(stand_in, 256)          # above 255 turns the rule off
    print("selftest ok")


def main():
    if "--selftest" in sys.argv[1:]:
        selftest()
        return
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--lat", type=float, required=True)
    ap.add_argument("--lon", type=float, required=True)
    ap.add_argument("--range", type=int, default=250, help="scope range in km")
    ap.add_argument("--tint", type=int, nargs="+", default=[11],
                    help="one or more TINT_LUM_NUM values to render")
    ap.add_argument("--stats", action="store_true",
                    help="also report the raw tile luminance distribution")
    ap.add_argument("--out", default="tint",
                    help="output prefix; writes <prefix><N>.png per value")
    ap.add_argument("--rgb565", action="store_true",
                    help="also write <prefix><N>.rgb565, the little-endian "
                         "800x480 dump desktop/airradar-ui --map loads")
    a = ap.parse_args()

    print(f"provider {PROVIDER['AR_TILE_HOST']}  recipe {PROVIDER['AR_MAP_RECIPE']}  "
          f"tone {PROVIDER['AR_TILE_TONE_BASE']}/{PROVIDER['AR_TILE_TONE_PIVOT']}/"
          f"{PROVIDER['AR_TILE_TONE_NUM']}/{PROVIDER['AR_TILE_TONE_DEN']}")
    z = choose_zoom(a.lat, a.range)
    mpp = MERC_MPP_Z0 * math.cos(math.radians(a.lat)) / (1 << z)
    step = (a.range * 1000.0 / mpp) * 2.0 / MAP_SIZE
    print(f"zoom {z}  {mpp:.1f} m/px  step {step:.3f} mosaic px per output px")

    mos, cx_px, cy_px = build_mosaic(a.lat, a.lon, z)

    if a.stats:
        px = mos.load()
        tone = tone_lut()
        v = sorted(luma565(*px[x, y])
                   for x in range(0, mos.size[0], 3)
                   for y in range(0, mos.size[1], 3))
        t = sorted(tone[lum] for lum in v)

        def q(s, p):
            return s[int(len(s) * p)]
        print(f"raw tile luma:   mean {statistics.mean(v):.1f} median {q(v, .5)} "
              f"p25 {q(v, .25)} p75 {q(v, .75)} max {v[-1]}")
        print(f"after the tone:  mean {statistics.mean(t):.1f} median {q(t, .5)} "
              f"p25 {q(t, .25)} p75 {q(t, .75)} max {t[-1]}")
        print("  (desktop/fakemap.cpp's synthetic ground is calibrated to these "
              "toned values at the London demo home, range 100)")

    for n in a.tint:
        img = render(mos, cx_px, cy_px, step, n)
        path = f"{a.out}{n}.png"
        img.save(path)
        if a.rgb565:
            write_rgb565(img, f"{a.out}{n}.rgb565")
        mean, med, mx = disc_stats(img)
        print(f"tint {n:>3}: disc mean {mean:5.1f}  median {med:5.1f}  max {mx:5.1f}"
              f"   -> {path}")


if __name__ == "__main__":
    main()
