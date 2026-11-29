# Hardware notes — Waveshare ESP32-S3-Touch-LCD-7 (Rev 1.2)

## Before you buy

One board. Nothing to solder, nothing to wire, no enclosure required to get started.

Everything runs on a single **Waveshare ESP32-S3-Touch-LCD-7 (Rev 1.2)** — a 7-inch
capacitive touchscreen with the microcontroller already on the back of the panel. It
arrives as one assembled unit — roughly US$50–70 depending on the seller at the time of
writing (a market range, not one seller's price). Plug in USB-C and it boots.

The vendor's page has photos of the board, its outline dimensions, the schematic
and a labelled view of its connectors:
[waveshare.com/wiki/ESP32-S3-Touch-LCD-7](https://www.waveshare.com/wiki/ESP32-S3-Touch-LCD-7).
Where to buy it is in the README's [Hardware](../README.md#hardware) section.

| | |
|---|---|
| **MCU** | ESP32-S3-WROOM-1-**N16R8** — dual-core Xtensa LX7 @ 240 MHz, Wi-Fi + BLE |
| **Flash** | 16 MB QIO — split 3 MB app / 9.9 MB FATFS for the on-device caches |
| **PSRAM** | **8 MB OPI** — this is the part that makes the project possible |
| **Display** | 7" IPS, 800×480, **RGB565 parallel** interface |
| **Touch** | GT911 five-point capacitive, over I²C |
| **Also on board** | CH422G I/O expander, CH343P USB-UART, microSD slot, RS485, CAN, battery header, spare I²C/UART headers |
| **Power** | USB-C, roughly 500 mA in normal use |

**Why this board specifically.** The two things that matter are the *parallel* display
interface and the 8 MB of PSRAM, and they go together. An SPI display cannot move
800×480×16 bits fast enough to redraw a live map; the RGB parallel bus can, because the
panel's DMA scans a framebuffer held in PSRAM continuously. That framebuffer is 768 KB,
which is why 8 MB of PSRAM rather than 2 MB is the deciding spec. The 16 MB flash then
leaves nearly 10 MB of FATFS free for the map cache — enough that,
with a map cached, the device draws it about five seconds after power-on, before Wi-Fi
has even associated.

That same DMA is also the project's central engineering constraint: it consumes most of
the available PSRAM bandwidth all the time, so every pixel the CPU writes is competing
with the panel refresh. Nearly every performance rule in this codebase traces back to it.

### Quirks worth knowing before you buy

Honest notes, all learned the hard way:

- **The backlight is on/off only.** There is no PWM dimming on this board, so night mode
  turns the panel off rather than dimming it.
- **There is a UART slide switch** on the board that gates flashing. In the wrong
  position you get *"No serial data received"* and nothing else. It catches everyone once.
- **The GT911 touch address latches at reset** from the INT pin. Left floating it comes
  up at either 0x5D or 0x14, more or less at random per power cycle. The firmware pins it
  deterministically, but a board sample with dead touch needs the alternate one: set
  `TOUCH_I2C_ADDR` to 0x14 in `firmware/AirRadar/src/hal/hal_display.cpp` and flash that
  build over USB (a build of your own is unsigned, so the network update refuses it).
- **On macOS you need the CH343 driver** — `brew install --cask wch-ch34x-usb-serial-driver`,
  which wants Rosetta on Apple Silicon.

> [!IMPORTANT]
> **The PSRAM setting is not optional.** It must be **OPI PSRAM**. Set wrong, the
> framebuffer fails to allocate and you get a black screen or a boot loop. It is the
> first thing to check on any "the screen is dead" report.

### The rest of the bill of materials

| Part | Notes |
|---|---|
| USB-C cable and a 5 V supply | Power and flashing. ~500 mA. |
| An ADS-B receiver on your LAN | Not required to start, but plan on one. Without it the panel runs on adsb.lol, which allows 500 requests a day per IP address without a key and answers HTTP 429 over that: at one request every 8 s the panel makes 500 in about 67 minutes (the README's [Data sources](../README.md#data-sources)). A Raspberry Pi running [adsb.im](https://adsb.im) with an RTL-SDR dongle is the usual pairing. |
| A stand or frame | *Optional.* The board has mounting holes; it sits fine on a desk stand. |

The rest of this file is the reference for bring-up and porting.

## Module
ESP32-S3-WROOM-1-N16R8: 16 MB QIO flash, 8 MB OPI PSRAM. CH343P USB-UART
(macOS: WCH CH34x driver cask). Onboard UART slide switch gates flashing.

## RGB565 panel pins (authoritative: `firmware/AirRadar/src/hal/hal_display.cpp`; the v6 `LGFX_Waveshare_7.h` matches)
- Blue  B0–B4: 14, 38, 18, 17, 10
- Green G0–G5: 39, 0, 45, 48, 47, 21
- Red   R0–R4: 1, 2, 42, 41, 40
- DE=5, VSYNC=3, HSYNC=46, PCLK=7
- Timings: hsync 8/4/8, vsync 16/4/16, pclk_active_neg=1, freq_write=14 MHz

## I2C bus (SDA=8, SCL=9)
- CH422G expander: mode reg 0x24 (write 0x01 = push-pull out), output reg 0x38.
  Bits: b1 TP_RST, b2 DISP/backlight (on/off only), b3 LCD_RST, b4 SD_CS. Normal 0x1E.
- GT911 touch: addr 0x5D (pinned by reset sequence; 0x14 is the alternate),
  INT = GPIO4, RST on expander b1. LovyanGFX Touch_GT911, i2c_port 0, 400 kHz.

## GT911 reset sequence (in ch422g_init)
Drive GPIO4 (INT) low as output → TP_RST low (out reg 0x1C) → 12 ms → TP_RST high
(0x1E) → 60 ms (address latch window with INT held low ⇒ 0x5D) → release INT to
input → Wire.end() so LovyanGFX's I2C driver owns the bus.

## Two properties of this board that constrain the software

**Flash and PSRAM share the MSPI bus, and flash operations cannot be
suspended.** `CONFIG_SPI_FLASH_AUTO_SUSPEND` is not set in the prebuilt
arduino-esp32 3.3.10 libraries (verified in the shipped sdkconfig), so while
flash is busy the panel's DMA cannot reach the framebuffer and **the whole
screen shakes**. Measured at ~150–220 ms per write, near-independent of size —
it is sector erase plus FAT metadata, not bytes. Chunking a small write
therefore makes it worse. It cannot be fixed with the prebuilt libraries; owning
the ESP-IDF configuration is `ROADMAP.md` v7.4 item 1.

**Geometry, for anything about legibility.** 800×480 over a 177.8 mm diagonal
is a **0.1906 mm pixel pitch**. The panel is used on a desk at about **0.9 m**,
measured — so a 13 px face subtends 6.5′ of arc against a ~5′ acuity limit and
a 16–22′ comfortable-reading band. Nothing on the panel is unresolvable; an
argument of the form "X disappears at distance" does not apply to this
installation and has twice been wrong. If you wall-mount yours, that changes,
and the table in `CLAUDE.md` gives the other five faces.

## Network (example setup — adapt to yours)
Give the ESP32 a stable address (DHCP reservation or the on-device static-IP screen).
Feeder: adsb.im on a Raspberry Pi — port 80 = Flask config app, port 8080 = tar1090
(`/data/aircraft.json`). If the feeder is on a different VLAN/subnet than the display,
add a firewall pass rule TCP → <feeder-ip>:8080 from the display's network.
