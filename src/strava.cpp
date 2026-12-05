// Strava API client: OAuth token handling, activity totals, monthly power curve.
#include "strava.h"
#include "net.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <LittleFS.h>

static const char* API = "https://www.strava.com/api/v3";
static const int MAX_STREAMS_PER_SYNC = 20;  // keeps us well under 100 req / 15 min

// ---------- PSRAM allocator for big JSON payloads ----------
struct SpiRamAllocator : ArduinoJson::Allocator {
  void* allocate(size_t n) override { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM); }
  void deallocate(void* p) override { heap_caps_free(p); }
  void* reallocate(void* p, size_t n) override { return heap_caps_realloc(p, n, MALLOC_CAP_SPIRAM); }
};
static SpiRamAllocator spiram;

// ---------- power cache (per-activity best efforts, LittleFS) ----------
struct PowerRec {
  uint64_t id;
  uint16_t best[N_POWER];
};
static std::vector<PowerRec> pcache;
static const char* PCACHE_FILE = "/power.bin";

static void actsCacheLoad();
static void extraLoad();

void powerCacheInit() {
  if (!LittleFS.begin(true)) return;
  actsCacheLoad();
  extraLoad();
  File f = LittleFS.open(PCACHE_FILE, "r");
  if (!f) return;
  PowerRec r;
  while (f.read((uint8_t*)&r, sizeof(r)) == sizeof(r)) pcache.push_back(r);
  f.close();
}

static void powerCacheSave() {
  File f = LittleFS.open(PCACHE_FILE, "w");
  if (!f) return;
  for (auto& r : pcache) f.write((const uint8_t*)&r, sizeof(r));
  f.close();
}

// ---------- activity cache (LittleFS) ----------
// Lets the display show numbers right after boot and lets syncs fetch only recent activities.
static const char* ACTS_FILE = "/acts.bin";
static const uint32_t ACTS_MAGIC = 0x53444133;  // "SDA3"; bump when Act or the header changes
struct ActsHeader {
  uint32_t magic;
  uint32_t count;
  int64_t lastFull;     // epoch of the last full download
  int64_t coveredFrom;  // `after` used by that download
  int64_t syncedAt;
  uint16_t power[N_POWER];
  uint8_t powerRides;
};
static time_t lastFull = 0;
static int64_t coveredFrom = INT64_MAX;

static void actsCacheLoad() {
  File f = LittleFS.open(ACTS_FILE, "r");
  if (!f) return;
  ActsHeader h;
  if (f.read((uint8_t*)&h, sizeof(h)) != sizeof(h) || h.magic != ACTS_MAGIC || h.count > 20000) {
    f.close();
    return;
  }
  std::vector<Act> acts(h.count);
  size_t want = h.count * sizeof(Act);
  bool ok = h.count == 0 || f.read((uint8_t*)acts.data(), want) == want;
  f.close();
  if (!ok) return;
  lastFull = h.lastFull;
  coveredFrom = h.coveredFrom;
  xSemaphoreTake(dataMutex, portMAX_DELAY);
  data.acts.swap(acts);
  memcpy(data.power, h.power, sizeof(h.power));
  data.powerRides = h.powerRides;
  data.syncedAt = h.syncedAt;
  data.valid = true;
  xSemaphoreGive(dataMutex);
  Serial.printf("[cache] %u activities from flash\n", (unsigned)h.count);
}

static void actsCacheSave() {
  File f = LittleFS.open(ACTS_FILE, "w");
  if (!f) return;
  xSemaphoreTake(dataMutex, portMAX_DELAY);
  ActsHeader h = {ACTS_MAGIC, (uint32_t)data.acts.size(), (int64_t)lastFull, coveredFrom, (int64_t)data.syncedAt, {0},
                  data.powerRides};
  memcpy(h.power, data.power, sizeof(h.power));
  f.write((const uint8_t*)&h, sizeof(h));
  if (h.count) f.write((const uint8_t*)data.acts.data(), h.count * sizeof(Act));
  xSemaphoreGive(dataMutex);
  f.close();
}

// ---------- last ride + lifetime (LittleFS) ----------
static const char* EXTRA_FILE = "/extra.bin";
static const uint32_t EXTRA_MAGIC = 0x4B4D3031;  // "KM01"; bump when LastRide or Lifetime change
struct ExtraFile {
  uint32_t magic;
  LastRide ride;
  Lifetime life;
};

static void extraLoad() {
  File f = LittleFS.open(EXTRA_FILE, "r");
  if (!f) return;
  ExtraFile* e = (ExtraFile*)ps_malloc(sizeof(ExtraFile));
  if (e && f.read((uint8_t*)e, sizeof(ExtraFile)) == sizeof(ExtraFile) && e->magic == EXTRA_MAGIC) {
    xSemaphoreTake(dataMutex, portMAX_DELAY);
    lastRide = e->ride;
    lifetime = e->life;
    xSemaphoreGive(dataMutex);
  }
  free(e);
  f.close();
}

