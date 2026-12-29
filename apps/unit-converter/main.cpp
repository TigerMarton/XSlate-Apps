// Unit Converter 2.0 for XSlate: 14 categories, a side-by-side unit picker, swap, decimals and live currency rates.
//
//   * tap the category bar to pick a category (or the < > edges to step through them)
//   * tap FROM or TO to open the picker: all units on the left, the units they convert to on the right
//   * the double arrow swaps FROM and TO
//   * CURRENCY: rates from the ECB via api.frankfurter.dev (free, no key), saved on the card with the "as of" date;
//     UPDATE uses the system Wi-Fi picker when not connected
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_ui.h"

namespace {

// ---- units -----------------------------------------------------------------------------------------------------------
// kind 0: base = v * f.  1: Fahrenheit.  2: Kelvin.  3: reciprocal (L/100 km).  4: currency (f unused, rate table).
struct Unit {
  const char* code;
  const char* name;
  double f;
  int kind;
};

const Unit kLength[] = {{"MM", "MILLIMETRE", 0.001, 0}, {"CM", "CENTIMETRE", 0.01, 0}, {"M", "METRE", 1, 0},
                        {"KM", "KILOMETRE", 1000, 0},   {"IN", "INCH", 0.0254, 0},      {"FT", "FOOT", 0.3048, 0},
                        {"YD", "YARD", 0.9144, 0},      {"MI", "MILE", 1609.344, 0},    {"NMI", "NAUTICAL MILE", 1852, 0}};
const Unit kMass[] = {{"MG", "MILLIGRAM", 1e-6, 0}, {"G", "GRAM", 0.001, 0},          {"KG", "KILOGRAM", 1, 0},
                      {"T", "TONNE", 1000, 0},      {"OZ", "OUNCE", 0.028349523125, 0}, {"LB", "POUND", 0.45359237, 0},
                      {"ST", "STONE", 6.35029318, 0}};
const Unit kTemp[] = {{"C", "CELSIUS", 1, 0}, {"F", "FAHRENHEIT", 1, 1}, {"K", "KELVIN", 1, 2}};
const Unit kVolume[] = {{"ML", "MILLILITRE", 0.001, 0},       {"L", "LITRE", 1, 0},
                        {"M3", "CUBIC METRE", 1000, 0},       {"TSP", "TEASPOON US", 0.00492892159375, 0},
                        {"TBSP", "TABLESPOON US", 0.01478676478125, 0}, {"FLOZ", "FLUID OUNCE US", 0.0295735295625, 0},
                        {"CUP", "CUP US", 0.2365882365, 0},   {"PT", "PINT US", 0.473176473, 0},
                        {"QT", "QUART US", 0.946352946, 0},   {"GAL", "GALLON US", 3.785411784, 0},
                        {"GALUK", "GALLON UK", 4.54609, 0}};
const Unit kArea[] = {{"CM2", "SQUARE CM", 1e-4, 0},     {"M2", "SQUARE METRE", 1, 0},      {"HA", "HECTARE", 10000, 0},
                      {"KM2", "SQUARE KM", 1e6, 0},      {"IN2", "SQUARE INCH", 6.4516e-4, 0}, {"FT2", "SQUARE FOOT", 0.09290304, 0},
                      {"YD2", "SQUARE YARD", 0.83612736, 0}, {"AC", "ACRE", 4046.8564224, 0}, {"MI2", "SQUARE MILE", 2589988.110336, 0}};
const Unit kSpeed[] = {{"M/S", "METRE/SECOND", 1, 0}, {"KM/H", "KM/HOUR", 1.0 / 3.6, 0}, {"MPH", "MILE/HOUR", 0.44704, 0},
                       {"KN", "KNOT", 1852.0 / 3600.0, 0}, {"FT/S", "FOOT/SECOND", 0.3048, 0}};
const Unit kTime[] = {{"MS", "MILLISECOND", 0.001, 0}, {"S", "SECOND", 1, 0},        {"MIN", "MINUTE", 60, 0},
                      {"H", "HOUR", 3600, 0},         {"DAY", "DAY", 86400, 0},     {"WEEK", "WEEK", 604800, 0},
                      {"YEAR", "YEAR (365.25 D)", 31557600, 0}};
const Unit kData[] = {{"BIT", "BIT", 0.125, 0},   {"B", "BYTE", 1, 0},        {"KB", "KILOBYTE", 1e3, 0},
                      {"MB", "MEGABYTE", 1e6, 0}, {"GB", "GIGABYTE", 1e9, 0}, {"TB", "TERABYTE", 1e12, 0},
                      {"KIB", "KIBIBYTE 1024", 1024, 0}, {"MIB", "MEBIBYTE 1024", 1048576, 0}, {"GIB", "GIBIBYTE 1024", 1073741824, 0},
                      {"TIB", "TEBIBYTE 1024", 1099511627776.0, 0}};
const Unit kEnergy[] = {{"J", "JOULE", 1, 0},        {"KJ", "KILOJOULE", 1000, 0},   {"CAL", "CALORIE", 4.184, 0},
                        {"KCAL", "KILOCALORIE", 4184, 0}, {"WH", "WATT HOUR", 3600, 0}, {"KWH", "KILOWATT HOUR", 3.6e6, 0},
                        {"BTU", "BTU", 1055.05585262, 0}};
const Unit kPower[] = {{"W", "WATT", 1, 0}, {"KW", "KILOWATT", 1000, 0}, {"HP", "HORSEPOWER", 745.69987158, 0},
                       {"PS", "METRIC HP", 735.49875, 0}};
const Unit kPressure[] = {{"PA", "PASCAL", 1, 0},        {"KPA", "KILOPASCAL", 1000, 0}, {"BAR", "BAR", 1e5, 0},
                          {"PSI", "POUND/SQ INCH", 6894.757293168, 0}, {"ATM", "ATMOSPHERE", 101325, 0},
                          {"MMHG", "MM MERCURY", 133.322387415, 0}, {"INHG", "INCH MERCURY", 3386.389, 0}};
const Unit kFuel[] = {{"KM/L", "KM PER LITRE", 1, 0},      {"L/100", "LITRE/100 KM", 100, 3},
                      {"MPG", "MILES/GALLON US", 0.425143707, 0}, {"MPGUK", "MILES/GALLON UK", 0.354006189, 0}};
const Unit kAngle[] = {{"DEG", "DEGREE", 1, 0}, {"RAD", "RADIAN", 57.29577951308232, 0}, {"GRAD", "GRADIAN", 0.9, 0},
                       {"TURN", "FULL TURN", 360, 0}};

// Currencies (the ECB set at api.frankfurter.dev). EUR is the base: rate[EUR] = 1.
const Unit kCurrency[] = {
    {"USD", "US DOLLAR", 0, 4},        {"EUR", "EURO", 0, 4},           {"CHF", "SWISS FRANC", 0, 4},
    {"GBP", "POUND STERLING", 0, 4},   {"JPY", "JAPANESE YEN", 0, 4},   {"CNY", "CHINESE YUAN", 0, 4},
    {"INR", "INDIAN RUPEE", 0, 4},     {"HUF", "HUNGARIAN FORINT", 0, 4}, {"PLN", "POLISH ZLOTY", 0, 4},
    {"CZK", "CZECH KORUNA", 0, 4},     {"RON", "ROMANIAN LEU", 0, 4},   {"SEK", "SWEDISH KRONA", 0, 4},
    {"NOK", "NORWEGIAN KRONE", 0, 4},  {"DKK", "DANISH KRONE", 0, 4},   {"ISK", "ICELANDIC KRONA", 0, 4},
    {"TRY", "TURKISH LIRA", 0, 4},     {"CAD", "CANADIAN DOLLAR", 0, 4}, {"AUD", "AUSTRALIAN DOLLAR", 0, 4},
    {"NZD", "NEW ZEALAND DOLLAR", 0, 4}, {"BRL", "BRAZILIAN REAL", 0, 4}, {"MXN", "MEXICAN PESO", 0, 4},
    {"KRW", "SOUTH KOREAN WON", 0, 4}, {"HKD", "HONG KONG DOLLAR", 0, 4}, {"SGD", "SINGAPORE DOLLAR", 0, 4},
    {"THB", "THAI BAHT", 0, 4},        {"IDR", "INDONESIAN RUPIAH", 0, 4}, {"MYR", "MALAYSIAN RINGGIT", 0, 4},
    {"PHP", "PHILIPPINE PESO", 0, 4},  {"ILS", "ISRAELI SHEKEL", 0, 4}, {"ZAR", "SOUTH AFRICAN RAND", 0, 4}};

struct Category {
  const char* name;
  const Unit* units;
  int count;
  int defFrom, defTo;
};

#define CAT(label, arr, a, b) {label, arr, static_cast<int>(sizeof(arr) / sizeof(arr[0])), a, b}
const Category kCats[] = {
    CAT("LENGTH", kLength, 7, 3),   CAT("MASS", kMass, 5, 2),         CAT("TEMPERATURE", kTemp, 0, 1),
    CAT("VOLUME", kVolume, 9, 1),   CAT("AREA", kArea, 7, 1),         CAT("SPEED", kSpeed, 1, 2),
    CAT("TIME", kTime, 3, 2),       CAT("DATA", kData, 4, 3),         CAT("ENERGY", kEnergy, 5, 3),
    CAT("POWER", kPower, 1, 2),     CAT("PRESSURE", kPressure, 3, 2), CAT("FUEL", kFuel, 1, 2),
    CAT("ANGLE", kAngle, 0, 1),     CAT("CURRENCY", kCurrency, 0, 1)};
#undef CAT
constexpr int kNumCats = sizeof(kCats) / sizeof(kCats[0]);
constexpr int kCurCat = kNumCats - 1;
constexpr int kNumCur = sizeof(kCurrency) / sizeof(kCurrency[0]);

// ---- state -----------------------------------------------------------------------------------------------------------
enum class View : uint8_t { Main, Units, Cats, Msg };
View gView = View::Main;
int gCat = 0;
int gFrom[kNumCats], gTo[kNumCats];
char gIn[20] = "1";
bool gNeg = false;
int gPage = 0;  // Units view paging
bool gDeep = true;

double gRate[kNumCur];     // per EUR; 0 = unknown
char gRateDate[16] = "";   // the ECB's date for these rates
char gChecked[24] = "";    // "23 DEC 21:05": when this device last fetched them
char gMsg[160] = "";
int gFetch = 0;            // 0 idle, 1 waiting for Wi-Fi, 2 render "updating", 3 run request now
char gHttp[4096];

const char* kMon[12] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};

