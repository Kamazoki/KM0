// Rendering for the LilyGO T-Display-S3, portrait: the 1.9" LCD (170x320, ST7789) or, built with
// KM0_AMOLED, the 1.91" AMOLED (240x536, RM67162 over QSPI).
// Pages are laid out on a 170x320 logical grid; on the AMOLED every coordinate is scaled by 240/170
// (with fonts generated at that size, so text stays sharp) and the spare height is split above and
// below, where AMOLED black is simply off.
// Design notes: one typeface (Inter), a strict grid, numbers do the talking,
// a single accent colour used sparingly (progress + current page).
#define LGFX_USE_V1
#include <LovyanGFX.hpp>
#include "display.h"
#include "ble_setup.h"
#ifdef KM0_AMOLED
#include "fonts_amoled/fonts.h"
#else
#include "fonts/fonts.h"
#endif

#ifdef KM0_AMOLED
class LGFX : public lgfx::LGFX_Device {
  lgfx::Panel_RM67162 _panel;
  lgfx::Bus_SPI _bus;

 public:
  LGFX() {
    {  // QSPI, pins from LilyGO's T-Display-S3 AMOLED (1.91") board definition
      auto c = _bus.config();
      c.spi_host = SPI2_HOST;
      c.spi_mode = 0;
      c.freq_write = 40000000;
      c.freq_read = 16000000;
      c.spi_3wire = true;
      c.use_lock = true;
      c.dma_channel = SPI_DMA_CH_AUTO;
      c.pin_sclk = 47;
      c.pin_io0 = 18;
      c.pin_io1 = 7;
      c.pin_io2 = 48;
      c.pin_io3 = 5;
      c.pin_dc = -1;
      _bus.config(c);
      _panel.setBus(&_bus);
    }
    {
      auto c = _panel.config();
      c.pin_cs = 6;
      c.pin_rst = 17;
      c.pin_busy = -1;
      c.readable = false;
      c.bus_shared = false;
      _panel.config(c);
    }
    setPanel(&_panel);
  }
};
#else
class LGFX : public lgfx::LGFX_Device {
  lgfx::Panel_ST7789 _panel;
  lgfx::Bus_Parallel8 _bus;
  lgfx::Light_PWM _light;

 public:
  LGFX() {
    {
      auto c = _bus.config();
      c.pin_wr = 8;
      c.pin_rd = 9;
      c.pin_rs = 7;
      c.pin_d0 = 39;
      c.pin_d1 = 40;
      c.pin_d2 = 41;
      c.pin_d3 = 42;
      c.pin_d4 = 45;
      c.pin_d5 = 46;
      c.pin_d6 = 47;
      c.pin_d7 = 48;
      c.freq_write = 20000000;
      _bus.config(c);
      _panel.setBus(&_bus);
    }
    {
      auto c = _panel.config();
      c.pin_cs = 6;
      c.pin_rst = 5;
      c.pin_busy = -1;
      c.panel_width = 170;
      c.panel_height = 320;
      c.offset_x = 35;
      c.offset_y = 0;
      c.offset_rotation = 0;
      c.readable = false;
      c.invert = true;
      c.rgb_order = false;
      c.dlen_16bit = false;
      c.bus_shared = false;
      _panel.config(c);
    }
    {
      auto c = _light.config();
      c.pin_bl = 38;
      c.invert = false;
      c.freq = 22000;
      c.pwm_channel = 7;
      _light.config(c);
      _panel.setLight(&_light);
    }
    setPanel(&_panel);
  }
};
#endif

static LGFX lcd;
static LGFX_Sprite sprA(&lcd), sprB(&lcd);
static LGFX_Sprite* cur = &sprA;
static LGFX_Sprite* nxt = &sprB;

static const int W = 170, H = 320, M = 14;  // logical grid every page is drawn on

// physical screen, and the logical -> physical mapping
#ifdef KM0_AMOLED
static const int PW = 240, PH = 536;
static constexpr float K = 240.0f / 170.0f;
#else
static const int PW = 170, PH = 320;
static constexpr float K = 1.0f;
#endif
static const int OY = (PH - (int)(H * K + 0.5f)) / 2;  // spare height, split above and below
static inline int X(float v) { return (int)lroundf(v * K); }
static inline int Y(float v) { return (int)lroundf(v * K) + OY; }

// drawing primitives in logical coordinates (edges are rounded, so neighbouring shapes still touch)
static void gRect(LGFX_Sprite* s, float x, float y, float w, float h, uint16_t c) {
  int x0 = X(x), y0 = Y(y);
  s->fillRect(x0, y0, max(1, X(x + w) - x0), max(1, Y(y + h) - y0), c);
}
static void gHLine(LGFX_Sprite* s, float x, float y, float w, uint16_t c) { s->drawFastHLine(X(x), Y(y), X(x + w) - X(x), c); }
static void gCircle(LGFX_Sprite* s, float x, float y, float r, uint16_t c) { s->fillCircle(X(x), Y(y), max(1, X(r)), c); }
static void gSmoothCircle(LGFX_Sprite* s, float x, float y, float r, uint16_t c) {
  s->fillSmoothCircle(x * K, y * K + OY, r * K, c);
}
static void gWideLine(LGFX_Sprite* s, float x0, float y0, float x1, float y1, float r, uint16_t c) {
  s->drawWideLine(x0 * K, y0 * K + OY, x1 * K, y1 * K + OY, r * K, c);
}
static void gRRect(LGFX_Sprite* s, float x, float y, float w, float h, float r, uint16_t c) {
  s->fillSmoothRoundRect(X(x), Y(y), X(x + w) - X(x), Y(y + h) - Y(y), X(r), c);
}
static void gTri(LGFX_Sprite* s, float x0, float y0, float x1, float y1, float x2, float y2, uint16_t c) {
  s->fillTriangle(X(x0), Y(y0), X(x1), Y(y1), X(x2), Y(y2), c);
}

// ---------- palette ----------
struct Palette {
  uint16_t bg, fg, dim, faint, accent;
};
static Palette P;

static bool nightOn = false;

