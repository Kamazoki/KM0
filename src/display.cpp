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
// Vertical positions use their own factor so the layout fills the whole height (on the AMOLED,
// 536/320 = 1.675 vs 1.41 across). Text and shapes keep the K scale, so nothing is stretched:
// icons and pixel art are drawn around a local anchor (see LocalY) where offsets scale by K.
static constexpr float KY = (float)PH / H;
static const int OY = 0;
static bool localOn = false;
static float localAnchor = 0;
static inline float Yf(float v) { return localOn ? localAnchor * KY + (v - localAnchor) * K : v * KY; }
static inline int X(float v) { return (int)lroundf(v * K); }
static inline int Y(float v) { return (int)lroundf(Yf(v)); }
struct LocalY {  // while alive, y offsets from `anchor` keep the shape's proportions
  explicit LocalY(float anchor) { localOn = true, localAnchor = anchor; }
  ~LocalY() { localOn = false; }
};

// drawing primitives in logical coordinates (edges are rounded, so neighbouring shapes still touch)
static void gRect(LGFX_Sprite* s, float x, float y, float w, float h, uint16_t c) {
  int x0 = X(x), y0 = Y(y);
  s->fillRect(x0, y0, max(1, X(x + w) - x0), max(1, Y(y + h) - y0), c);
}
static void gHLine(LGFX_Sprite* s, float x, float y, float w, uint16_t c) { s->drawFastHLine(X(x), Y(y), X(x + w) - X(x), c); }
static void gCircle(LGFX_Sprite* s, float x, float y, float r, uint16_t c) { s->fillCircle(X(x), Y(y), max(1, X(r)), c); }
static void gSmoothCircle(LGFX_Sprite* s, float x, float y, float r, uint16_t c) {
  s->fillSmoothCircle(x * K, Yf(y), r * K, c);
}
static void gWideLine(LGFX_Sprite* s, float x0, float y0, float x1, float y1, float r, uint16_t c) {
  s->drawWideLine(x0 * K, Yf(y0), x1 * K, Yf(y1), r * K, c);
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
#ifdef KM0_AMOLED
// extra sizes for the bespoke AMOLED pages (physical pixels): label 18, sub 16, tiny 15, body 18,
// name 26, mid 30, PR 32
enum FontId { F_BRAND, F_H72, F_H60, F_H48, F_H40, F_V28, F_V22, F_B16, F_L12, F_S11,
              F_ALAB, F_ASUB, F_ATINY, F_ABODY, F_ANAME, F_AMID, F_APR, F_COUNT };
static const uint8_t* const FONT_DATA[F_COUNT] = {font_brand,    font_hero72, font_hero60, font_hero48,  font_hero40,
                                                  font_value28,  font_value22, font_body16, font_label12, font_small11,
                                                  font_a_label,  font_a_sub,  font_a_tiny, font_a_body,  font_a_name,
                                                  font_a_mid,    font_a_pr};
#else
enum FontId { F_BRAND, F_H72, F_H60, F_H48, F_H40, F_V28, F_V22, F_B16, F_L12, F_S11, F_COUNT };
static const uint8_t* const FONT_DATA[F_COUNT] = {font_brand, font_hero72, font_hero60, font_hero48, font_hero40, font_value28,
                                                  font_value22, font_body16,  font_label12, font_small11};
#endif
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
  LocalY keep(cy);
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
  LocalY keep(y);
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
  LocalY keep(ry);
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
  const float top = 0, bot = H;  // the layout already spans the full physical height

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

uint32_t displayCardAge() { return cardOn ? millis() - cardStart : UINT32_MAX; }  // ms since the card appeared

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


// ---------- last ride + lifetime: shared helpers ----------
static const char* SPORT_ONE[SP_COUNT] = {"ACTIVITY", "RIDE", "RUN", "SWIM", "WALK"};
static const char* SPORT_MANY[SP_COUNT] = {"ACTIVITIES", "RIDES", "RUNS", "SWIMS", "WALKS"};

// the route, fitted into a box (physical pixels), with the shown segments' stretches on top
static void drawRoute(LGFX_Sprite* s, int bx, int by, int bw, int bh, float lineW, float segW, float dotR) {
  const LastRide& r = lastRide;
  if (r.nPts < 2) return;
  float x0 = 1e30f, x1 = -1e30f, y0 = 1e30f, y1 = -1e30f;
  for (int i = 0; i < r.nPts; i++) {
    x0 = min(x0, r.pts[i][0]), x1 = max(x1, r.pts[i][0]);
    y0 = min(y0, r.pts[i][1]), y1 = max(y1, r.pts[i][1]);
  }
  float k = min(bw / max(x1 - x0, 1e-6f), bh / max(y1 - y0, 1e-6f));
  float ox = bx + (bw - (x1 - x0) * k) / 2, oy = by + (bh - (y1 - y0) * k) / 2;
  auto px = [&](int i) { return ox + (r.pts[i][0] - x0) * k; };
  auto py = [&](int i) { return oy + (r.pts[i][1] - y0) * k; };
  for (int i = 1; i < r.nPts; i++) s->drawWideLine(px(i - 1), py(i - 1), px(i), py(i), lineW, P.accent);
  for (int j = 0; j < r.nSegs; j++)
    for (int i = r.segs[j].a + 1; i <= r.segs[j].b && i < r.nPts; i++)
      s->drawWideLine(px(i - 1), py(i - 1), px(i), py(i), segW, P.fg);
  s->fillSmoothCircle(px(0), py(0), dotR, P.fg);
}

static String clockStr(int32_t secs) {  // 1:48, 1:02:03
  char b[16];
  if (secs >= 3600) snprintf(b, sizeof(b), "%d:%02d:%02d", (int)(secs / 3600), (int)(secs / 60 % 60), (int)(secs % 60));
  else snprintf(b, sizeof(b), "%d:%02d", (int)(secs / 60), (int)(secs % 60));
  return b;
}
static String ordinal(int n) {
  const char* suf = (n % 100 >= 11 && n % 100 <= 13) ? "TH" : n % 10 == 1 ? "ST" : n % 10 == 2 ? "ND" : n % 10 == 3 ? "RD" : "TH";
  return String(n) + suf;
}
// badge ("KOM", "2ND", "PR" or "") and the line under the segment name, with its colour
static String segBadge(const SegResult& g) {
  if (g.komRank == 1) return lastRide.qom ? "QOM" : "KOM";
  if (g.komRank) return ordinal(g.komRank);
  if (g.prRank == 1) return "PR";
  return "";
}
static String segNote(const SegResult& g, bool& hot) {
  const char* xom = lastRide.qom ? "QOM" : "KOM";
  hot = false;
  if (g.komRank == 1) return hot = true, String("NEW ") + xom;
  if (g.komTime > 0) {
    int32_t gap = max<int32_t>(1, g.time - g.komTime);
    hot = gap <= max<int32_t>(10, g.komTime / 20);  // within 5% (or 10 s): a KOM in reach
    return "+" + clockStr(gap) + " TO " + xom;
  }
  if (g.komRank) return "TOP 10 OVERALL";
  if (g.prRank == 1) return "PERSONAL BEST";
  if (g.prRank) return ordinal(g.prRank) + " BEST TIME";
  return "";
}
// "TODAY 08:15", "YESTERDAY", "SAT 5 DEC"
static String whenStr(const Act& a) {
  int64_t d = a.localTs / 86400, today = localNaiveNow() / 86400;
  int secs = (int)(a.localTs % 86400);
  char b[24];
  if (d == today) snprintf(b, sizeof(b), "TODAY %02d:%02d", secs / 3600, (secs / 60) % 60);
  else if (d == today - 1) snprintf(b, sizeof(b), "YESTERDAY");
  else {
    int y;
    unsigned m, dd;
    civilFromDays(d, y, m, dd);
    snprintf(b, sizeof(b), "%s %u %s", DAYS3[(int)((d % 7 + 11) % 7)], dd, MONTHS[m - 1]);
  }
  return b;
}
static Totals3 lifeTotals(uint8_t sport) {
  const Lifetime& l = lifetime;
  if (sport == SP_RIDE) return l.ride;
  if (sport == SP_RUN) return l.run;
  if (sport == SP_SWIM) return l.swim;
  return {l.ride.count + l.run.count + l.swim.count, l.ride.dist + l.run.dist + l.swim.dist,
          l.ride.elev + l.run.elev + l.swim.elev, l.ride.secs + l.run.secs + l.swim.secs};
}
static String noBar(String t) {  // '|' separates subtitle variants
  t.replace("|", "/");
  t.toUpperCase();
  return t;
}

// LCD versions (logical 170 x 320 grid)
static void renderLast(LGFX_Sprite* s) {
  const LastRide& r = lastRide;
  if (!r.valid) {
    drawHeader(s, "LAST RIDE", "", "");
    wrapCentered(s, F_S11, "Your latest ride shows here after the next sync", 160, 14, P.dim);
    return;
  }
  const Act& a = r.act;
  String when = whenStr(a);
  drawHeader(s, String("LAST ") + SPORT_ONE[a.sport], when, "");
  text(s, F_S11, fitText(s, F_S11, a.name, W - 2 * M), M, 41 + 14, P.dim);
  if (r.nPts >= 2) drawRoute(s, X(M + 4), Y(64), X(W - 2 * M - 8), Y(74), 1.0f, 1.6f, 2.5f);
  else tracked(s, F_S11, "NO GPS TRACK", W / 2, 104, P.faint, 1, 2);

  String d = fmtDistance(a.dist);
  int f = textW(s, F_H48, d) + 26 <= W - 2 * M ? F_H48 : F_H40;
  text(s, f, d, M - 1, 192, P.fg);
  text(s, F_B16, cfg.miles ? " mi" : " km", M - 1 + textW(s, f, d), 192, P.dim);
  drawDuration(s, M, 222, a.moving, F_V22, F_S11);
  float e = cfg.miles ? a.elev * 3.28084f : a.elev;
  String ev = thousands(lroundf(e)), unit = cfg.miles ? " ft" : " m";
  int uw = textW(s, F_S11, unit);
  text(s, F_S11, unit, W - M, 222, P.dim, textdatum_t::baseline_right);
  text(s, F_V22, ev, W - M - uw, 222, P.fg, textdatum_t::baseline_right);

  gHLine(s, M, 236, W - 2 * M, P.faint);
  if (!r.nSegs) {
    String msg = !r.detailed ? "" : r.segCount ? "" : "No segments on this ride";
    if (r.kudos) msg = String(r.kudos) + (r.kudos == 1 ? " KUDO" : " KUDOS");
    if (msg.length()) tracked(s, F_S11, msg, M, 258, P.dim, 1);
    return;
  }
  for (int i = 0; i < r.nSegs && i < 2; i++) {
    const SegResult& g = r.segs[i];
    int y = 254 + i * 34;
    String t = clockStr(g.time);
    int tw = textW(s, F_B16, t);
    text(s, F_B16, t, W - M, y, P.fg, textdatum_t::baseline_right);
    text(s, F_B16, fitText(s, F_B16, g.name, W - 2 * M - tw - 8), M, y, P.fg);
    bool hot;
    String note = segNote(g, hot), badge = segBadge(g);
    if (badge.length() && badge != "PR" && note.indexOf(badge) < 0) note = badge + " - " + note;
    tracked(s, F_S11, note, M, y + 16, hot ? P.accent : P.dim, 1);
  }
}

static void renderLife(LGFX_Sprite* s, const PageDef& pg) {
  const Lifetime& l = lifetime;
  if (!l.valid) {
    drawHeader(s, "LIFETIME", "", SPORT_NAMES[pg.sport]);
    wrapCentered(s, F_S11, "All-time totals show here after the next sync", 160, 14, P.dim);
    return;
  }
  Totals3 t = lifeTotals(pg.sport);
  drawHeader(s, "LIFETIME", thousands(t.count) + " " + (t.count == 1 ? SPORT_ONE[pg.sport] : SPORT_MANY[pg.sport]),
             SPORT_NAMES[pg.sport]);
  float div = cfg.miles ? 1609.344f : 1000.0f, around = cfg.miles ? 24901.0f : 40075.0f;
  String v = thousands(lroundf(t.dist / div));
  text(s, heroFont(s, v, W - 2 * M), v, M - 2, 124, P.fg);
  tracked(s, F_L12, cfg.miles ? "MILES" : "KILOMETRES", M, 146, P.dim, 2);
  float laps = t.dist / div / around;
  gRect(s, M, 158, W - 2 * M, 3, P.faint);
  gRect(s, M, 158, (int)roundf((W - 2 * M) * (laps - floorf(laps))), 3, P.accent);
  char b[16];
  snprintf(b, sizeof(b), "%.2fx", laps);
  tracked(s, F_S11, b, M, 179, P.accent, 1);
  tracked(s, F_S11, "AROUND THE EARTH", W - M, 179, P.dim, 1, 1);

  gHLine(s, M, 192, W - 2 * M, P.faint);
  tracked(s, F_L12, "MOVING TIME", M, 214, P.dim, 2);
  drawDuration(s, M, 246, t.secs);
  gHLine(s, M, 262, W - 2 * M, P.faint);
  bool rides = pg.sport == SP_RIDE || pg.sport == SP_ALL;
  tracked(s, F_S11, rides ? "LONGEST" : "CLIMB", M, 282, P.dim, 1);
  if (rides) tracked(s, F_S11, "CLIMB", W - M, 282, P.dim, 1, 1);
  float e = cfg.miles ? t.elev * 3.28084f : t.elev;
  String ev = e >= 100000 && !cfg.miles ? thousands(lroundf(e / 1000)) + " km" : thousands(lroundf(e)) + (cfg.miles ? " ft" : " m");
  if (rides) {
    text(s, F_V22, fmtDistance(l.longest), M, 306, P.fg);
    text(s, F_V22, ev, W - M, 306, P.fg, textdatum_t::baseline_right);
  } else
    text(s, F_V22, ev, M, 306, P.fg);
}

#ifdef KM0_AMOLED
// ---------- bespoke AMOLED pages ----------
// Drawn natively in AMOLED pixels (240 x 536, 20 px margins), following design/amoled-mockups.html.
// Same language as the LCD pages, plus one more layer of information per page.
static const int AM = 20, AIW = PW - 2 * AM;
static const int A_STATS_Y = 444;  // moving time / climb: same place, bottom-aligned, on every distance page

static void ptext(LGFX_Sprite* s, int font, const String& t, int x, int base, uint16_t c,
                  textdatum_t d = textdatum_t::baseline_left) {
  useFont(s, font);
  s->setTextColor(c);
  s->setTextDatum(d);
  s->drawString(t, x, base);
}
static int pW(LGFX_Sprite* s, int font, const String& t) {
  useFont(s, font);
  return s->textWidth(t);
}
static int ptrW(LGFX_Sprite* s, int font, const String& t, int track) {
  useFont(s, font);
  auto g = glyphs(t);
  int w = 0;
  for (size_t i = 0; i < g.size(); i++) w += s->textWidth(g[i]) + (i + 1 < g.size() ? track : 0);
  return w;
}
static void ptr(LGFX_Sprite* s, int font, const String& t, int x, int base, uint16_t c, int track, int align = 0) {
  int w = ptrW(s, font, t, track);
  if (align == 1) x -= w;
  if (align == 2) x -= w / 2;
  s->setTextColor(c);
  s->setTextDatum(textdatum_t::baseline_left);
  for (auto& g : glyphs(t)) {
    s->drawString(g, x, base);
    x += s->textWidth(g) + track;
  }
}
static String pfit(LGFX_Sprite* s, int font, String t, int maxW) {
  if (pW(s, font, t) <= maxW) return t;
  while (t.length() > 1 && pW(s, font, t + "...") > maxW) t.remove(t.length() - 1);
  t.trim();
  return t + "...";
}
static int pHero(LGFX_Sprite* s, const String& v, int maxW) {  // 102, 85, 68, 56 px
  for (int f : {F_H72, F_H60, F_H48, F_H40})
    if (pW(s, f, v) <= maxW) return f;
  return F_H40;
}
static String countWord(int n, uint8_t sport) {
  static const char* one[SP_COUNT] = {"ACTIVITY", "RIDE", "RUN", "SWIM", "WALK"};
  static const char* many[SP_COUNT] = {"ACTIVITIES", "RIDES", "RUNS", "SWIMS", "WALKS"};
  return String(n) + " " + (n == 1 ? one[sport] : many[sport]);
}

// first of the candidates that fits the width (letter-spaced), else the last one, tighter
static String aFit(LGFX_Sprite* s, int font, const std::vector<String>& cands, int maxW, int& track) {
  for (auto& c : cands)
    for (int t : {1, 0})
      if (ptrW(s, font, c, t) <= maxW) return track = t, c;
  track = 0;
  return cands.back();
}

// header: label + tag (or sync status), sub, rule with the period progress
static void aHeader(LGFX_Sprite* s, const String& label, const String& sub, const String& tag, float prog,
                    uint16_t subColor = 0) {
  ptr(s, F_ALAB, label, AM, 43, P.fg, 2);
  const char* st = nullptr;
  switch (syncState) {
    case SYNC_OFFLINE: st = "OFFLINE"; break;
    case SYNC_AUTH: st = "RELINK"; break;
    case SYNC_ERROR: st = "ERROR"; break;
    case SYNC_RATE: st = "LIMIT"; break;
    default: break;
  }
  String right = st ? String(st) : tag;
  if (right.length() && ptrW(s, F_ALAB, label, 2) + 12 + ptrW(s, F_ALAB, right, 2) <= AIW)
    ptr(s, F_ALAB, right, PW - AM, 43, st ? P.accent : P.dim, 2, 1);
  if (syncState == SYNC_RUNNING) s->fillSmoothCircle(PW - 8, 8, 3, P.accent);
  std::vector<String> cands;  // "A | B | C" = variants, longest first
  for (int i = 0, j; i <= (int)sub.length(); i = j + 1) {
    j = sub.indexOf('|', i);
    if (j < 0) j = sub.length();
    String c = sub.substring(i, j);
    c.trim();
    cands.push_back(c);
  }
  int track;
  String fit = aFit(s, F_ASUB, cands, AIW, track);
  ptr(s, F_ASUB, fit, AM, 68, subColor ? subColor : P.dim, track);
  s->drawFastHLine(AM, 82, AIW, P.faint);
  if (prog >= 0) s->fillRect(AM, 81, (int)roundf(AIW * constrain(prog, 0.0f, 1.0f)), 3, P.accent);
}

// value with small dim units, e.g. "1h 46m" or "412 m"; returns the width
struct Piece {
  String t;
  bool unit;
};
static int pieces(LGFX_Sprite* s, const std::vector<Piece>& ps, int x, int base, int align, int numFont = F_AMID,
                  int unitFont = F_ABODY) {
  int w = 0;
  for (auto& p : ps) w += pW(s, p.unit ? unitFont : numFont, p.t);
  if (align == 1) x -= w;
  for (auto& p : ps) {
    int f = p.unit ? unitFont : numFont;
    ptext(s, f, p.t, x, base, p.unit ? P.dim : P.fg);
    x += pW(s, f, p.t);
  }
  return w;
}
static std::vector<Piece> durPieces(int32_t secs) {
  int h = secs / 3600, m = (secs % 3600) / 60;
  std::vector<Piece> ps;
  if (h > 0) ps.push_back({String(h), false}), ps.push_back({"h", true});
  if (h < 100) {
    char b[4];
    snprintf(b, sizeof(b), h > 0 ? "%02d" : "%d", m);
    if (h > 0) ps.push_back({" ", true});
    ps.push_back({b, false}), ps.push_back({"m", true});
  }
  return ps;
}
static std::vector<Piece> climbPieces(float metres) {
  float e = cfg.miles ? metres * 3.28084f : metres;
  return {{thousands(lroundf(e)), false}, {cfg.miles ? " ft" : " m", true}};
}
// two columns under a rule: label (tiny) over value
static void aStats(LGFX_Sprite* s, int y, const char* l1, const std::vector<Piece>& v1, const char* l2,
                   const std::vector<Piece>& v2) {
  s->drawFastHLine(AM, y, AIW, P.faint);
  auto width = [&](const std::vector<Piece>& v, int nf) {
    int w = 0;
    for (auto& p : v) w += pW(s, p.unit ? F_ABODY : nf, p.t);
    return w;
  };
  int nf = F_AMID;  // 30 px, or 23 px when both values don't fit side by side
  if (l2 && width(v1, nf) + width(v2, nf) + 16 > AIW) nf = F_B16;
  ptr(s, F_ATINY, l1, AM, y + 30, P.dim, 1);
  pieces(s, v1, AM, y + 66, 0, nf);
  if (l2) {
    ptr(s, F_ATINY, l2, PW - AM, y + 30, P.dim, 1, 1);
    pieces(s, v2, PW - AM, y + 66, 1, nf);
  }
}
// bar chart: one bar per value, labels under, one highlighted
static void aBars(LGFX_Sprite* s, int y, int h, const float* vals, int n, const char* const* labels, int hi) {
  int gap = n > 14 ? 3 : 8;
  float bw = (AIW - gap * (n - 1)) / (float)n, mx = 0;
  for (int i = 0; i < n; i++) mx = max(mx, vals[i]);
  if (mx <= 0) mx = 1;
  for (int i = 0; i < n; i++) {
    int x0 = AM + (int)roundf(i * (bw + gap)), x1 = AM + (int)roundf(i * (bw + gap) + bw);
    int bh = vals[i] > 0 ? max(2, (int)roundf(vals[i] / mx * h)) : 1;
    uint16_t c = i == hi ? P.accent : vals[i] > 0 ? P.fg : P.faint;
    s->fillRect(x0, y + h - bh, x1 - x0, bh, c);
    if (labels) ptr(s, F_ATINY, labels[i], (x0 + x1) / 2, y + h + 24, i == hi ? P.accent : P.dim, 0, 2);
  }
}

static void aRenderDistance(LGFX_Sprite* s, const PageDef& pg) {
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
    sub = "DAY " + String((int)(todayD - fromD + 1));
    prog = (now - fromD * 86400) / (float)((nextD - fromD) * 86400);
  }
  Totals t = totals(fromD * 86400, pg.sport);
  // shorter fallbacks if the count doesn't fit: "SAT 5 DEC", "WEEK 49", "DECEMBER"
  String alt = sub;
  if (pg.type == PG_TODAY) alt = String(DAYS3[lt.tm_wday]) + " " + String(lt.tm_mday) + " " + MONTHS[lt.tm_mon];
  if (pg.type == PG_WEEK) {
    int64_t th = fromD + 3;  // ISO week: the week's Thursday decides the year
    int ty;
    unsigned tm_, td;
    civilFromDays(th, ty, tm_, td);
    alt = "WEEK " + String((int)((th - daysFromCivil(ty, 1, 1)) / 7 + 1));
  }
  if (pg.type == PG_MONTH) alt = MONTHS_FULL[lt.tm_mon];
  String alt2 = pg.type == PG_MONTH ? String(MONTHS[lt.tm_mon]) : alt;  // "DEC"
  if (t.count) {
    String n = String(" \xC2\xB7 ") + countWord(t.count, pg.sport);
    sub = sub + n + " | " + alt + n + " | " + alt2 + n + " | " + countWord(t.count, pg.sport);
  }
  aHeader(s, label, sub, SPORT_NAMES[pg.sport], prog);

  float div = cfg.miles ? 1609.344f : 1000.0f;
  String v = fmtDistance(t.dist);
  ptext(s, pHero(s, v, AIW + 4), v, AM - 4, 192, P.fg);
  ptr(s, F_ALAB, cfg.miles ? "MILES" : "KILOMETRES", AM, 236, P.dim, 2);
  auto inPage = [&](const Act& a) { return a.localTs >= fromD * 86400 && (pg.sport == SP_ALL || a.sport == pg.sport); };

  if (pg.type == PG_TODAY) {  // today's activities, newest first
    s->drawFastHLine(AM, 252, AIW, P.faint);
    ptr(s, F_ATINY, "ACTIVITIES", AM, 282, P.dim, 1);
    std::vector<const Act*> list;
    for (auto& a : data.acts)
      if (inPage(a)) list.push_back(&a);
    std::sort(list.begin(), list.end(), [](const Act* a, const Act* b) { return a->localTs > b->localTs; });
    if (list.empty()) ptr(s, F_ABODY, "Nothing yet today", AM, 318, P.dim, 0);
    for (size_t i = 0; i < list.size() && i < 3; i++) {
      const Act* a = list[i];
      int base = 318 + i * 34, secs = (int)(a->localTs % 86400);
      char hm[8];
      snprintf(hm, sizeof(hm), "%02d:%02d", secs / 3600, (secs / 60) % 60);
      ptr(s, F_ATINY, hm, AM, base, P.dim, 0);
      int nx = AM + ptrW(s, F_ATINY, hm, 0) + 10;
      String km = fmtDistance(a->dist);
      int dw = pW(s, F_ABODY, km);
      ptext(s, F_ABODY, km, PW - AM, base, P.fg, textdatum_t::baseline_right);
      ptext(s, F_ASUB, pfit(s, F_ASUB, a->name, PW - AM - dw - 10 - nx), nx, base, P.fg);
    }
    aStats(s, A_STATS_Y, "MOVING TIME", durPieces(t.secs), "CLIMB", climbPieces(t.elev));
    return;
  }

  if (pg.type == PG_WEEK) {  // a bar per day, Monday to Sunday
    float vals[7] = {0};
    for (auto& a : data.acts)
      if (inPage(a)) {
        int d = (int)(a.localTs / 86400 - fromD);
        if (d >= 0 && d < 7) vals[d] += a.dist / div;
      }
    static const char* const L[7] = {"M", "T", "W", "T", "F", "S", "S"};
    aBars(s, 268, 100, vals, 7, L, (int)(todayD - fromD));
    aStats(s, A_STATS_Y, "MOVING TIME", durPieces(t.secs), "CLIMB", climbPieces(t.elev));
    return;
  }

  if (pg.type == PG_MONTH) {  // a calendar of dots, bigger for longer days
    unsigned ny = 0, nm = 0, nd = 0;
    int yy;
    civilFromDays(fromD, yy, ny, nd);
    int64_t nextD = lt.tm_mon == 11 ? daysFromCivil(y + 1, 1, 1) : daysFromCivil(y, lt.tm_mon + 2, 1);
    int days = (int)(nextD - fromD), first = (int)((fromD % 7 + 10) % 7);  // Monday = 0 (1970-01-01 was a Thursday)
    (void)nm;
    float km[31] = {0}, mx = 0;
    for (auto& a : data.acts)
      if (inPage(a)) {
        int d = (int)(a.localTs / 86400 - fromD);
        if (d >= 0 && d < 31) km[d] += a.dist / div;
      }
    for (int d = 0; d < days; d++) mx = max(mx, km[d]);
    static const char* const L[7] = {"M", "T", "W", "T", "F", "S", "S"};
    float cw = AIW / 7.0f;
    for (int c = 0; c < 7; c++) ptr(s, F_ATINY, L[c], AM + (int)(c * cw + cw / 2), 272, P.dim, 0, 2);
    int today = (int)(todayD - fromD);
    uint16_t future = lcd.color565(0x1A, 0x1A, 0x1A);
    for (int d = 0; d < days; d++) {
      int c = (d + first) % 7, r = (d + first) / 7;
      float cx = AM + c * cw + cw / 2, cy = 294 + r * 23;
      float r0 = km[d] > 0 ? (6 + roundf(km[d] / (mx > 0 ? mx : 1) * 8)) / 2.0f : 1.5f;
      uint16_t col = d == today ? P.accent : km[d] > 0 ? P.fg : d < today ? P.faint : future;
      s->fillSmoothCircle(cx, cy, r0, col);
    }
    aStats(s, A_STATS_Y, "MOVING TIME", durPieces(t.secs), "CLIMB", climbPieces(t.elev));
    return;
  }

  // year: goal pace (if set), then a bar per month
  int barsY = 270, barsH = 108;
  if (cfg.yearGoal > 0) {
    float done = t.dist / div, goal = cfg.yearGoal;
    s->fillRect(AM, 252, AIW, 4, P.faint);
    s->fillRect(AM, 252, (int)roundf(AIW * constrain(done / goal, 0.0f, 1.0f)), 4, P.fg);
    int tick = AM + (int)roundf(AIW * constrain(prog, 0.0f, 1.0f));
    s->fillRect(constrain(tick - 1, AM, AM + AIW - 3), 246, 3, 16, P.accent);
    float diff = done - goal * constrain(prog, 0.0f, 1.0f);
    String status;
    uint16_t col = P.dim;
    if (done >= goal) status = "GOAL REACHED", col = P.accent;
    else if (fabsf(diff) < 1) status = "ON PACE", col = P.fg;
    else if (diff > 0) status = thousands(lroundf(diff)) + " AHEAD", col = P.fg;
    else status = thousands(lroundf(-diff)) + " BEHIND";
    ptr(s, F_ATINY, status, AM, 284, col, 1);
    ptr(s, F_ATINY, "OF " + thousands(cfg.yearGoal), PW - AM, 284, P.dim, 1, 1);
    barsY = 304, barsH = 76;
  }
  float vals[12] = {0};
  for (auto& a : data.acts)
    if (inPage(a)) {
      int yy;
      unsigned m, d;
      civilFromDays(a.localTs / 86400, yy, m, d);
      if (m >= 1 && m <= 12) vals[m - 1] += a.dist / div;
    }
  static const char* const ML[12] = {"J", "F", "M", "A", "M", "J", "J", "A", "S", "O", "N", "D"};
  aBars(s, barsY, barsH, vals, 12, ML, lt.tm_mon);
  aStats(s, A_STATS_Y, "MOVING TIME", durPieces(t.secs), "CLIMB", climbPieces(t.elev));
}