constexpr int kMargin = 16;
int sw() { return gfx_screen_w(); }
int sh() { return gfx_screen_h(); }
int gutter() { return gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_GUTTER); }
int bodyTop() { return gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP); }
bool inside(int x, int y, int bx, int by, int bw, int bh) { return x >= bx && x < bx + bw && y >= by && y < by + bh; }

// ---- files -----------------------------------------------------------------------------------------------------------
void saveState() {
  char buf[200];
  int n = std::snprintf(buf, sizeof(buf), "%d %s %d\n", gCat, gNeg ? "-" : "+", 0);
  for (int c = 0; c < kNumCats && n < static_cast<int>(sizeof(buf)) - 12; ++c) n += std::snprintf(buf + n, sizeof(buf) - n, "%d %d\n", gFrom[c], gTo[c]);
  fs_write("uc.state", buf, n);
}

void loadState() {
  for (int c = 0; c < kNumCats; ++c) {
    gFrom[c] = kCats[c].defFrom;
    gTo[c] = kCats[c].defTo;
  }
  char buf[200] = {};
  const int n = fs_read("uc.state", buf, sizeof(buf) - 1);
  if (n <= 0) return;
  buf[n] = '\0';
  const char* p = buf;
  int cat = 0, zero = 0;
  char sign[4] = {};
  int used = 0;
  if (std::sscanf(p, "%d %3s %d%n", &cat, sign, &zero, &used) < 2) return;
  if (cat >= 0 && cat < kNumCats) gCat = cat;
  p += used;
  for (int c = 0; c < kNumCats; ++c) {
    int a = 0, b = 0;
    if (std::sscanf(p, "%d %d%n", &a, &b, &used) != 2) break;
    p += used;
    if (a >= 0 && a < kCats[c].count && b >= 0 && b < kCats[c].count && a != b) {
      gFrom[c] = a;
      gTo[c] = b;
    }
  }
}