static void extraSave() {
  ExtraFile* e = (ExtraFile*)ps_malloc(sizeof(ExtraFile));
  if (!e) return;
  xSemaphoreTake(dataMutex, portMAX_DELAY);
  e->magic = EXTRA_MAGIC;
  e->ride = lastRide;
  e->life = lifetime;
  xSemaphoreGive(dataMutex);
  File f = LittleFS.open(EXTRA_FILE, "w");
  if (f) {
    f.write((const uint8_t*)e, sizeof(ExtraFile));
    f.close();
  }
  free(e);
}

void powerCacheClear() {
  LittleFS.remove(EXTRA_FILE);
  xSemaphoreTake(dataMutex, portMAX_DELAY);
  lastRide.valid = false;
  lifetime.valid = false;
  xSemaphoreGive(dataMutex);  // forget everything downloaded (new account / factory reset)
  pcache.clear();
  LittleFS.remove(PCACHE_FILE);
  LittleFS.remove(ACTS_FILE);
  lastFull = 0;
  coveredFrom = INT64_MAX;
}


static PowerRec* cacheFind(uint64_t id) {
  for (auto& r : pcache)
    if (r.id == id) return &r;
  return nullptr;
}

// ---------- HTTP helpers ----------
static String urlEncode(const String& s) {
  String o;
  const char* hex = "0123456789ABCDEF";
  for (char c : s) {
    if (isalnum((unsigned char)c) || c == '-' || c == '_' || c == '.' || c == '~') o += c;
    else {
      o += '%';
      o += hex[(c >> 4) & 15];
      o += hex[c & 15];
    }
  }
  return o;
}

void beginHttps(HTTPClient& http, WiFiClientSecure& client, const String& url) {
  client.setCACert(TRUSTED_ROOT_CAS);
  client.setHandshakeTimeout(20);
  http.setTimeout(20000);
  http.setReuse(false);
  http.useHTTP10(true);  // no chunked encoding -> we can stream-parse the body
  http.begin(client, url);
  http.addHeader("Accept", "application/json");
}

static int postToken(const String& body, JsonDocument& doc, String& err) {
  WiFiClientSecure client;
  HTTPClient http;
  beginHttps(http, client, "https://www.strava.com/oauth/token");
  http.addHeader("Content-Type", "application/x-www-form-urlencoded");
  int code = http.POST(body);
  if (code == 200) {
    DeserializationError e = deserializeJson(doc, http.getStream());
    if (e) {
      err = String("bad token response: ") + e.c_str();
      code = -100;
    }
  } else if (code > 0) {
    JsonDocument d;
    String s = http.getString();
    err = "Strava said " + String(code);
    if (!deserializeJson(d, s) && d["message"].is<const char*>()) err += String(": ") + d["message"].as<const char*>();
    JsonArrayConst errs = d["errors"].as<JsonArrayConst>();
    if (errs.size()) err += String(" (") + (errs[0]["field"] | "") + " " + (errs[0]["code"] | "") + ")";
  } else {
    err = "network: " + http.errorToString(code);
  }
  http.end();
  return code;
}

static void storeTokens(JsonDocument& doc) {
  cfg.accessToken = doc["access_token"] | "";
  if (doc["refresh_token"].is<const char*>()) cfg.refreshToken = doc["refresh_token"].as<const char*>();
  cfg.tokenExpiry = doc["expires_at"] | 0;
  configSaveTokens();
}

bool stravaExchangeCode(const String& clientId, const String& secret, const String& code, String& err) {
  if (WiFi.status() != WL_CONNECTED) {
    err = "Device is not on Wi-Fi yet";
    return false;
  }
  xSemaphoreTake(netMutex, portMAX_DELAY);
  JsonDocument doc;
  String body = "client_id=" + urlEncode(clientId) + "&client_secret=" + urlEncode(secret) + "&code=" + urlEncode(code) +
                "&grant_type=authorization_code";
  int rc = postToken(body, doc, err);
  bool ok = false;
  if (rc == 200 && doc["access_token"].is<const char*>()) {
    cfg.clientId = clientId;
    cfg.clientSecret = secret;
    storeTokens(doc);
    String fn = doc["athlete"]["firstname"] | "";
    String ln = doc["athlete"]["lastname"] | "";
    cfg.athlete = fn + (ln.length() ? " " + ln.substring(0, 1) + "." : "");
    configSave();
    powerCacheClear();
    ok = true;
  }
  xSemaphoreGive(netMutex);
  return ok;
}

// returns 200 on success, 401 when the link is broken, other codes on transient failure
static int ensureToken(String& err) {
  time_t now = time(nullptr);
  if (cfg.accessToken.length() && (time_t)cfg.tokenExpiry > now + 300) return 200;
  JsonDocument doc;
  String body = "client_id=" + urlEncode(cfg.clientId) + "&client_secret=" + urlEncode(cfg.clientSecret) +
                "&grant_type=refresh_token&refresh_token=" + urlEncode(cfg.refreshToken);
  int rc = postToken(body, doc, err);
  if (rc == 200 && doc["access_token"].is<const char*>()) {
    storeTokens(doc);
    return 200;
  }
  if (rc == 400 || rc == 401) return 401;
  return rc;
}