static void setPalette() {
  if (cfg.light && !nightOn)  // warm grey, near-black ink, Braun orange
    P = {lcd.color565(0xE9, 0xE7, 0xE2), lcd.color565(0x1C, 0x1C, 0x1C), lcd.color565(0x7C, 0x7A, 0x75),
         lcd.color565(0xC8, 0xC5, 0xBE), lcd.color565(0xE5, 0x54, 0x0F)};
  else
    P = {lcd.color565(0, 0, 0), lcd.color565(0xF2, 0xF2, 0xF0), lcd.color565(0x8A, 0x8A, 0x88),
         lcd.color565(0x30, 0x30, 0x30), lcd.color565(0xFF, 0x64, 0x1E)};
}

// ---------- fonts ----------
enum FontId { F_BRAND, F_H72, F_H60, F_H48, F_H40, F_V28, F_V22, F_B16, F_L12, F_S11, F_COUNT };
static const uint8_t* const FONT_DATA[F_COUNT] = {font_brand, font_hero72, font_hero60, font_hero48, font_hero40, font_value28,
                                                  font_value22, font_body16,  font_label12, font_small11};
static int loaded[2] = {-1, -1};

static void useFont(LGFX_Sprite* s, int id) {
  int slot = (s == &sprA) ? 0 : 1;
  if (loaded[slot] == id) return;
  s->unloadFont();
  s->loadFont(FONT_DATA[id]);
  loaded[slot] = id;
}

static int textW(LGFX_Sprite* s, int font, const String& t) {  // logical width
  useFont(s, font);
  return (int)lroundf(s->textWidth(t) / K);
}

static void text(LGFX_Sprite* s, int font, const String& t, int x, int baseline, uint16_t color,
                 textdatum_t datum = textdatum_t::baseline_left) {
  useFont(s, font);
  s->setTextColor(color);
  s->setTextDatum(datum);
  s->drawString(t, X(x), Y(baseline));
}

// letter-spaced uppercase label
static std::vector<String> glyphs(const String& t) {  // split into UTF-8 characters
  std::vector<String> out;
  for (size_t i = 0; i < t.length();) {
    uint8_t c = t[i];
    size_t n = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
    out.push_back(t.substring(i, min(t.length(), i + n)));
    i += n;
  }
  return out;
}

static int trackedW(LGFX_Sprite* s, int font, const String& t, int track) {
  useFont(s, font);
  auto g = glyphs(t);
  int w = 0;  // physical
  for (size_t i = 0; i < g.size(); i++) w += s->textWidth(g[i]) + (i + 1 < g.size() ? X(track) : 0);
  return (int)lroundf(w / K);
}

static void tracked(LGFX_Sprite* s, int font, const String& t, int x, int baseline, uint16_t color, int track = 1,
                    int align = 0) {  // align: 0 left, 1 right, 2 centre
  int w = trackedW(s, font, t, track);
  if (align == 1) x -= w;
  if (align == 2) x -= w / 2;
  s->setTextColor(color);
  s->setTextDatum(textdatum_t::baseline_left);
  int px = X(x);
  for (auto& c : glyphs(t)) {
    s->drawString(c, px, Y(baseline));
    px += s->textWidth(c) + X(track);
  }
}

static void wrapCentered(LGFX_Sprite* s, int font, const String& t, int baseline, int lineH, uint16_t color) {
  useFont(s, font);
  int maxW = W - 2 * M;
  String line, word;
  std::vector<String> lines;
  String src = t + " ";
  for (size_t i = 0; i < src.length(); i++) {
    char c = src[i];
    if (c == ' ' || c == '\n') {
      String cand = line.length() ? line + " " + word : word;
      if (textW(s, font, cand) > maxW && line.length()) {
        lines.push_back(line);
        line = word;
      } else
        line = cand;
      word = "";
      if (c == '\n') {
        lines.push_back(line);
        line = "";
      }
    } else
      word += c;
  }
  if (line.length()) lines.push_back(line);
  for (size_t i = 0; i < lines.size(); i++) text(s, font, lines[i], W / 2, baseline + i * lineH, color, textdatum_t::baseline_center);
}

// ---------- formatting ----------
static const char* THIN = "\xE2\x80\x89";
static const char* MONTHS[12] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};
static const char* MONTHS_FULL[12] = {"JANUARY", "FEBRUARY", "MARCH",     "APRIL",   "MAY",      "JUNE",
                                      "JULY",    "AUGUST",   "SEPTEMBER", "OCTOBER", "NOVEMBER", "DECEMBER"};
static const char* SPORT_NAMES[SP_COUNT] = {"", "RIDE", "RUN", "SWIM", "WALK"};
static const char* DAYS[7] = {"SUNDAY", "MONDAY", "TUESDAY", "WEDNESDAY", "THURSDAY", "FRIDAY", "SATURDAY"};

static String thousands(long v) {
  String s(v), out;
  int n = s.length();
  for (int i = 0; i < n; i++) {
    out += s[i];
    int left = n - 1 - i;
    if (left > 0 && left % 3 == 0) out += THIN;
  }
  return out;
}

static String fmtDistance(float metres) {
  float v = metres / (cfg.miles ? 1609.344f : 1000.0f);
  if (v < 100) {
    char b[16];
    snprintf(b, sizeof(b), "%.1f", v);
    return b;
  }
  return thousands(lroundf(v));
}

static void civilFromDays(int64_t z, int& y, unsigned& m, unsigned& d) {
  z += 719468;
  const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  const unsigned doe = (unsigned)(z - era * 146097);
  const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  y = (int)(yoe + era * 400);
  const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const unsigned mp = (5 * doy + 2) / 153;
  d = doy - (153 * mp + 2) / 5 + 1;
  m = mp < 10 ? mp + 3 : mp - 9;
  y += (m <= 2);
}

// ---------- building blocks ----------
// bottom corners: Bluetooth setup mark (left); sync status is drawn by drawHeader (right)
static void drawDots(LGFX_Sprite* s, int index) {
}

