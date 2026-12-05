#include "app.h"
#include <Preferences.h>

Config cfg;
DataSet data;
Weather weather;
Act newAct;
LastRide lastRide;
Lifetime lifetime;
int newActCount = 0;
SemaphoreHandle_t dataMutex = nullptr;
SemaphoreHandle_t netMutex = nullptr;
volatile SyncState syncState = SYNC_IDLE;
volatile uint32_t dataVersion = 0;
String syncMessage;
volatile bool demoMode = false;

const uint16_t POWER_SECS[N_POWER] = {5, 15, 30, 60, 120, 300, 600, 1200, 1800, 3600};
const char* const POWER_LABELS[N_POWER] = {"5s", "15s", "30s", "1m", "2m", "5m", "10m", "20m", "30m", "60m"};
const char* const SPORT_KEYS[SP_COUNT] = {"all", "ride", "run", "swim", "walk"};
const char* const PAGE_KEYS[PG_COUNT] = {"week", "month", "year", "power", "today", "weather", "arcade", "last", "lifetime"};

static Preferences prefs;

static void defaultPages() {
  cfg.pages = {{PG_TODAY, SP_ALL},  {PG_LAST, SP_RIDE},    {PG_WEEK, SP_ALL},   {PG_MONTH, SP_ALL}, {PG_YEAR, SP_ALL},
               {PG_LIFE, SP_RIDE}, {PG_POWER, SP_RIDE}, {PG_WEATHER, SP_ALL}, {PG_ARCADE, SP_ALL}};
}

static int keyIndex(const char* const* keys, int n, const char* k) {
  if (!k) return -1;
  for (int i = 0; i < n; i++)
    if (strcmp(keys[i], k) == 0) return i;
  return -1;
}

static void pagesFromJson(JsonArrayConst arr) {
  std::vector<PageDef> out;
  for (JsonObjectConst p : arr) {
    int t = keyIndex(PAGE_KEYS, PG_COUNT, p["type"] | "");
    int s = keyIndex(SPORT_KEYS, SP_COUNT, p["sport"] | "all");
    if (t < 0) continue;
    out.push_back({(uint8_t)t, (uint8_t)(s < 0 ? 0 : s)});
    if (out.size() >= 12) break;
  }
  if (!out.empty()) cfg.pages = out;
}

static String pagesToJson() {
  JsonDocument d;
  JsonArray a = d.to<JsonArray>();
  for (auto& p : cfg.pages) {
    JsonObject o = a.add<JsonObject>();
    o["type"] = PAGE_KEYS[p.type];
    o["sport"] = SPORT_KEYS[p.sport];
  }
  String s;
  serializeJson(d, s);
  return s;
}