static void aRenderPower(LGFX_Sprite* s) {
  struct tm lt;
  localNaiveNow(&lt);
  String sub = cfg.powerDays ? String(cfg.powerDays) + " DAYS" : String(MONTHS_FULL[lt.tm_mon]);
  if (data.powerRides) sub += String(" \xC2\xB7 ") + countWord(data.powerRides, SP_RIDE);
  aHeader(s, "BEST POWER", sub, "", -1);

  std::vector<int> idx;
  for (int k = 0; k < N_POWER; k++)
    if (cfg.powerMask & (1 << k)) idx.push_back(k);
  if (idx.size() > 6) idx.resize(6);

  // the curve: every duration we have, on a log time axis, selected ones dotted
  int lo = 9999, hi = 0;
  for (int k = 0; k < N_POWER; k++)
    if (data.power[k]) lo = min(lo, (int)data.power[k]), hi = max(hi, (int)data.power[k]);
  const float top = 106, h = 132;
  if (hi > 0) {
    float pad = max(20.0f, (hi - lo) * 0.08f), a = lo - pad, b = hi + pad;
    auto px = [](int k) { return AM + (logf(POWER_SECS[k]) - logf(5)) / (logf(3600) - logf(5)) * AIW; };
    auto py = [&](int w) { return top + h - (w - a) / (b - a) * h; };
    int prev = -1;
    for (int k = 0; k < N_POWER; k++) {
      if (!data.power[k]) continue;
      if (prev >= 0) s->drawWideLine(px(prev), py(data.power[prev]), px(k), py(data.power[k]), 1.0f, P.accent);
      prev = k;
    }
    for (int k : idx)
      if (data.power[k]) s->fillSmoothCircle(px(k), py(data.power[k]), 3, P.fg);
    ptr(s, F_ATINY, "5S", AM, 268, P.dim, 1);
    ptr(s, F_ATINY, "60M", PW - AM, 268, P.dim, 1, 1);
  } else {
    String msg = cfg.powerDays ? "No power-meter rides in the last " + String(cfg.powerDays) + " days"
                               : String("No power data yet this month");
    useFont(s, F_ASUB);
    ptext(s, F_ASUB, pfit(s, F_ASUB, msg, AIW), PW / 2, 180, P.dim, textdatum_t::baseline_center);
  }

  if (idx.empty()) return;
  int y0 = 288, rowH = min(48, (530 - y0) / (int)idx.size());
  for (size_t i = 0; i < idx.size(); i++) {
    int k = idx[i], y = y0 + i * rowH;
    if (i) s->drawFastHLine(AM, y, AIW, P.faint);
    String lab = POWER_LABELS[k];
    lab.toUpperCase();
    String num = lab.substring(0, lab.length() - 1), unit = lab.endsWith("S") ? " SEC" : " MIN";
    ptr(s, F_ATINY, num + unit, AM, y + 32, P.dim, 1);
    uint16_t w = data.power[k];
    ptr(s, F_ALAB, "W", PW - AM, y + 38, P.dim, 0, 1);
    ptext(s, F_V22, w ? thousands(w) : String("\xE2\x80\x94"), PW - 44, y + 38, P.fg, textdatum_t::baseline_right);
  }
}

