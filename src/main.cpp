// KM0 — a quiet little cycling stats display (works with Strava) for the LilyGO T-Display S3.
//
// Buttons (portrait):  BOOT (GPIO0)  short = next page,          hold = Bluetooth setup for 10 min
//                      KEY  (GPIO14) short = night/day toggle,   hold = sync now
#include <WiFi.h>
#include "app.h"
#include "ble_setup.h"
#include "display.h"
#include "strava.h"
#include "net.h"

// Big anti-aliased glyphs are rasterised on the stack by LovyanGFX: give the loop task room.
SET_LOOP_TASK_STACK_SIZE(32 * 1024);

#ifdef KM0_AMOLED
static const int BTN_PREV = 0, BTN_NEXT = 21;  // AMOLED board: the second button is on IO21
#else
static const int BTN_PREV = 0, BTN_NEXT = 14;
#endif
static const uint32_t BLE_WINDOW_MS = 10UL * 60 * 1000;

static String devName;
static uint32_t bleUntil = 0;
static int page = 0;
static uint32_t lastFlip = 0, lastMinute = 0;
static uint32_t shownVersion = 0xFFFFFFFF;
static String shownScreen;
static bool carousel = false;
static int serialNav = 0;  // debug page navigation over serial

// ---------- buttons ----------
struct Button {
  int pin;
  bool down = false, longFired = false;
  uint32_t since = 0;
  explicit Button(int p) : pin(p) {}
};
static Button bPrev(BTN_PREV), bNext(BTN_NEXT);

// returns 1 short press, 2 long press, 0 nothing
static int pollButton(Button& b) {
  bool d = digitalRead(b.pin) == LOW;
  uint32_t now = millis();
  if (d && !b.down) {
    b.down = true;
    b.longFired = false;
    b.since = now;
  } else if (d && b.down && !b.longFired && now - b.since > 1200) {
    b.longFired = true;
    return 2;
  } else if (!d && b.down) {
    b.down = false;
    if (!b.longFired && now - b.since > 30) return 1;
  }
  return 0;
}

// ---------- helpers ----------
static const char* syncStateName() {
  switch (syncState) {
    case SYNC_RUNNING: return "syncing";
    case SYNC_OFFLINE: return "offline";
    case SYNC_AUTH: return "auth_error";
    case SYNC_ERROR: return "error";
    case SYNC_RATE: return "rate_limited";
    default: return "ok";
  }
}

static bool configured() { return cfg.hasWifi() && cfg.hasStrava(); }

static void openBleWindow() {
  bleUntil = millis() + BLE_WINDOW_MS;
  if (!bleAdvertising()) bleAdvertise(true);
  shownScreen = "";
  shownVersion--;  // force redraw to show the BT mark
}

static bool connectWifi(const String& ssid, const String& pass, uint32_t timeoutMs) {
  WiFi.disconnect(false, false);
  delay(100);
  WiFi.begin(ssid.c_str(), pass.c_str());
  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < timeoutMs) delay(200);
  return WiFi.status() == WL_CONNECTED;
}

// Night = between today's sunset and sunrise (from the weather forecast); 21:00-06:00 until a forecast arrives.
static bool isNightTime(const struct tm& lt) {
  int rise = -1, set = -1;
  xSemaphoreTake(dataMutex, portMAX_DELAY);
  if (weather.valid) rise = weather.sunrise, set = weather.sunset;
  xSemaphoreGive(dataMutex);
  int m = lt.tm_hour * 60 + lt.tm_min;
  if (rise >= 0 && set > rise) return m >= set || m < rise;
  return lt.tm_hour >= 21 || lt.tm_hour < 6;
}

// KEY toggles night/day by hand; the override lasts until the schedule next flips (sunset / sunrise)
static int8_t nightOverride = -1;  // -1 none, 0 forced day, 1 forced night (red)
static bool overrideSched = false;
static bool nightNow = false;

static void applyNightDim() {
  struct tm lt;
  if (!timeValid()) return;
  localNaiveNow(&lt);
  bool sched = cfg.night && isNightTime(lt);
  if (nightOverride >= 0 && sched != overrideSched) nightOverride = -1;  // schedule boundary passed: back to auto
  bool night = nightOverride >= 0 ? nightOverride == 1 : sched;
  bool red = nightOverride == 1 || (night && cfg.night == 2);
  uint8_t level = night ? min(cfg.brightness, cfg.nightBrightness) : cfg.brightness;
  static int lastLevel = -1;
  if (level != lastLevel)
    Serial.printf("[night] %s, brightness %u (day %u, night %u)\n", night ? (red ? "night red" : "night dim") : "day",
                  level, cfg.brightness, cfg.nightBrightness);
  lastLevel = level;
  nightNow = night;
  displayBrightness(level);
  if (displayNight(red)) {  // skin changed: redraw whatever is on screen
    shownScreen = "";
    shownVersion--;
  }
}