// Read the whole response body into PSRAM. More robust than stream-parsing a slow TLS socket.
char* readBody(HTTPClient& http, size_t& len, String& err) {
  len = 0;
  int cl = http.getSize();  // -1 when unknown
  WiFiClient* s = http.getStreamPtr();
  size_t cap = cl > 0 ? (size_t)cl + 1 : 128 * 1024;
  char* buf = (char*)ps_malloc(cap);
  if (!buf || !s) {
    err = "out of memory";
    free(buf);
    return nullptr;
  }
  uint32_t last = millis();
  for (;;) {
    if (cl > 0 && len >= (size_t)cl) break;
    int a = s->available();
    if (a > 0) {
      if (len + a + 1 > cap) {
        size_t ncap = cap * 2;
        char* nb = (char*)ps_realloc(buf, ncap);
        if (!nb) { err = "out of memory"; free(buf); return nullptr; }
        buf = nb;
        cap = ncap;
      }
      int r = s->read((uint8_t*)buf + len, min((size_t)a, cap - len - 1));
      if (r > 0) { len += r; last = millis(); }
    } else if (!s->connected()) {
      // server closed (HTTP/1.0): decrypted records may still be pending, so drain them
      uint32_t t0 = millis();
      while (millis() - t0 < 1500) {
        if (len + 4097 > cap) {
          char* nb = (char*)ps_realloc(buf, cap * 2);
          if (!nb) break;
          buf = nb;
          cap *= 2;
        }
        int r = s->read((uint8_t*)buf + len, 4096);
        if (r > 0) { len += r; t0 = millis(); }
        else vTaskDelay(pdMS_TO_TICKS(10));
      }
      break;
    } else if (millis() - last > 20000) {
      err = "download timed out after " + String(len) + " bytes";
      free(buf);
      return nullptr;
    } else {
      vTaskDelay(pdMS_TO_TICKS(5));
    }
  }
  buf[len] = 0;
  if (cl > 0 && len < (size_t)cl) {
    err = "download cut at " + String(len) + "/" + String(cl) + " bytes";
    free(buf);
    return nullptr;
  }
  return buf;
}

static int apiGet(HTTPClient& http, WiFiClientSecure& client, const String& path) {
  beginHttps(http, client, String(API) + path);
  http.addHeader("Authorization", "Bearer " + cfg.accessToken);
  return http.GET();
}

static bool parseLocal(const char* s, int64_t& out) {
  int y, mo, d, h, mi, se;
  if (!s || sscanf(s, "%d-%d-%dT%d:%d:%d", &y, &mo, &d, &h, &mi, &se) != 6) return false;
  out = daysFromCivil(y, mo, d) * 86400 + h * 3600 + mi * 60 + se;
  return true;
}

static int fetchActivities(time_t after, std::vector<Act>& out, String& err) {
  JsonDocument filter;
  JsonObject f = filter.add<JsonObject>();
  for (const char* k : {"id", "name", "distance", "moving_time", "total_elevation_gain", "sport_type", "start_date_local", "device_watts", "pr_count", "average_watts"})
    f[k] = true;

  int attempt = 0;
  for (int page = 1; page <= 10; page++) {
    WiFiClientSecure client;
    HTTPClient http;
    int code = apiGet(http, client, "/athlete/activities?per_page=200&page=" + String(page) + "&after=" + String((long)after));
    if (code != 200) {
      err = code > 0 ? "activities: HTTP " + String(code) : "network: " + http.errorToString(code);
      http.end();
      return code;
    }
    size_t len;
    char* body = readBody(http, len, err);
    http.end();
    JsonDocument doc(&spiram);
    DeserializationError e = body ? deserializeJson(doc, body, len, DeserializationOption::Filter(filter))
                                  : DeserializationError(DeserializationError::IncompleteInput);
    Serial.printf("[sync] activities page %d: %u bytes%s\n", page, (unsigned)len, e ? " (incomplete)" : "");
    free(body);
    if (e) {
      if (++attempt < 3) {  // flaky download: try the same page again
        page--;
        vTaskDelay(pdMS_TO_TICKS(1500));
        continue;
      }
      err = String("activities json: ") + e.c_str() + " (" + String(len) + " B)";
      return -200;
    }
    attempt = 0;
    JsonArray arr = doc.as<JsonArray>();
    for (JsonObject a : arr) {
      Act x;
      if (!parseLocal(a["start_date_local"], x.localTs)) continue;
      x.id = a["id"].as<uint64_t>();
      x.dist = a["distance"] | 0.0f;
      x.moving = a["moving_time"] | 0;
      x.elev = a["total_elevation_gain"] | 0.0f;
      x.sport = sportFromType(a["sport_type"]);
      x.watts = a["device_watts"] | false;
      x.prs = (uint8_t)min(255, a["pr_count"] | 0);
      x.avgWatts = x.watts ? (uint16_t)constrain(lroundf(a["average_watts"] | 0.0f), 0L, 2000L) : 0;
      strlcpy(x.name, a["name"] | "", sizeof(x.name));
      out.push_back(x);
    }
    if (arr.size() < 200) break;
  }
  return 200;
}