static void aRenderWeather(LGFX_Sprite* s) {
  struct tm lt;
  localNaiveNow(&lt);
  String place = weather.place;
  place.toUpperCase();
  String sub = place.length() ? place : String(DAYS[lt.tm_wday]) + " " + String(lt.tm_mday) + " " + MONTHS[lt.tm_mon];
  bool stale = weather.valid && time(nullptr) - weather.at > 3600;
  if (stale) {
    struct tm at;
    localtime_r(&weather.at, &at);
    char b[24];
    snprintf(b, sizeof(b), "UPDATED %02d:%02d", at.tm_hour, at.tm_min);
    sub = b;
  }
  aHeader(s, "WEATHER", sub, "", -1, stale ? P.accent : 0);
  if (!weather.valid) {
    ptext(s, F_ABODY, "Waiting for the forecast", PW / 2, 200, P.dim, textdatum_t::baseline_center);
    return;
  }
  drawWxIcon(s, 42, 81, wxKind(weather.code));  // logical coords: centred around (60, 135) on the panel
  ptext(s, F_H48, deg(weather.now), 118, 163, P.fg);
  ptr(s, F_ALAB, wxName(weather.code), AM, 206, P.dim, 2);
  ptr(s, F_ATINY, deg(weather.tmax) + " / " + deg(weather.tmin), AM, 232, P.dim, 1);
  ptr(s, F_ATINY, "RAIN " + String(weather.precip) + "%", PW - AM, 232, P.dim, 1, 1);
  s->drawFastHLine(AM, 250, AIW, P.faint);

  // the day by the hour: temperature line, rain chances as bars, "now" in the accent
  if (weather.hourly) {
    float tmin = 1e9, tmax = -1e9;
    for (int i = 0; i < 24; i++) tmin = min(tmin, weather.hourT[i]), tmax = max(tmax, weather.hourT[i]);
    if (tmax - tmin < 2) tmax = tmin + 2;
    auto tx = [](float i) { return AM + i * AIW / 23.0f; };
    auto ty = [&](float t) { return 336 - (t - tmin) / (tmax - tmin) * 60; };
    for (int i = 0; i < 24; i++)
      if (weather.hourP[i]) {
        int bh = max(1, (int)roundf(weather.hourP[i] * 0.4f));
        s->fillRect((int)tx(i) - 3, 378 - bh, 6, bh, P.dim);
      }
    for (int i = 1; i < 24; i++) s->drawWideLine(tx(i - 1), ty(weather.hourT[i - 1]), tx(i), ty(weather.hourT[i]), 1.0f, P.fg);
    float nowH = lt.tm_hour + lt.tm_min / 60.0f;
    s->drawFastVLine((int)roundf(tx(nowH)), 268, 110, P.accent);
    for (int hh : {0, 6, 12, 18}) ptr(s, F_ATINY, String(hh), (int)tx(hh), 402, P.dim, 0, hh ? 2 : 0);
  }

  s->drawFastHLine(AM, 418, AIW, P.faint);
  ptr(s, F_ATINY, "SUNRISE", AM, 448, P.dim, 1);
  ptr(s, F_ATINY, "SUNSET", PW - AM, 448, P.dim, 1, 1);
  if (weather.sunrise >= 0) ptext(s, F_AMID, hhmm(weather.sunrise), AM, 484, P.fg);
  if (weather.sunset >= 0) ptext(s, F_AMID, hhmm(weather.sunset), PW - AM, 484, P.fg, textdatum_t::baseline_right);
  int nowMin = lt.tm_hour * 60 + lt.tm_min;
  float f = 0;
  if (weather.sunrise >= 0 && weather.sunset > weather.sunrise)
    f = constrain((nowMin - weather.sunrise) / (float)(weather.sunset - weather.sunrise), 0.0f, 1.0f);
  s->fillRect(AM, 504, AIW, 2, P.faint);
  if (f > 0) s->fillRect(AM, 503, (int)roundf(AIW * f), 4, P.accent);
}