// ---------- BLE commands ----------
static void toggleNight() {
  struct tm lt;
  localNaiveNow(&lt);
  overrideSched = cfg.night && isNightTime(lt);
  nightOverride = nightNow ? 0 : 1;
  applyNightDim();
}

// Internet time: (re)started whenever Wi-Fi gets an address, so the first request isn't lost
// while the network is still coming up (it otherwise waits a long retry before asking again).
static void startClock() { configTzTime(cfg.tz.c_str(), "pool.ntp.org", "time.google.com", "time.cloudflare.com"); }

static void sendInfo() {
  JsonDocument out;
  out["type"] = "info";
  out["fw"] = FW_VERSION;
#ifdef KM0_AMOLED
  out["board"] = "amoled";  // lets the setup page preview the right layout
#else
  out["board"] = "lcd";
#endif
  out["name"] = devName;
  JsonObject w = out["wifi"].to<JsonObject>();
  w["ssid"] = cfg.ssid;
  w["connected"] = WiFi.status() == WL_CONNECTED;
  if (WiFi.status() == WL_CONNECTED) {
    w["ip"] = WiFi.localIP().toString();
    w["rssi"] = WiFi.RSSI();
  }
  JsonObject s = out["strava"].to<JsonObject>();
  s["linked"] = cfg.hasStrava();
  s["athlete"] = cfg.athlete;
  s["client_id"] = cfg.clientId;
  s["state"] = syncStateName();
  s["message"] = syncMessage;
  s["activities"] = (int)data.acts.size();
  s["synced_at"] = (long)data.syncedAt;
  configToJson(out["settings"].to<JsonObject>());
  bleSend(out);
}