static void drawHeader(LGFX_Sprite* s, const String& label, const String& sub, const String& tag) {
  tracked(s, F_L12, label, M, 24, P.fg, 2);
  tracked(s, F_S11, sub, M, 41, P.dim, 1);
  // sync status, discreet: a problem replaces the sport tag (in accent), syncing is a tiny dot
  const char* st = nullptr;
  switch (syncState) {
    case SYNC_OFFLINE: st = "OFFLINE"; break;
    case SYNC_AUTH: st = "RELINK"; break;
    case SYNC_ERROR: st = "ERROR"; break;
    case SYNC_RATE: st = "LIMIT"; break;
    default: break;
  }
  String right = st ? String(st) : tag;
  uint16_t rc = st ? P.accent : P.dim;
  if (right.length() && trackedW(s, F_L12, label, 2) + 10 + trackedW(s, F_L12, right, 2) <= W - 2 * M)
    tracked(s, F_L12, right, W - M, 24, rc, 2, 1);
  if (syncState == SYNC_RUNNING) gCircle(s, W - 6, 6, 2, P.accent);
}

static void drawProgress(LGFX_Sprite* s, int y, float f) {
  f = constrain(f, 0.0f, 1.0f);
  gHLine(s, M, y, W - 2 * M, P.faint);
  int fw = (int)roundf((W - 2 * M) * f);
  if (fw > 0) gRect(s, M, y - 1, fw, 3, P.accent);
}

// "6h 12m" with numbers in fg and units small + dim; baseline aligned
static void drawDuration(LGFX_Sprite* s, int x, int baseline, int32_t secs, int numFont = F_V28, int unitFont = F_B16) {
  int h = secs / 3600, m = (secs % 3600) / 60;
  struct Part {
    String t;
    bool unit;
  };
  std::vector<Part> parts;
  if (h > 0) parts.push_back({String(h), false}), parts.push_back({"h", true});
  if (h < 100) {
    if (h > 0) parts.push_back({" ", true});
    char b[4];
    snprintf(b, sizeof(b), h > 0 ? "%02d" : "%d", m);
    parts.push_back({b, false});
    parts.push_back({"m", true});
  }
  for (auto& p : parts) {
    int f = p.unit ? unitFont : numFont;
    text(s, f, p.t, x, baseline, p.unit ? P.dim : P.fg);
    x += textW(s, f, p.t) + (p.unit ? 0 : 1);
  }
}

static int heroFont(LGFX_Sprite* s, const String& v, int maxW) {
  for (int f : {F_H72, F_H60, F_H48, F_H40})
    if (textW(s, f, v) <= maxW) return f;
  return F_H40;
}

// ---------- pages ----------
struct Totals {
  float dist = 0, elev = 0;
  int32_t secs = 0;
  int count = 0;
};

static Totals totals(int64_t from, uint8_t sport) {
  Totals t;
  for (auto& a : data.acts) {
    if (a.localTs < from) continue;
    if (sport != SP_ALL && a.sport != sport) continue;
    t.dist += a.dist;
    t.secs += a.moving;
    t.elev += a.elev;
    t.count++;
  }
  return t;
}


// Year goal: "GOAL 15 000" next to the unit, a bar filled to the distance with an accent tick where
// today's pace says you should be, then how far ahead/behind that is.
static void drawYearGoal(LGFX_Sprite* s, float metres, float yearFrac, int unitY) {
  float done = metres / (cfg.miles ? 1609.344f : 1000.0f);
  float goal = cfg.yearGoal;

  int x = M, w = W - 2 * M, y = unitY + 12;
  gRect(s, x, y, w, 3, P.faint);
  gRect(s, x, y, (int)roundf(w * constrain(done / goal, 0.0f, 1.0f)), 3, P.fg);
  int tick = x + (int)roundf(w * constrain(yearFrac, 0.0f, 1.0f));
  gRect(s, constrain(tick - 1, x, x + w - 2), y - 4, 2, 11, P.accent);

  // status left (the unit is printed just above), goal right if it fits
  float diff = done - goal * constrain(yearFrac, 0.0f, 1.0f);
  String status;
  uint16_t col = P.dim;
  if (done >= goal) status = "GOAL REACHED", col = P.accent;
  else if (fabsf(diff) < 1) status = "ON PACE", col = P.fg;
  else if (diff > 0) status = thousands(lroundf(diff)) + " AHEAD", col = P.fg;
  else status = thousands(lroundf(-diff)) + " BEHIND";
  int y2 = y + 21;
  tracked(s, F_S11, status, M, y2, col, 1);
  int room = w - trackedW(s, F_S11, status, 1) - 8;
  for (String of : {"OF " + thousands(cfg.yearGoal), "/ " + thousands(cfg.yearGoal)})
    if (trackedW(s, F_S11, of, 0) <= room) {
      tracked(s, F_S11, of, W - M, y2, P.dim, 0, 1);
      break;
    }
}