// Best average power over each POWER_SECS window, from the watts + time streams.
static int fetchPower(uint64_t id, uint16_t best[N_POWER], String& err) {
  memset(best, 0, sizeof(uint16_t) * N_POWER);
  WiFiClientSecure client;
  HTTPClient http;
  char path[96];
  snprintf(path, sizeof(path), "/activities/%llu/streams?keys=time,watts&key_by_type=true", (unsigned long long)id);
  int code = apiGet(http, client, path);
  if (code != 200) {
    err = "streams: HTTP " + String(code);
    http.end();
    return code;
  }
  JsonDocument filter;
  filter["time"]["data"] = true;
  filter["watts"]["data"] = true;
  size_t len;
  char* body = readBody(http, len, err);
  http.end();
  if (!body) return -201;
  JsonDocument doc(&spiram);
  DeserializationError e = deserializeJson(doc, body, len, DeserializationOption::Filter(filter));
  free(body);
  if (e) {
    err = String("streams json: ") + e.c_str();
    return -200;
  }
  JsonArray ta = doc["time"]["data"], wa = doc["watts"]["data"];
  size_t n = min(ta.size(), wa.size());
  if (n < 2) return 200;

  int32_t* t = (int32_t*)ps_malloc(n * 4);
  uint16_t* w = (uint16_t*)ps_malloc(n * 2);
  if (!t || !w) {
    free(t);
    free(w);
    err = "out of memory";
    return -300;
  }
  size_t i = 0;
  for (JsonVariant v : ta) { if (i < n) t[i++] = v | 0; }
  i = 0;
  for (JsonVariant v : wa) { if (i < n) w[i++] = (uint16_t)constrain(v | 0, 0, 3000); }
  doc.clear();

  int32_t total = min<int32_t>(t[n - 1] + 1, 16 * 3600);
  uint16_t* sec = (uint16_t*)ps_calloc(total > 0 ? total : 1, 2);
  if (sec && total > 0) {
    // resample to 1 Hz; short gaps hold the value, long gaps (pauses) count as zero
    for (i = 0; i < n; i++) {
      int32_t t0 = t[i], t1 = (i + 1 < n) ? t[i + 1] : t0 + 1;
      if (t0 < 0 || t0 >= total || t1 <= t0) continue;
      int32_t end = (t1 - t0 > 10) ? t0 + 1 : min(t1, total);
      for (int32_t s = t0; s < end; s++) sec[s] = w[i];
    }
    for (int k = 0; k < N_POWER; k++) {
      int32_t d = POWER_SECS[k];
      if (d > total) break;
      uint32_t sum = 0, mx = 0;
      for (int32_t s = 0; s < total; s++) {
        sum += sec[s];
        if (s >= d) sum -= sec[s - d];
        if (s >= d - 1 && sum > mx) mx = sum;
      }
      best[k] = mx / d;
    }
  }
  free(sec);
  free(t);
  free(w);
  return 200;
}


// ---------- last ride: route, segments, KOM times ----------
static uint64_t athleteId = 0;
static char athleteSex = 'M';

static int fetchAthlete(String& err) {
  if (athleteId) return 200;
  WiFiClientSecure client;
  HTTPClient http;
  int code = apiGet(http, client, "/athlete");
  if (code == 200) {
    JsonDocument filter, doc;
    filter["id"] = true;
    filter["sex"] = true;
    if (!deserializeJson(doc, http.getStream(), DeserializationOption::Filter(filter))) {
      athleteId = doc["id"].as<uint64_t>();
      const char* sx = doc["sex"] | "M";
      athleteSex = sx[0] == 'F' ? 'F' : 'M';
    }
  } else err = "athlete: HTTP " + String(code);
  http.end();
  return athleteId ? 200 : code;
}

// "4:12", "1:02:03" or "45s" -> seconds
static int32_t parseClock(const char* t) {
  if (!t || !*t) return 0;
  int32_t v = 0, part = 0;
  for (const char* p = t; *p; p++) {
    if (isdigit((unsigned char)*p)) part = part * 10 + (*p - '0');
    else if (*p == ':') v = (v + part) * 60, part = 0;
  }
  return v + part;
}