static void aRenderLast(LGFX_Sprite* s) {
  const LastRide& r = lastRide;
  if (!r.valid) {
    aHeader(s, "LAST RIDE", "", "", -1);
    ptext(s, F_ABODY, "After the next sync", PW / 2, 220, P.dim, textdatum_t::baseline_center);
    return;
  }
  const Act& a = r.act;
  String when = whenStr(a), name = noBar(a.name);
  String head = when + " \xC2\xB7 ";
  String sub = head + pfit(s, F_ASUB, name, AIW - pW(s, F_ASUB, head) - 4) + " | " + when;
  aHeader(s, String("LAST ") + SPORT_ONE[a.sport], sub, "", -1);

  // route
  if (r.nPts >= 2) drawRoute(s, AM + 4, 96, AIW - 8, 122, 1.2f, 2.0f, 4.0f);
  else ptr(s, F_ATINY, "NO GPS TRACK", PW / 2, 164, P.faint, 1, 2);

  // distance, with kudos and PRs beside it when they fit
  String d = fmtDistance(a.dist), unit = cfg.miles ? " mi" : " km";
  int f = F_H40;
  for (int c : {F_H48, F_H40})
    if (pW(s, c, d) + pW(s, F_ABODY, unit) <= AIW) { f = c; break; }
  ptext(s, f, d, AM - 3, 296, P.fg);
  int dw = pW(s, f, d) + pW(s, F_ABODY, unit);
  ptext(s, F_ABODY, unit, AM - 3 + pW(s, f, d), 296, P.dim);
  int room = AIW - dw - 12;
  if (r.kudos) {
    String k = String(r.kudos) + (r.kudos == 1 ? " KUDO" : " KUDOS");
    if (ptrW(s, F_ATINY, k, 1) <= room) ptr(s, F_ATINY, k, PW - AM, 296, P.dim, 1, 1);
  }
  if (a.prs) {
    String p = String(a.prs) + (a.prs == 1 ? " PR" : " PRS");
    if (ptrW(s, F_ATINY, p, 1) <= room) ptr(s, F_ATINY, p, PW - AM, r.kudos ? 272 : 296, P.accent, 1, 1);
  }

  // time, climb, power (or speed): three columns
  // time as h:mm (like a bike computer) so three values fit across
  char hm[12];
  snprintf(hm, sizeof(hm), "%d:%02d", (int)(a.moving / 3600), (int)(a.moving / 60 % 60));
  std::vector<Piece> v[3] = {{{hm, false}}, climbPieces(a.elev), {}};
  const char* lab[3] = {"TIME", "CLIMB", "POWER"};
  if (a.avgWatts) v[2] = {{String(a.avgWatts), false}, {" W", true}};
  else {
    char sb[12];
    snprintf(sb, sizeof(sb), "%.1f", a.moving > 0 ? a.dist / a.moving * (cfg.miles ? 2.23694f : 3.6f) : 0.0f);
    v[2] = {{sb, false}, {cfg.miles ? " mph" : " km/h", true}};
    lab[2] = "SPEED";
  }
  // values at 30 px when the three fit with room between them, else 23 px with smaller units
  int nf = F_AMID, uf = F_ABODY, w[3], tot = 0;
  for (int pass = 0; pass < 2; pass++) {
    tot = 0;
    for (int i = 0; i < 3; i++) {
      w[i] = 0;
      for (auto& p : v[i]) w[i] += pW(s, p.unit ? uf : nf, p.t);
      tot += w[i];
    }
    if (tot + 28 <= AIW) break;
    nf = F_B16, uf = F_ATINY;
  }
  s->drawFastHLine(AM, 314, AIW, P.faint);
  int gapW = (AIW - tot) / 2, x = AM;
  for (int i = 0; i < 3; i++) {
    int lx = i == 0 ? AM : i == 2 ? PW - AM : x + w[i] / 2;
    ptr(s, F_ATINY, lab[i], lx, 340, P.dim, 1, i == 0 ? 0 : i == 2 ? 1 : 2);
    pieces(s, v[i], i == 2 ? PW - AM : x, 370, i == 2 ? 1 : 0, nf, uf);
    x += w[i] + gapW;
  }

  // segments: the best results, closest to the KOM first
  s->drawFastHLine(AM, 386, AIW, P.faint);
  ptr(s, F_ATINY, "SEGMENTS", AM, 408, P.dim, 1);
  if (r.segCount) {
    String n = String(r.segCount);
    if (r.koms) n += String(" \xC2\xB7 ") + String(r.koms) + " " + (r.qom ? "QOM" : "KOM") + (r.koms > 1 ? "S" : "");
    ptr(s, F_ATINY, n, PW - AM, 408, P.dim, 1, 1);
  }
  if (!r.nSegs) {
    const char* msg = !r.detailed ? "Loading..." : "None on this ride";
    ptext(s, F_ABODY, msg, AM, 444, P.dim);
    return;
  }
  for (int i = 0; i < r.nSegs; i++) {
    const SegResult& g = r.segs[i];
    int y = 418 + i * 38, nx = AM + 50;
    String b = segBadge(g);
    if (b.length()) {
      bool kom = g.komRank == 1, top = g.komRank > 1;
      uint16_t col = kom || top ? P.accent : P.dim;
      if (kom) s->fillSmoothRoundRect(AM, y + 3, 42, 20, 3, P.accent);
      else s->drawRoundRect(AM, y + 3, 42, 20, 3, col), s->drawRoundRect(AM + 1, y + 4, 40, 18, 2, col);
      ptr(s, F_ATINY, b, AM + 21, y + 18, kom ? P.bg : top ? P.accent : P.fg, 0, 2);
    } else
      s->fillSmoothCircle(AM + 21, y + 13, 2, P.faint);
    // name on its own line; your time, then how far off the KOM, underneath
    ptext(s, F_ABODY, pfit(s, F_ABODY, g.name, PW - AM - nx), nx, y + 18, P.fg);
    String t = clockStr(g.time);
    ptr(s, F_ATINY, t, nx, y + 35, P.fg, 1);
    bool hot;
    String note = segNote(g, hot);
    if (note.length()) ptr(s, F_ATINY, note, nx + ptrW(s, F_ATINY, t, 1) + 10, y + 35, hot ? P.accent : P.dim, 1);
  }
}