// Demo mode: made-up but plausible numbers, used for the screenshots in the guides (no personal data).
// Nothing is saved; a reboot brings the real data back.
static void loadDemo() {
  demoMode = true;
  struct tm lt;
  int64_t now = localNaiveNow(&lt);
  int64_t today = daysFromCivil(lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday) * 86400;
  int64_t yearStart = daysFromCivil(lt.tm_year + 1900, 1, 1) * 86400;
  std::vector<Act> acts;
  uint32_t seed = 12345;
  auto rnd = [&](int lo, int hi) { seed = seed * 1103515245 + 12345; return lo + (int)((seed >> 16) % (hi - lo + 1)); };
  for (int64_t d = yearStart; d < today; d += 86400) {
    if (rnd(0, 9) < 4) continue;  // ride on about 6 days in 10
    Act a = {};
    a.id = 1000 + acts.size();
    a.localTs = d + rnd(7, 17) * 3600;
    a.dist = rnd(35, 100) * 1000.0f;
    a.moving = (int32_t)(a.dist / 1000 / rnd(24, 30) * 3600);
    a.elev = rnd(150, 1300);
    a.sport = rnd(0, 9) < 8 ? SP_RIDE : SP_RUN;
    if (a.sport == SP_RUN) a.dist /= 6, a.moving = (int32_t)(a.dist / 1000 * 330), a.elev /= 8;
    a.watts = a.sport == SP_RIDE;
    a.avgWatts = a.watts ? rnd(180, 260) : 0;
    strlcpy(a.name, a.sport == SP_RIDE ? "Morning Ride" : "Easy Run", sizeof(a.name));
    acts.push_back(a);
  }
  Act t = {};  // today's ride, for the Today page and the new-activity card
  t.id = 999999;
  t.localTs = max(today + 60, now - 2 * 3600);  // a couple of hours ago, still today
  t.dist = 42300;
  t.moving = 3660;
  t.elev = 412;
  t.sport = SP_RIDE;
  t.watts = true;
  t.prs = 2;
  t.avgWatts = 231;
  strlcpy(t.name, "Coffee loop", sizeof(t.name));
  acts.push_back(t);

  const uint16_t pw[N_POWER] = {1024, 890, 702, 512, 428, 366, 331, 309, 296, 278};
  Weather w;
  w.valid = true;
  w.now = 9;
  w.tmax = 12;
  w.tmin = 6;
  w.code = 2;
  w.precip = 20;
  w.sunrise = 7 * 60 + 58;
  w.sunset = 16 * 60 + 59;
  w.place = "Paris";
  const float temps[24] = {5, 5, 4, 4, 4, 5, 6, 7, 8, 9, 10, 11, 12, 12, 11, 10, 9, 8, 8, 7, 7, 6, 6, 5};
  const uint8_t rain[24] = {0, 0, 0, 0, 10, 20, 30, 20, 10, 0, 0, 0, 0, 0, 10, 20, 40, 60, 50, 30, 10, 0, 0, 0};
  memcpy(w.hourT, temps, sizeof(temps));
  memcpy(w.hourP, rain, sizeof(rain));
  w.hourly = true;
  w.at = time(nullptr);


  // last ride: a made-up loop with three segments; lifetime totals
  LastRide* lr = (LastRide*)ps_malloc(sizeof(LastRide));
  if (lr) {
    new (lr) LastRide();
    lr->valid = lr->detailed = true;
    lr->act = t;
    lr->act.moving = 6060;
    lr->kudos = 14;
    static const float wp[][2] = {{0, 0},     {.3f, -.05f}, {.55f, -.3f}, {.6f, -.62f}, {.82f, -.8f}, {1.1f, -.78f},
                                  {1.25f, -.55f}, {1.5f, -.5f}, {1.62f, -.2f}, {1.45f, .05f}, {1.5f, .35f}, {1.25f, .55f},
                                  {.95f, .5f}, {.78f, .7f},  {.45f, .66f}, {.3f, .4f},  {.08f, .3f},  {0, 0}};
    const int nw = sizeof(wp) / sizeof(wp[0]);
    for (int i = 0; i + 1 < nw; i++)
      for (int j = 0; j < 10 && lr->nPts < ROUTE_MAX; j++) {
        float f = j / 10.0f, wob = sinf(f * (float)M_PI) * 0.025f;
        lr->pts[lr->nPts][0] = wp[i][0] + (wp[i + 1][0] - wp[i][0]) * f + (rnd(0, 100) / 100.0f - .5f) * wob;
        lr->pts[lr->nPts][1] = wp[i][1] + (wp[i + 1][1] - wp[i][1]) * f + (rnd(0, 100) / 100.0f - .5f) * wob;
        lr->nPts++;
      }
    lr->pts[lr->nPts][0] = 0, lr->pts[lr->nPts][1] = 0, lr->nPts++;
    lr->segCount = 18;
    lr->koms = 1;
    lr->nSegs = 3;
    auto seg = [](SegResult& g, const char* n, int32_t t, int32_t kom, uint8_t kr, uint8_t pr, uint16_t a, uint16_t b) {
      strlcpy(g.name, n, sizeof(g.name));
      g.time = t, g.komTime = kom, g.komRank = kr, g.prRank = pr, g.a = a, g.b = b;
    };
    seg(lr->segs[0], "Rue du Moulin", 108, 108, 1, 1, 22, 40);
    seg(lr->segs[1], "C\xC3\xB4te de la Butte", 270, 264, 2, 1, 74, 88);
    seg(lr->segs[2], "Bois sprint", 52, 41, 0, 1, 126, 138);
  }
  Lifetime life;
  life.valid = true;
  life.ride = {2318, 48213000.0f, 512400.0f, 2041 * 3600};
  life.run = {214, 1830000.0f, 21000.0f, 170 * 3600};
  life.swim = {12, 18000.0f, 0, 6 * 3600};
  life.longest = 214000;
  life.biggestClimb = 3120;
  life.at = time(nullptr);

  xSemaphoreTake(dataMutex, portMAX_DELAY);
  if (lr) lastRide = *lr;
  lifetime = life;
  data.acts.swap(acts);
  memcpy(data.power, pw, sizeof(pw));
  data.powerRides = 9;
  data.valid = true;
  weather = w;
  newAct = t;
  xSemaphoreGive(dataMutex);
  free(lr);
  cfg.athlete = "Alex";  // in RAM only
  syncState = SYNC_IDLE;
  dataVersion++;
}