static void renderDistance(LGFX_Sprite* s, const PageDef& pg) {
  struct tm lt;
  int64_t now = localNaiveNow(&lt);
  int y = lt.tm_year + 1900;
  int64_t todayD = daysFromCivil(y, lt.tm_mon + 1, lt.tm_mday);
  int64_t fromD;
  float prog;
  String label, sub;
  if (pg.type == PG_TODAY) {
    fromD = todayD;
    label = "TODAY";
    sub = String(DAYS[lt.tm_wday]) + " " + String(lt.tm_mday) + " " + MONTHS[lt.tm_mon];
    prog = (now - fromD * 86400) / 86400.0f;
  } else if (pg.type == PG_WEEK) {
    fromD = todayD - (lt.tm_wday + 6) % 7;
    int y0, y1;
    unsigned m0, d0, m1, d1;
    civilFromDays(fromD, y0, m0, d0);
    civilFromDays(fromD + 6, y1, m1, d1);
    label = "THIS WEEK";
    sub = String(d0) + (m0 != m1 ? String(" ") + MONTHS[m0 - 1] : "") + " - " + String(d1) + " " + MONTHS[m1 - 1];
    prog = (now - fromD * 86400) / (7.0f * 86400);
  } else if (pg.type == PG_MONTH) {
    fromD = daysFromCivil(y, lt.tm_mon + 1, 1);
    int64_t nextD = lt.tm_mon == 11 ? daysFromCivil(y + 1, 1, 1) : daysFromCivil(y, lt.tm_mon + 2, 1);
    label = "THIS MONTH";
    sub = String(MONTHS_FULL[lt.tm_mon]) + " " + String(y);
    prog = (now - fromD * 86400) / (float)((nextD - fromD) * 86400);
  } else {
    fromD = daysFromCivil(y, 1, 1);
    int64_t nextD = daysFromCivil(y + 1, 1, 1);
    label = "THIS YEAR";
    sub = String(y) + " - DAY " + String((int)(todayD - fromD + 1));
    prog = (now - fromD * 86400) / (float)((nextD - fromD) * 86400);
  }
  Totals t = totals(fromD * 86400, pg.sport);

  drawHeader(s, label, sub, SPORT_NAMES[pg.sport]);
  drawProgress(s, 52, prog);

  // a yearly goal (if set) adds a pace bar under the number; everything else shifts to make room
  bool goal = pg.type == PG_YEAR && cfg.yearGoal > 0;
  int heroY = goal ? 124 : 140, unitY = goal ? 146 : 164, rule1 = goal ? 192 : 184, timeL = goal ? 214 : 208,
      timeV = goal ? 246 : 242, rule2 = goal ? 264 : 262, statL = goal ? 284 : 282;

  String v = fmtDistance(t.dist);
  int f = heroFont(s, v, W - 2 * M);
  text(s, f, v, M - 2, heroY, P.fg);
  tracked(s, F_L12, cfg.miles ? "MILES" : "KILOMETRES", M, unitY, P.dim, 2);
  if (goal) drawYearGoal(s, t.dist, prog, unitY);

  gHLine(s, M, rule1, W - 2 * M, P.faint);
  tracked(s, F_L12, "MOVING TIME", M, timeL, P.dim, 2);
  drawDuration(s, M, timeV, t.secs);

  gHLine(s, M, rule2, W - 2 * M, P.faint);
  tracked(s, F_S11, "SESSIONS", M, statL, P.dim, 1);
  tracked(s, F_S11, "CLIMB", W - M, statL, P.dim, 1, 1);
  String cnt = String(t.count);
  text(s, F_V22, cnt, M, 306, P.fg);
  float e = cfg.miles ? t.elev * 3.28084f : t.elev;
  String ev = thousands(lroundf(e));
  String unit = cfg.miles ? " ft" : " m";
  int room = W - 2 * M - textW(s, F_V22, cnt) - 12;
  int vf = (textW(s, F_V22, ev) + textW(s, F_B16, unit) <= room) ? F_V22 : F_B16;
  int uw = textW(s, F_B16, unit);
  text(s, F_B16, unit, W - M, 306, P.dim, textdatum_t::baseline_right);
  text(s, vf, ev, W - M - uw, 306, P.fg, textdatum_t::baseline_right);
}

static void renderPower(LGFX_Sprite* s) {
  struct tm lt;
  localNaiveNow(&lt);
  // "30 DAYS - 12 RIDES" for a rolling window, "DECEMBER - 4 RIDES" for the calendar month
  String sub = cfg.powerDays ? String(cfg.powerDays) + " DAYS" : String(MONTHS_FULL[lt.tm_mon]);
  if (data.powerRides) sub += " - " + String(data.powerRides) + (data.powerRides == 1 ? " RIDE" : " RIDES");
  drawHeader(s, "BEST POWER", sub, "");

  std::vector<int> idx;
  for (int k = 0; k < N_POWER; k++)
    if (cfg.powerMask & (1 << k)) idx.push_back(k);
  if (idx.size() > 6) idx.resize(6);
  if (idx.empty()) return;

  int top = 58, bottom = 306;
  int rowH = min(50, (bottom - top) / (int)idx.size());
  bool any = false;
  for (size_t i = 0; i < idx.size(); i++) {
    int k = idx[i];
    int y0 = top + i * rowH;
    int base = y0 + rowH / 2 + 10;
    if (i) gHLine(s, M, y0, W - 2 * M, P.faint);
    String lab = POWER_LABELS[k];
    lab.toUpperCase();
    // "5S" -> "5 SEC", "20M" -> "20 MIN"
    String unit = lab.endsWith("S") ? "SEC" : "MIN";
    String num = lab.substring(0, lab.length() - 1);
    text(s, F_V22, num, M, base, P.dim);
    tracked(s, F_S11, unit, M + textW(s, F_V22, num) + 4, base, P.dim, 1);
    uint16_t w = data.power[k];
    if (w) any = true;
    int uw = textW(s, F_B16, " W");
    text(s, F_B16, " W", W - M, base, P.dim, textdatum_t::baseline_right);
    text(s, F_V28, w ? thousands(w) : String("\xE2\x80\x94"), W - M - uw, base, P.fg, textdatum_t::baseline_right);
  }
  if (!any)
    wrapCentered(s, F_S11, cfg.powerDays ? "No power-meter rides in the last " + String(cfg.powerDays) + " days"
                                         : String("No power data yet this month"), 180, 14, P.dim);
}


// ---------- weather ----------
enum WxKind { WX_SUN, WX_PARTLY, WX_CLOUD, WX_FOG, WX_DRIZZLE, WX_RAIN, WX_SNOW, WX_THUNDER };

static WxKind wxKind(int c) {
  if (c == 0) return WX_SUN;
  if (c <= 2) return WX_PARTLY;
  if (c == 3) return WX_CLOUD;
  if (c == 45 || c == 48) return WX_FOG;
  if (c >= 51 && c <= 57) return WX_DRIZZLE;
  if ((c >= 61 && c <= 67) || (c >= 80 && c <= 82)) return WX_RAIN;
  if ((c >= 71 && c <= 77) || c == 85 || c == 86) return WX_SNOW;
  if (c >= 95) return WX_THUNDER;
  return WX_CLOUD;
}

