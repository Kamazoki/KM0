# Set up your KM0

For anyone who was **given a KM0** (already flashed). You'll connect it to your Wi-Fi and your own Strava account. It takes about 10 minutes, once.

> Building your own from a bare board? Start with [Build your own](build.md), then come back here.

**You need**

- Your KM0 and a USB-C power source (a phone charger or a computer port).
- A computer with **Chrome or Edge**, or an Android phone with Chrome. Safari and Firefox don't support Bluetooth on web pages. On iPhone, use the free [Bluefy](https://apps.apple.com/app/bluefy-web-ble-browser/id1492822055) browser.
- Your Wi-Fi name and password. KM0 needs a **2.4 GHz** network; most home routers have one.
- A Strava account.

---

## 1. Power it on

Plug in the USB-C cable. After the KM0 splash, the screen says **SETUP** with its Bluetooth name in orange (`KM0-XXXX`, the last 4 characters differ on every unit).

<p>
<img src="img/splash.png" width="170" alt="Boot splash">
<img src="img/setup-screen.png" width="170" alt="Setup screen with the Bluetooth name">
</p>

## 2. Open the setup page

Open **[kamazoki.github.io/KM0/setup.html](https://kamazoki.github.io/KM0/setup.html)** in Chrome or Edge. You can also open the `km0-setup.html` file you received: double-click it, and make sure it opens in Chrome or Edge.

The page lives entirely in your browser; your passwords are only ever sent to the KM0 itself, over Bluetooth.

![The setup page](img/setup-page.png)

## 3. Connect (step 01)

Click **Connect display**, pick `KM0-XXXX` in the list and click **Pair**. The dot turns green and the KM0 shows a thin orange line blinking at the bottom edge while the page is connected.

- KM0 can be found for **10 minutes after power-on**. Missed the window? Hold the **BOOT** button for 2 seconds, or unplug and replug.
- On a Mac, the first time, macOS may ask to let Chrome use Bluetooth: allow it in *System Settings → Privacy & Security → Bluetooth*.

## 4. Wi-Fi (step 02)

Click **Scan networks**, pick yours, type the password and click **Join network**. After a few seconds you'll see *Connected* with the KM0's address.

## 5. Strava (step 03)

Strava requires each person to use their **own free "API application"**. It's a 2-minute form, and you only do it once.

1. Open [strava.com/settings/api](https://www.strava.com/settings/api) (log in if asked) and fill in the form:

   | Field | What to enter |
   |---|---|
   | Application Name | `KM0` (anything works) |
   | Category | *Visualizer* (any is fine) |
   | Club | leave empty |
   | Website | `http://localhost` |
   | Application Description | `My desk display` |
   | **Authorization Callback Domain** | **`localhost`** (exactly this) |

   Tick the agreement and click **Create**. If Strava asks for an app icon, upload `km0-app-icon.png` ([download](https://kamazoki.github.io/KM0/km0-app-icon.png)).
2. On the page that follows (*My API Application*), copy the **Client ID** (a number) and the **Client Secret** (click *show*, 40 characters) into the setup page.
3. Click **Authorize on Strava**. A Strava tab opens: keep **every box ticked** and click **Authorize**.
4. You land on a page saying **"This site can't be reached"**. That's normal, and it means it worked. Copy the **whole address** from the address bar (it contains `code=`), paste it into *Address after approving*, and click **Link Strava** right away (the code expires after a few minutes).

The status shows your name, and KM0 starts downloading this year's activities (about 30 seconds) with a little cyclist on screen.

<img src="img/sync.png" width="170" alt="Fetching activities">

> **Something went wrong?** Most often the callback domain isn't exactly `localhost`, or the code was used twice. Just click **Authorize on Strava** again for a fresh code.

## 6. Pages and display (steps 04 and 05)

- **Pages**: the carousel, in order. Add, remove or reorder pages, and choose a sport for each one (all sports, cycling, running, swimming, walk & hike). The preview on the right shows what each page looks like.
- **Power durations**: up to 6 of 5 s, 15 s, 30 s, 1, 2, 5, 10, 20, 30, 60 min (needs rides with a power meter), and **Best power over**: the last 30 days, the last 90 days, or this calendar month.
- **Yearly goal** (optional): adds a pace bar to the year page. Leave it empty for none.
- **Display**: seconds per page, refresh interval, km or miles, dark or light theme, brightness, night mode, upside-down mounting, time zone and the weather location (automatic, a searched city, or your current position).

Click **Save to display**. Done: you can close the page.

---

## Everyday use

| | |
|---|---|
| **Pages** | Change by themselves every few seconds. |
| **BOOT** short press | Next page. |
| **BOOT** hold 2 s | Bluetooth setup again for 10 minutes (to change settings later). |
| **KEY** short press | Night ↔ day by hand. |
| **KEY** hold 1 s | Sync with Strava now. |

- **Updates**: KM0 checks Strava every 15 minutes (adjustable). A new activity slides up as a card for a few seconds:

  <img src="img/card.png" width="170" alt="New activity card">

- **Night mode**: from sunset to sunrise (taken from the weather forecast for your location) the screen turns red and dims (Off / Dim / Red in the setup page). Until the first forecast arrives it uses 21:00 to 06:00. The KEY button switches by hand until the next sunset or sunrise.

  <img src="img/night.png" width="170" alt="Night mode">

- **After a power cut**: KM0 reconnects and shows your numbers again on its own.

## The pages

On the **AMOLED**:

![The pages on the AMOLED](img/amoled/gallery.png)

**Last ride** draws your newest ride's route in orange, with the segments in white. Below it are the three best segment results, closest to the KOM first: a solid **KOM** badge when you took it, **2ND** to **10TH** for a top-10 placing, **PR** for a personal best. Underneath each is your time and how far off the KOM you were, in orange when it was within 5% (a KOM in reach). Rides recorded without GPS show no route. **Lifetime** shows Strava's all-time totals; Strava only counts activities whose visibility is set to *Everyone*, so private rides are missing from it.

On the **LCD**:

| | | | |
|:-:|:-:|:-:|:-:|
| <img src="img/today.png" width="150"><br>Today | <img src="img/week.png" width="150"><br>This week | <img src="img/month.png" width="150"><br>This month | <img src="img/year.png" width="150"><br>This year (+ goal) |
| <img src="img/power.png" width="150"><br>Best power | <img src="img/weather.png" width="150"><br>Weather today | <img src="img/arcade.png" width="150"><br>Arcade rider | |

The LCD also has the *Last ride* (route and two segments) and *Lifetime* pages, in the same compact style.

The orange bar under each title shows how much of the day, week, month or year has gone by. *Moving time* is the time in motion, as on Strava. Best power is computed by KM0 from your power-meter rides over the last 30 days (or 90 days, or the calendar month: *Best power over* in the setup page). Rides without a power meter, like most e-bike commutes, don't count.

## Troubleshooting

| Problem | Fix |
|---|---|
| `KM0-XXXX` isn't in the Bluetooth list | Hold **BOOT** 2 s (or replug), stay within a few metres, and use Chrome or Edge. On a Mac, allow Bluetooth for Chrome in System Settings. |
| *Connect display* is greyed out | The browser has no Web Bluetooth: use Chrome or Edge (or Bluefy on iPhone). |
| Wi-Fi: *could not join* | Check the password. KM0 can't use 5 GHz-only networks or networks with a login page (hotels, some offices). |
| Strava: *Bad Request* or *invalid code* | Authorize again for a fresh code. Check the callback domain is exactly `localhost`. |
| Top-right says **RELINK** | The Strava link was revoked or expired: redo step 03. |
| Top-right says **OFFLINE** | No internet. KM0 keeps showing the last numbers and retries every minute. |
| Numbers look wrong | Hold **KEY** 1 s to sync now. Check each page's sport filter. |
| Start over | Setup page → *Maintenance* → **Factory reset** (erases Wi-Fi, Strava and settings). |

## Privacy

Your Wi-Fi password and Strava keys are stored **only on the KM0**. It talks directly to Strava (encrypted, certificate-checked), to [Open-Meteo](https://open-meteo.com) for the weather, and, only when no weather location is set, to [ipapi.co](https://ipapi.co) to guess your city. Nothing goes through any other server.