static void aRenderLife(LGFX_Sprite* s, const PageDef& pg) {
  const Lifetime& l = lifetime;
  if (!l.valid) {
    aHeader(s, "LIFETIME", "", SPORT_NAMES[pg.sport], -1);
    ptext(s, F_ABODY, "After the next sync", PW / 2, 220, P.dim, textdatum_t::baseline_center);
    return;
  }
  Totals3 t = lifeTotals(pg.sport);
  String cnt = thousands(t.count) + " " + (t.count == 1 ? SPORT_ONE[pg.sport] : SPORT_MANY[pg.sport]);
  aHeader(s, "LIFETIME", cnt, SPORT_NAMES[pg.sport], -1);

  float div = cfg.miles ? 1609.344f : 1000.0f, around = cfg.miles ? 24901.0f : 40075.0f;
  float dist = t.dist / div;
  String v = thousands(lroundf(dist));
  ptext(s, pHero(s, v, AIW + 4), v, AM - 4, 192, P.fg);
  ptr(s, F_ALAB, cfg.miles ? "MILES" : "KILOMETRES", AM, 236, P.dim, 2);

  // around the equator: how many laps, and how far into the current one
  float laps = dist / around, part = laps - floorf(laps);
  char b[16];
  snprintf(b, sizeof(b), "%.2fx", laps);
  ptr(s, F_ATINY, "AROUND THE EARTH", AM, 284, P.dim, 1);
  s->fillRect(AM, 300, AIW, 2, P.faint);
  s->fillRect(AM, 299, max(1, (int)roundf(AIW * part)), 4, P.accent);
  ptr(s, F_ATINY, b, AM, 328, P.accent, 1);
  ptr(s, F_ATINY, thousands(lroundf(around * (1 - part))) + " TO LAP " + String((int)laps + 2), PW - AM, 328, P.dim, 1, 1);

  bool rides = pg.sport == SP_RIDE || pg.sport == SP_ALL;
  if (rides && l.longest > 0)
    aStats(s, 356, "LONGEST", {{fmtDistance(l.longest), false}, {cfg.miles ? " mi" : " km", true}}, "TOP CLIMB",
           climbPieces(l.biggestClimb));
  std::vector<Piece> climb = climbPieces(t.elev);
  if (!cfg.miles && t.elev >= 100000) climb = {{thousands(lroundf(t.elev / 1000)), false}, {" km", true}};
  aStats(s, A_STATS_Y, "MOVING TIME", durPieces(t.secs), "CLIMB", climb);
}