void saveRates() {
  std::string out = std::string(gRateDate) + "\n" + (gChecked[0] ? gChecked : "-") + "\n";
  for (int i = 0; i < kNumCur; ++i) {
    char line[40];
    std::snprintf(line, sizeof(line), "%s %.8g\n", kCurrency[i].code, gRate[i]);
    out += line;
  }
  fs_write("uc.rates", out.data(), static_cast<int32_t>(out.size()));
}

void loadRates() {
  for (double& r : gRate) r = 0;
  gRateDate[0] = gChecked[0] = '\0';
  static char buf[1200];
  const int n = fs_read("uc.rates", buf, sizeof(buf) - 1);
  if (n <= 0) return;
  buf[n] = '\0';
  char* p = buf;
  char* nl = std::strchr(p, '\n');
  if (!nl) return;
  *nl = '\0';
  std::snprintf(gRateDate, sizeof(gRateDate), "%s", p);
  p = nl + 1;
  nl = std::strchr(p, '\n');
  if (!nl) return;
  *nl = '\0';
  if (std::strcmp(p, "-") != 0) std::snprintf(gChecked, sizeof(gChecked), "%s", p);
  p = nl + 1;
  while (*p) {
    char code[8] = {};
    double v = 0;
    int used = 0;
    if (std::sscanf(p, "%7s %lf%n", code, &v, &used) != 2) break;
    p += used;
    while (*p == '\n' || *p == '\r') ++p;
    for (int i = 0; i < kNumCur; ++i)
      if (std::strcmp(code, kCurrency[i].code) == 0 && v > 0) gRate[i] = v;
  }
}

// ---- conversion ------------------------------------------------------------------------------------------------------
double toBase(const Unit& u, int idx, double v, bool& ok) {
  switch (u.kind) {
    case 1: return (v - 32.0) * 5.0 / 9.0;
    case 2: return v - 273.15;
    case 3:
      if (v == 0) ok = false;
      return ok ? 100.0 / v : 0;
    case 4:
      if (gRate[idx] <= 0) ok = false;
      return ok ? v / gRate[idx] : 0;
    default: return v * u.f;
  }
}

double fromBase(const Unit& u, int idx, double b, bool& ok) {
  switch (u.kind) {
    case 1: return b * 9.0 / 5.0 + 32.0;
    case 2: return b + 273.15;
    case 3:
      if (b == 0) ok = false;
      return ok ? 100.0 / b : 0;
    case 4:
      if (gRate[idx] <= 0) ok = false;
      return ok ? b * gRate[idx] : 0;
    default: return b / u.f;
  }
}

double inputValue() {
  const double v = std::atof(gIn);
  return gNeg ? -v : v;
}

// Converts the typed number; false when it cannot be done (no rates yet, division by zero).
bool convert(double& out) {
  const Category& c = kCats[gCat];
  bool ok = true;
  const double base = toBase(c.units[gFrom[gCat]], gFrom[gCat], inputValue(), ok);
  if (!ok) return false;
  out = fromBase(c.units[gTo[gCat]], gTo[gCat], base, ok);
  return ok && std::isfinite(out);
}