void configLoad() {
  prefs.begin("dash", true);
  cfg.ssid = prefs.getString("ssid", "");
  cfg.pass = prefs.getString("pass", "");
  cfg.clientId = prefs.getString("cid", "");
  cfg.clientSecret = prefs.getString("csec", "");
  cfg.refreshToken = prefs.getString("rtok", "");
  cfg.accessToken = prefs.getString("atok", "");
  cfg.tokenExpiry = prefs.getUInt("aexp", 0);
  cfg.athlete = prefs.getString("ath", "");
  cfg.tz = prefs.getString("tz", cfg.tz);
  cfg.dwell = prefs.getUShort("dwell", cfg.dwell);
  cfg.refreshMin = prefs.getUShort("refr", cfg.refreshMin);
  cfg.miles = prefs.getBool("mi", false);
  cfg.flip = prefs.getBool("flip", false);
  cfg.light = prefs.getBool("light", false);
  cfg.night = prefs.getUChar("nmode", 2);
  cfg.nightBrightness = prefs.getUChar("nbri", 140);
  cfg.yearGoal = prefs.getUInt("ygoal", 0);
  cfg.brightness = prefs.getUChar("bri", cfg.brightness);
  cfg.powerMask = prefs.getUShort("pmask", cfg.powerMask);
  cfg.powerDays = prefs.getUShort("pwin", cfg.powerDays);
  cfg.ledV1 = prefs.getBool("led1", false);
  cfg.lat = prefs.getFloat("lat", NAN);
  cfg.lon = prefs.getFloat("lon", NAN);
  cfg.place = prefs.getString("place", "");
  String pages = prefs.getString("pages", "");
  uint8_t pgv = prefs.getUChar("pgv", 1);
  prefs.end();

  defaultPages();
  if (pages.length()) {
    JsonDocument d;
    if (!deserializeJson(d, pages)) pagesFromJson(d.as<JsonArrayConst>());
  }
  if (pgv < 2 && pages.length()) {  // v2 added Today (first) and Weather (last)
    uint8_t sport = cfg.pages.empty() ? SP_ALL : cfg.pages[0].sport;
    cfg.pages.insert(cfg.pages.begin(), {PG_TODAY, sport});
    cfg.pages.push_back({PG_WEATHER, SP_ALL});
  }
  if (pgv < 3 && pages.length()) {  // v3 added the arcade rider (last)
    cfg.pages.push_back({PG_ARCADE, SP_ALL});
  }
  if (pgv < 4 && pages.length()) {  // v4 added Last ride (after Today) and Lifetime (after This year)
    auto at = [](uint8_t type) {
      for (size_t i = 0; i < cfg.pages.size(); i++)
        if (cfg.pages[i].type == type) return (int)i;
      return -1;
    };
    int t = at(PG_TODAY);
    cfg.pages.insert(cfg.pages.begin() + (t >= 0 ? t + 1 : 0), {PG_LAST, SP_RIDE});
    int y = at(PG_YEAR), p = at(PG_POWER);
    int pos = y >= 0 ? y + 1 : p >= 0 ? p : (int)cfg.pages.size();
    cfg.pages.insert(cfg.pages.begin() + pos, {PG_LIFE, SP_RIDE});
  }
  if (pgv < 4 && pages.length()) configSave();
}

void configSave() {
  prefs.begin("dash", false);
  prefs.putString("ssid", cfg.ssid);
  prefs.putString("pass", cfg.pass);
  prefs.putString("cid", cfg.clientId);
  prefs.putString("csec", cfg.clientSecret);
  prefs.putString("ath", cfg.athlete);
  prefs.putString("tz", cfg.tz);
  prefs.putUShort("dwell", cfg.dwell);
  prefs.putUShort("refr", cfg.refreshMin);
  prefs.putBool("mi", cfg.miles);
  prefs.putBool("flip", cfg.flip);
  prefs.putBool("light", cfg.light);
  prefs.putUChar("nmode", cfg.night);
  prefs.putUChar("nbri", cfg.nightBrightness);
  prefs.putUInt("ygoal", cfg.yearGoal);
  prefs.putUChar("bri", cfg.brightness);
  prefs.putUShort("pmask", cfg.powerMask);
  prefs.putUShort("pwin", cfg.powerDays);
  prefs.putBool("led1", cfg.ledV1);
  prefs.putString("pages", pagesToJson());
  prefs.putUChar("pgv", 4);
  prefs.putFloat("lat", cfg.lat);
  prefs.putFloat("lon", cfg.lon);
  prefs.putString("place", cfg.place);
  prefs.end();
  configSaveTokens();
}

void configSaveTokens() {
  prefs.begin("dash", false);
  prefs.putString("rtok", cfg.refreshToken);
  prefs.putString("atok", cfg.accessToken);
  prefs.putUInt("aexp", cfg.tokenExpiry);
  prefs.end();
}

void configReset() {
  prefs.begin("dash", false);
  prefs.clear();
  prefs.end();
}

void configToJson(JsonObject o) {
  JsonArray pages = o["pages"].to<JsonArray>();
  for (auto& p : cfg.pages) {
    JsonObject j = pages.add<JsonObject>();
    j["type"] = PAGE_KEYS[p.type];
    j["sport"] = SPORT_KEYS[p.sport];
  }
  JsonArray pw = o["power"].to<JsonArray>();
  for (int i = 0; i < N_POWER; i++)
    if (cfg.powerMask & (1 << i)) pw.add(POWER_LABELS[i]);
  o["power_window"] = cfg.powerDays;  // days, 0 = calendar month
  o["status_led"] = cfg.ledV1;
  o["dwell"] = cfg.dwell;
  o["refresh"] = cfg.refreshMin;
  o["units"] = cfg.miles ? "mi" : "km";
  o["flip"] = cfg.flip;
  o["theme"] = cfg.light ? "light" : "dark";
  o["night"] = cfg.night == 2 ? "red" : cfg.night == 1 ? "dim" : "off";
  o["brightness"] = cfg.brightness;
  o["night_brightness"] = cfg.nightBrightness;
  o["year_goal"] = cfg.yearGoal;
  o["tz"] = cfg.tz;
  if (!isnan(cfg.lat)) {
    o["lat"] = cfg.lat;
    o["lon"] = cfg.lon;
  }
  o["place"] = cfg.place;
}