// new activity: takes the whole screen, sliding up from the bottom
static void aDrawCard(LGFX_Sprite* s) {
  uint32_t t = millis() - cardStart;
  float k = 1;
  if (t < CARD_ANIM) k = (float)t / CARD_ANIM;
  else if (t > CARD_MS - CARD_ANIM) k = (float)(CARD_MS - t) / CARD_ANIM;
  k = 1 - (1 - k) * (1 - k) * (1 - k);
  int o = PH - (int)roundf(PH * k);  // offset of the card's top edge
  s->fillRect(0, o, PW, PH - o, P.bg);
  s->fillRect(0, o, PW, 4, P.accent);

  int64_t days = card.localTs / 86400;
  int wd = (int)((days % 7 + 11) % 7), secs = (int)(card.localTs % 86400);
  char when[24];
  snprintf(when, sizeof(when), "%s %02d:%02d", DAYS3[wd], secs / 3600, (secs / 60) % 60);
  ptr(s, F_ALAB, CARD_SPORT[card.sport < SP_COUNT ? card.sport : 0], AM, o + 52, P.accent, 2);
  ptr(s, F_ATINY, cardMore > 0 ? "+" + String(cardMore) : String(when), PW - AM, o + 52, P.dim, 1, 1);
  ptext(s, F_ANAME, pfit(s, F_ANAME, card.name, AIW), AM, o + 92, P.fg);

  String d = fmtDistance(card.dist);
  ptext(s, pHero(s, d, AIW + 4), d, AM - 4, o + 210, P.fg);
  ptr(s, F_ALAB, cfg.miles ? "MILES" : "KILOMETRES", AM, o + 250, P.dim, 2);

  aStats(s, o + 266, "MOVING TIME", durPieces(card.moving), "CLIMB", climbPieces(card.elev));
  float spd = card.moving > 0 ? card.dist / card.moving * (cfg.miles ? 2.23694f : 3.6f) : 0;
  char sb[12];
  snprintf(sb, sizeof(sb), "%.1f", spd);
  std::vector<Piece> sp = {{sb, false}, {cfg.miles ? " mph" : " km/h", true}};
  if (card.avgWatts)
    aStats(s, o + 346, "AVG SPEED", sp, "AVG POWER", {{String(card.avgWatts), false}, {" W", true}});
  else
    aStats(s, o + 346, "AVG SPEED", sp, nullptr, {});

  if (card.prs) {
    s->drawFastHLine(AM, o + 434, AIW, P.faint);
    ptext(s, F_APR, String(card.prs) + (card.prs == 1 ? " PR" : " PRs"), AM, o + 480, P.accent);
    ptr(s, F_ATINY, card.prs == 1 ? "NEW PERSONAL RECORD" : "NEW PERSONAL RECORDS", AM, o + 512, P.dim, 1);
  }
}
#endif