int gSig = 8;  // significant digits; the readout lowers it until the line fits in the big font

void fmtNumber(double v, char* out, size_t cap) {
  if (v == 0) {
    std::snprintf(out, cap, "0");
    return;
  }
  const double a = std::fabs(v);
  if (gCat == kCurCat && a < 1e12) {  // money: 2 decimals from 100 up, 4 below, more only for tiny amounts
    if (a >= 100) std::snprintf(out, cap, "%.*f", gSig >= 5 ? 2 : 0, v);
    else if (a >= 1) std::snprintf(out, cap, "%.*f", gSig >= 7 ? 4 : (gSig >= 5 ? 2 : 0), v);
    else {
      std::snprintf(out, cap, "%.*g", gSig < 6 ? gSig : 6, v);
      return;
    }
    char* dot = std::strchr(out, '.');
    char* e = out + std::strlen(out) - 1;
    while (dot && e > dot && *e == '0') *e-- = '\0';
    if (dot && e == dot) *e = '\0';
    return;
  }
  if (a >= 1e12 || a < 1e-4) {
    std::snprintf(out, cap, "%.*G", gSig < 6 ? gSig : 6, v);
  } else if (a >= 1e8) {
    std::snprintf(out, cap, "%.2f", v);
    char* dot = std::strchr(out, '.');
    if (dot) {
      char* e = out + std::strlen(out) - 1;
      while (e > dot && *e == '0') *e-- = '\0';
      if (e == dot) *e = '\0';
    }
  } else {
    std::snprintf(out, cap, "%.*g", gSig, v);
  }
}

// ---- drawing helpers -------------------------------------------------------------------------------------------------
void textAt(int font, int x, int y, int w, int h, const char* s, bool black, int align) {  // align 0 left, 1 centre, 2 right
  int f = font;
  while (f > XSLATE_FONT_TILE && gfx_text_w(f, s) > w) --f;
  const int tw = gfx_text_w(f, s);
  int dx = align == 1 ? x + (w - tw) / 2 : (align == 2 ? x + w - tw : x);
  if (dx < x) dx = x;
  gfx_draw_caps_centered(f, dx, y, h, s, black);
}

void button(int x, int y, int w, int h, const char* label, bool filled, int font = XSLATE_FONT_UI) {
  if (filled) {
    gfx_fill_rect(x, y, w, h, 1);
  } else {
    gfx_fill_rect(x, y, w, h, 0);
    gfx_rect(x, y, w, h, 2, 1);
  }
  textAt(font, x, y, w, h, label, !filled, 1);
}

// Two arrows, one over the other: the swap sign.
void drawSwap(int x, int y, int w, int h) {
  gfx_rect(x, y, w, h, 2, 1);
  const int cx = x + w / 2, cy = y + h / 2;
  gfx_fill_rect(cx - 14, cy - 14, 26, 4, 1);  // upper arrow, pointing right
  for (int d = -8; d <= 8; ++d) {
    const int len = (8 - (d < 0 ? -d : d)) * 3 / 2;
    gfx_line(cx + 12, cy - 12 + d, cx + 12 + len, cy - 12 + d, 1);
  }
  gfx_fill_rect(cx - 12, cy + 10, 26, 4, 1);  // lower arrow, pointing left
  for (int d = -8; d <= 8; ++d) {
    const int len = (8 - (d < 0 ? -d : d)) * 3 / 2;
    gfx_line(cx - 12, cy + 12 + d, cx - 12 - len, cy + 12 + d, 1);
  }
}

// ---- layout (shared by drawing and touch) ----------------------------------------------------------------------------
struct Layout {
  int catY, catH, unitsY, unitsH, resY, resH, curY, curH, padTop, keyH, keyW, full, boxW, swapW;
};

Layout layout() {
  Layout L{};
  const int g = gutter();
  L.full = sw() - 2 * kMargin;
  L.catY = 76 + 8;  // right under the title band
  L.catH = 52;
  L.unitsY = L.catY + L.catH + g;
  L.unitsH = 80;
  L.swapW = 60;
  L.boxW = (L.full - L.swapW - 2 * g) / 2;
  L.resY = L.unitsY + L.unitsH + g;
  L.resH = 104;
  L.curY = L.resY + L.resH;
  L.curH = gCat == kCurCat ? 56 : 0;
  L.padTop = L.curY + L.curH + (L.curH ? g : 0);
  const int padH = sh() - kMargin - L.padTop;
  L.keyH = (padH - 4 * g) / 5;
  L.keyW = (L.full - 2 * g) / 3;
  return L;
}

const char* kKeys[5][3] = {{"CLR", "DEL", "+/-"}, {"7", "8", "9"}, {"4", "5", "6"}, {"1", "2", "3"}, {"0", "0", "."}};