static const char* wxName(int c) {
  switch (c) {
    case 0: return "CLEAR";
    case 1: return "MOSTLY CLEAR";
    case 2: return "PARTLY CLOUDY";
    case 3: return "OVERCAST";
    case 45: case 48: return "FOG";
    case 51: case 53: case 55: case 56: case 57: return "DRIZZLE";
    case 61: case 80: return "LIGHT RAIN";
    case 63: case 81: return "RAIN";
    case 65: case 82: return "HEAVY RAIN";
    case 66: case 67: return "FREEZING RAIN";
    case 71: case 85: return "LIGHT SNOW";
    case 73: case 75: case 77: case 86: return "SNOW";
    case 95: return "THUNDERSTORM";
    case 96: case 99: return "STORM, HAIL";
    default: return "";
  }
}

static void sun(LGFX_Sprite* s, int cx, int cy, int r) {
  gSmoothCircle(s, cx, cy, r, P.accent);
  for (int i = 0; i < 8; i++) {
    float a = i * PI / 4;
    gWideLine(s, cx + cosf(a) * (r + 6), cy + sinf(a) * (r + 6), cx + cosf(a) * (r + 12), cy + sinf(a) * (r + 12), 1.6f,
                    P.accent);
  }
}

// solid cloud made of overlapping discs; grow > 0 draws a halo (used to cut it out of the sun)
static void cloud(LGFX_Sprite* s, int cx, int cy, uint16_t c, int grow = 0) {
  gSmoothCircle(s, cx - 13, cy + 3, 11 + grow, c);
  gSmoothCircle(s, cx + 1, cy - 5, 15 + grow, c);
  gSmoothCircle(s, cx + 15, cy + 4, 10 + grow, c);
  gRRect(s, cx - 24 - grow, cy + 2 - grow, 50 + 2 * grow, 12 + 2 * grow, 6 + grow, c);
}

static void drawWxIcon(LGFX_Sprite* s, int cx, int cy, WxKind k) {
  switch (k) {
    case WX_SUN: sun(s, cx, cy, 14); break;
    case WX_PARTLY:
      sun(s, cx + 10, cy - 10, 11);
      cloud(s, cx - 4, cy + 8, P.bg, 3);
      cloud(s, cx - 4, cy + 8, P.fg);
      break;
    case WX_CLOUD: cloud(s, cx, cy, P.fg); break;
    case WX_FOG:
      for (int i = 0; i < 4; i++) {
        int y = cy - 15 + i * 10, x0 = cx - 26 + (i % 2) * 8, x1 = cx + 26 - ((i + 1) % 2) * 8;
        gWideLine(s, x0, y, x1, y, 1.8f, i == 3 ? P.dim : P.fg);
      }
      break;
    case WX_DRIZZLE:
    case WX_RAIN: {
      cloud(s, cx, cy - 8, P.fg);
      int len = k == WX_RAIN ? 10 : 5;
      for (int i = 0; i < 3; i++) {
        int x = cx - 12 + i * 12, y = cy + 14;
        gWideLine(s, x, y, x - 4, y + len, 1.6f, P.fg);
      }
      break;
    }
    case WX_SNOW:
      cloud(s, cx, cy - 8, P.fg);
      for (int i = 0; i < 3; i++) {
        gSmoothCircle(s, cx - 12 + i * 12, cy + 17, 2, P.fg);
        gSmoothCircle(s, cx - 6 + i * 12, cy + 25, 2, P.fg);
      }
      break;
    case WX_THUNDER:
      cloud(s, cx, cy - 8, P.fg);
      gTri(s, cx + 2, cy + 10, cx - 7, cy + 23, cx + 1, cy + 23, P.accent);
      gTri(s, cx - 2, cy + 21, cx + 6, cy + 21, cx - 4, cy + 34, P.accent);
      break;
  }
}

static String deg(float v) { return String((int)lroundf(v)) + "\xC2\xB0"; }
static String hhmm(int m) {
  char b[8];
  snprintf(b, sizeof(b), "%02d:%02d", m / 60, m % 60);
  return b;
}

static void renderWeather(LGFX_Sprite* s) {
  struct tm lt;
  localNaiveNow(&lt);
  String place = weather.place;
  place.toUpperCase();
  if (place.length() > 18) place = place.substring(0, 18);
  String sub = place.length() ? place : String(DAYS[lt.tm_wday]) + " " + String(lt.tm_mday) + " " + MONTHS[lt.tm_mon];
  bool stale = weather.valid && time(nullptr) - weather.at > 3600;  // over an hour without a fresh forecast
  if (stale) {
    struct tm at;
    localtime_r(&weather.at, &at);
    char b[24];
    snprintf(b, sizeof(b), "UPDATED %02d:%02d", at.tm_hour, at.tm_min);
    sub = b;
  }
  drawHeader(s, "WEATHER", stale ? String("") : sub, "");
  if (stale) tracked(s, F_S11, sub, M, 41, P.accent, 1);  // stale forecast: say when it's from, in the accent
  if (!weather.valid) {
    wrapCentered(s, F_B16, "Waiting for the forecast", 160, 20, P.dim);
    return;
  }
  drawWxIcon(s, M + 30, 106, wxKind(weather.code));

  // high / low and rain, stacked right of the icon (label above value)
  const int cx = M + 74, colW = W - M - cx;
  String hi = deg(weather.tmax), lo = deg(weather.tmin), sep = "  ";
  int f1 = (textW(s, F_V22, hi + sep + lo) <= colW) ? F_V22 : F_B16;
  tracked(s, F_S11, "HIGH / LOW", cx, 78, P.dim, 1);
  text(s, f1, hi, cx, 102, P.fg);
  text(s, f1, lo, cx + textW(s, f1, hi + sep), 102, P.dim);
  String rain = String(weather.precip) + "%";
  tracked(s, F_S11, "RAIN", cx, 130, P.dim, 1);
  text(s, textW(s, F_V22, rain) <= colW ? F_V22 : F_B16, rain, cx, 154, P.fg);

  String t = deg(weather.now);
  text(s, heroFont(s, t, W - 2 * M), t, M - 2, 222, P.fg);
  tracked(s, F_L12, wxName(weather.code), M, 246, P.dim, 2);

  // daylight: sunrise -> sunset, filled up to now
  int nowMin = lt.tm_hour * 60 + lt.tm_min;
  float f = 0;
  if (weather.sunrise >= 0 && weather.sunset > weather.sunrise)
    f = (nowMin - weather.sunrise) / (float)(weather.sunset - weather.sunrise);
  drawProgress(s, 262, f);
  tracked(s, F_S11, "SUNRISE", M, 282, P.dim, 1);
  tracked(s, F_S11, "SUNSET", W - M, 282, P.dim, 1, 1);
  if (weather.sunrise >= 0) text(s, F_V22, hhmm(weather.sunrise), M, 306, P.fg);
  if (weather.sunset >= 0) text(s, F_V22, hhmm(weather.sunset), W - M, 306, P.fg, textdatum_t::baseline_right);
}