static void render(LGFX_Sprite* s, int index) {
  s->fillSprite(P.bg);
  if (cfg.pages.empty()) return;
  index = index % cfg.pages.size();
  const PageDef& pg = cfg.pages[index];
  xSemaphoreTake(dataMutex, portMAX_DELAY);
#ifdef KM0_AMOLED
  if (pg.type == PG_POWER) aRenderPower(s);
  else if (pg.type == PG_WEATHER) aRenderWeather(s);
  else if (pg.type == PG_ARCADE) renderArcade(s, pg);
  else if (pg.type == PG_LAST) aRenderLast(s);
  else if (pg.type == PG_LIFE) aRenderLife(s, pg);
  else aRenderDistance(s, pg);
  xSemaphoreGive(dataMutex);
  if (displayCardActive()) aDrawCard(s);
#else
  if (pg.type == PG_POWER) renderPower(s);
  else if (pg.type == PG_WEATHER) renderWeather(s);
  else if (pg.type == PG_ARCADE) renderArcade(s, pg);
  else if (pg.type == PG_LAST) renderLast(s);
  else if (pg.type == PG_LIFE) renderLife(s, pg);
  else renderDistance(s, pg);
  xSemaphoreGive(dataMutex);
  if (pg.type != PG_ARCADE) drawDots(s, index);
  if (displayCardActive()) drawCard(s);
#endif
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