// Google encoded polyline -> projected points (x east, y south, equal scale), thinned to ROUTE_MAX
static uint16_t decodeRoute(const char* enc, float (*out)[2]) {
  if (!enc || !*enc) return 0;
  size_t n = 0;
  for (const char* p = enc; *p; p++) n += ((*p - 63) & 0x20) == 0;  // a value ends on each byte < 0x20
  size_t pts = n / 2;
  if (pts < 2) return 0;
  int step = (pts + ROUTE_MAX - 1) / ROUTE_MAX;
  int32_t lat = 0, lon = 0;
  float k = 0;
  uint16_t m = 0;
  size_t i = 0;
  const char* p = enc;
  while (*p) {
    int32_t d[2];
    for (int c = 0; c < 2; c++) {
      int32_t r = 0, sh = 0, b;
      do {
        if (!*p) return m;
        b = *p++ - 63;
        r |= (b & 0x1f) << sh;
        sh += 5;
      } while (b >= 0x20);
      d[c] = (r & 1) ? ~(r >> 1) : (r >> 1);
    }
    lat += d[0];
    lon += d[1];
    if (i == 0) k = cosf(lat * 1e-5f * (float)M_PI / 180);
    if ((i % step == 0 || !*p) && m < ROUTE_MAX) {
      out[m][0] = lon * 1e-5f * k;
      out[m][1] = -lat * 1e-5f;
      m++;
    }
    i++;
  }
  return m;
}

static int nearestPt(const LastRide& r, float lat, float lon, int from) {
  if (!r.nPts) return 0;
  float k = 0;
  // recover the projection factor from the first point's latitude
  float lat0 = -r.pts[0][1];
  k = cosf(lat0 * (float)M_PI / 180);
  float x = lon * k, y = -lat, best = 1e30f;
  int bi = from;
  for (int i = from; i < r.nPts; i++) {
    float dx = r.pts[i][0] - x, dy = r.pts[i][1] - y, d = dx * dx + dy * dy;
    if (d < best) best = d, bi = i;
  }
  return bi;
}

static int32_t komCache(uint64_t seg, int32_t set = -1) {  // segment id -> KOM time, kept for this session
  static std::vector<std::pair<uint64_t, int32_t>> c;
  for (auto& e : c)
    if (e.first == seg) return set >= 0 ? (e.second = set) : e.second;
  if (set >= 0) {
    if (c.size() > 64) c.erase(c.begin());
    c.push_back({seg, set});
    return set;
  }
  return -1;
}

static int fetchKom(uint64_t seg, int32_t& out, String& err) {
  int32_t c = komCache(seg);
  if (c >= 0) return out = c, 200;
  WiFiClientSecure client;
  HTTPClient http;
  int code = apiGet(http, client, "/segments/" + String((unsigned long long)seg));
  if (code == 200) {
    JsonDocument filter, doc;
    filter["xoms"] = true;
    size_t len;
    char* body = readBody(http, len, err);
    if (body && !deserializeJson(doc, body, len, DeserializationOption::Filter(filter))) {
      out = parseClock(doc["xoms"][athleteSex == 'F' ? "qom" : "kom"] | "");
      if (!out) out = parseClock(doc["xoms"]["overall"] | "");
      komCache(seg, out);
    }
    free(body);
  } else err = "segment: HTTP " + String(code);
  http.end();
  return code;
}

static const int MAX_KOM_LOOKUPS = 8;