// ---------- arcade rider ----------
// Original top-down pixel cyclist. w = tyre, g = rider, o = helmet, s = legs
static const char* const RIDER_TOP[15] = {
    ".....w.....", ".....w.....", ".....w.....", ".....w.....", "..ggggggg..",
    "..g..w..g..", "..g.....g..", "...g.o.g...", "...gooog...", "..ggooogg..",
    "..ggggggg..", "..ggggggg..", "...ggggg...", "...ggggg...", "....ggg....",
};
static const char* const RIDER_LEGS[2][7] = {
    {"..s.....s..", "..s..w..s..", "..s..w.....", "..s..w.....", ".....w.....", ".....w.....", ".....w....."},
    {"..s.....s..", "..s..w..s..", ".....w..s..", ".....w..s..", ".....w.....", ".....w.....", ".....w....."},
};

// 3x5 pixel font (rows as 3-bit masks)
static uint8_t const* pixGlyph(char c) {
  static const uint8_t G[][5] = {
      {7, 5, 5, 5, 7}, {2, 6, 2, 2, 7}, {7, 1, 7, 4, 7}, {7, 1, 7, 1, 7}, {5, 5, 7, 1, 1},  // 0-4
      {7, 4, 7, 1, 7}, {7, 4, 7, 5, 7}, {7, 1, 1, 1, 1}, {7, 5, 7, 5, 7}, {7, 5, 7, 1, 7},  // 5-9
      {2, 5, 7, 5, 5}, {6, 5, 5, 5, 6}, {7, 4, 7, 4, 7}, {5, 5, 7, 5, 5}, {5, 5, 6, 5, 5},  // A D E H K
      {5, 7, 7, 5, 5}, {7, 5, 5, 5, 7}, {7, 5, 7, 4, 4}, {6, 5, 6, 5, 5}, {7, 2, 2, 2, 2},  // M O P R T
      {5, 5, 5, 5, 7}, {5, 5, 2, 2, 2}, {0, 0, 0, 0, 2}, {0, 0, 0, 0, 0}};                 // U Y . space
  static const char* keys = "0123456789ADEHKMOPRTUY. ";
  const char* p = strchr(keys, c);
  return G[p ? p - keys : 23];
}

static int pixText(LGFX_Sprite* s, const char* t, int x, int y, int sc, uint16_t c, bool right = false) {
  int w = strlen(t) * 4 * sc - sc;
  if (right) x -= w;
  for (const char* p = t; *p; p++, x += 4 * sc) {
    const uint8_t* g = pixGlyph(*p);
    for (int r = 0; r < 5; r++)
      for (int k = 0; k < 3; k++)
        if (g[r] & (4 >> k)) gRect(s, x + k * sc, y + r * sc, sc, sc, c);
  }
  return w;
}

// Draws the pixel rider at (rx, ry), sc screen pixels per sprite pixel; frame 0/1 = pedal stroke.
static void drawPixelRider(LGFX_Sprite* s, int rx, int ry, int sc, int frame, uint16_t tyre, uint16_t body,
                           uint16_t helmet, uint16_t legs) {
  for (int r = 0; r < 22; r++) {
    const char* row = r < 15 ? RIDER_TOP[r] : RIDER_LEGS[frame][r - 15];
    for (int c = 0; c < 11; c++) {
      uint16_t col;
      switch (row[c]) {
        case 'w': col = tyre; break;
        case 'g': col = body; break;
        case 'o': col = helmet; break;
        case 's': col = legs; break;
        default: continue;
      }
      gRect(s, rx + c * sc, ry + r * sc, sc, sc, col);
    }
  }
}

static void renderArcade(LGFX_Sprite* s, const PageDef& pg) {
  const uint16_t black = lcd.color565(0, 0, 0), white = lcd.color565(0xF2, 0xF2, 0xF0);
  const uint16_t grey = lcd.color565(0x55, 0x55, 0x55), orange = lcd.color565(0xFF, 0x64, 0x1E);
  s->fillSprite(black);
  uint32_t t = millis();
  const float top = -OY / K, bot = H + OY / K;  // the full physical height, in logical units

  // road: dashed edges + centre line scrolling down = riding up
  int off = (t / 16) % 24;
  for (float y = top - 24 + off; y < bot; y += 24) {
    gRect(s, 12, y, 3, 12, white);
    gRect(s, W - 15, y, 3, 12, white);
  }
  int off2 = (t / 16) % 36;
  for (float y = top - 36 + off2; y < bot; y += 36) gRect(s, W / 2 - 1, y, 3, 18, grey);

  // rider: climbs from bottom to top every 6 s with a gentle weave
  const int sc = 4, rw = 11 * sc, rh = 22 * sc;
  float ph = (t % 6000) / 6000.0f;
  int ry = (int)(bot + 10 - ph * (bot - top + rh + 20));
  int rx = W / 2 - rw / 2 + (int)(sinf(t / 700.0f) * 18);
  drawPixelRider(s, rx, ry, sc, (t / 140) % 2, grey, white, orange, lcd.color565(0xB0, 0xB0, 0xAC));

  // HUD: this year's and today's distance as the score
  struct tm lt;
  localNaiveNow(&lt);
  int64_t today = daysFromCivil(lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday) * 86400;
  int64_t year = daysFromCivil(lt.tm_year + 1900, 1, 1) * 86400;
  float div = cfg.miles ? 1609.344f : 1000.0f;
  char y[12], d[12];
  snprintf(y, sizeof(y), "%ld", lroundf(totals(year, pg.sport).dist / div));
  snprintf(d, sizeof(d), "%.1f", totals(today, pg.sport).dist / div);
  gRect(s, 0, top, W, 44 - top, black);
  pixText(s, "YEAR", 18, 10, 2, orange);
  pixText(s, y, 18, 24, 2, white);
  pixText(s, "TODAY", W - 18, 10, 2, orange, true);
  pixText(s, d, W - 18, 24, 2, white, true);
}