static void handleCommand(const String& line) {
  JsonDocument in;
  JsonDocument out;
  if (deserializeJson(in, line)) {
    out["type"] = "error";
    out["error"] = "bad json";
    bleSend(out);
    return;
  }
  String cmd = in["cmd"] | "";
  Serial.printf("[ble] cmd %s\n", cmd.c_str());
  bleUntil = millis() + BLE_WINDOW_MS;  // activity keeps the window open

  if (cmd == "hello" || cmd == "status") {
    sendInfo();

  } else if (cmd == "scan") {
    bleLog("Scanning Wi-Fi...");
    int n = WiFi.scanNetworks(false, false);
    out["type"] = "scan";
    JsonArray arr = out["networks"].to<JsonArray>();
    std::vector<String> seen;
    for (int i = 0; i < n && arr.size() < 15; i++) {
      String ssid = WiFi.SSID(i);
      if (!ssid.length() || std::find(seen.begin(), seen.end(), ssid) != seen.end()) continue;
      seen.push_back(ssid);
      JsonObject o = arr.add<JsonObject>();
      o["ssid"] = ssid;
      o["rssi"] = WiFi.RSSI(i);
      o["secure"] = WiFi.encryptionType(i) != WIFI_AUTH_OPEN;
    }
    WiFi.scanDelete();
    bleSend(out);

  } else if (cmd == "wifi") {
    String ssid = in["ssid"] | "", pass = in["pass"] | "";
    out["type"] = "wifi";
    if (!ssid.length()) {
      out["ok"] = false;
      out["error"] = "missing network name";
    } else {
      displayMessage("WI-FI", "Connecting", ssid);
      shownScreen = "";
      bleLog("Connecting to " + ssid + "...");
      bool ok = connectWifi(ssid, pass, 20000);
      out["ok"] = ok;
      if (ok) {
        cfg.ssid = ssid;
        cfg.pass = pass;
        configSave();
        out["ip"] = WiFi.localIP().toString();
        if (cfg.hasStrava()) syncStart();
      } else {
        out["error"] = WiFi.status() == WL_NO_SSID_AVAIL ? "network not found" : "could not join (check the password)";
        if (cfg.hasWifi()) WiFi.begin(cfg.ssid.c_str(), cfg.pass.c_str());  // back to the old one
      }
    }
    bleSend(out);

  } else if (cmd == "strava") {
    String id = in["client_id"] | "", secret = in["client_secret"] | "", code = in["code"] | "";
    out["type"] = "strava";
    String err;
    bleLog("Linking Strava...");
    if (!id.length() || !secret.length() || !code.length()) {
      out["ok"] = false;
      out["error"] = "client id, secret and code are required";
    } else if (stravaExchangeCode(id, secret, code, err)) {
      out["ok"] = true;
      out["athlete"] = cfg.athlete;
      { // forget the old account's numbers right away
        xSemaphoreTake(dataMutex, portMAX_DELAY);
        data = DataSet();
        xSemaphoreGive(dataMutex);
      }
      syncStart();
    } else {
      out["ok"] = false;
      out["error"] = err;
    }
    bleSend(out);

  } else if (cmd == "settings") {
    JsonObjectConst s = in["settings"].is<JsonObjectConst>() ? in["settings"].as<JsonObjectConst>() : in.as<JsonObjectConst>();
    configApplySettings(s);
    configSave();
    startClock();
    displayApplySettings();
    applyNightDim();
    if (s["pages"].is<JsonArrayConst>() || page >= (int)cfg.pages.size()) page = 0;
    shownScreen = "";
    shownVersion--;
    out["type"] = "settings";
    out["ok"] = true;
    bleSend(out);

  } else if (cmd == "demo") {  // sample data for screenshots, until reboot
    loadDemo();
    out["type"] = "demo";
    out["ok"] = true;
    bleSend(out);

  } else if (cmd == "refresh") {
    syncNow();
    out["type"] = "refresh";
    out["ok"] = true;
    bleSend(out);

  } else if (cmd == "unlink") {
    cfg.refreshToken = cfg.accessToken = "";
    cfg.tokenExpiry = 0;
    cfg.athlete = "";
    configSave();
    out["type"] = "unlink";
    out["ok"] = true;
    bleSend(out);

  } else if (cmd == "reset") {
    out["type"] = "reset";
    out["ok"] = true;
    bleSend(out);
    delay(300);
    configReset();
    powerCacheClear();
    WiFi.disconnect(true, true);
    delay(300);
    ESP.restart();

  } else {
    out["type"] = "error";
    out["error"] = "unknown command";
    bleSend(out);
  }
}

// ---------- screens ----------
static void showScreen(const String& key, const char* label, const String& title, const String& l1, const String& l2 = "",
                       bool accent = false, bool rider = false) {
  if (shownScreen == key) {
    static uint32_t lastTick = 0;
    if (rider && millis() - lastTick >= 40) {  // keep the cyclist pedalling
      lastTick = millis();
      displayMessageTick();
    }
    return;
  }
  shownScreen = key;
  carousel = false;
  displayMessage(label, title, l1, l2, accent, rider);
}