// details of the newest activity: route, kudos, segment efforts (+ the KOM time of the best ones)
static int fetchLastRide(const Act& a, LastRide& r, String& err) {
  r.valid = true;
  r.act = a;
  r.detailed = false;
  r.nPts = r.segCount = r.koms = r.nSegs = 0;
  r.kudos = 0;
  WiFiClientSecure client;
  HTTPClient http;
  int code = apiGet(http, client, "/activities/" + String((unsigned long long)a.id) + "?include_all_efforts=true");
  if (code != 200) {
    err = "activity: HTTP " + String(code);
    http.end();
    return code;
  }
  size_t len;
  char* body = readBody(http, len, err);
  http.end();
  if (!body) return -201;
  JsonDocument filter;
  filter["kudos_count"] = true;
  filter["map"]["summary_polyline"] = true;
  JsonObject fe = filter["segment_efforts"].add<JsonObject>();
  for (const char* k : {"name", "elapsed_time", "kom_rank", "pr_rank"}) fe[k] = true;
  fe["segment"]["id"] = true;
  fe["segment"]["start_latlng"] = true;
  fe["segment"]["end_latlng"] = true;
  JsonDocument doc(&spiram);
  DeserializationError e = deserializeJson(doc, body, len, DeserializationOption::Filter(filter));
  free(body);
  if (e) {
    err = String("activity json: ") + e.c_str();
    return -200;
  }
  r.kudos = doc["kudos_count"] | 0;
  r.qom = athleteSex == 'F';
  r.nPts = decodeRoute(doc["map"]["summary_polyline"] | "", r.pts);

  struct Cand {
    JsonObject o;
    int score;
  };
  std::vector<Cand> cands;
  for (JsonObject se : doc["segment_efforts"].as<JsonArray>()) {
    r.segCount++;
    int kr = se["kom_rank"] | 0, pr = se["pr_rank"] | 0;
    if (kr == 1) r.koms++;
    // look up the KOM for the best placings first, then PRs, then the rest (in ride order)
    int score = kr ? kr : pr ? 10 + pr : 100;
    cands.push_back({se, score});
  }
  std::stable_sort(cands.begin(), cands.end(), [](const Cand& x, const Cand& y) { return x.score < y.score; });
  if (cands.size() > MAX_KOM_LOOKUPS) cands.resize(MAX_KOM_LOOKUPS);

  std::vector<SegResult> res;
  for (auto& c : cands) {
    SegResult s = {};
    strlcpy(s.name, c.o["name"] | "", sizeof(s.name));
    s.time = c.o["elapsed_time"] | 0;
    s.komRank = c.o["kom_rank"] | 0;
    s.prRank = c.o["pr_rank"] | 0;
    uint64_t sid = c.o["segment"]["id"].as<uint64_t>();
    if (sid) {
      int kc = fetchKom(sid, s.komTime, err);
      if (kc == 429) return 429;
    }
    JsonArray st = c.o["segment"]["start_latlng"], en = c.o["segment"]["end_latlng"];
    if (r.nPts && st.size() == 2 && en.size() == 2) {
      s.a = nearestPt(r, st[0], st[1], 0);
      s.b = nearestPt(r, en[0], en[1], s.a);
    }
    res.push_back(s);
  }
  // closest to the KOM first (a KOM counts as zero); unknown KOM times last
  auto gap = [](const SegResult& s) -> int32_t {
    if (s.komRank == 1) return 0;
    if (!s.komTime) return INT32_MAX - 100 + (s.prRank ? s.prRank : 50);
    return max<int32_t>(1, s.time - s.komTime);
  };
  std::stable_sort(res.begin(), res.end(), [&](const SegResult& x, const SegResult& y) { return gap(x) < gap(y); });
  for (size_t i = 0; i < res.size() && i < 3; i++) r.segs[r.nSegs++] = res[i];
  r.detailed = true;
  return 200;
}

static int fetchLifetime(Lifetime& l, String& err) {
  WiFiClientSecure client;
  HTTPClient http;
  int code = apiGet(http, client, "/athletes/" + String((unsigned long long)athleteId) + "/stats");
  if (code == 200) {
    JsonDocument doc;
    if (!deserializeJson(doc, http.getStream())) {
      auto tot = [&](const char* k) {
        JsonObject o = doc[k];
        return Totals3{o["count"] | 0u, o["distance"] | 0.0f, o["elevation_gain"] | 0.0f, o["moving_time"] | 0};
      };
      l.ride = tot("all_ride_totals");
      l.run = tot("all_run_totals");
      l.swim = tot("all_swim_totals");
      l.longest = doc["biggest_ride_distance"] | 0.0f;
      l.biggestClimb = doc["biggest_climb_elevation_gain"] | 0.0f;
      l.at = time(nullptr);
      l.valid = true;
    } else {
      err = "stats json";
      code = -200;
    }
  } else err = "stats: HTTP " + String(code);
  http.end();
  return code;
}

static bool hasPage(uint8_t type, uint8_t* sport = nullptr) {
  for (auto& p : cfg.pages)
    if (p.type == type) {
      if (sport) *sport = p.sport;
      return true;
    }
  return false;
}

// Last ride and lifetime, only when those pages are shown. Called with netMutex held.
// Returns 429 when Strava's rate limit was hit.
static int syncExtras(const std::vector<Act>& acts) {
  String err;
  bool changed = false;
  int rc = 200;
  uint8_t sport = SP_ALL;
  if (hasPage(PG_LAST, &sport)) {
    const Act* newest = nullptr;
    for (auto& a : acts)
      if ((sport == SP_ALL || a.sport == sport) && (!newest || a.localTs > newest->localTs)) newest = &a;
    xSemaphoreTake(dataMutex, portMAX_DELAY);
    bool need = newest && (!lastRide.valid || lastRide.act.id != newest->id || !lastRide.detailed);
    bool gone = !newest && lastRide.valid;
    if (gone) lastRide.valid = false, changed = true;
    xSemaphoreGive(dataMutex);
    if (need) {
      LastRide* r = (LastRide*)ps_malloc(sizeof(LastRide));
      if (r) {
        new (r) LastRide();
        fetchAthlete(err);
        rc = fetchLastRide(*newest, *r, err);
        Serial.printf("[sync] last ride %s: %u route points, %u segments, %u kept (%d)\n", r->act.name, r->nPts,
                      r->segCount, r->nSegs, rc);
        if (rc != 200) r->nSegs = 0;  // keep the summary, retry the details next sync
        xSemaphoreTake(dataMutex, portMAX_DELAY);
        if (rc == 200 || lastRide.act.id != newest->id) lastRide = *r;
        else lastRide.act = *newest;  // same ride, details failed: refresh the numbers only
        xSemaphoreGive(dataMutex);
        free(r);
        changed = true;
      }
    } else if (newest) {  // keep the numbers current (edited title, recalculated distance)
      xSemaphoreTake(dataMutex, portMAX_DELAY);
      if (memcmp(&lastRide.act, newest, sizeof(Act))) lastRide.act = *newest, changed = true;
      xSemaphoreGive(dataMutex);
    }
  }
  if (rc != 429 && hasPage(PG_LIFE) && (!lifetime.valid || time(nullptr) - lifetime.at > 20 * 3600)) {
    Lifetime l;
    if (fetchAthlete(err) == 200 && (rc = fetchLifetime(l, err)) == 200) {
      xSemaphoreTake(dataMutex, portMAX_DELAY);
      lifetime = l;
      xSemaphoreGive(dataMutex);
      changed = true;
      Serial.printf("[sync] lifetime: %u rides, %.0f km\n", l.ride.count, l.ride.dist / 1000);
    }
  }
  if (changed && !demoMode) extraSave();
  if (err.length()) Serial.printf("[sync] extras: %s\n", err.c_str());
  return rc == 429 ? 429 : 200;
}