bool displayIsAnimated(int index) {
  return !cfg.pages.empty() && cfg.pages[index % cfg.pages.size()].type == PG_ARCADE;
}

// ---------- new activity card ----------
static Act card;
static int cardMore = 0;
static uint32_t cardStart = 0;
static bool cardOn = false;
static const uint32_t CARD_MS = 9000, CARD_ANIM = 380;
static const char* CARD_SPORT[SP_COUNT] = {"NEW ACTIVITY", "NEW RIDE", "NEW RUN", "NEW SWIM", "NEW WALK"};
static const char* DAYS3[7] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};

void displayShowCard(const Act& a, int count) {
  card = a;
  cardMore = count - 1;
  cardStart = millis();
  cardOn = true;
}

bool displayCardActive() {
  if (cardOn && millis() - cardStart > CARD_MS) cardOn = false;
  return cardOn;
}

static String fitText(LGFX_Sprite* s, int font, String t, int maxW) {
  if (textW(s, font, t) <= maxW) return t;
  while (t.length() > 1 && textW(s, font, t + "...") > maxW) t.remove(t.length() - 1);
  t.trim();
  return t + "...";
}

static void drawCard(LGFX_Sprite* s) {
  uint32_t t = millis() - cardStart;
  float k = 1;
  if (t < CARD_ANIM) k = (float)t / CARD_ANIM;
  else if (t > CARD_MS - CARD_ANIM) k = (float)(CARD_MS - t) / CARD_ANIM;
  k = 1 - (1 - k) * (1 - k) * (1 - k);  // ease-out
  const int ch = 156;
  int y0 = H - (int)roundf(ch * k);
  gRect(s, 0, y0, W, H - y0, P.bg);
  gRect(s, 0, y0, W, 2, P.accent);

  tracked(s, F_L12, CARD_SPORT[card.sport < SP_COUNT ? card.sport : 0], M, y0 + 26, P.accent, 2);
  if (cardMore > 0) tracked(s, F_S11, "+" + String(cardMore), W - M, y0 + 26, P.dim, 1, 1);
  text(s, F_S11, fitText(s, F_S11, card.name, W - 2 * M), M, y0 + 44, P.dim);

  // distance, big, with its unit
  String d = fmtDistance(card.dist);
  int f = textW(s, F_H48, d) + 30 <= W - 2 * M ? F_H48 : F_H40;
  text(s, f, d, M - 1, y0 + 94, P.fg);
  text(s, F_B16, cfg.miles ? " mi" : " km", M - 1 + textW(s, f, d), y0 + 94, P.dim);

  drawDuration(s, M, y0 + 124, card.moving, F_V22, F_S11);
  float e = cfg.miles ? card.elev * 3.28084f : card.elev;
  String ev = thousands(lroundf(e)), unit = cfg.miles ? " ft" : " m";
  int uw = textW(s, F_S11, unit);
  text(s, F_S11, unit, W - M, y0 + 124, P.dim, textdatum_t::baseline_right);
  text(s, F_V22, ev, W - M - uw, y0 + 124, P.fg, textdatum_t::baseline_right);

  // when it started, and PRs if any
  int64_t days = card.localTs / 86400;
  int wd = (int)((days % 7 + 11) % 7);  // 1970-01-01 was a Thursday
  char when[24];
  int secs = (int)(card.localTs % 86400);
  snprintf(when, sizeof(when), "%s %02d:%02d", DAYS3[wd], secs / 3600, (secs / 60) % 60);
  tracked(s, F_S11, when, M, y0 + 146, P.dim, 1);
  if (card.prs) tracked(s, F_S11, String(card.prs) + (card.prs == 1 ? " PR" : " PRS"), W - M, y0 + 146, P.accent, 1, 1);
}

static void render(LGFX_Sprite* s, int index) {
  s->fillSprite(P.bg);
  if (cfg.pages.empty()) return;
  index = index % cfg.pages.size();
  const PageDef& pg = cfg.pages[index];
  xSemaphoreTake(dataMutex, portMAX_DELAY);
  if (pg.type == PG_POWER) renderPower(s);
  else if (pg.type == PG_WEATHER) renderWeather(s);
  else if (pg.type == PG_ARCADE) renderArcade(s, pg);
  else renderDistance(s, pg);
  xSemaphoreGive(dataMutex);
  if (pg.type != PG_ARCADE) drawDots(s, index);
  if (displayCardActive()) drawCard(s);
}

// ---------- public ----------
void displayBegin() {
#ifdef KM0_AMOLED
  pinMode(38, OUTPUT);  // AMOLED power (PMIC enable)
  digitalWrite(38, HIGH);
#else
  pinMode(15, OUTPUT);  // LCD power rail (needed on battery)
  digitalWrite(15, HIGH);
#endif
  lcd.init();
  for (auto* s : {&sprA, &sprB}) {
    s->setColorDepth(16);
    s->setPsram(true);
    s->createSprite(PW, PH);
  }
  displayApplySettings();
}

void displayApplySettings() {
  lcd.setRotation(cfg.flip ? 2 : 0);
  setPalette();
  displayBrightness(cfg.brightness);
}

void displayBrightness(uint8_t v) { lcd.setBrightness(v); }

// thin accent bar along the bottom edge while the setup page is connected (blinks from main loop)
static bool barOn = false;
static void drawLinkBar() {
  if (barOn) {
    lcd.fillRect(0, PH - 3, PW, 3, nightOn ? lcd.color565(170, 20, 7) : P.accent);
  } else {  // restore what's underneath from the current frame
    lcd.setClipRect(0, PH - 3, PW, 3);
    cur->pushSprite(0, 0);
    lcd.clearClipRect();
  }
}