// ---- main screen -----------------------------------------------------------------------------------------------------
void renderMain() {
  const Layout L = layout();
  const int g = gutter();
  const Category& c = kCats[gCat];
  gfx_clear(0);
  gfx_header_band("UNIT CONVERTER");

  // category bar
  gfx_fill_rect(kMargin, L.catY, L.full, L.catH, 1);
  char hdr[40];
  std::snprintf(hdr, sizeof(hdr), "<   %s   >", c.name);
  textAt(XSLATE_FONT_UI, kMargin, L.catY, L.full, L.catH, hdr, false, 1);

  // FROM  swap  TO
  const Unit& uf = c.units[gFrom[gCat]];
  const Unit& ut = c.units[gTo[gCat]];
  const int tileH = gfx_font_metric(XSLATE_FONT_TILE, XSLATE_METRIC_LINE_HEIGHT);
  for (int side = 0; side < 2; ++side) {
    const int bx = side == 0 ? kMargin : kMargin + L.boxW + g + L.swapW + g;
    const Unit& u = side == 0 ? uf : ut;
    gfx_rect(bx, L.unitsY, L.boxW, L.unitsH, 2, 1);
    textAt(XSLATE_FONT_TILE, bx + 10, L.unitsY + 6, L.boxW - 20, tileH, side == 0 ? "FROM" : "TO", true, 0);
    textAt(XSLATE_FONT_UI, bx + 6, L.unitsY + 18, L.boxW - 12, 42, u.code, true, 1);
    textAt(XSLATE_FONT_TILE, bx + 6, L.unitsY + L.unitsH - tileH - 6, L.boxW - 12, tileH, u.name, true, 1);
  }
  drawSwap(kMargin + L.boxW + g, L.unitsY, L.swapW, L.unitsH);

  // readout: both lines in the same (UI) font; the digits are cut down until the result fits
  char numStr[40], line[64];
  std::snprintf(line, sizeof(line), "%s%s %s", gNeg && std::atof(gIn) != 0 ? "-" : "", gIn, uf.code);
  textAt(XSLATE_FONT_UI, kMargin, L.resY + 2, L.full, 44, line, true, 2);
  double out = 0;
  if (convert(out)) {
    for (gSig = 8; gSig > 3; --gSig) {
      fmtNumber(out, numStr, sizeof(numStr));
      std::snprintf(line, sizeof(line), "= %s %s", numStr, ut.code);
      if (gfx_text_w(XSLATE_FONT_UI, line) <= L.full) break;
    }
    fmtNumber(out, numStr, sizeof(numStr));
    std::snprintf(line, sizeof(line), "= %s %s", numStr, ut.code);
    gSig = 8;
  } else {
    std::snprintf(line, sizeof(line), "= --");
  }
  textAt(XSLATE_FONT_UI, kMargin, L.resY + 50, L.full, 44, line, true, 2);
  gfx_fill_rect(kMargin, L.resY + L.resH - 4, L.full, 3, 1);

  // currency: as-of line and UPDATE
  if (L.curH) {
    const int btnW = 140;
    char l1[48], l2[48];
    if (gRateDate[0]) std::snprintf(l1, sizeof(l1), "ECB RATES AS OF %s", gRateDate);
    else std::snprintf(l1, sizeof(l1), "NO RATES YET");
    if (gChecked[0]) std::snprintf(l2, sizeof(l2), "UPDATED %s", gChecked);
    else std::snprintf(l2, sizeof(l2), "TAP UPDATE");
    textAt(XSLATE_FONT_TILE, kMargin, L.curY + 4, L.full - btnW - g, tileH + 4, l1, true, 0);
    textAt(XSLATE_FONT_TILE, kMargin, L.curY + 8 + tileH, L.full - btnW - g, tileH + 4, l2, true, 0);
    button(kMargin + L.full - btnW, L.curY + 2, btnW, L.curH - 4, "UPDATE", true);
  }

  // keypad
  for (int r = 0; r < 5; ++r) {
    for (int col = 0; col < 3; ++col) {
      if (r == 4 && col == 1) continue;  // the 0 key is two wide
      const int kx = kMargin + col * (L.keyW + g);
      const int ky = L.padTop + r * (L.keyH + g);
      const int kw = (r == 4 && col == 0) ? 2 * L.keyW + g : L.keyW;
      button(kx, ky, kw, L.keyH, kKeys[r][col], r == 0 && col == 0);
    }
  }
  gfx_commit(XSLATE_REFRESH_FAST);  // always the light refresh: no full-screen flash (some ghosting is accepted)
  gDeep = false;
}

void pressKey(int row, int col) {
  const char* k = kKeys[row][col];
  const size_t n = std::strlen(gIn);
  if (std::strcmp(k, "CLR") == 0) {
    std::snprintf(gIn, sizeof(gIn), "0");
    gNeg = false;
  } else if (std::strcmp(k, "DEL") == 0) {
    if (n <= 1) std::snprintf(gIn, sizeof(gIn), "0");
    else gIn[n - 1] = '\0';
    if (std::strcmp(gIn, "-") == 0 || gIn[0] == '\0') std::snprintf(gIn, sizeof(gIn), "0");
    if (std::atof(gIn) == 0 && !std::strchr(gIn, '.')) gNeg = false;
  } else if (std::strcmp(k, "+/-") == 0) {
    gNeg = !gNeg;
  } else if (std::strcmp(k, ".") == 0) {
    if (!std::strchr(gIn, '.') && n < 12) {
      gIn[n] = '.';
      gIn[n + 1] = '\0';
    }
  } else if (n < 12) {
    if (std::strcmp(gIn, "0") == 0) gIn[0] = '\0';
    const size_t m = std::strlen(gIn);
    gIn[m] = k[0];
    gIn[m + 1] = '\0';
  }
}

