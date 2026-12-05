// Today's forecast from Open-Meteo (free, no key). Location comes from the setup page,
// or, if none was set, from an IP lookup (ipapi.co) done once per boot.
#include "app.h"
#include "net.h"

volatile bool weatherFailed = false;

static float autoLat = NAN, autoLon = NAN;
static String autoPlace;

static bool getJson(const String& url, JsonDocument& doc, String& err) {
  WiFiClientSecure client;
  HTTPClient http;
  beginHttps(http, client, url);
  http.setUserAgent("km0/" FW_VERSION);
  int code = http.GET();
  if (code != 200) {
    err = "HTTP " + String(code);
    http.end();
    return false;
  }
  size_t len;
  char* body = readBody(http, len, err);
  http.end();
  if (!body) return false;
  DeserializationError e = deserializeJson(doc, body, len);
  free(body);
  if (e) err = e.c_str();
  return !e;
}

static int minutesOf(const char* iso) {  // "2026-11-28T08:18" -> 498
  int h, m;
  const char* t = iso ? strchr(iso, 'T') : nullptr;
  if (!t || sscanf(t + 1, "%d:%d", &h, &m) != 2) return -1;
  return h * 60 + m;
}

void weatherFetch() {
  if (demoMode) return;
  float lat = cfg.lat, lon = cfg.lon;
  String place = cfg.place;
  String err;
  if (isnan(lat) || isnan(lon)) {
    if (isnan(autoLat)) {
      JsonDocument geo;
      if (getJson("https://ipapi.co/json/", geo, err) && geo["latitude"].is<float>()) {
        autoLat = geo["latitude"];
        autoLon = geo["longitude"];
        autoPlace = geo["city"] | "";
      } else {
        Serial.printf("[weather] location lookup failed: %s\n", err.c_str());
        weatherFailed = true;
        return;
      }
    }
    lat = autoLat;
    lon = autoLon;
    place = autoPlace;
  }

  char url[400];
  snprintf(url, sizeof(url),
           "https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
           "&current=temperature_2m&daily=weather_code,temperature_2m_max,temperature_2m_min,sunrise,sunset,"
           "precipitation_probability_max&hourly=temperature_2m,precipitation_probability&timezone=auto&forecast_days=1%s",
           lat, lon, cfg.miles ? "&temperature_unit=fahrenheit" : "");
  JsonDocument doc;
  if (!getJson(url, doc, err)) {
    Serial.printf("[weather] %s\n", err.c_str());
    weatherFailed = true;
    return;
  }
  Weather w;
  w.now = doc["current"]["temperature_2m"] | 0.0f;
  JsonObject d = doc["daily"];
  w.code = d["weather_code"][0] | 0;
  w.tmax = d["temperature_2m_max"][0] | 0.0f;
  w.tmin = d["temperature_2m_min"][0] | 0.0f;
  w.precip = d["precipitation_probability_max"][0] | 0;
  w.sunrise = minutesOf(d["sunrise"][0]);
  w.sunset = minutesOf(d["sunset"][0]);
  JsonArray ht = doc["hourly"]["temperature_2m"], hp = doc["hourly"]["precipitation_probability"];
  if (ht.size() >= 24) {
    int i = 0;
    for (JsonVariant v : ht) { if (i < 24) w.hourT[i++] = v | 0.0f; }
    i = 0;
    for (JsonVariant v : hp) { if (i < 24) w.hourP[i++] = (uint8_t)constrain(v | 0, 0, 100); }
    w.hourly = true;
  }
  w.place = place;
  w.at = time(nullptr);
  w.valid = true;
  if (demoMode) return;
  xSemaphoreTake(dataMutex, portMAX_DELAY);
  weather = w;
  xSemaphoreGive(dataMutex);
  dataVersion++;
  weatherFailed = false;
  Serial.printf("[weather] %s %.1f (%.0f/%.0f) code %d\n", place.c_str(), w.now, w.tmin, w.tmax, w.code);
}