void displayLinkBar(bool on) {
  if (on == barOn) return;
  barOn = on;
  drawLinkBar();
}

// ---------- night skin ----------
// Like a watch's night mode: each pixel becomes greyscale, then is multiplied by red, so white turns
// bright red, greys turn darker reds and black stays black. One 64K-entry lookup table, built once.
static uint16_t* nightLut = nullptr;

static void buildNightLut() {
  nightLut = (uint16_t*)ps_malloc(65536 * 2);
  if (!nightLut) return;
  for (uint32_t raw = 0; raw < 65536; raw++) {
    uint16_t v = (uint16_t)((raw >> 8) | (raw << 8));  // sprite buffers hold byte-swapped RGB565
    int r = ((v >> 11) & 31) * 255 / 31, g = ((v >> 5) & 63) * 255 / 63, b = (v & 31) * 255 / 31;
    int y = (r * 77 + g * 150 + b * 29) >> 8;
    y = (int)(powf(y / 255.0f, 0.7f) * 255.0f + 0.5f);  // lift mid-tones so grey labels stay readable in red
    if ((r | g | b) == 0) y = 0;
    uint16_t o = lcd.color565(y, y * 30 / 255, y * 10 / 255);  // multiply by #FF1E0A
    nightLut[raw] = (uint16_t)((o >> 8) | (o << 8));
  }
}

static void nightify(LGFX_Sprite* s) {
  if (!nightOn || !nightLut) return;
  uint16_t* p = (uint16_t*)s->getBuffer();
  for (int i = 0; i < PW * PH; i++) p[i] = nightLut[p[i]];
}

bool displayNight(bool on) {
  if (on == nightOn) return false;
  if (on && !nightLut) buildNightLut();
  nightOn = on;
  setPalette();
  return true;
}


// last message, kept so animated screens can redraw themselves
static String msgLabel, msgTitle, msgL1, msgL2;
static bool msgAccent = false, msgRider = false;

void displayMessage(const char* label, const String& title, const String& line1, const String& line2, bool accentTitle,
                    bool rider) {
  msgLabel = label;
  msgTitle = title;
  msgL1 = line1;
  msgL2 = line2;
  msgAccent = accentTitle;
  msgRider = rider;
  LGFX_Sprite* s = nxt;
  s->fillSprite(P.bg);
  if (strcmp(label, "KM0") == 0) {  // brand mark: "KM" in ink, the 0 in the accent colour
    tracked(s, F_L12, "KM", M, 24, P.fg, 2);
    tracked(s, F_L12, "0", M + trackedW(s, F_L12, "KM", 2) + 2, 24, P.accent, 2);
  } else {
    tracked(s, F_L12, label, M, 24, P.fg, 2);
  }
  gHLine(s, M, 36, W - 2 * M, P.faint);
  if (rider) {  // title higher, the cyclist in the middle, the message under it
    wrapCentered(s, F_V22, title, 106, 28, accentTitle ? P.accent : P.fg);
    // the arcade rider, standing still in the middle, pedalling
    drawPixelRider(s, W / 2 - 16, 128, 3, (millis() / 140) % 2, P.dim, P.fg, P.accent, P.dim);
    if (line1.length()) wrapCentered(s, F_B16, line1, 228, 21, P.dim);
  } else {
    wrapCentered(s, F_V22, title, 140, 28, accentTitle ? P.accent : P.fg);
    if (line1.length()) wrapCentered(s, F_B16, line1, 200, 21, P.dim);
  }
  if (line2.length()) wrapCentered(s, F_S11, line2, 284, 15, P.dim);
  nightify(s);
  s->pushSprite(0, 0);
  std::swap(cur, nxt);
  if (barOn) drawLinkBar();
}

// Boot splash: the KM0 wordmark across the full width, "KM" in ink and the 0 in the accent,
// with a tracked caption under it like the unit label under a stat.
void displaySplash(const String& greeting, const String& footer) {
  LGFX_Sprite* s = nxt;
  s->fillSprite(P.bg);
  int x = M - (int)lroundf(FONT_BRAND_INK_LEFT / K);  // ink starts exactly on the left margin
  text(s, F_BRAND, "KM", x, 150, P.fg);
  text(s, F_BRAND, "0", x + textW(s, F_BRAND, "KM"), 150, P.accent);
  tracked(s, F_L12, "KILOMETRE ZERO", M, 176, P.dim, 2);
  if (greeting.length()) text(s, F_B16, greeting, M, 266, P.fg);
  if (footer.length()) text(s, F_S11, footer, M, 290, P.dim);
  nightify(s);
  s->pushSprite(0, 0);
  std::swap(cur, nxt);
  if (barOn) drawLinkBar();
}

void displayPage(int index, int direction) {
  render(nxt, index);
  nightify(nxt);
  if (direction == 0) {
    nxt->pushSprite(0, 0);
  } else {
    const int frames = 14;
    lcd.startWrite();
    for (int f = 1; f <= frames; f++) {
      float t = (float)f / frames;
      float e = 1 - (1 - t) * (1 - t) * (1 - t);  // ease-out cubic
      int x = (int)roundf(e * PW) * direction;
      cur->pushSprite(-x, 0);
      nxt->pushSprite(PW * direction - x, 0);
    }
    lcd.endWrite();
  }
  std::swap(cur, nxt);
  if (barOn) drawLinkBar();
}

// Debug: dump the on-screen sprite over serial as raw RGB565 (big-endian), used by tools/screenshot.py
void displayDump() {
  Serial.printf("SHOT %d %d\n", PW, PH);
  Serial.flush();
  const uint8_t* p = (const uint8_t*)cur->getBuffer();
  for (int i = 0; i < PW * PH * 2; i += 2048) {
    Serial.write(p + i, min(2048, PW * PH * 2 - i));
    Serial.flush();
  }
  Serial.println();
}

bool displayMessageAnimated() { return msgRider; }
void displayMessageTick() {
  if (msgRider) displayMessage(msgLabel.c_str(), msgTitle, msgL1, msgL2, msgAccent, true);
}