static void updateScreen() {
  String bt = bleConnected() ? "Connected to setup page" : (bleAdvertising() ? "Bluetooth: " + devName : "");
  if (!cfg.hasWifi()) {
    return showScreen("setup" + bt, "SETUP", devName, "Open the setup page in Chrome and connect over Bluetooth",
                      bleConnected() ? "Connected" : "", true);
  }
  if (WiFi.status() != WL_CONNECTED && !data.valid) {
    return showScreen("wifi" + bt, "WI-FI", "Connecting", cfg.ssid, bt);
  }
  if (!cfg.hasStrava()) {
    return showScreen("strava" + bt, "STRAVA", "Link Strava", "Continue on the setup page", bt, true);
  }
  if (data.valid && !timeValid()) return showScreen("time" + bt, "KM0", "Connecting", cfg.ssid, bt);
  if (!data.valid) {
    if (syncState == SYNC_AUTH) return showScreen("auth", "STRAVA", "Relink Strava", syncMessage, bt, true);
    if (syncState == SYNC_ERROR || syncState == SYNC_OFFLINE || syncState == SYNC_RATE)
      return showScreen("err" + syncMessage, "SYNC", "Retrying", syncMessage, bt);
    return showScreen("sync", "STRAVA", cfg.athlete.length() ? cfg.athlete : "Syncing", "Fetching your activities", bt, false, true);
  }

  // carousel
  uint32_t now = millis();
  if (carousel) {  // a sync found a new activity: show its card over the current page
    xSemaphoreTake(dataMutex, portMAX_DELAY);
    if (newActCount > 0) {
      displayShowCard(newAct, newActCount);
      newActCount = 0;
    }
    xSemaphoreGive(dataMutex);
  }
  static bool cardWas = false;
  bool cardNow = displayCardActive();
  if (carousel && (cardNow || cardWas)) {  // animate the card; the carousel waits until it's gone
    static uint32_t lastCardFrame = 0;
    if (now - lastCardFrame >= 33 || !cardNow) {
      lastCardFrame = now;
      displayPage(page, 0);
    }
    cardWas = cardNow;
    lastFlip = now;
    return;
  }
  if (!carousel) {
    carousel = true;
    shownScreen = "";
    lastFlip = now;
    displayPage(page, 0);
    shownVersion = dataVersion;
    return;
  }
  if (cfg.pages.size() > 1 && now - lastFlip > cfg.dwell * 1000UL) {
    page = (page + 1) % cfg.pages.size();
    displayPage(page, 1);
    lastFlip = now;
    shownVersion = dataVersion;
  } else if (displayIsAnimated(page)) {
    static uint32_t lastFrame = 0;
    if (now - lastFrame >= 33) {  // ~30 fps
      lastFrame = now;
      displayPage(page, 0);
    }
  } else if (shownVersion != dataVersion || now - lastMinute > 60000) {
    lastMinute = now;
    displayPage(page, 0);
    shownVersion = dataVersion;
  }
}

static void showSplash() {
  displaySplash(cfg.athlete.length() ? "Hello, " + cfg.athlete : String("Hello"), "by minigorille.com \xc2\xb7 v" FW_VERSION);
}

// ---------- arduino ----------
void setup() {
  Serial.setRxBufferSize(2048);  // room for JSON commands sent over USB
  Serial.begin(115200);
  dataMutex = xSemaphoreCreateMutex();
  netMutex = xSemaphoreCreateMutex();
  pinMode(BTN_PREV, INPUT_PULLUP);
  pinMode(BTN_NEXT, INPUT_PULLUP);

  configLoad();
  displayBegin();

  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.onEvent([](WiFiEvent_t, WiFiEventInfo_t) { startClock(); }, ARDUINO_EVENT_WIFI_STA_GOT_IP);
  uint8_t mac[6];
  WiFi.macAddress(mac);
  char name[24];
  snprintf(name, sizeof(name), "KM0-%02X%02X", mac[4], mac[5]);
  devName = name;
  WiFi.setHostname("km0");

  showSplash();

  powerCacheInit();
  bleBegin(devName);
  openBleWindow();
  startClock();

  if (cfg.hasWifi()) WiFi.begin(cfg.ssid.c_str(), cfg.pass.c_str());
  if (configured()) syncStart();
  delay(4000);  // let the splash (and credit) be read
  Serial.printf("[boot] %s heap %u psram %u\n", devName.c_str(), ESP.getFreeHeap(), ESP.getFreePsram());
}

