# Screens

What the panel shows, one screen at a time. The README's
[Screens](../README.md#screens) section is the short version.

## The main screen

<div align="center">

<img src="img/panel.png" width="800" alt="AirRadar main screen: a dark base map under a coverage disc ringed by a graduated bearing bezel, twenty aircraft around London Heathrow with their callsigns, low arrivals in amber clustered near the centre, a coasting callsign prefixed with a tilde, a full hour of traffic history as a sparkline in the left card, and a Qantas 787-9 pinned in the right-hand card with its Perth to London route and a live instrument grid">

<sub>Rendered by the firmware's own UI code in the <a href="../desktop/README.md">desktop harness</a>,
on synthetic traffic around a public demo location (London Heathrow) — a capture off a real panel
shows its owner's sky, and a sky with a clock and distances on it is enough to find the receiver.
Twenty aircraft in a busy sky; the pinned target is a Boeing 787-9 inbound on
<b>Perth → London</b>, so the right-hand card carries its route, airframe and a live instrument
grid, with the operator's ICAO code in its brand colour standing in for a logo. The sparkline in
the left card is a full hour of aircraft-in-range, one bar per minute. Coasting callsigns are greyed
and prefixed <code>~</code>: those positions are dead-reckoned from the last known heading rather
than reported, and the panel says so instead of drawing them like the rest. The row above the
sparkline reads <code>3&nbsp;COASTING</code> rather than <code>LAST HOUR</code> — the two share the
slot, and the count wins whenever there is one. The disc is ringed by a bearing scale graduated
every 10°. The ground is the harness's synthetic stand-in for the map. On the panel it is real
cartography: Esri World Dark Gray Base, see <a href="../README.md#data-sources">Data sources</a>.</sub>

</div>

**The coverage lens.** The map covers all 800×480, but everything outside your receiver's
range is dimmed with a feathered falloff — so the scope still reads as a disc without drawing a
hard edge across the geography. The tiles are Esri World Dark Gray Base, a base with no labels
(see [Data sources](../README.md#data-sources)): place names at this zoom are not legible across a
room, only textural, and the scope wants a ground rather than a map.

**The aircraft-data credit.** While the fallback is in use, the panel shows `ADS-B: adsb.lol, ODbL` above the
Overview card and the web console footer carries adsb.lol's full ODbL notice. The
credit follows the last source that supplied aircraft, so it stays up while those
aircraft coast or go stale, and clears at the next good feeder poll.

## An emergency

<div align="center">

<img src="img/panel-emergency.png" width="700" alt="The same display with an emergency: Air Canada 337 squawking 7600 drawn as a red glyph, an alert strip in the Overview card reading 7600 RADIO, and a red squawk value in the Selected card, while every other target keeps its altitude colour">

<sub><b>The same display, something wrong.</b> A squawk of <b>7600</b> is radio failure, and it is
the one condition that overrides the altitude palette: red glyph, red squawk value, and an alert
strip in the Overview card. The strip says <code>7600 RADIO</code> — the number alone asks the
reader to remember which of three codes it is, and the one moment to not require that is this one.
Every other target keeps its altitude colour, because red means emergency and nothing else, which is also why
the airline brand tile is the only other red on the panel and why it is kept small. Note that the
sparkline is gone: it shares this slot and yields it whenever something is wrong. Rendered in the
desktop harness — waiting for a real 7600 is not a documentation strategy, and the alternative is
flashing a build with the state hardcoded, which is how this device once got boot-looped.</sub>

</div>

## Pinning a target, and the legend

**Tap any target** to pin it. The right-hand card fills in with the operator tile,
route, airframe, and a live instrument grid — altitude or flight level, speed, heading,
vertical rate, distance and squawk — plus a seconds-since-last-report counter, so you
always know how fresh the picture is.

**Tap `?`** for the legend. It is deliberately *not* a manual: it explains only what the
display **encodes** — what the colours, sizes, dimming, rings and dots mean — because
anything the panel already labels needs no explanation.

<div align="center">

<img src="img/legend.png" width="700" alt="The legend overlay: three columns headed Targets, Scope and Panels, each entry pairing a live sample — a recoloured aircraft glyph, a ring, a coloured dot, a piece of sample text — with a one-line explanation of what it encodes">

<sub><b>The legend.</b> Every entry carries a live sample drawn by the same code that draws the
real thing, so it cannot drift from the display it explains. Built once at boot and hidden, so
it costs nothing until you ask for it. It documents the marks that carry meaning and nothing
else — including the ones that say the panel is unsure: a <code>~</code> before a coasting
callsign, <code>--</code> for a route it could not resolve, and an amber count meaning more
aircraft are up than the ring is showing.</sub>

</div>

## Settings

**Everything is configurable on-device.** First boot walks you through Wi-Fi and your
location, on a three-layer touch keyboard and a numpad, then offers a password and a feeder
URL. After that nothing needs a computer — the whole settings tree lives behind the gear.

<div align="center">

<img src="img/panel-settings.png" width="700" alt="The on-device settings screen on its Network tab: four tabs, Radar, Display, Network and System, on the title line, Network underlined; the Network card with Wi-Fi, IP mode, feeder and Home Assistant on the left; the Web access card with the web password and the device's address on the right">

<sub>Settings on the panel, on its Network tab. Four tabs, two cards each, nothing to scroll:
<b>Radar</b> has location, favourites and range, then the class, altitude and watchlist filters;
<b>Display</b> has labels, night mode, metric/imperial units and a time zone picked from a list
rather than typed as a POSIX string, then the map layers; <b>Network</b> has Wi-Fi, static IP,
feeder URL and Home Assistant, then <b>Web access</b>: the <b>Web password</b> row (the Web &amp; API password) beside
the address you type it at; <b>System</b> has reboot, then the version, name and source. Rows are
44 px so a fingertip is the unit of design, not a cursor. The password was called a panel password
for four versions and never locked the panel, which is the sort of thing only a stranger reading
the label notices. Settings reopens on the tab you last used, until the next reboot. Captured
from the desktop harness, which has no real network settings to redact.</sub>

</div>

## Elsewhere

The four first-run screens are pictured in [INSTALL.md](INSTALL.md#first-boot), and
the web console in [WEB_CONSOLE.md](WEB_CONSOLE.md).