void configApplySettings(JsonObjectConst o) {
  if (o["pages"].is<JsonArrayConst>()) pagesFromJson(o["pages"].as<JsonArrayConst>());
  if (o["power"].is<JsonArrayConst>()) {
    uint16_t m = 0;
    for (JsonVariantConst v : o["power"].as<JsonArrayConst>()) {
      int i = keyIndex(POWER_LABELS, N_POWER, v.as<const char*>());
      if (i >= 0) m |= 1 << i;
    }
    if (m) cfg.powerMask = m;
  }
  if (o["status_led"].is<bool>()) cfg.ledV1 = o["status_led"];
  if (o["power_window"].is<int>()) {
    int d = o["power_window"];
    cfg.powerDays = d <= 0 ? 0 : constrain(d, 7, 365);
  }
  if (o["dwell"].is<int>()) cfg.dwell = constrain(o["dwell"].as<int>(), 3, 600);
  if (o["refresh"].is<int>()) cfg.refreshMin = constrain(o["refresh"].as<int>(), 5, 720);
  if (o["units"].is<const char*>()) cfg.miles = strcmp(o["units"], "mi") == 0;
  if (o["flip"].is<bool>()) cfg.flip = o["flip"];
  if (o["theme"].is<const char*>()) cfg.light = strcmp(o["theme"], "light") == 0;
  if (o["night"].is<const char*>()) cfg.night = o["night"] == "red" ? 2 : o["night"] == "dim" ? 1 : 0;
  else if (o["night"].is<bool>()) cfg.night = o["night"] ? 2 : 0;
  if (o["brightness"].is<int>()) cfg.brightness = constrain(o["brightness"].as<int>(), 10, 255);
  if (o["year_goal"].is<int>()) cfg.yearGoal = constrain(o["year_goal"].as<long>(), 0L, 1000000L);
  if (o["night_brightness"].is<int>()) cfg.nightBrightness = constrain(o["night_brightness"].as<int>(), 5, 255);
  if (o["tz"].is<const char*>() && strlen(o["tz"]) > 2) cfg.tz = o["tz"].as<const char*>();
  if (o["lat"].is<float>() && o["lon"].is<float>()) {
    cfg.lat = o["lat"];
    cfg.lon = o["lon"];
    cfg.place = o["place"] | "";
  } else if (o["location"] == "auto") {
    cfg.lat = cfg.lon = NAN;
    cfg.place = "";
  }
}

// ---------- time helpers ----------
int64_t daysFromCivil(int y, unsigned m, unsigned d) {
  y -= m <= 2;
  const int era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = (unsigned)(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return (int64_t)era * 146097 + (int64_t)doe - 719468;
}

bool timeValid() { return time(nullptr) > 1700000000; }

int64_t localNaiveNow(struct tm* out) {
  time_t now = time(nullptr);
  struct tm t;
  localtime_r(&now, &t);
  if (out) *out = t;
  return daysFromCivil(t.tm_year + 1900, t.tm_mon + 1, t.tm_mday) * 86400 + t.tm_hour * 3600 + t.tm_min * 60 + t.tm_sec;
}

uint8_t sportFromType(const char* t) {
  if (!t) return SP_ALL;
  if (strstr(t, "Ride") || !strcmp(t, "Velomobile") || !strcmp(t, "Handcycle")) return SP_RIDE;
  if (strstr(t, "Run")) return SP_RUN;
  if (strstr(t, "Swim")) return SP_SWIM;
  if (strstr(t, "Walk") || strstr(t, "Hike")) return SP_WALK;
  return SP_ALL;  // other: counted only in "all"
}
