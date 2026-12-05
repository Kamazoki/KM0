# KM0

**Chaque sortie commence au km 0.**
A small, quiet desk display for your Strava numbers, built on a LilyGO T-Display-S3 (1.9″ LCD or 1.91″ AMOLED).

![KM0 pages](guide/img/gallery.png)

Today, this week, this month and this year (distance, moving time, sessions, climb, plus an optional yearly goal with a pace bar), best power over the last 30 days (or 90, or the calendar month), today's weather with sunrise and sunset, and a little arcade rider. New activities slide up as a card, and from sunset to sunrise the screen turns red and dims.

## Get started

| | |
|---|---|
| **I was given a KM0** | [Set up your KM0](guide/setup.md): Bluetooth, Wi-Fi and Strava from the setup page, about 10 minutes. |
| **I'm building my own** | [Build your own](guide/build.md): get a T-Display-S3 (LCD or AMOLED), flash it from your browser, then set it up. |

Web pages (GitHub Pages): [home](https://kamazoki.github.io/KM0/) · [setup page](https://kamazoki.github.io/KM0/setup.html) · [web flasher](https://kamazoki.github.io/KM0/flash.html)

## Buttons

| Button | Short press | Hold |
|---|---|---|
| **BOOT** (IO0) | Next page | 2 s: Bluetooth setup for 10 minutes |
| **KEY** (IO14 on LCD, IO21 on AMOLED) | Night ↔ day | 1 s: sync with Strava now |
| **RST** | Restart | |

## Under the hood

ESP32-S3 firmware (PlatformIO, Arduino, LovyanGFX, NimBLE, ArduinoJson) and a single-file Web Bluetooth setup page. Your Wi-Fi password and Strava keys stay on the device, which talks directly to Strava and Open-Meteo.

- Totals come from each activity's local start time (weeks start on Monday) and use moving time, as Strava does.
- Sync: a full download of the year once a day, otherwise only the last few days (1 request), cached in flash so numbers show right after boot.
- Best power is computed on the device from each power-meter ride's watts stream, downloaded once and cached.

Project layout, serial debug keys and how to publish a new version: [guide/build.md](guide/build.md#for-tinkerers).

---

KM0 by [minigorille.com](https://minigorille.com) · [MIT license](LICENSE) · works with Strava · not affiliated with or endorsed by Strava · font: [Inter](https://rsms.me/inter/) (SIL OFL).