void swapUnits() { std::swap(gFrom[gCat], gTo[gCat]); }

void stepCat(int dir) {
  gCat = (gCat + dir + kNumCats) % kNumCats;
  gDeep = true;
}

// ---- unit picker: all units on the left, what they convert to on the right ------------------------------------------
struct PickGeom {
  int top, rowH, rows, footY, footH, colW, rightX, total;
};

PickGeom pickGeom() {
  PickGeom P{};
  const int g = gutter();
  P.footH = 60;
  P.footY = sh() - kMargin - P.footH;
  P.top = bodyTop() + 34;
  P.rowH = 62;
  P.rows = (P.footY - g - P.top) / (P.rowH + 4);
  P.colW = (sw() - 2 * kMargin - g) / 2;
  P.rightX = kMargin + P.colW + g;
  P.total = kCats[gCat].count;
  return P;
}

// Right-hand list: every unit except the one on the left.
int rightIndex(int slot) {
  const int from = gFrom[gCat];
  return slot < from ? slot : slot + 1;
}

void drawUnitRow(int x, int y, int w, int h, const Unit& u, bool selected) {
  if (selected) gfx_fill_rect(x, y, w, h, 1);
  else gfx_rect(x, y, w, h, 2, 1);
  textAt(XSLATE_FONT_UI, x + 8, y + 2, w - 16, 36, u.code, !selected, 0);
  textAt(XSLATE_FONT_TILE, x + 8, y + 36, w - 16, 22, u.name, !selected, 0);
}

void renderUnits() {
  const PickGeom P = pickGeom();
  const int g = gutter();
  const Category& c = kCats[gCat];
  gfx_clear(0);
  gfx_header_band(c.name);
  textAt(XSLATE_FONT_TILE, kMargin, P.top - 32, P.colW, 26, "CONVERT FROM", true, 0);
  textAt(XSLATE_FONT_TILE, P.rightX, P.top - 32, P.colW, 26, "CONVERT TO", true, 0);
  const int pages = (P.total + P.rows - 1) / P.rows;
  if (gPage >= pages) gPage = pages - 1;
  for (int r = 0; r < P.rows; ++r) {
    const int slot = gPage * P.rows + r;
    const int y = P.top + r * (P.rowH + 4);
    if (slot < P.total) drawUnitRow(kMargin, y, P.colW, P.rowH, c.units[slot], slot == gFrom[gCat]);
    if (slot < P.total - 1) {
      const int ui = rightIndex(slot);
      drawUnitRow(P.rightX, y, P.colW, P.rowH, c.units[ui], ui == gTo[gCat]);
    }
  }
  const int third = (sw() - 2 * kMargin - 2 * g) / 3;
  if (pages > 1) {
    button(kMargin, P.footY, third, P.footH, "DONE", true);
    button(kMargin + third + g, P.footY, third, P.footH, "PREV", false);
    button(kMargin + 2 * (third + g), P.footY, third, P.footH, "NEXT", false);
    char pg[16];
    std::snprintf(pg, sizeof(pg), "%d/%d", gPage + 1, pages);
    textAt(XSLATE_FONT_TILE, kMargin + third + g, P.footY - 28, 2 * third + g, 24, pg, true, 1);
  } else {
    button(kMargin, P.footY, sw() - 2 * kMargin, P.footH, "DONE", true);
  }
  gfx_commit(XSLATE_REFRESH_FAST);
}

void tapUnits(int tx, int ty) {
  const PickGeom P = pickGeom();
  const int g = gutter();
  const int pages = (P.total + P.rows - 1) / P.rows;
  const int third = (sw() - 2 * kMargin - 2 * g) / 3;
  if (inside(tx, ty, kMargin, P.footY, pages > 1 ? third : sw() - 2 * kMargin, P.footH)) {
    gView = View::Main;
    return;
  }
  if (pages > 1 && inside(tx, ty, kMargin + third + g, P.footY, third, P.footH)) {
    gPage = (gPage + pages - 1) % pages;
    return;
  }
  if (pages > 1 && inside(tx, ty, kMargin + 2 * (third + g), P.footY, third, P.footH)) {
    gPage = (gPage + 1) % pages;
    return;
  }
  if (ty < P.top || ty >= P.top + P.rows * (P.rowH + 4)) return;
  const int r = (ty - P.top) / (P.rowH + 4);
  const int slot = gPage * P.rows + r;
  if (tx < kMargin + P.colW + g / 2) {
    if (slot >= P.total) return;
    const int old = gFrom[gCat];
    gFrom[gCat] = slot;
    if (gTo[gCat] == slot) gTo[gCat] = old;  // never the same unit on both sides
  } else if (slot < P.total - 1) {
    gTo[gCat] = rightIndex(slot);
    gView = View::Main;
  }
}