// ---------- sync ----------
static TaskHandle_t syncTask = nullptr;

static void setState(SyncState s, const String& msg) {
  syncState = s;
  syncMessage = msg;
  if (msg.length()) Serial.printf("[sync] %s\n", msg.c_str());
  dataVersion++;
}

static void doSync() {
  if (demoMode || !cfg.hasWifi() || !cfg.hasStrava()) return;
  if (WiFi.status() != WL_CONNECTED) {
    WiFi.begin(cfg.ssid.c_str(), cfg.pass.c_str());
    for (int i = 0; i < 40 && WiFi.status() != WL_CONNECTED; i++) vTaskDelay(pdMS_TO_TICKS(250));
    if (WiFi.status() != WL_CONNECTED) return setState(SYNC_OFFLINE, "offline");
  }
  for (int i = 0; i < 120 && !timeValid(); i++) vTaskDelay(pdMS_TO_TICKS(250));  // up to 30 s
  if (!timeValid()) return setState(SYNC_OFFLINE, "no time");

  xSemaphoreTake(netMutex, portMAX_DELAY);
  weatherFetch();
  xSemaphoreGive(netMutex);

  setState(SYNC_RUNNING, "");
  xSemaphoreTake(netMutex, portMAX_DELAY);
  String err;
  int rc = ensureToken(err);
  if (rc != 200) {
    xSemaphoreGive(netMutex);
    return setState(rc == 401 ? SYNC_AUTH : SYNC_ERROR, err);
  }

  struct tm lt;
  int64_t now = localNaiveNow(&lt);
  int64_t today = daysFromCivil(lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday) * 86400;
  int64_t weekStart = today - (int64_t)((lt.tm_wday + 6) % 7) * 86400;
  int64_t monthStart = daysFromCivil(lt.tm_year + 1900, lt.tm_mon + 1, 1) * 86400;
  int64_t yearStart = daysFromCivil(lt.tm_year + 1900, 1, 1) * 86400;
  // best power covers the last N days, or the calendar month when powerDays is 0
  int64_t powerStart = cfg.powerDays ? today - (int64_t)(cfg.powerDays - 1) * 86400 : monthStart;
  int64_t earliest = min(min(weekStart, yearStart), powerStart);
  (void)now;
  // naive local -> UTC epoch is off by the UTC offset; 2 days of margin covers any zone
  time_t afterFull = (time_t)(earliest - 2 * 86400);
  time_t nowEpoch = time(nullptr);

  // Full download at most once a day (catches edits/deletes of older activities and the
  // new year); otherwise only re-fetch the last few days and merge.
  std::vector<Act> cached;
  xSemaphoreTake(dataMutex, portMAX_DELAY);
  cached = data.acts;
  xSemaphoreGive(dataMutex);
  bool full = cached.empty() || nowEpoch - lastFull > 24 * 3600 || afterFull < coveredFrom;
  int64_t maxTs = 0;
  for (auto& a : cached) maxTs = max(maxTs, a.localTs);
  // 4 days back from the newest activity catches late uploads (e.g. a watch synced the next day)
  time_t after = full ? afterFull : (time_t)max<int64_t>(afterFull, maxTs - 4 * 86400);

  std::vector<Act> acts;
  acts.reserve(256);
  rc = fetchActivities(after, acts, err);
  if (rc == 200 && full) {
    lastFull = nowEpoch;
    coveredFrom = afterFull;
  } else if (rc == 200) {
    // everything starting >= cutoff is guaranteed to be in this response (UTC offsets < 1 day),
    // so drop it from the cache and take the fresh copy: this also handles edits and deletions
    int64_t cutoff = (int64_t)after + 86400;
    std::vector<Act> merged;
    merged.reserve(cached.size() + acts.size());
    for (auto& a : cached)
      if (a.localTs < cutoff && a.localTs >= afterFull) merged.push_back(a);
    for (auto& a : acts)
      if (a.localTs >= cutoff) merged.push_back(a);
    Serial.printf("[sync] incremental: %u fetched, %u total\n", (unsigned)acts.size(), (unsigned)merged.size());
    acts.swap(merged);
  }
  if (rc != 200) {
    xSemaphoreGive(netMutex);
    if (rc == 429) return setState(SYNC_RATE, "rate limited");
    if (rc == 401) return setState(SYNC_AUTH, err);
    return setState(SYNC_ERROR, err);
  }

  // power: best efforts in the window, from rides with a power meter
  uint16_t month[N_POWER] = {0};
  uint8_t rides = 0;
  int fetched = 0;
  std::vector<PowerRec> keep;
  bool partial = false;
  for (auto& a : acts) {
    if (!a.watts || a.localTs < powerStart) continue;
    PowerRec* r = cacheFind(a.id);
    PowerRec rec;
    if (!r) {
      if (fetched >= MAX_STREAMS_PER_SYNC) {
        partial = true;
        continue;
      }
      rec.id = a.id;
      int sc = fetchPower(a.id, rec.best, err);
      fetched++;
      if (sc == 429) {
        partial = true;
        break;
      }
      if (sc != 200 && sc != 404) continue;  // transient: retry next sync
      pcache.push_back(rec);
      r = &pcache.back();
    }
    keep.push_back(*r);
    rides++;
    for (int k = 0; k < N_POWER; k++) month[k] = max(month[k], r->best[k]);
  }
  if (!demoMode && syncExtras(acts) == 429) partial = true;
  xSemaphoreGive(netMutex);

  if (keep.size() != pcache.size() || fetched) {
    pcache = keep;  // prune everything outside the window
    powerCacheSave();
  }

  // anything that wasn't in the previous data and started in the last 2 days is "new" (not on first setup)
  const Act* newest = nullptr;
  int fresh = 0;
  if (!cached.empty()) {
    int64_t recent = localNaiveNow() - 2 * 86400;
    for (auto& a : acts) {
      if (a.localTs < recent) continue;
      bool known = false;
      for (auto& c : cached)
        if (c.id == a.id) { known = true; break; }
      if (known) continue;
      fresh++;
      if (!newest || a.localTs > newest->localTs) newest = &a;
    }
  }

  if (demoMode) return;  // demo started while we were downloading: keep the sample data on screen

  xSemaphoreTake(dataMutex, portMAX_DELAY);
  if (newest) {
    newAct = *newest;
    newActCount = fresh;
    Serial.printf("[sync] new activity: %s (%u total new)\n", newest->name, fresh);
  }
  data.acts.swap(acts);
  memcpy(data.power, month, sizeof(month));
  data.powerRides = rides;
  data.syncedAt = time(nullptr);
  data.valid = true;
  xSemaphoreGive(dataMutex);
  actsCacheSave();
  setState(SYNC_IDLE, partial ? "partial power data" : "");
  Serial.printf("[sync] %s: %u activities, %u power rides, heap %u, psram %u\n", full ? "full" : "quick", (unsigned)data.acts.size(), rides,
                ESP.getFreeHeap(), ESP.getFreePsram());
  if (partial) {  // more rides to fetch: pace it at ~20 streams per 4 min (Strava allows 100 per 15 min)
    vTaskDelay(pdMS_TO_TICKS(240000));
    syncNow();
  }
}

