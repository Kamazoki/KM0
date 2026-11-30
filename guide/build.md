# Build your own KM0

For anyone with a **bare LilyGO T-Display-S3**. You'll flash KM0 onto it, then set it up like any other KM0.

## 1. Get the hardware

| Part | Notes |
|---|---|
| **LilyGO T-Display-S3** | The **1.9″ LCD** version (170 × 320, ST7789), ESP32-S3 with **16 MB flash and 8 MB PSRAM**. Headers soldered or not, it doesn't matter. ✗ Not the T-Display-S3 *AMOLED*, *Long* or *Pro*: they use different screens. The touch version has the same screen and should work, but it hasn't been tested. |
| USB-C cable | It must carry **data**, not just charge. |
| Power | Any USB charger. A 3.7 V LiPo battery on the JST connector works too, but KM0 is meant to stay plugged in. |
| Case (optional) | Any T-Display-S3 case. KM0 is used in portrait; the setup page has an *upside down* option if the USB ends up on top. |

**About the two LEDs:** the board's green power LED and red charge LED are wired in hardware, so firmware can't switch them off. The red one stays lit or flickers when no battery is connected. A dab of black tape hides them.

## 2. Flash KM0

Pick one of these three ways.

### A. From the browser (easiest)

1. Plug the board into a computer and open **[kamazoki.github.io/KM0/flash.html](https://kamazoki.github.io/KM0/flash.html)** in **Chrome or Edge**.
2. Click **Install KM0** and pick the port called `USB JTAG/serial debug unit` (on a Mac: `cu.usbmodem…`).
3. Accept **Erase device** (first install), and wait for *Installation complete*.
4. Press **RST** or replug. You'll see the KM0 splash, then **SETUP**.

![The flasher page](img/flash-page.png)

> **The board isn't in the list?** Put it in download mode: hold **BOOT**, tap **RST**, release **BOOT**, and click Install again. Press **RST** once after flashing. Still nothing? Try another cable; it's very often a charge-only cable.

### B. With esptool (command line)

Download the latest `km0-<version>.bin` from the [Releases page](https://github.com/Kamazoki/KM0/releases/latest) (also in [`docs/firmware/`](../docs/firmware)), then:

```bash
pip install esptool
```

```bash
esptool.py --chip esp32s3 write_flash 0x0 km0-1.0.1.bin
```

This merged image also clears the settings, which is right for a first install. To update a board **and keep its Wi-Fi and Strava link**, use the browser flasher without *Erase*, or option C.

### C. Build from source (PlatformIO)

```bash
pip install platformio
```

```bash
git clone git@github.com:Kamazoki/KM0.git && cd KM0
```

```bash
pio run -t upload
```

PlatformIO downloads the ESP32 toolchain and libraries on the first build (a few minutes). Watch the logs with `pio device monitor`.

## 3. Set it up

Follow **[Set up your KM0](setup.md)** from step 2: Bluetooth, Wi-Fi, Strava, pages.

---

## For tinkerers

**Project layout**

| Path | What |
|---|---|
| `src/main.cpp` | State machine, buttons, carousel, Bluetooth commands |
| `src/display.cpp` | All rendering: pages, weather icons, arcade rider, night skin, cards |
| `src/strava.cpp` | OAuth, incremental activity sync, power curves, flash caches |
| `src/weather.cpp` | Open-Meteo forecast and IP-based location |
| `src/ble_setup.cpp` | Bluetooth (NimBLE) service used by the setup page |
| `src/config.cpp` | Settings stored in flash (NVS) |
| `setup/km0-setup.html` | The setup page (a single file, Web Bluetooth) |
| `docs/` | The GitHub Pages site: home, setup page, web flasher, firmware |
| `tools/gen_fonts.py` | Turns the Inter TTFs into anti-aliased fonts in `src/fonts/` |
| `tools/screenshot.py` | Pulls screenshots from a connected KM0 over USB |
| `tools/release.sh` | Builds the firmware and refreshes `docs/` |

**Publishing a new version**

1. Bump `FW_VERSION` in `src/app.h`.
2. Run `tools/release.sh`. It builds, writes `docs/firmware/` (merged image, separate parts and `manifest.json`), and copies the setup page and screenshots into `docs/`.
3. Commit and push. The web flasher serves the new version.

**Serial debug keys** (115200 baud over USB): `S` screenshot, `N`/`P` next/previous page, `R` sync now, `T` night/day toggle, `X`/`Y` night skin on/off, `C` new-activity card, `F` sync screen, `U` setup screen, `H` splash, `W` pretend the forecast is stale (tests the weather retry). A line of JSON runs a setup command, for example `{"cmd":"status"}`, and `{"cmd":"demo"}` loads sample data (used for these screenshots) until the next reboot.

**How it works, briefly**

- The setup page talks to the KM0 over Bluetooth using newline-delimited JSON. Secrets go one way only: the KM0 never sends them back.
- The KM0 exchanges the Strava code itself and keeps the refresh token in flash (NVS).
- Sync: a full download of the year once a day, otherwise only the last few days (1 request). Activities are cached in LittleFS, so numbers show right after boot.
- Best power: KM0 fetches each new power-meter ride's watts stream once, computes the best averages for 10 durations, and caches the result.
- TLS is verified against bundled root certificates (`src/certs.h`).
- Font: [Inter](https://rsms.me/inter/) (SIL Open Font License).
