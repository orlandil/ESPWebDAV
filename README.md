# ESPWebDAV for the FYSETC SD-WIFI — fixed and improved

🇬🇧 English · 🇮🇹 [Italiano](README.it.md)

An alternative firmware for the **FYSETC SD-WIFI** (the version with the card reader and the on-board
USB-serial chip, ESP8285). It sits in the SD slot of a 3D printer and lets you send G-code over WiFi
instead of moving the card back and forth.

It is the [FYSETC ESPWebDAV](https://github.com/FYSETC/ESPWebDAV) firmware (v1.1.1, itself a fork of
[ardyesp/ESPWebDAV](https://github.com/ardyesp/ESPWebDAV)) with a set of bug fixes and a few additions.
The way it shares the card with the printer is unchanged: the SD-WIFI only touches the card when the
printer has left it alone for 20 seconds.

Ready-made firmware: see [Releases](../../releases).

## What changed compared to FYSETC v1.1.1

**Bugs that could freeze the module, crash it or damage files**

1. A client that connects and sends nothing (a port scanner, a phone going to sleep) froze the server
   until a reset. Now it is dropped after 3 seconds.
2. A WebDAV `LOCK` request with a body longer than 1 KB wrote past a buffer. HTTP request and header
   lines are now limited too.
3. The card was mounted only once, at power-on. After the printer (or the card reader) had written to it,
   the module kept using an old copy of the FAT and could overwrite those files. The card is now mounted
   again whenever the printer has used it, or when it has not been used for 5 seconds.
4. An upload that slowed down for a moment was saved with its data shifted, without any error. Now a
   block is written only when it has arrived whole. On a fragmented card (no contiguous free space) the
   file is written the normal way instead of failing. Uploading an empty file now empties it.
5. The interrupt that watches the printer's chip-select line ran from flash, so it could crash the module
   while the flash was being written (settings, firmware update). It now runs from IRAM.
6. SdFat 1.x redefines `F()` on the ESP8266, so every "flash" string actually lived in RAM. The core's
   `F()` is restored, so page texts and WebDAV replies stay in flash (about 9 KB of RAM saved in this
   version).

**Things that did not work**

7. With no SD card at power-on, the module never tried again until a reset. Now it tries at every request.
8. With no WiFi at power-on (router still starting after a power cut) the module gave up after 30 seconds.
   It now tries again every minute, and reconnects after a WiFi loss. `ip.gcode` is rewritten only when
   the address changes.
9. SSIDs and passwords with spaces, `;`, `*` or `\` now work, from `SETUP.INI` and from `M50`/`M51`.
   A `SETUP.INI` saved by Windows Notepad (UTF-8 with BOM) is read correctly. An empty `PASSWORD` means
   an open network.
10. `DELETE` now removes folders that contain files.
11. `COPY` was announced but not implemented: it now copies files and whole folders.
12. `MOVE` now decodes the destination (spaces, `+`, `%xx`) and honours `Overwrite`. Moving or copying a
    folder into itself is refused instead of looping.
13. Names with `&`, `<`, spaces and so on are encoded in WebDAV replies (they broke the file list), and a
    `+` in a file name no longer turns into a space.
14. Files get the real date and time (NTP), in the time zone set in `SETUP.INI`. Before, every file was
    dated 1980 or 2000.

**New**

15. **A web page** for any browser (`http://<module IP>/`): file list (folders first, size, date),
    download, upload with a button or by dragging files onto the page (progress and speed shown, asks
    before replacing a file), delete files and folders, free space on the card. English, or Italian when
    the browser is in Italian.
16. **Firmware update from that page** (bottom of the main page). Nothing runs in the background, so it
    costs nothing until you use it. It is refused while the printer is using the card, and the module
    checks that the file is an ESP8266 firmware of this project before switching to it; otherwise the
    running firmware stays.
17. **Diagnosis when the card is not found.** Under "No SD card" the module says why: the card's error
    code (also after a second try at 4 MHz), whether something else is moving the card's lines, whether
    the module can drive each line high and low, and its own supply voltage. If a slower clock works, the
    module keeps it.

## First installation (USB cable)

1. Download `sd-wifi-webdav-<version>.bin` from [Releases](../../releases).
2. Set the switch on the module to **USB2UART**.
3. Hold the **FLSH** button, connect the module to the computer with the USB cable, release FLSH.
4. Write the firmware at address 0, for example with [esptool](https://github.com/espressif/esptool):
   ```
   esptool.py --port COM3 write_flash 0x0 sd-wifi-webdav-<version>.bin
   ```
   (`/dev/ttyUSB0` on Linux, `/dev/cu.usbserial-…` on macOS.)
5. Press **RST** to start it.
6. **Unplug the module and plug it in again once.** Right after a USB upload the ESP8266 refuses
   firmware updates over WiFi ("Invalid bootstrapping state") until it is power-cycled.

Later versions can be installed from the web page.

## Configuration

The card must be FAT16 or FAT32 (exFAT is not supported: see Limits).

**SETUP.INI** in the root of the card (example in [`ini/`](ini/SETUP.INI)):

```
SSID=My network
PASSWORD=my password
TIMEZONE=+1
DST=EU
```

- `TIMEZONE` (optional): offset from UTC in standard time, e.g. `+1`, `-5`, `+5:30`. Default `+1`.
- `DST` (optional): summer time rule, `EU`, `US` or `NONE`. Default `EU`.

WiFi and time zone are saved in the module, so they stay even if the file is removed.

**Serial commands** (switch on USB2UART, 115200 baud): `M50 <ssid>`, `M51 <password>`, `M52` (connect),
`M53` (status). The module prints its IP address on the serial port, and writes it to `ip.gcode` on the
card: "printing" that file shows the address on the printer's display.

## Use

- **Browser**: open `http://<module IP>/`.
- **As a network drive (WebDAV)**: Windows Explorer `\\<module IP>\DavWWWRoot`, or Map network drive.
  macOS Finder: Go → Connect to Server → `http://<module IP>/`. Linux file managers: `dav://<module IP>/`.

**With the printer**

- After uploading a file, refresh/initialise the card from the printer's menu before printing, so the
  printer reads the card again and sees the new file.
- While the printer is using the card (printing, browsing the SD menu) and for 20 seconds afterwards,
  the module answers "The printer is using the SD card".
- Do not open the printer's SD menu while an upload is running: both would drive the card at the same
  time. The module cannot prevent this, because the printer does not ask.

**Printers tried**

- **Creality Ender 3 V3 SE (stock firmware): does not work while the module is in the printer.** The
  printer reads the card through the module, but the module cannot: the card does not answer its first
  command (error 0x20), also at 4 MHz, with a freshly inserted card, with USB power and with the switch
  on USB2UART. Every line can be driven, nothing else is moving them and the supply is 3.5 V; outside the
  printer the same module and card work. The likely cause is that the printer keeps its SD outputs
  driven even when idle (clock low, MOSI and CS high), so the module's signals do not reach the card
  cleanly. The original FYSETC firmware shares the bus the same way, so it is not expected to do better.
  Reports from other printers are welcome.

## Limits

- File names with accented letters show as `?` and cannot be created (SdFat 1.x).
- exFAT cards (most cards of 64 GB and more) must be reformatted as FAT32.
- One client at a time; uploads at about 250 KB/s.
- No password: anyone on your WiFi can read and change the card.
- The free space is counted by reading the whole FAT: about 4 seconds on an 8 GB card. It is counted
  again only after a change.

## Building

**PlatformIO** (recommended): `pio run`, upload with `pio run -t upload`. The versions are pinned in
[`platformio.ini`](platformio.ini): ESP8266 core 2.4.2 (`espressif8266@1.8.0`) and SdFat 1.1.4. Newer
cores do not build with SdFat 1.x.

**Arduino IDE**: the sources are in the root as before. Use ESP8266 core **2.4.2**, SdFat **1.1.4** and
the board "Generic ESP8285 Module".

The firmware contains the marker `FYSETC-SDWIFI-FW1`: the web update refuses files without it. Keep it
if you build your own version.

## Tests

[`tests/`](tests) contains the tests used on the real module (they create and delete their own folders
on the card):

- `python3 tests/test_webdav.py <ip>`: 16 WebDAV checks (uploads, slow and interrupted uploads, odd names,
  COPY/MOVE/DELETE, LOCK with a long body, silent client, NTP dates).
- `python3 tests/test_page.py <ip> <firmware.bin>`: the web page in a real browser (Playwright), ending
  with a firmware update.

## License

GPL-3.0, like [ardyesp/ESPWebDAV](https://github.com/ardyesp/ESPWebDAV) on which this is based. See
[LICENSE](LICENSE).