void loop() {
  String cmd = blePoll();
  if (cmd.length()) handleCommand(cmd);

  // close the Bluetooth window once the device is set up
  static bool wasConnected = false;
  if (bleConnected() != wasConnected) {
    wasConnected = bleConnected();
    shownScreen = "";
    shownVersion--;
    if (!wasConnected) bleUntil = millis() + 60000;  // a minute of grace after the page closes
  }
  if (bleAdvertising() && configured() && !bleConnected() && (int32_t)(millis() - bleUntil) > 0) {
    bleAdvertise(false);
    shownVersion--;
  }

  int p = pollButton(bPrev), n = pollButton(bNext);
  if (p) Serial.printf("[button] BOOT (IO%d) %s\n", BTN_PREV, p == 2 ? "hold" : "press");
  if (n) Serial.printf("[button] KEY (IO%d) %s\n", BTN_NEXT, n == 2 ? "hold" : "press");
  while (Serial.available()) {  // debug: S = screenshot, H = boot splash, N/P = next/previous page, R = sync, X/Y = night on/off
    int c = Serial.read();
    if (c == '{') {  // a JSON command, same protocol as the Bluetooth setup page
      String line = "{" + Serial.readStringUntil('\n');
      handleCommand(line);
      continue;
    }
    if (c == 'S') displayDump();
    if (c == 'H') showSplash();
    if (c == 'N') serialNav = 1;
    if (c == 'P') serialNav = -1;
    if (c == 'R') syncNow();
    if (c == 'T') toggleNight();  // same as a KEY short press
    if (c == 'W') {  // test: pretend the forecast is 2 h old and the last fetch failed (retry should fix it)
      xSemaphoreTake(dataMutex, portMAX_DELAY);
      weather.at -= 7200;
      xSemaphoreGive(dataMutex);
      weatherFailed = true;
      dataVersion++;
    }
    if (c == 'F') displayMessage("STRAVA", cfg.athlete, "Fetching your activities", "", false, true);  // sync screen preview
    if (c == 'U') displayMessage("SETUP", devName, "Open the setup page in Chrome and connect over Bluetooth", "", true);  // first-run screen
    if (c == 'C') {  // preview the new-activity card with the latest activity
      xSemaphoreTake(dataMutex, portMAX_DELAY);
      const Act* last = nullptr;
      for (auto& a : data.acts)
        if (!last || a.localTs > last->localTs) last = &a;
      if (last) {
        newAct = *last;
        newActCount = 1;
      }
      xSemaphoreGive(dataMutex);
    }
    if (c == 'X' || c == 'Y') {  // preview the night skin on/off (until the next schedule check)
      displayNight(c == 'X');
      shownScreen = "";
      shownVersion--;
    }
  }
  int nav = (p == 1) ? 1 : 0;  // BOOT: next page
  if (n == 1) toggleNight();   // KEY: night <-> day
  if (serialNav) nav = serialNav;
  serialNav = 0;
  if (carousel && cfg.pages.size() > 1) {
    if (nav == 1) {
      page = (page + 1) % cfg.pages.size();
      displayPage(page, 1);
      lastFlip = millis();
    } else if (nav == -1) {
      page = (page + cfg.pages.size() - 1) % cfg.pages.size();
      displayPage(page, -1);
      lastFlip = millis();
    }
  }
  if (n == 2) syncNow();
  if (p == 2) openBleWindow();

  static uint32_t lastDim = 0, nightVersion = 0;  // right after the clock is set, on new data (sunset times), every 30 s
  if (dataVersion != nightVersion) nightVersion = dataVersion, lastDim = 0;
  if ((lastDim == 0 || millis() - lastDim > 30000) && timeValid()) {
    lastDim = millis() | 1;
    applyNightDim();
  }

  updateScreen();
  bool blink = bleConnected() && (millis() / 600) % 2 == 0;
  displayLinkBar(blink);  // blink while the setup page is connected
#ifdef KM0_AMOLED
  if (cfg.ledV1) {  // V1's green LED: off; slow blink with the bar while connected, fast blink for 3 s on a new ride
    uint32_t age = displayCardAge();
    bool fresh = age < 3000 && (age / 200) % 2 == 0;
    digitalWrite(38, (blink || fresh) ? HIGH : LOW);
  }
#endif
  delay(10);
}
