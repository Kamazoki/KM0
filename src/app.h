// Shared types and state for KM0
#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>
#include <vector>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#define FW_VERSION "1.4.0"

// ---------- pages ----------
enum Sport : uint8_t { SP_ALL = 0, SP_RIDE, SP_RUN, SP_SWIM, SP_WALK, SP_COUNT };
enum PageType : uint8_t { PG_WEEK = 0, PG_MONTH, PG_YEAR, PG_POWER, PG_TODAY, PG_WEATHER, PG_ARCADE, PG_LAST, PG_LIFE, PG_COUNT };

struct PageDef {
  uint8_t type;
  uint8_t sport;
};

constexpr int N_POWER = 10;
extern const uint16_t POWER_SECS[N_POWER];
extern const char* const POWER_LABELS[N_POWER];
extern const char* const SPORT_KEYS[SP_COUNT];
extern const char* const PAGE_KEYS[PG_COUNT];

// ---------- config (persisted in NVS) ----------
struct Config {
  String ssid, pass;
  String clientId, clientSecret, refreshToken, accessToken;
  uint32_t tokenExpiry = 0;
  String athlete;
  String tz = "CET-1CEST,M3.5.0,M10.5.0/3";
  std::vector<PageDef> pages;
  uint16_t dwell = 8;        // seconds per page
  uint16_t refreshMin = 15;  // minutes between syncs
  bool miles = false;
  bool flip = false;
  bool light = false;  // light (Braun) theme
  uint8_t night = 2;  // sunset to sunrise: 0 off, 1 dim, 2 dim + red skin
  uint8_t nightBrightness = 140;  // backlight during night hours
  uint32_t yearGoal = 0;          // yearly distance goal in display units (km or mi); 0 = none
  uint8_t brightness = 180;
  uint16_t powerMask = 0b1010101001;  // 5s 1m 5m 20m 60m
  bool ledV1 = false;  // AMOLED V1: IO38 drives the green LED (on V2 it powers the screen, so never touch it)
  uint16_t powerDays = 30;  // best-power window: last N days (30 or 90), 0 = calendar month
  float lat = NAN, lon = NAN;  // weather location; NAN = automatic (IP based)
  String place;

  bool hasWifi() const { return ssid.length() > 0; }
  bool hasStrava() const { return clientId.length() && clientSecret.length() && refreshToken.length(); }
};
extern Config cfg;

void configLoad();
void configSave();
void configSaveTokens();
void configReset();
void configToJson(JsonObject o);         // public settings, never secrets
void configApplySettings(JsonObjectConst o);

// ---------- data ----------
struct Act {
  uint64_t id;
  int64_t localTs;  // naive local seconds (from start_date_local)
  float dist;       // metres
  int32_t moving;   // seconds
  float elev;       // metres
  uint8_t sport;
  bool watts;
  uint8_t prs;    // personal records Strava counted on it
  uint16_t avgWatts;  // average power, only from a power meter (0 otherwise)
  char name[40];  // activity title, for the "new activity" card
};

struct DataSet {
  std::vector<Act> acts;
  uint16_t power[N_POWER] = {0};  // best efforts in the current month
  uint8_t powerRides = 0;         // rides with power this month
  time_t syncedAt = 0;
  bool valid = false;
};
extern DataSet data;

struct Weather {
  bool valid = false;
  float now = 0, tmax = 0, tmin = 0;
  int code = 0;       // WMO weather code for the day
  int precip = 0;     // max precipitation probability, %
  int sunrise = -1;   // minutes after local midnight
  int sunset = -1;
  String place;
  time_t at = 0;
  bool hourly = false;     // hourly values below are filled
  float hourT[24] = {0};   // temperature by hour, today
  uint8_t hourP[24] = {0}; // precipitation probability by hour, %
};
extern Weather weather;  // guarded by dataMutex

// Last ride page: the newest activity (of the page's sport) with its route and segment results
constexpr int ROUTE_MAX = 400;  // route points kept (Strava's summary polyline, thinned)
struct SegResult {
  char name[40];
  int32_t time;     // your elapsed time, s
  int32_t komTime;  // the segment's KOM (or QOM) time, s; 0 = unknown
  uint8_t komRank;  // 1 = fastest ever, 2..10 = top 10 overall, 0 = neither
  uint8_t prRank;   // 1..3 = your best / 2nd / 3rd time, 0 = neither
  uint16_t a, b;    // stretch of the route it covers (indices into LastRide::pts)
};
struct LastRide {
  bool valid = false;
  bool detailed = false;  // segments + kudos fetched
  bool qom = false;       // compare with the QOM (athlete profile says female)
  Act act = {};
  uint16_t kudos = 0;
  uint16_t nPts = 0;
  float pts[ROUTE_MAX][2];  // x east, y south, same scale on both axes (arbitrary units)
  uint16_t segCount = 0;    // segments ridden
  uint8_t koms = 0;         // ...of which fastest ever
  uint8_t nSegs = 0;        // best results kept below, closest to the KOM first
  SegResult segs[3];
};
extern LastRide lastRide;  // guarded by dataMutex

// Lifetime page: all-time totals from /athletes/{id}/stats (activities visible to Everyone only)
struct Totals3 {
  uint32_t count;
  float dist, elev;  // metres
  int32_t secs;
};
struct Lifetime {
  bool valid = false;
  Totals3 ride = {}, run = {}, swim = {};
  float longest = 0, biggestClimb = 0;  // rides, metres
  time_t at = 0;
};
extern Lifetime lifetime;  // guarded by dataMutex

// newest activity found by the last sync that wasn't there before (guarded by dataMutex)
extern Act newAct;
extern int newActCount;  // 0 = nothing new
extern SemaphoreHandle_t dataMutex;
extern SemaphoreHandle_t netMutex;

enum SyncState : uint8_t { SYNC_IDLE, SYNC_RUNNING, SYNC_OFFLINE, SYNC_AUTH, SYNC_ERROR, SYNC_RATE };
extern volatile SyncState syncState;
extern volatile uint32_t dataVersion;
extern String syncMessage;
extern volatile bool demoMode;  // sample data for screenshots; syncing paused until reboot

// ---------- time helpers ----------
int64_t daysFromCivil(int y, unsigned m, unsigned d);
int64_t localNaiveNow(struct tm* out = nullptr);
bool timeValid();
uint8_t sportFromType(const char* t);