// ---- category picker -------------------------------------------------------------------------------------------------
void renderCats() {
  const int g = gutter();
  const int footH = 60, footY = sh() - kMargin - footH;
  const int top = bodyTop();
  const int rows = (kNumCats + 1) / 2;
  const int cellH = (footY - g - top - (rows - 1) * g) / rows;
  const int cellW = (sw() - 2 * kMargin - g) / 2;
  gfx_clear(0);
  gfx_header_band("CATEGORY");
  for (int i = 0; i < kNumCats; ++i) {
    const int x = kMargin + (i % 2) * (cellW + g);
    const int y = top + (i / 2) * (cellH + g);
    button(x, y, cellW, cellH, std::strcmp(kCats[i].name, "TEMPERATURE") == 0 ? "TEMP" : kCats[i].name, i == gCat);
  }
  button(kMargin, footY, sw() - 2 * kMargin, footH, "BACK", false);
  gfx_commit(XSLATE_REFRESH_FAST);
}

void tapCats(int tx, int ty) {
  const int g = gutter();
  const int footH = 60, footY = sh() - kMargin - footH;
  const int top = bodyTop();
  const int rows = (kNumCats + 1) / 2;
  const int cellH = (footY - g - top - (rows - 1) * g) / rows;
  const int cellW = (sw() - 2 * kMargin - g) / 2;
  if (ty >= footY) {
    gView = View::Main;
    return;
  }
  for (int i = 0; i < kNumCats; ++i) {
    const int x = kMargin + (i % 2) * (cellW + g);
    const int y = top + (i / 2) * (cellH + g);
    if (inside(tx, ty, x, y, cellW, cellH)) {
      gCat = i;
      gView = View::Main;
      gDeep = true;
      return;
    }
  }
}

// ---- messages ---------------------------------------------------------------------------------------------------------
void showMessage(const char* text) {
  std::snprintf(gMsg, sizeof(gMsg), "%s", text);
  gView = View::Msg;
}

void renderMsg() {
  gfx_clear(0);
  gfx_header_band("CURRENCY");
  const int footH = 60, footY = sh() - kMargin - footH;
  const int top = bodyTop() + 40;
  xui_draw_wrapped(XSLATE_FONT_UI, kMargin, top, sw() - 2 * kMargin, footY - top - 20, gMsg, 1, 1);
  button(kMargin, footY, sw() - 2 * kMargin, footH, "BACK", true);
  gfx_commit(XSLATE_REFRESH_FAST);
}

void renderBusy() {
  gfx_clear(0);
  gfx_header_band("CURRENCY");
  xui_draw_wrapped(XSLATE_FONT_LARGE, kMargin, bodyTop() + 60, sw() - 2 * kMargin, 200, "UPDATING RATES...", 1, 1);
  xui_draw_wrapped(XSLATE_FONT_TILE, kMargin, bodyTop() + 300, sw() - 2 * kMargin, 60,
                   "THE SCREEN WILL SIT STILL FOR A MOMENT.", 1, 1);
  gfx_commit(XSLATE_REFRESH_FAST);
}

// ---- rates download --------------------------------------------------------------------------------------------------
const char* findAfter(const char* hay, const char* needle) {
  const char* p = std::strstr(hay, needle);
  return p ? p + std::strlen(needle) : nullptr;
}

bool parseRates(const char* json) {
  const char* d = findAfter(json, "\"date\":\"");
  const char* rates = findAfter(json, "\"rates\":{");
  if (!d || !rates) return false;
  char date[16] = {};
  std::strncpy(date, d, 10);
  double fresh[kNumCur] = {};
  int found = 0;
  for (int i = 0; i < kNumCur; ++i) {
    if (std::strcmp(kCurrency[i].code, "EUR") == 0) {
      fresh[i] = 1;
      continue;
    }
    char key[12];
    std::snprintf(key, sizeof(key), "\"%s\":", kCurrency[i].code);
    const char* v = findAfter(rates, key);
    if (!v) continue;
    const double r = std::atof(v);
    if (r > 0) {
      fresh[i] = r;
      ++found;
    }
  }
  if (found < 10) return false;
  for (int i = 0; i < kNumCur; ++i)
    if (fresh[i] > 0) gRate[i] = fresh[i];  // a code the service dropped keeps its last rate
  std::snprintf(gRateDate, sizeof(gRateDate), "%s", date);
  return true;
}

void doUpdate() {
  const int32_t n = net_http_get("https://api.frankfurter.dev/v1/latest", gHttp, static_cast<int32_t>(sizeof(gHttp)) - 1);
  if (n > 0) {
    gHttp[n] = '\0';
    if (parseRates(gHttp)) {
      int32_t d6[6] = {};
      if (sys_local_date(d6) && d6[1] >= 1 && d6[1] <= 12)
        std::snprintf(gChecked, sizeof(gChecked), "%d %s %02d:%02d", d6[2], kMon[d6[1] - 1], d6[3], d6[4]);
      else
        gChecked[0] = '\0';
      saveRates();
      gView = View::Main;
      gDeep = true;
      return;
    }
    showMessage("THE REPLY WAS NOT UNDERSTOOD. TRY AGAIN LATER.");
    return;
  }
  char m[120];
  if (n == -2) std::snprintf(m, sizeof(m), "WI-FI NOT CONNECTED. TAP UPDATE TO TRY AGAIN.");
  else if (n == -4) std::snprintf(m, sizeof(m), "NOT ENOUGH MEMORY FOR A SECURE CONNECTION. CLOSE OTHER APPS AND TRY AGAIN.");
  else std::snprintf(m, sizeof(m), "COULD NOT REACH THE RATES SERVER (%d / HTTP %d). TRY AGAIN LATER.", n, net_last_status());
  showMessage(m);
}