static void syncLoop(void*) {
  for (;;) {
    doSync();
    uint32_t waitMs = (uint32_t)cfg.refreshMin * 60000UL;
    if (syncState == SYNC_OFFLINE || syncState == SYNC_ERROR) waitMs = 60000;
    if (syncState == SYNC_OFFLINE && syncMessage == "no time") waitMs = 15000;  // the clock usually lands within seconds
    if (syncState == SYNC_RATE) waitMs = 16 * 60000UL;
    // wait for the next sync, waking every 30 s: a failed weather fetch is retried on its own
    // (no Strava requests) once 2 minutes have passed since the last attempt
    uint32_t start = millis(), lastWeather = millis();
    while (millis() - start < waitMs) {
      uint32_t left = waitMs - (millis() - start);
      if (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(min<uint32_t>(left, 30000)))) break;
      if (weatherFailed && millis() - lastWeather >= 120000 && WiFi.status() == WL_CONNECTED && timeValid()) {
        lastWeather = millis();
        xSemaphoreTake(netMutex, portMAX_DELAY);
        weatherFetch();
        xSemaphoreGive(netMutex);
      }
    }
  }
}

void syncStart() {
  if (syncTask) return syncNow();
  xTaskCreatePinnedToCore(syncLoop, "sync", 16384, nullptr, 1, &syncTask, 0);
}

void syncNow() {
  if (syncTask) xTaskNotifyGive(syncTask);
}