// ---- input -----------------------------------------------------------------------------------------------------------
void tapMain(int tx, int ty) {
  const Layout L = layout();
  const int g = gutter();
  if (inside(tx, ty, kMargin, L.catY, L.full, L.catH)) {
    if (tx < kMargin + L.full / 5) stepCat(-1);
    else if (tx >= kMargin + L.full - L.full / 5) stepCat(1);
    else gView = View::Cats;
    return;
  }
  if (inside(tx, ty, kMargin, L.unitsY, L.boxW, L.unitsH) ||
      inside(tx, ty, kMargin + L.boxW + g + L.swapW + g, L.unitsY, L.boxW, L.unitsH)) {
    gPage = 0;
    gView = View::Units;
    return;
  }
  if (inside(tx, ty, kMargin + L.boxW + g, L.unitsY, L.swapW, L.unitsH)) {
    swapUnits();
    return;
  }
  if (L.curH && inside(tx, ty, kMargin + L.full - 140, L.curY, 140, L.curH)) {
    const int32_t r = net_connect();
    if (r == 1) {
      gFetch = 2;
    } else if (r == 0) {
      gFetch = 1;
    } else {
      showMessage("WI-FI NOT CONNECTED. TAP UPDATE TO TRY AGAIN.");
    }
    return;
  }
  for (int r = 0; r < 5; ++r) {
    for (int col = 0; col < 3; ++col) {
      if (r == 4 && col == 1) continue;
      const int kx = kMargin + col * (L.keyW + g);
      const int ky = L.padTop + r * (L.keyH + g);
      const int kw = (r == 4 && col == 0) ? 2 * L.keyW + g : L.keyW;
      if (inside(tx, ty, kx, ky, kw, L.keyH)) {
        pressKey(r, col);
        return;
      }
    }
  }
}

}  // namespace

extern "C" {

XSLATE_EXPORT(app_init) void app_init(void) {
  loadState();
  loadRates();
  gView = View::Main;
  gFetch = 0;
  gDeep = true;
}

XSLATE_EXPORT(app_loop) void app_loop(void) {
  if (gFetch == 1) {
    const int32_t r = net_poll();
    if (r == 1) {
      gFetch = 2;
      sys_request_update();
    } else if (r < 0) {
      gFetch = 0;
      showMessage("WI-FI NOT CONNECTED. TAP UPDATE TO TRY AGAIN.");
      sys_request_update();
    }
    return;
  }
  if (gFetch == 2) return;
  if (gFetch == 3) {  // the "updating" screen is up: now the (blocking) request
    gFetch = 0;
    doUpdate();
    sys_request_update();
    return;
  }
  if (input_was_released(XSLATE_BTN_BACK)) {
    if (gView == View::Main) {
      saveState();
      sys_leave();
    } else {
      gView = View::Main;
      sys_request_update();
    }
    return;
  }
  bool changed = false;
  if (gView == View::Main) {
    if (input_was_pressed(XSLATE_BTN_RIGHT) || input_was_pressed(XSLATE_BTN_DOWN)) {
      stepCat(1);
      changed = true;
    } else if (input_was_pressed(XSLATE_BTN_LEFT) || input_was_pressed(XSLATE_BTN_UP)) {
      stepCat(-1);
      changed = true;
    } else if (input_was_pressed(XSLATE_BTN_CONFIRM)) {
      swapUnits();
      changed = true;
    }
  } else if (gView == View::Units) {
    const int pages = (kCats[gCat].count + pickGeom().rows - 1) / pickGeom().rows;
    if (pages > 1 && (input_was_pressed(XSLATE_BTN_DOWN) || input_was_pressed(XSLATE_BTN_RIGHT))) {
      gPage = (gPage + 1) % pages;
      changed = true;
    } else if (pages > 1 && (input_was_pressed(XSLATE_BTN_UP) || input_was_pressed(XSLATE_BTN_LEFT))) {
      gPage = (gPage + pages - 1) % pages;
      changed = true;
    } else if (input_was_pressed(XSLATE_BTN_CONFIRM)) {
      gView = View::Main;
      changed = true;
    }
  }
  int32_t tx = 0, ty = 0;
  if (input_was_tapped(&tx, &ty)) {
    switch (gView) {
      case View::Main: tapMain(tx, ty); break;
      case View::Units: tapUnits(tx, ty); break;
      case View::Cats: tapCats(tx, ty); break;
      case View::Msg: gView = View::Main; break;
    }
    changed = true;
  }
  if (changed) {
    if (gView == View::Main) saveState();
    if (gFetch != 1) sys_request_update();
  }
}

XSLATE_EXPORT(app_render) void app_render(void) {
  if (gFetch == 2) {
    renderBusy();
    gFetch = 3;
    sys_request_update();  // one more loop: the request runs there
    return;
  }
  switch (gView) {
    case View::Main: renderMain(); break;
    case View::Units: renderUnits(); break;
    case View::Cats: renderCats(); break;
    case View::Msg: renderMsg(); break;
  }
}

XSLATE_EXPORT(app_on_exit) void app_on_exit(void) {}

}  // extern "C"
