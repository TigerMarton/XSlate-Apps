// Wordle for XSlate: the original screens and download flow, ported to the xslate_v1 API.
//
//   * menu / game / archive calendar / how to play / "get puzzles" screens as in the built-in Wordle
//   * GET PUZZLES downloads once the device is on Wi-Fi (join it from the XSlate Store; a hint is shown otherwise)
//   * EXPLAIN: every answer's meaning is saved on the card, so it can be read offline
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_ui.h"
#include "WordleCore.h"

namespace {

// Stock firmware has no Wi-Fi picker for apps: the radio is joined from the XSlate Store (or Settings) first.
constexpr int kDispFont = XSLATE_FONT_LARGE;
constexpr int kTileFont = XSLATE_FONT_UI;
constexpr const char* kNoWifi = "NO WI-FI";
constexpr const char* kNoWifiHelp =
    "GO BACK TO THE APPS/GAMES MENU, AND OPEN THE XSLATE STORE TO CONNECT TO THE WIFI (+ ICON, TOP RIGHT).";
int32_t wifiConnect() { return net_is_connected() ? 1 : -1; }
int32_t wifiPoll() { return -1; }

using wordle::Mark;

// ---- files (all in the app's own folder on the card) ---------------------------------------------------------------
constexpr const char* kAnswersFile = "wordle.ans";
constexpr const char* kWordsFile = "wordle.words";
constexpr const char* kResultsFile = "wordle.res";
constexpr const char* kGamesFile = "wordle.games";  // "<day> <guesses>" per line, so a day put down is picked up again
constexpr const char* kDefIndexFile = "wordle.dix";  // one byte per day: '1' meaning saved, '2' dictionary has none
constexpr const char* kDictFile = "wordle.dict";    // every saved meaning: one "<day> <text>" line each
constexpr const char* kDebugFile = "wordle.dbg";    // the start of the last reply that could not be read

constexpr const char* kEra1Url = "https://raw.githubusercontent.com/mfilej/wrdl/main/solutions-era1.txt";
constexpr const char* kRecentUrl = "https://raw.githubusercontent.com/mfilej/wrdl/main/solutions.txt";
constexpr const char* kWordsUrl = "https://raw.githubusercontent.com/mfilej/wrdl/main/valid.txt";
constexpr const char* kDailyUrl = "https://www.nytimes.com/svc/wordle/v2/%04d-%02d-%02d.json";
constexpr const char* kDefUrl = "https://api.dictionaryapi.dev/api/v2/entries/en/%s";

// A gap longer than this is fetched from the archive rather than day by day.
constexpr int kMaxDailyFetches = 14;
// Explanations fetched per GET PUZZLES (newest and already-played days first). Run it again for more.
constexpr int kDefWindow = 60;               // meanings fetched by default: today and the 59 days before
constexpr size_t kDictMax = 200 * 1024;     // the dictionary is read whole, so it stays small

const char* const kMonths[12] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};
const char* const kMonthNames[12] = {"JANUARY", "FEBRUARY", "MARCH",     "APRIL",   "MAY",      "JUNE",
                                     "JULY",    "AUGUST",   "SEPTEMBER", "OCTOBER", "NOVEMBER", "DECEMBER"};

// ---- the original's numbers ----------------------------------------------------------------------------------------
constexpr int kMargin = 16;
constexpr int kGutter = 12;
constexpr int kRule = 3;
constexpr int kRowHeight = 62;
constexpr int kPillHeight = 52;
constexpr int kTile = 58;
constexpr int kTileGap = 8;
constexpr int kKeyGap = 6;
constexpr int kKeyH = 74;
constexpr int kKeysBelowGrid = 16;
constexpr int kFooterH = 56;
constexpr int kMessageH = 22;
const char* const kKeyRows[3] = {"QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM"};

enum class View : uint8_t { Menu, Game, Archive, HowTo, Import, Explain, Since };
enum class Step : uint8_t { Connecting, WaitWifi, Ready, Era1, Recent, Words, Daily, Defs, Done, Failed };
enum class Job : uint8_t { Puzzles, OneExplanation };

View gView = View::Menu;
wordle::Game gGame;
std::string gAnswers, gWords, gResults, gGames, gDefIndex;
const char* gMessage = nullptr;

int gCalYear = 2026, gCalMonth = 1;
int gExplainDay = -1;
int gPickDay = 0;
int gExpPage = 0, gExpPages = 1, gExpDayShown = -2;  // paging of a long meaning
int gExpState = 0;  // what the Explain screen shows: 0 nothing saved, 1 a meaning, 2 no entry

// the download
Step gStep = Step::Done;
Job gJob = Job::Puzzles;
bool gShown = false;  // the frame for the current step has been committed
char gDetail[64] = "";
int gImported = 0;
int gDailyNext = 0;
int gDefsDone = 0;
int gDefFails = 0;
int gDefTries = 0;
std::vector<int16_t> gDefQueue;
size_t gDefAt = 0;
View gAfterImport = View::Menu;
char gHttp[24576];

// key layout, computed once per frame and used by the tap as well
struct Keys {
  int top = 0, keyW = 0, keyH = 0, gap = 0, wide = 0;
  int rowLeft[3] = {};
  bool valid = false;
};
Keys gKeys;

// ---- small helpers -------------------------------------------------------------------------------------------------
int sw() { return gfx_screen_w(); }
int sh() { return gfx_screen_h(); }
int chrome() { return gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_CHROME_HEIGHT); }

bool readFileStr(const char* name, std::string& out) {
  out.clear();
  const int32_t size = fs_file_size(name);
  if (size <= 0 || size > 500000) return false;
  out.resize(static_cast<size_t>(size));
  const int32_t got = fs_read(name, &out[0], size);
  if (got <= 0) {
    out.clear();
    return false;
  }
  out.resize(static_cast<size_t>(got));
  return true;
}

// The word list is 65 KB and only a game needs it, so it is read when first wanted, not at start-up.
bool ensureWords() {
  if (gWords.empty()) readFileStr(kWordsFile, gWords);
  return !gWords.empty();
}

void writeFile(const char* name, const std::string& data) { fs_write(name, data.data(), static_cast<int32_t>(data.size())); }

// Text centred in a box (cap-height centred, the way the original's centredText does).
void textCentre(int font, int x, int y, int w, int h, const char* s, bool black = true) {
  const int tw = gfx_text_w(font, s);
  gfx_draw_caps_centered(font, x + (w - tw) / 2, y, h, s, black ? 1 : 0);
}
void textLeft(int font, int x, int y, int h, const char* s, bool black = true) {
  gfx_draw_caps_centered(font, x, y, h, s, black ? 1 : 0);
}
void textRight(int font, int xRight, int y, int h, const char* s, bool black = true) {
  gfx_draw_caps_centered(font, xRight - gfx_text_w(font, s), y, h, s, black ? 1 : 0);
}
// Fits a line into w by dropping to a smaller font, and as a last resort clips with "..".
void textFit(int maxFont, int x, int y, int w, int h, const char* s, bool black = true) {
  xui_draw_fitted_centered(maxFont, x, y, w, h, s, black ? 1 : 0);
}

// The header band, with the original's small right-hand label.
void header(const char* title, const char* right) {
  gfx_header_band(title);
  if (right && right[0]) {
    const int band = 76;
    const int lh = gfx_font_metric(XSLATE_FONT_TILE, XSLATE_METRIC_LINE_HEIGHT);
    textRight(XSLATE_FONT_TILE, sw() - kMargin, (band - lh) / 2, lh, right, false);
  }
}

void pill(int x, int y, int w, int h, const char* label, bool enabled, bool filled = false) {
  if (!enabled) {
    xui_fill_dither(x, y, w, h, 0);
    gfx_rect(x, y, w, h, 2, 1);
  } else if (filled) {
    gfx_fill_rect(x, y, w, h, 1);
  } else {
    gfx_fill_rect(x, y, w, h, 0);
    gfx_rect(x, y, w, h, 2, 1);
  }
  textFit(XSLATE_FONT_UI, x, y, w, h, label, !(filled && enabled));
}

// Between the 25% and 50% greys the SDK offers: 3 of every 8 pixels black.
void greyFill(int x, int y, int w, int h) {
  static uint8_t tile[8 * 16];
  static bool init = false;
  if (!init) {
    static const uint8_t rows[4] = {0xAA, 0x44, 0xAA, 0x11};
    for (int r = 0; r < 16; ++r)
      for (int i = 0; i < 8; ++i) tile[r * 8 + i] = rows[r & 3];
    init = true;
  }
  gfx_fill_rect(x, y, w, h, 0);
  for (int yy = 0; yy < h; yy += 16)
    for (int xx = 0; xx < w; xx += 64) gfx_blit_1bpp(tile, std::min(64, w - xx), std::min(16, h - yy), x + xx, y + yy, 1);
}

bool inside(int x, int y, int bx, int by, int bw, int bh) { return x >= bx && x < bx + bw && y >= by && y < by + bh; }

// text at half grey: drawn black, then every other pixel of its box whitened
void greyText(int font, int x, int y, int w, int h, const char* s) {
  textCentre(font, x, y, w, h, s, true);
  static uint8_t pat[8 * 40];
  static bool init = false;
  if (!init) {
    for (int r = 0; r < 40; ++r)
      for (int i = 0; i < 8; ++i) pat[r * 8 + i] = (r & 1) ? 0x55 : 0xAA;
    init = true;
  }
  for (int yy = 0; yy < h; yy += 40) {
    const int bh = std::min(40, h - yy);
    for (int xx = 0; xx < w; xx += 64) gfx_blit_1bpp(pat, std::min(64, w - xx), bh, x + xx, y + yy, 0);
  }
}

// a filled triangle, one span per row
void fillTri(int x0, int y0, int x1, int y1, int x2, int y2) {
  int ymin = std::min({y0, y1, y2}), ymax = std::max({y0, y1, y2});
  for (int y = ymin; y <= ymax; ++y) {
    int xl = 100000, xr = -100000;
    const int px[3] = {x0, x1, x2}, py[3] = {y0, y1, y2};
    for (int i = 0; i < 3; ++i) {
      const int j = (i + 1) % 3;
      const int ya = py[i], yb = py[j];
      if ((y < std::min(ya, yb)) || (y > std::max(ya, yb)) || ya == yb) continue;
      const int x = px[i] + (px[j] - px[i]) * (y - ya) / (yb - ya);
      xl = std::min(xl, x);
      xr = std::max(xr, x);
    }
    if (xl <= xr) gfx_fill_rect(xl, y, xr - xl + 1, 1, 1);
  }
}

void sparkle(int cx, int cy, int r) {
  const int w = std::max(1, r / 3);
  fillTri(cx, cy - r, cx - w, cy, cx + w, cy);
  fillTri(cx, cy + r, cx - w, cy, cx + w, cy);
  fillTri(cx - r, cy, cx, cy - w, cx, cy + w);
  fillTri(cx + r, cy, cx, cy - w, cx, cy + w);
}

void thick(int x0, int y0, int x1, int y1, int w) { xui_draw_thick_line(x0, y0, x1, y1, w, 1); }

void formatDay(int day, bool withYear, char* out, size_t cap) {
  int y = 0, m = 0, d = 0;
  wordle::dateOfDay(day, y, m, d);
  if (m < 1 || m > 12) {
    std::snprintf(out, cap, "#%d", day);
  } else if (withYear) {
    std::snprintf(out, cap, "%d %s %d", d, kMonths[m - 1], y);
  } else {
    std::snprintf(out, cap, "%s %d", kMonths[m - 1], d);
  }
}

// ---- the day ---------------------------------------------------------------------------------------------------------
int today() {
  int32_t dt[6] = {};
  // No clock, or an unset one (it reads long ago): the newest puzzle on the card stands in for today.
  if (sys_local_date(dt) && dt[0] >= 2024) return wordle::dayIndex(dt[0], dt[1], dt[2]);
  return wordle::lastKnownDay(gAnswers);
}

// The puzzle the menu offers: today's, or the newest held when today's is not on the card yet.
int newestDay() {
  const int last = wordle::lastKnownDay(gAnswers);
  const int now = today();
  return last < now ? last : now;
}

bool finished(uint8_t r) { return (r >= 1 && r <= wordle::kRows) || r == wordle::kLost; }

int nextUnfinished() {
  for (int day = newestDay(); day >= 0; --day) {
    char w[wordle::kLetters];
    if (!finished(wordle::resultOf(gResults, day) & 0x7F) && wordle::answerFor(gAnswers, day, w)) return day;
  }
  return -1;
}

// ---- saved games -----------------------------------------------------------------------------------------------------
void saveGame() {
  if (gGame.day() < 0) return;
  char key[16];
  const int keyLen = std::snprintf(key, sizeof(key), "%d ", gGame.day());
  std::string out;
  out.reserve(gGames.size() + 48);
  size_t at = 0;
  while (at < gGames.size()) {
    const size_t end = gGames.find('\n', at);
    const size_t len = (end == std::string::npos ? gGames.size() : end) - at;
    if (!(len > static_cast<size_t>(keyLen) && gGames.compare(at, keyLen, key) == 0) && len > 0) {
      out.append(gGames, at, len);
      out += '\n';
    }
    if (end == std::string::npos) break;
    at = end + 1;
  }
  if (gGame.guesses() > 0) {
    out += key;
    out += gGame.save();
    out += '\n';
  }
  gGames = out;
  writeFile(kGamesFile, gGames);
}

void openDay(int day) {
  char answer[wordle::kLetters];
  if (!wordle::answerFor(gAnswers, day, answer)) return;
  if (!ensureWords()) {
    gMessage = "Get the puzzles again.";
    return;
  }
  gGame.start(day, answer);
  char key[16];
  const int keyLen = std::snprintf(key, sizeof(key), "%d ", day);
  size_t at = 0;
  while (at < gGames.size()) {
    const size_t end = gGames.find('\n', at);
    const size_t len = (end == std::string::npos ? gGames.size() : end) - at;
    if (len > static_cast<size_t>(keyLen) && gGames.compare(at, keyLen, key) == 0) {
      if (!gGame.load(day, gGames.substr(at + keyLen, len - keyLen))) gGame.start(day, answer);
      break;
    }
    if (end == std::string::npos) break;
    at = end + 1;
  }
  if (wordle::resultOf(gResults, day) == 0) {
    wordle::putResult(gResults, day, static_cast<uint8_t>(wordle::kStarted | (day == today() ? wordle::kOnTheDay : 0)));
    writeFile(kResultsFile, gResults);
  }
  gMessage = nullptr;
  gView = View::Game;
}

bool listedWord(void*, const char* word) {
  ensureWords();
  return wordle::isWord(gWords.data(), gWords.size() / wordle::kLetters, word); }

void submit() {
  const wordle::Game::Submit result = gGame.submit(listedWord, nullptr);
  gMessage = nullptr;
  switch (result) {
    case wordle::Game::Submit::Short:
    case wordle::Game::Submit::Over:
      return;
    case wordle::Game::Submit::NotAWord:
      gMessage = "Not in the word list.";
      return;
    case wordle::Game::Submit::Scored:
      saveGame();
      return;
    case wordle::Game::Submit::Won:
    case wordle::Game::Submit::Lost: {
      saveGame();
      // The first finish is the one kept: replaying a day never rewrites it, and a finish on the puzzle's own date
      // is what the record counts.
      const uint8_t before = wordle::resultOf(gResults, gGame.day());
      if ((before & 0x7F) == 0 || (before & 0x7F) == wordle::kStarted) {
        const uint8_t value = result == wordle::Game::Submit::Won ? static_cast<uint8_t>(gGame.guesses()) : wordle::kLost;
        const bool onTheDay = gGame.day() == today();
        wordle::putResult(gResults, gGame.day(), static_cast<uint8_t>(value | (onTheDay ? wordle::kOnTheDay : 0)));
        writeFile(kResultsFile, gResults);
      }
      return;
    }
  }
}

// ---- explanations ---------------------------------------------------------------------------------------------------
// The index file starts with a version byte ('B'), then one byte per day. An index without it is from a build that
// looked the words up at the wrong address and marked them all "no entry": it is dropped.
char defMark(int day) {
  if (day < 0 || static_cast<size_t>(day) + 1 >= gDefIndex.size()) return '0';
  return gDefIndex[static_cast<size_t>(day) + 1];
}

bool hasDef(int day) {
  const char c = defMark(day);
  return c == '1' || c == '2';
}

void markDef(int day, char how) {
  if (day < 0) return;
  if (gDefIndex.empty()) gDefIndex = "B";
  if (gDefIndex.size() <= static_cast<size_t>(day) + 1) gDefIndex.resize(static_cast<size_t>(day) + 2, '0');
  gDefIndex[static_cast<size_t>(day) + 1] = how;
}

// The dictionary is one file read whole. It is only in memory while a download or the Explain screen needs it.
std::string gDict;
bool gDictLoaded = false, gDictDirty = false;

void loadDict() {
  if (gDictLoaded) return;
  gDict.clear();
  readFileStr(kDictFile, gDict);
  gDictLoaded = true;
  gDictDirty = false;
}

void saveDict() {
  if (gDictLoaded && gDictDirty) {
    writeFile(kDictFile, gDict);
    gDictDirty = false;
  }
}

void freeDict() {
  saveDict();
  std::string().swap(gDict);
  gDictLoaded = false;
}

// [start, end) of the line for this day, or false.
bool dictLine(int day, size_t& start, size_t& end) {
  char key[16];
  const int keyLen = std::snprintf(key, sizeof(key), "%d ", day);
  size_t at = 0;
  while (at < gDict.size()) {
    size_t nl = gDict.find('\n', at);
    if (nl == std::string::npos) nl = gDict.size();
    if (nl - at > static_cast<size_t>(keyLen) - 1 && gDict.compare(at, keyLen, key) == 0) {
      start = at;
      end = nl;
      return true;
    }
    at = nl + 1;
  }
  return false;
}

bool dictFind(int day, std::string& out) {
  size_t a = 0, b = 0;
  if (!dictLine(day, a, b)) return false;
  char key[16];
  const int keyLen = std::snprintf(key, sizeof(key), "%d ", day);
  out.assign(gDict, a + static_cast<size_t>(keyLen), b - a - static_cast<size_t>(keyLen));
  for (char& c : out)
    if (c == '|') c = '\n';
  return true;
}

void dictPut(int day, const std::string& text) {
  std::string flat = text;
  for (char& c : flat) {
    if (c == '\n') c = '|';
    else if (c == '\r') c = ' ';
  }
  char key[16];
  std::snprintf(key, sizeof(key), "%d ", day);
  size_t a = 0, b = 0;
  if (dictLine(day, a, b)) gDict.erase(a, b - a + (b < gDict.size() ? 1 : 0));
  gDict += key;
  gDict += flat;
  gDict += '\n';
  gDictDirty = true;
}

// One JSON string value starting after its opening quote -> out. Returns the position after the closing quote, or
// nullptr if the text ends first (the reply may be cut short).
const char* readJsonString(const char* p, const char* end, std::string& out) {
  out.clear();
  while (p < end) {
    const unsigned char c = static_cast<unsigned char>(*p);
    if (c == '"') return p + 1;
    if (c == '\\') {
      if (p + 1 >= end) return nullptr;
      const char e = p[1];
      p += 2;
      if (e == 'n' || e == 't' || e == 'r') {
        out += ' ';
      } else if (e == 'u') {
        if (end - p < 4) return nullptr;
        unsigned v = 0;
        for (int i = 0; i < 4; ++i) {
          const char h = p[i];
          v = v * 16 + static_cast<unsigned>(h <= '9' ? h - '0' : (h | 32) - 'a' + 10);
        }
        p += 4;
        if (v == 0x2018 || v == 0x2019) out += '\'';
        else if (v == 0x201C || v == 0x201D) out += '"';
        else if (v == 0x2013 || v == 0x2014) out += '-';
        else if (v < 0x80 && v >= 0x20) out += static_cast<char>(v);
        else if (out.empty() || out.back() != '?') out += '?';
      } else {
        out += e;
      }
      continue;
    }
    if (c == 0xE2 && end - p >= 3 && static_cast<unsigned char>(p[1]) == 0x80) {  // curly quotes, dashes
      const unsigned char k = static_cast<unsigned char>(p[2]);
      p += 3;
      if (k == 0x98 || k == 0x99) out += '\'';
      else if (k == 0x9C || k == 0x9D) out += '"';
      else if (k == 0x93 || k == 0x94) out += '-';
      else if (k == 0xA6) out += "...";
      else if (out.empty() || out.back() != '?') out += '?';
      continue;
    }
    if (c >= 0xC0) {  // UTF-8 lead byte: skip its continuation bytes
      ++p;
      while (p < end && (static_cast<unsigned char>(*p) & 0xC0) == 0x80) ++p;
      if (out.empty() || out.back() != '?') out += '?';
      continue;
    }
    if (c >= 0x20 && c < 0x80) out += static_cast<char>(c);
    ++p;
  }
  return nullptr;
}

const char* findKey(const char* p, const char* end, const char* key) {
  const size_t n = std::strlen(key);
  for (; p + n < end; ++p)
    if (*p == '"' && std::memcmp(p, key, n) == 0) return p + n;
  return nullptr;
}

// The value of "name": "..." from `from` on: position just after its opening quote, whatever whitespace sits
// around the colon.
const char* findStringValue(const char* from, const char* end, const char* name) {
  char key[40];
  std::snprintf(key, sizeof(key), "\"%s\"", name);
  while (true) {
    const char* p = findKey(from, end, key);
    if (!p) return nullptr;
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) ++p;
    if (p < end && *p == ':') {
      ++p;
      while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) ++p;
      if (p < end && *p == '"') return p + 1;
    }
    from = p;
  }
}

// dictionaryapi.dev: [{"word":..,"meanings":[{"partOfSpeech":"noun","definitions":[{"definition":"..."}, ...]}, ...]}]
// full: up to three parts of speech with up to four numbered meanings each ("NOUN\n1. ...\n2. ...").
// short (older days, to keep the file small): "noun: first meaning" for two parts of speech.
bool parseDefinition(const char* json, int n, std::string& out, bool full) {
  const char* end = json + n;
  const char* p = findKey(json, end, "\"meanings\"");
  if (!p) p = json;
  out.clear();
  const int maxParts = full ? 3 : 2;
  const int maxDefs = full ? 4 : 1;
  const size_t total = full ? 700 : 260;
  const char* cur = p;
  for (int part = 0; part < maxParts; ++part) {
    const char* pos = findStringValue(cur, end, "partOfSpeech");
    if (!pos) break;
    std::string name;
    const char* after = readJsonString(pos, end, name);
    if (!after) break;
    const char* nextPos = findStringValue(after, end, "partOfSpeech");
    const char* limit = nextPos ? nextPos : end;
    std::string block;
    const char* q = after;
    for (int d = 0; d < maxDefs; ++d) {
      const char* defKey = findStringValue(q, limit, "definition");
      if (!defKey) break;
      std::string def;
      const char* done = readJsonString(defKey, end, def);
      if (!done) break;
      q = done;
      size_t room = full ? 170 : (out.empty() ? 150 : 90);
      if (def.size() > room) {
        def.resize(room);
        const size_t sp = def.rfind(' ');
        if (sp != std::string::npos && sp > room / 2) def.resize(sp);
        def += "...";
      }
      std::string line;
      if (full) {
        char num[8];
        std::snprintf(num, sizeof(num), "%d. ", d + 1);
        line = std::string(num) + def;
      } else {
        line = name + ": " + def;
      }
      if (out.size() + block.size() + line.size() + 8 > total && (d > 0 || !out.empty())) break;
      if (!block.empty()) block += '\n';
      block += line;
    }
    cur = after;
    if (block.empty()) continue;
    if (!out.empty()) out += '\n';
    if (full) out += name + "\n";
    out += block;
  }
  return !out.empty();
}

int gDiagN = 0, gDiagStatus = 0;
bool gDiagParse = false;

// What went wrong the last time, for the screen.
void diagText(char* out, size_t cap) {
  if (gDiagParse) std::snprintf(out, cap, "UNREADABLE REPLY, %d BYTES", gDiagN);
  else std::snprintf(out, cap, "NO ANSWER (%d / HTTP %d)", gDiagN, gDiagStatus);
}

// One lookup. 1 = text in `out`, 0 = the dictionary says it has no such word (HTTP 404), -1 = anything else.
int lookup(const char* word, std::string& out, bool full) {
  char url[96];
  std::snprintf(url, sizeof(url), kDefUrl, word);
  const int32_t n = net_http_get(url, gHttp, static_cast<int32_t>(sizeof(gHttp)));
  gDiagN = n;
  gDiagStatus = net_last_status();
  gDiagParse = false;
  if (n > 0) {
    if (parseDefinition(gHttp, n, out, full)) return 1;
    // A reply we could not read is not "no entry": keep its start so the cause can be seen, and try again later.
    fs_write(kDebugFile, gHttp, n < 300 ? n : 300);
    gDiagParse = true;
    return -1;
  }
  if (n == -5 && gDiagStatus == 404) return 0;
  return -1;
}

// Fetches one day's meaning into the dictionary. 1 = saved, 0 = the dictionary has none (remembered), -1 = failed
// (not remembered, so it is tried again later).
int fetchDefinition(int day) {
  char word[wordle::kLetters + 1] = {};
  if (!wordle::answerFor(gAnswers, day, word)) return 0;
  for (int i = 0; i < wordle::kLetters; ++i)
    if (word[i] >= 'A' && word[i] <= 'Z') word[i] = static_cast<char>(word[i] - 'A' + 'a');
  const bool full = day > newestDay() - 60;
  std::string text;
  int r = lookup(word, text, full);
  if (r == 0 && word[4] == 's') {
    // Plurals and verb forms (PARKS) are rarely listed: explain the stem instead (PARK, or BABIES -> BABY).
    char stem[wordle::kLetters + 1] = {};
    std::memcpy(stem, word, 4);
    if (word[3] == 'e' && word[2] == 'i') {  // ...ies
      stem[2] = 'y';
      stem[3] = '\0';
    }
    std::string base;
    const int r2 = lookup(stem, base, full);
    if (r2 == 1) {
      std::string up(stem);
      for (char& c : up) c = static_cast<char>(c >= 'a' && c <= 'z' ? c - 32 : c);
      text = "Form of " + up + ".\n" + base;
      r = 1;
    } else if (r2 < 0) {
      r = -1;
    }
  }
  loadDict();
  if (r == 1) {
    dictPut(day, text);
    markDef(day, '1');
    return 1;
  }
  if (r == 0) {
    markDef(day, '2');
    return 0;
  }
  return -1;
}

void saveDefIndex() { writeFile(kDefIndexFile, gDefIndex); }

// The days from `minDay` to the newest that still need a meaning, newest first (today leads).
void buildDefQueue(int minDay) {
  gDefQueue.clear();
  const int last = std::min(wordle::lastKnownDay(gAnswers), newestDay());
  for (int d = last; d >= minDay && d >= 0; --d) {
    char w[wordle::kLetters];
    if (!hasDef(d) && wordle::answerFor(gAnswers, d, w)) gDefQueue.push_back(static_cast<int16_t>(d));
  }
  gDefAt = 0;
}

int missingSince(int minDay) {
  int n = 0;
  const int last = std::min(wordle::lastKnownDay(gAnswers), newestDay());
  for (int d = last; d >= minDay && d >= 0; --d) {
    char w[wordle::kLetters];
    if (!hasDef(d) && wordle::answerFor(gAnswers, d, w)) ++n;
  }
  return n;
}

int defaultMinDay() { return std::max(0, newestDay() - (kDefWindow - 1)); }
int missingDefs() { return missingSince(defaultMinDay()); }

// The old build kept one file per day (d<N>.txt) and marked every day, wrongly. They are removed once, and the
// index starts again.
bool gNeedClean = false;
void cleanOldFiles() {
  const int last = wordle::lastKnownDay(gAnswers);
  if (!gNeedClean || last < 0) return;  // waits until the archive is on the card
  for (int d = std::max(0, last - 400); d <= last; ++d) {
    char name[24];
    std::snprintf(name, sizeof(name), "d%d.txt", d);
    fs_delete(name);
  }
  gDefIndex = "B";
  fs_delete(kDefIndexFile);
  fs_write(kDictFile, "", 0);
  gNeedClean = false;
}

// ---- GET PUZZLES: the download ---------------------------------------------------------------------------------------
void setStep(Step step, const char* detail) {
  gStep = step;
  std::snprintf(gDetail, sizeof(gDetail), "%s", detail);
  gShown = false;
  sys_request_update();
}

int gDefMinOverride = -1;
int gDefMin = 0;

void beginImport(Job job, View after) {
  gDefMin = gDefMinOverride;  // -1: the default window, worked out once the puzzles are on the card
  gDefMinOverride = -1;
  gJob = job;
  gAfterImport = after;
  gView = View::Import;
  gImported = 0;
  gDefsDone = 0;
  gDefFails = 0;
  gDefTries = 0;
  setStep(Step::Connecting, "JOINING WI-FI");
}

// Stops a download between two steps: whatever is on the card stays, and the half-read data in memory is put back
// to what the card holds.
void cancelImport() {
  fs_delete("tmp_e1.txt");
  fs_delete("tmp_rec.txt");
  fs_delete("tmp_w.txt");
  gAnswers.clear();
  readFileStr(kAnswersFile, gAnswers);
  gWords.clear();
  freeDict();
  saveDefIndex();
  gView = gAfterImport;
  gMessage = nullptr;
  sys_request_update();
}

void fail(const char* why) { setStep(Step::Failed, why); }

void parseAnswers(const char* tmp) {
  std::string raw;
  if (!readFileStr(tmp, raw)) return;
  size_t pos = 0;
  while (pos < raw.size()) {
    size_t nl = raw.find('\n', pos);
    if (nl == std::string::npos) nl = raw.size();
    int day = -1;
    char word[wordle::kLetters];
    if (wordle::parseAnswerLine(raw.data() + pos, nl - pos, day, word)) wordle::putAnswer(gAnswers, day, word);
    pos = nl + 1;
  }
  fs_delete(tmp);
}

struct W5 {
  char c[5];
};
bool w5less(const W5& a, const W5& b) { return std::memcmp(a.c, b.c, 5) < 0; }
bool w5eq(const W5& a, const W5& b) { return std::memcmp(a.c, b.c, 5) == 0; }

bool parseWords(const char* tmp) {
  std::string().swap(gWords);  // free the old list first: this is the peak of the whole download
  std::string raw;
  if (!readFileStr(tmp, raw)) return false;
  std::string words;
  words.reserve(raw.size());
  size_t pos = 0;
  while (pos < raw.size()) {
    size_t nl = raw.find('\n', pos);
    if (nl == std::string::npos) nl = raw.size();
    size_t len = nl - pos;
    while (len > 0 && (raw[pos + len - 1] == '\r' || raw[pos + len - 1] == ' ')) --len;
    if (len == wordle::kLetters) {
      char w[5];
      bool ok = true;
      for (int i = 0; i < 5; ++i) {
        char c = raw[pos + i];
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
        if (c < 'A' || c > 'Z') {
          ok = false;
          break;
        }
        w[i] = c;
      }
      if (ok) words.append(w, 5);
    }
    pos = nl + 1;
  }
  fs_delete(tmp);
  if (words.size() < 1000 * 5) return false;
  // valid.txt arrives sorted; if it ever does not, sort in place rather than reject it.
  W5* a = reinterpret_cast<W5*>(&words[0]);
  size_t n = words.size() / 5;
  if (!std::is_sorted(a, a + n, w5less)) std::sort(a, a + n, w5less);
  n = static_cast<size_t>(std::unique(a, a + n, w5eq) - a);
  words.resize(n * 5);
  gWords = std::move(words);
  writeFile(kWordsFile, gWords);
  return true;
}

void importLoop() {
  switch (gStep) {
    case Step::Connecting: {
      const int r = wifiConnect();
      if (r == 1) setStep(Step::Ready, "DOWNLOADING");
      else if (r == 0) setStep(Step::WaitWifi, "JOINING WI-FI");
      else fail(kNoWifi);
      return;
    }
    case Step::WaitWifi: {
      const int r = wifiPoll();
      if (r == 1) setStep(Step::Ready, "DOWNLOADING");
      else if (r < 0) fail(kNoWifi);
      return;
    }
    default:
      break;
  }
  // From here every step blocks on the network, so its frame must be on the panel first.
  if (!gShown) return;
  switch (gStep) {
    case Step::Ready: {
      cleanOldFiles();
      if (gJob == Job::OneExplanation) {
        const int r = fetchDefinition(gExplainDay);
        freeDict();
        saveDefIndex();
        if (r < 0) {
          char why[64];
          diagText(why, sizeof(why));
          fail(why);
        } else {
          gImported = r;
          setStep(Step::Done, r ? "SAVED ON THE CARD" : "NO ENTRY FOR THIS WORD");
        }
        return;
      }
      const bool haveWords = fs_file_size(kWordsFile) > 0;
      const int held = wordle::lastKnownDay(gAnswers);
      if (!haveWords || held < 0 || today() - held > kMaxDailyFetches) setStep(Step::Era1, "PUZZLE ARCHIVE 1 OF 3");
      else {
        gDailyNext = held + 1;
        setStep(Step::Daily, "TODAY'S PUZZLE");
      }
      return;
    }
    case Step::Era1:
      if (net_download_file(kEra1Url, "tmp_e1.txt") <= 0) return fail("DOWNLOAD FAILED");
      parseAnswers("tmp_e1.txt");
      setStep(Step::Recent, "PUZZLE ARCHIVE 2 OF 3");
      return;
    case Step::Recent:
      if (net_download_file(kRecentUrl, "tmp_rec.txt") <= 0) return fail("DOWNLOAD FAILED");
      parseAnswers("tmp_rec.txt");
      if (wordle::lastKnownDay(gAnswers) < 0) return fail("BAD DATA");
      setStep(Step::Words, "WORD LIST 3 OF 3");
      return;
    case Step::Words:
      if (net_download_file(kWordsUrl, "tmp_w.txt") <= 0) return fail("DOWNLOAD FAILED");
      if (!parseWords("tmp_w.txt")) return fail("BAD DATA");
      gDailyNext = wordle::lastKnownDay(gAnswers) + 1;
      setStep(Step::Daily, "TODAY'S PUZZLE");
      return;
    case Step::Daily: {
      // The days the archive has not caught up with, never past today, so nothing on the card is a word nobody has
      // played yet.
      const int now = today();
      const int first = wordle::lastKnownDay(gAnswers) + 1;
      int fetched = 0;
      bool more = false;
      for (int day = std::max(first, gDailyNext); day <= now && fetched < kMaxDailyFetches; ++day, ++fetched) {
        int y = 0, m = 0, d = 0;
        wordle::dateOfDay(day, y, m, d);
        char url[96];
        std::snprintf(url, sizeof(url), kDailyUrl, y, m, d);
        const int32_t n = net_http_get(url, gHttp, 1024);
        int got = -1;
        char w[wordle::kLetters];
        if (n <= 0 || !wordle::parseDailyJson(std::string(gHttp, static_cast<size_t>(n)), got, w) || got != day) break;
        wordle::putAnswer(gAnswers, day, w);
        gDailyNext = day + 1;
      }
      (void)more;
      writeFile(kAnswersFile, gAnswers);
      gImported = wordle::lastKnownDay(gAnswers) + 1;
      if (fetched == kMaxDailyFetches && wordle::lastKnownDay(gAnswers) < now) return setStep(Step::Daily, "TODAY'S PUZZLE");
      cleanOldFiles();
      buildDefQueue(gDefMin >= 0 ? gDefMin : defaultMinDay());
      if (gDefQueue.empty()) return setStep(Step::Done, "TAP TO PLAY");
      loadDict();
      setStep(Step::Defs, "EXPLANATIONS");
      return;
    }
    case Step::Defs: {
      const bool full = gDict.size() > kDictMax;
      if (gDefAt >= gDefQueue.size() || gDefFails >= 4 || full) {
        freeDict();
        saveDefIndex();
        char buf[64];
        const int left = static_cast<int>(gDefQueue.size() - std::min(gDefQueue.size(), gDefAt));
        if (full) std::snprintf(buf, sizeof(buf), "%d SAVED. DICTIONARY FULL", gDefsDone);
        else if (gDefFails >= 4) {
          char why[48];
          diagText(why, sizeof(why));
          std::snprintf(buf, sizeof(buf), "%d SAVED. %s", gDefsDone, why);
        } else if (left > 0) std::snprintf(buf, sizeof(buf), "%d SAVED, %d LEFT", gDefsDone, left);
        else std::snprintf(buf, sizeof(buf), "TAP TO PLAY");
        return setStep(Step::Done, buf);
      }
      const int r = fetchDefinition(gDefQueue[gDefAt]);
      if (r < 0) {
        // no answer: try the same day once more, then leave it for a later run
        if (++gDefTries >= 2) {
          gDefTries = 0;
          ++gDefAt;
          ++gDefFails;
        }
      } else {
        gDefFails = 0;
        gDefTries = 0;
        ++gDefAt;
        ++gDefsDone;
        if (gDefsDone % 10 == 0) {
          saveDict();
          saveDefIndex();
        }
      }
      char buf[64];
      std::snprintf(buf, sizeof(buf), "EXPLANATIONS %d OF %d", gDefsDone + 1, static_cast<int>(gDefQueue.size()));
      setStep(Step::Defs, buf);
      return;
    }
    default:
      return;
  }
}

// ---- calendar (archive) ----------------------------------------------------------------------------------------------
struct CalDay {
  uint8_t day = 0;
  bool inArchive = false, played = false, lost = false, finished = false;
};
CalDay gCells[42];
int gCalPlayed = 0;
struct CalLayout {
  int x = 0, y = 0, cell = 0, gap = 0;
  bool valid = false;
} gCal;

void buildCalendar() {
  for (auto& c : gCells) c = CalDay{};
  gCalPlayed = 0;
  const int first = wordle::dayIndex(gCalYear, gCalMonth, 1);
  const int next = gCalMonth == 12 ? wordle::dayIndex(gCalYear + 1, 1, 1) : wordle::dayIndex(gCalYear, gCalMonth + 1, 1);
  // Day 0, 2021-06-19, was a Saturday; cells run Sunday first.
  const int lead = ((first % 7) + 7 + 6) % 7;
  const int newest = newestDay();
  for (int day = first; day < next; ++day) {
    const int i = lead + day - first;
    if (i >= 42) break;
    CalDay& c = gCells[i];
    c.day = static_cast<uint8_t>(day - first + 1);
    char w[wordle::kLetters];
    c.inArchive = day <= newest && wordle::answerFor(gAnswers, day, w);
    if (!c.inArchive) continue;
    const uint8_t r = wordle::resultOf(gResults, day) & 0x7F;
    c.played = r != 0;
    c.finished = finished(r);
    c.lost = r == wordle::kLost;
    if (c.finished) ++gCalPlayed;
  }
}

void showMonthOf(int day) {
  int d = 0;
  wordle::dateOfDay(day, gCalYear, gCalMonth, d);
  buildCalendar();
}

bool canStep(int months) {
  int month = gCalMonth + months, year = gCalYear;
  while (month < 1) month += 12, --year;
  while (month > 12) month -= 12, ++year;
  const int first = wordle::dayIndex(year, month, 1);
  const int next = month == 12 ? wordle::dayIndex(year + 1, 1, 1) : wordle::dayIndex(year, month + 1, 1);
  return next > 0 && first <= newestDay();
}

void stepMonths(int months) {
  if (!canStep(months)) return;
  gCalMonth += months;
  while (gCalMonth < 1) gCalMonth += 12, --gCalYear;
  while (gCalMonth > 12) gCalMonth -= 12, ++gCalYear;
  buildCalendar();
}

// ---- drawing: tiles and keys -----------------------------------------------------------------------------------------
// Right place: solid black. In the word: a heavy border and a dot. Not in the word: grey. Empty: a thin border;
// typed: a firmer one.
void cell(int x, int y, int w, int h, char letter, Mark mark, int font) {
  char text[2] = {letter, '\0'};
  const bool has = letter != '\0';
  const auto ink = [&](const bool black) {
    if (has) textCentre(font, x, y, w, h, text, black);
  };
  switch (mark) {
    case Mark::Empty:
      gfx_rect(x, y, w, h, 1, 1);
      ink(true);
      return;
    case Mark::Typed:
      gfx_rect(x, y, w, h, 2, 1);
      ink(true);
      return;
    case Mark::Absent:
      greyFill(x, y, w, h);
      ink(true);
      return;
    case Mark::Present: {
      gfx_rect(x, y, w, h, 3, 1);
      const int dot = w >= 48 ? 10 : 7;
      gfx_fill_circle(x + w - dot / 2 - 4, y + 4 + dot / 2, dot / 2, 1);
      ink(true);
      return;
    }
    case Mark::Correct:
      gfx_fill_rect(x, y, w, h, 1);
      ink(false);
      return;
  }
}

int rowLen(int row) { return static_cast<int>(std::strlen(kKeyRows[row])); }

Keys keyboardLayout(int top) {
  Keys k;
  k.valid = true;
  k.top = top;
  k.gap = kKeyGap;
  k.keyH = std::min(kKeyH, (sh() - 6 - top - 2 * kKeyGap) / 3);
  const int inner = sw() - 2 * kMargin;
  k.keyW = (inner - 9 * kKeyGap) / 10;
  k.wide = k.keyW * 3 / 2 + kKeyGap / 2;
  for (int row = 0; row < 3; ++row) {
    const int n = rowLen(row);
    const int width = n * k.keyW + (n - 1) * k.gap + (row == 2 ? 2 * (k.wide + k.gap) : 0);
    k.rowLeft[row] = (sw() - width) / 2;
  }
  return k;
}

void keyRect(const Keys& k, int row, int i, int& x, int& y) {
  const int start = k.rowLeft[row] + (row == 2 ? k.wide + k.gap : 0);
  x = start + i * (k.keyW + k.gap);
  y = k.top + row * (k.keyH + k.gap);
}
void enterRect(const Keys& k, int& x, int& y) {
  x = k.rowLeft[2];
  y = k.top + 2 * (k.keyH + k.gap);
}
void eraseRect(const Keys& k, int& x, int& y) {
  int lx = 0, ly = 0;
  keyRect(k, 2, rowLen(2) - 1, lx, ly);
  x = lx + k.keyW + k.gap;
  y = ly;
}

// 0 for a gap, otherwise 'A'-'Z', '\n' (enter) or '\b' (erase)
char keyAt(const Keys& k, int tx, int ty) {
  if (!k.valid) return 0;
  int x = 0, y = 0;
  enterRect(k, x, y);
  if (inside(tx, ty, x, y, k.wide, k.keyH)) return '\n';
  eraseRect(k, x, y);
  if (inside(tx, ty, x, y, k.wide, k.keyH)) return '\b';
  for (int row = 0; row < 3; ++row)
    for (int i = 0; i < rowLen(row); ++i) {
      keyRect(k, row, i, x, y);
      if (inside(tx, ty, x, y, k.keyW, k.keyH)) return kKeyRows[row][i];
    }
  return 0;
}

void tickIcon(int x, int y, int w, int h, bool white) {
  const int cx = x + w / 2, cy = y + h / 2;
  const int on = white ? 0 : 1;
  (void)on;
  // two thick strokes: the short one down, the long one up
  xui_draw_thick_line(cx - 10, cy + 1, cx - 3, cy + 8, 4, white ? 0 : 1);
  xui_draw_thick_line(cx - 3, cy + 8, cx + 11, cy - 9, 4, white ? 0 : 1);
}

void deleteIcon(int x, int y, int w, int h) {
  const int cx = x + w / 2, cy = y + h / 2;
  // a backspace key: pointed at the left, with an X in it
  xui_draw_thick_line(cx - 13, cy, cx - 5, cy - 9, 2, 1);
  xui_draw_thick_line(cx - 5, cy - 9, cx + 13, cy - 9, 2, 1);
  xui_draw_thick_line(cx + 13, cy - 9, cx + 13, cy + 9, 2, 1);
  xui_draw_thick_line(cx + 13, cy + 9, cx - 5, cy + 9, 2, 1);
  xui_draw_thick_line(cx - 13, cy, cx - 5, cy + 9, 2, 1);
  xui_draw_thick_line(cx - 3, cy - 4, cx + 7, cy + 4, 2, 1);
  xui_draw_thick_line(cx + 7, cy - 4, cx - 3, cy + 4, 2, 1);
}

// ---- screens ---------------------------------------------------------------------------------------------------------
void renderGame() {
  gfx_clear(0);
  const int W = sw(), H = sh();
  const bool over = gGame.over();
  char date[16];
  formatDay(gGame.day(), false, date, sizeof(date));
  if (over) {
    char answer[wordle::kLetters + 1] = {};
    for (int i = 0; i < wordle::kLetters; ++i) answer[i] = gGame.answer()[i];
    char result[28];
    if (gGame.status() == wordle::Game::Status::Won) std::snprintf(result, sizeof(result), "%d / %d", gGame.guesses(), wordle::kRows);
    else std::snprintf(result, sizeof(result), "X / %d", wordle::kRows);
    header(answer, result);
  } else {
    header("WORDLE", date);
  }

  const int messageTop = chrome() + kGutter;
  const int gridTop = messageTop + kMessageH + 4;
  if (gMessage) textCentre(XSLATE_FONT_TILE, 0, messageTop, W, kMessageH, gMessage);

  const int gridW = wordle::kLetters * kTile + (wordle::kLetters - 1) * kTileGap;
  const int left = (W - gridW) / 2;
  for (int r = 0; r < wordle::kRows; ++r) {
    for (int c = 0; c < wordle::kLetters; ++c) {
      char letter = '\0';
      Mark mark = Mark::Empty;
      if (r < gGame.guesses()) {
        letter = gGame.guess(r)[c];
        mark = gGame.marks(r)[c];
      } else if (r == gGame.guesses() && !over && c < gGame.typed()) {
        letter = gGame.typing()[c];
        mark = Mark::Typed;
      }
      cell(left + c * (kTile + kTileGap), gridTop + r * (kTile + kTileGap), kTile, kTile, letter, mark, kTileFont);
    }
  }
  const int gridBottom = gridTop + wordle::kRows * kTile + (wordle::kRows - 1) * kTileGap;

  if (over) {
    // The keyboard gives way to how it went and where to go from here.
    const int barW = W - 2 * kMargin;
    const int barY = H - kMargin - kFooterH;
    char verdict[24];
    if (gGame.status() == wordle::Game::Status::Won) std::snprintf(verdict, sizeof(verdict), "SOLVED IN %d", gGame.guesses());
    else std::snprintf(verdict, sizeof(verdict), "NOT SOLVED");
    const int areaTop = gridBottom + kKeysBelowGrid;
    textCentre(kDispFont, 0, areaTop, W, barY - areaTop, verdict);
    const int third = (barW - 2 * kGutter) / 3;
    const bool canNext = nextUnfinished() >= 0;
    pill(kMargin, barY, third, kFooterH, "ARCHIVE", true);
    pill(kMargin + third + kGutter, barY, third, kFooterH, "EXPLAIN", true);
    pill(kMargin + 2 * (third + kGutter), barY, barW - 2 * (third + kGutter), kFooterH, "NEXT", canNext);
    gKeys = Keys{};
    gfx_commit(XSLATE_REFRESH_FAST);
    return;
  }

  gKeys = keyboardLayout(gridBottom + kKeysBelowGrid);
  for (int row = 0; row < 3; ++row) {
    for (int i = 0; i < rowLen(row); ++i) {
      const char letter = kKeyRows[row][i];
      const Mark mark = gGame.key(letter);
      int x = 0, y = 0;
      keyRect(gKeys, row, i, x, y);
      if (mark == Mark::Empty) {
        gfx_rect(x, y, gKeys.keyW, gKeys.keyH, 1, 1);
        char t[2] = {letter, '\0'};
        textCentre(XSLATE_FONT_UI, x, y, gKeys.keyW, gKeys.keyH, t);
      } else {
        cell(x, y, gKeys.keyW, gKeys.keyH, letter, mark, XSLATE_FONT_UI);
      }
    }
  }
  int x = 0, y = 0;
  enterRect(gKeys, x, y);
  if (gGame.typed() == wordle::kLetters) {
    gfx_fill_rounded_rect(x, y, gKeys.wide, gKeys.keyH, 8, 1);
    tickIcon(x, y, gKeys.wide, gKeys.keyH, true);
  } else {
    xui_fill_dither(x, y, gKeys.wide, gKeys.keyH, 0);
    gfx_rounded_rect(x, y, gKeys.wide, gKeys.keyH, 8, 1, 1);
    tickIcon(x, y, gKeys.wide, gKeys.keyH, false);
  }
  eraseRect(gKeys, x, y);
  gfx_rounded_rect(x, y, gKeys.wide, gKeys.keyH, 8, 2, 1);
  deleteIcon(x, y, gKeys.wide, gKeys.keyH);
  gfx_commit(XSLATE_REFRESH_FAST);
}

// The menu's own geometry, shared by the drawing and the tap.
struct MenuGeo {
  int bodyX, bodyY, bodyW, listTop;
};
MenuGeo menuGeo() {
  MenuGeo g;
  g.bodyX = kMargin;
  g.bodyY = chrome() + kGutter * 3;
  g.bodyW = sw() - 2 * kMargin;
  g.listTop = sh() - kMargin - 3 * (kRowHeight + 4);
  return g;
}

bool upToDate() {
  const int day = newestDay();
  return day >= 0 && wordle::lastKnownDay(gAnswers) >= today();
}

void renderMenu() {
  gfx_clear(0);
  header("WORDLE", nullptr);
  const MenuGeo g = menuGeo();
  const int day = newestDay();
  char date[24] = "NONE YET";
  const char* state = "NOT STARTED";
  char stateBuf[24];
  if (day >= 0) {
    formatDay(day, true, date, sizeof(date));
    const uint8_t r = wordle::resultOf(gResults, day) & 0x7F;
    if (r >= 1 && r <= wordle::kRows) {
      std::snprintf(stateBuf, sizeof(stateBuf), "SOLVED IN %d", r);
      state = stateBuf;
    } else if (r == wordle::kLost) {
      state = "NOT SOLVED";
    } else if (r == wordle::kStarted) {
      state = "IN PROGRESS";
    }
  }
  // Today, in the biggest type, is also the way into today's game.
  textLeft(kDispFont, g.bodyX, g.bodyY, 60, date);
  textLeft(XSLATE_FONT_UI, g.bodyX, g.bodyY + 60, 30, state);
  gfx_fill_rect(g.bodyX, g.bodyY + 104, g.bodyW, kRule, 1);

  const wordle::Stats st = wordle::statsFor(gResults, today());
  char stats[64];
  std::snprintf(stats, sizeof(stats), "%d PLAYED   %d WON   STREAK %d", st.played, st.won, st.streak);
  textLeft(XSLATE_FONT_TILE, g.bodyX, g.bodyY + 118, 24, stats);

  // The one piece of decor is the player's own record: how many guesses each win took, 1 to 6, as bars.
  int most = 1;
  for (const int n : st.wins) most = n > most ? n : most;
  const int rowH = 30, chartTop = g.bodyY + 166, labelW = 28, countW = 44;
  const int barMax = g.bodyW - labelW - countW - 16;
  for (int i = 0; i < wordle::kRows; ++i) {
    const int y = chartTop + i * (rowH + 8);
    char label[12];
    std::snprintf(label, sizeof(label), "%d", i + 1);
    textCentre(XSLATE_FONT_UI, g.bodyX, y, labelW, rowH, label);
    const int n = st.wins[i];
    const int w = n == 0 ? 0 : (barMax * n + most - 1) / most;
    const int tx = g.bodyX + labelW + 8;
    gfx_rect(tx, y, barMax, rowH, 1, 1);
    if (w > 0) gfx_fill_rect(tx, y, w, rowH, 1);
    char count[12];
    std::snprintf(count, sizeof(count), "%d", n);
    textCentre(XSLATE_FONT_UI, tx + barMax + 8, y, countW, rowH, count);
  }
  textCentre(XSLATE_FONT_TILE, g.bodyX, chartTop + 6 * (rowH + 8) + 4, g.bodyW, 24, "GUESSES PER WIN");

  const int missing = missingDefs();
  char total[16];
  std::snprintf(total, sizeof(total), "%d", day + 1);
  char left[24];
  std::snprintf(left, sizeof(left), "%d LEFT", missing);
  // Third row: puzzles first, then the latest 60 meanings, then (all there) a way to fetch older ones.
  const char* third = !upToDate() ? "GET PUZZLES" : (missing > 0 ? "GET MEANINGS" : "OLDER MEANINGS");
  const char* thirdValue = !upToDate() ? "WI-FI" : (missing > 0 ? left : "DATE");
  const char* labels[3] = {"HOW TO PLAY", "ARCHIVE", third};
  const char* values[3] = {"", total, thirdValue};
  for (int i = 0; i < 3; ++i) {
    const int y = g.listTop + i * (kRowHeight + 4);
    const bool enabled = !(i == 1 && day < 0);
    gfx_rect(g.bodyX, y, g.bodyW, kRowHeight, enabled ? 2 : 1, 1);
    textLeft(XSLATE_FONT_UI, g.bodyX + kGutter + 4, y, kRowHeight, labels[i]);
    if (values[i][0]) textRight(XSLATE_FONT_TILE, g.bodyX + g.bodyW - kGutter - 4, y, kRowHeight, values[i]);
  }
  gfx_commit(XSLATE_REFRESH_FAST);
}

void renderHowTo() {
  gfx_clear(0);
  header("HOW TO PLAY", nullptr);
  const int x = kMargin, w = sw() - 2 * kMargin;
  int y = chrome() + kGutter;
  const int headH = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_LINE_HEIGHT);
  const int proseH = gfx_font_metric(XSLATE_FONT_TILE, XSLATE_METRIC_LINE_HEIGHT);
  textLeft(XSLATE_FONT_UI, x, y, headH, "SIX GUESSES FOR ONE WORD");
  y += headH + 6;
  xui_draw_wrapped(XSLATE_FONT_TILE, x, y, w, proseH * 2 + 6, "Type a five-letter word and tap the tick. Each letter is then marked.", 1, 0);
  y += proseH * 2 + 24;
  struct Example {
    char letter;
    Mark mark;
    const char* meaning;
  };
  const Example examples[] = {
      {'P', Mark::Correct, "In the word, in this spot"},
      {'L', Mark::Present, "In the word, somewhere else"},
      {'C', Mark::Absent, "Not in the word"},
  };
  for (const Example& e : examples) {
    cell(x, y, kTile, kTile, e.letter, e.mark, kTileFont);
    textLeft(XSLATE_FONT_TILE, x + kTile + 16, y, kTile, e.meaning);
    y += kTile + 16;
  }
  y += 8;
  xui_draw_wrapped(XSLATE_FONT_TILE, x, y, w, proseH * 2 + 6, "A new word every day. Past days are in the archive.", 1, 0);
  gfx_commit(XSLATE_REFRESH_FAST);
}

// Archive geometry: the steppers, the grid and the TODAY pill, derived once for the drawing and the tap.
struct ArchiveGeo {
  int x, w, stepY[2], pillY, gridX, gridY, cell, gap;
};
ArchiveGeo archiveGeo() {
  ArchiveGeo g;
  g.x = kMargin;
  g.w = sw() - 2 * kMargin;
  int y = chrome() + kGutter;
  g.stepY[0] = y;
  y += kRowHeight + 4;
  g.stepY[1] = y;
  y += kRowHeight + 4;
  y += kGutter;
  g.pillY = sh() - kMargin - kPillHeight;
  g.gap = 3;
  g.cell = (g.w - 6 * g.gap) / 7;
  const int blockH = 28 + 6 * g.cell + 5 * g.gap;
  const int availH = g.pillY - y;
  const int top = y + (availH - blockH) / 2;
  g.gridX = g.x;
  g.gridY = top + 28;
  return g;
}

void renderArchive() {
  gfx_clear(0);
  const ArchiveGeo g = archiveGeo();
  char played[24];
  std::snprintf(played, sizeof(played), "%d PLAYED", gCalPlayed);
  header("ARCHIVE", played);

  pill(g.x, g.pillY, g.w, kPillHeight, "TODAY", true);

  char yearText[12];
  std::snprintf(yearText, sizeof(yearText), "%d", gCalYear);
  for (int i = 0; i < 2; ++i) {
    const bool isYear = i == 0;
    const int y = g.stepY[i];
    gfx_rect(g.x, y, g.w, kRowHeight, 1, 1);
    textLeft(XSLATE_FONT_UI, g.x + kGutter, y, kRowHeight, isYear ? "YEAR" : "MONTH");
    const int bw = 52, vw = 150;
    const int right = g.x + g.w - kGutter;
    const int plusX = right - bw, valueX = plusX - 6 - vw, minusX = valueX - 6 - bw;
    textCentre(XSLATE_FONT_UI, valueX, y, vw, kRowHeight, isYear ? yearText : kMonthNames[gCalMonth - 1]);
    const bool canDown = canStep(isYear ? -12 : -1), canUp = canStep(isYear ? 12 : 1);
    pill(minusX, y + 6, bw, kRowHeight - 12, "-", canDown);
    pill(plusX, y + 6, bw, kRowHeight - 12, "+", canUp);
  }

  static const char* kInitials[7] = {"S", "M", "T", "W", "T", "F", "S"};
  for (int c = 0; c < 7; ++c) textCentre(XSLATE_FONT_TILE, g.gridX + c * (g.cell + g.gap), g.gridY - 28, g.cell, 22, kInitials[c]);

  int32_t dt[6] = {};
  int todayCell = -1;
  const int now = today();
  int ty = 0, tm = 0, td = 0;
  wordle::dateOfDay(now, ty, tm, td);
  if (ty == gCalYear && tm == gCalMonth) {
    const int first = wordle::dayIndex(gCalYear, gCalMonth, 1);
    todayCell = ((first % 7) + 7 + 6) % 7 + td - 1;
  }
  (void)dt;

  for (int i = 0; i < 42; ++i) {
    const CalDay& d = gCells[i];
    if (d.day == 0) continue;
    const int x = g.gridX + (i % 7) * (g.cell + g.gap);
    const int y = g.gridY + (i / 7) * (g.cell + g.gap);
    if (d.inArchive) gfx_rect(x, y, g.cell, g.cell, 1, 1);
    if (i == todayCell) gfx_rect(x, y, g.cell, g.cell, 4, 1);
    char label[8];
    std::snprintf(label, sizeof(label), "%d", d.day);
    if (d.inArchive) textCentre(XSLATE_FONT_TILE, x, y + 6, g.cell, 22, label);
    else greyText(XSLATE_FONT_TILE, x, y + 6, g.cell, 22, label);
    if (d.played) {
      const int top = y + 6 + 22 + 8;
      const int room = y + g.cell - 5 - top;
      const int mark = std::min(room, g.cell / 2);
      const int mx = x + (g.cell - mark) / 2, my = top + (room - mark) / 2;
      if (d.lost) {
        const int inset = mark / 5;
        thick(mx + inset, my + inset, mx + mark - inset, my + mark - inset, 3);
        thick(mx + mark - inset, my + inset, mx + inset, my + mark - inset, 3);
      } else if (!d.finished) {
        gfx_rounded_rect(mx + 3, my + 3, mark - 6, mark - 6, (mark - 6) / 2, 1, 1);
      } else {
        sparkle(mx + mark / 2, my + mark / 2, mark / 2);
      }
    }
  }
  gfx_commit(XSLATE_REFRESH_FAST);
}

void renderImport() {
  gfx_clear(0);
  const bool done = gStep == Step::Done;
  const bool failed = gStep == Step::Failed;
  header(gJob == Job::OneExplanation ? "EXPLAIN" : "GET PUZZLES", nullptr);
  const int x = kMargin, w = sw() - 2 * kMargin;
  const int pillY = sh() - kMargin - kPillHeight;
  pill(x, pillY, w, kPillHeight, done ? (gJob == Job::OneExplanation ? "READ" : "PLAY") : (failed ? "BACK" : "CANCEL"), true);

  const int bodyTop = chrome() + kGutter * 2;
  const int bodyH = pillY - bodyTop;
  const int panelH = 190;
  const int py = bodyTop + (bodyH - panelH) / 2 - kGutter;
  const int ink = done ? 0 : 1;  // text colour on the panel
  if (done) gfx_fill_rect(x, py, w, panelH, 1);
  else gfx_rect(x, py, w, panelH, 4, 1);

  if (done || failed) {
    char hero[16];
    if (gJob == Job::OneExplanation) std::snprintf(hero, sizeof(hero), "%s", failed ? "--" : (gImported ? "OK" : "NONE"));
    else std::snprintf(hero, sizeof(hero), "%d", gImported);
    textCentre(kDispFont, x, py + 28, w, 52, failed ? "--" : hero, ink == 1);
  } else {
    xui_draw_wrapped(XSLATE_FONT_UI, x + kGutter, py + 14, w - 2 * kGutter, 70,
                     gStep == Step::Defs ? "SAVING THE MEANING OF EACH WORD. THE SCREEN WILL SIT STILL."
                                         : "THIS TAKES A MINUTE. THE SCREEN WILL SIT STILL.",
                     ink, 1);
  }
  // the doubled line, the header band's own motif
  gfx_fill_rect(x + 70, py + 96, w - 140, kRule, ink);
  gfx_fill_rect(x + 70, py + 104, w - 140, 1, ink);
  char caption[64];
  if (done && gJob == Job::Puzzles) std::snprintf(caption, sizeof(caption), "PUZZLES ON THE CARD");
  else std::snprintf(caption, sizeof(caption), "%s", gDetail);
  xui_draw_wrapped(XSLATE_FONT_UI, x + kGutter, py + 124, w - 2 * kGutter, 60, caption, ink, 1);
  if (failed && std::strcmp(gDetail, kNoWifi) == 0) {
    const int hy = py + panelH + 14;
    xui_draw_wrapped(XSLATE_FONT_UI, x, hy, w, pillY - hy - 12, kNoWifiHelp, 1, 1);
  }
  if (done && gJob == Job::Puzzles && gDetail[0] && std::strcmp(gDetail, "TAP TO PLAY") != 0) {
    xui_draw_wrapped(XSLATE_FONT_TILE, x, py + panelH + 14, w, 60, gDetail, 1, 1);
  }
  gfx_commit(XSLATE_REFRESH_FAST);
  gShown = true;
}

// ---- OLDER MEANINGS: pick how far back to fetch ----------------------------------------------------------------------
void pickStep(int row, int dir) {
  int y = 0, m = 0, d = 0;
  wordle::dateOfDay(gPickDay, y, m, d);
  int day = gPickDay;
  if (row == 0) day = wordle::dayIndex(y + dir, m, std::min(d, 28));
  else if (row == 1) {
    int mm = m + dir, yy = y;
    if (mm < 1) mm = 12, --yy;
    if (mm > 12) mm = 1, ++yy;
    day = wordle::dayIndex(yy, mm, std::min(d, 28));
  } else day = gPickDay + dir;
  gPickDay = std::max(0, std::min(day, newestDay()));
}

void renderSince() {
  gfx_clear(0);
  header("OLDER MEANINGS", nullptr);
  int y0 = 0, m0 = 0, d0 = 0;
  wordle::dateOfDay(gPickDay, y0, m0, d0);
  const int x = kMargin, w = sw() - 2 * kMargin;
  int y = chrome() + kGutter;
  textLeft(XSLATE_FONT_UI, x, y, 30, "SAVE MEANINGS BACK TO");
  y += 40;
  const char* names[3] = {"YEAR", "MONTH", "DAY"};
  char vals[3][16];
  std::snprintf(vals[0], sizeof(vals[0]), "%d", y0);
  std::snprintf(vals[1], sizeof(vals[1]), "%s", kMonths[m0 - 1]);
  std::snprintf(vals[2], sizeof(vals[2]), "%d", d0);
  for (int i = 0; i < 3; ++i) {
    const int ry = y + i * (kRowHeight + 4);
    gfx_rect(x, ry, w, kRowHeight, 1, 1);
    textLeft(XSLATE_FONT_UI, x + kGutter, ry, kRowHeight, names[i]);
    const int bw = 52, vw = 130;
    const int plusX = x + w - kGutter - bw, valueX = plusX - 6 - vw, minusX = valueX - 6 - bw;
    textCentre(XSLATE_FONT_UI, valueX, ry, vw, kRowHeight, vals[i]);
    pill(minusX, ry + 6, bw, kRowHeight - 12, "-", gPickDay > 0);
    pill(plusX, ry + 6, bw, kRowHeight - 12, "+", gPickDay < newestDay());
  }
  y += 3 * (kRowHeight + 4) + 20;
  const int count = missingSince(gPickDay);
  char line[64];
  std::snprintf(line, sizeof(line), "%d MEANINGS TO DOWNLOAD", count);
  textCentre(XSLATE_FONT_UI, x, y, w, 36, line);
  y += 44;
  xui_draw_wrapped(XSLATE_FONT_TILE, x, y, w, 70, "Newest first. You can cancel at any time and what is saved stays.", 1, 1);
  const int barY = sh() - kMargin - kFooterH;
  const int half = (w - kGutter) / 2;
  pill(x, barY, half, kFooterH, "BACK", true);
  pill(x + half + kGutter, barY, w - half - kGutter, kFooterH, "DOWNLOAD", count > 0, true);
  gfx_commit(XSLATE_REFRESH_FAST);
}

void handleSinceTap(int tx, int ty) {
  const int x = kMargin, w = sw() - 2 * kMargin;
  const int y = chrome() + kGutter + 40;
  for (int i = 0; i < 3; ++i) {
    const int ry = y + i * (kRowHeight + 4);
    const int bw = 52, vw = 130;
    const int plusX = x + w - kGutter - bw, valueX = plusX - 6 - vw, minusX = valueX - 6 - bw;
    if (inside(tx, ty, minusX, ry + 6, bw, kRowHeight - 12)) pickStep(i, -1);
    else if (inside(tx, ty, plusX, ry + 6, bw, kRowHeight - 12)) pickStep(i, 1);
  }
  const int barY = sh() - kMargin - kFooterH;
  const int half = (w - kGutter) / 2;
  if (!inside(tx, ty, x, barY, w, kFooterH)) return;
  if (tx < x + half) {
    gView = View::Menu;
  } else if (missingSince(gPickDay) > 0) {
    gDefMinOverride = gPickDay;
    beginImport(Job::Puzzles, View::Menu);
  }
}

// Word-wraps `text` ('\n' = line break) to `w` pixels in `font`.
std::vector<std::string> wrapText(int font, int w, const std::string& text) {
  std::vector<std::string> lines;
  size_t i = 0;
  while (i <= text.size()) {
    size_t e = text.find('\n', i);
    if (e == std::string::npos) e = text.size();
    const std::string para = text.substr(i, e - i);
    std::string cur;
    size_t k = 0;
    while (k < para.size()) {
      size_t sp = para.find(' ', k);
      if (sp == std::string::npos) sp = para.size();
      const std::string word = para.substr(k, sp - k);
      const std::string tryLine = cur.empty() ? word : cur + " " + word;
      if (!cur.empty() && gfx_text_w(font, tryLine.c_str()) > w) {
        lines.push_back(cur);
        cur = word;
      } else {
        cur = tryLine;
      }
      k = sp + 1;
    }
    lines.push_back(cur);
    i = e + 1;
  }
  return lines;
}

void renderExplain() {
  gfx_clear(0);
  char date[24];
  formatDay(gExplainDay, true, date, sizeof(date));
  header("EXPLAIN", nullptr);
  const int x = kMargin, w = sw() - 2 * kMargin;
  char word[wordle::kLetters + 1] = {};
  wordle::answerFor(gAnswers, gExplainDay, word);
  int y = chrome() + kGutter * 2;
  textCentre(XSLATE_FONT_HUGE, x, y, w, 110, word);
  y += 118;
  textCentre(XSLATE_FONT_TILE, x, y, w, 24, date);
  y += 36;
  gfx_fill_rect(x, y, w, kRule, 1);
  y += kRule + 20;

  const int barY = sh() - kMargin - kFooterH;
  std::string text;
  bool have = false;
  if (defMark(gExplainDay) == '1') {
    loadDict();
    have = dictFind(gExplainDay, text);
    freeDict();
  }
  const bool none = !have && defMark(gExplainDay) == '2';
  gExpState = have ? 1 : (none ? 2 : 0);
  if (gExpDayShown != gExplainDay) {
    gExpDayShown = gExplainDay;
    gExpPage = 0;
  }
  gExpPages = 1;
  if (have) {
    const int areaH = barY - y - 48;
    int font = XSLATE_FONT_UI;
    std::vector<std::string> lines = wrapText(font, w, text);
    int lineH = std::max(22, gfx_font_metric(font, XSLATE_METRIC_INK_HEIGHT) + 10);
    if (static_cast<int>(lines.size()) * lineH > areaH) {
      font = XSLATE_FONT_TILE;
      lines = wrapText(font, w, text);
      lineH = std::max(22, gfx_font_metric(font, XSLATE_METRIC_INK_HEIGHT) + 10);
    }
    const int perPage = std::max(1, areaH / lineH);
    gExpPages = (static_cast<int>(lines.size()) + perPage - 1) / perPage;
    if (gExpPage >= gExpPages) gExpPage = 0;
    for (int i = 0; i < perPage; ++i) {
      const size_t idx = static_cast<size_t>(gExpPage * perPage + i);
      if (idx >= lines.size()) break;
      if (!lines[idx].empty()) gfx_draw_caps_centered(font, x, y + i * lineH, lineH, lines[idx].c_str(), 1);
    }
    textCentre(XSLATE_FONT_TILE, x, barY - 38, w, 22, "SAVED ON THE CARD  -  DICTIONARYAPI.DEV");
  } else if (none) {
    xui_draw_wrapped(XSLATE_FONT_UI, x, y, w, barY - y - 20, "THE DICTIONARY HAS NO ENTRY FOR THIS WORD.", 1, 1);
  } else {
    xui_draw_wrapped(XSLATE_FONT_UI, x, y, w, barY - y - 20,
                     "NO MEANING SAVED YET. DOWNLOAD IT NOW, OR USE GET MEANINGS ON THE MENU.", 1, 1);
  }
  const bool canDownload = !have && !none;
  if (canDownload) {
    const int half = (w - kGutter) / 2;
    pill(x, barY, half, kFooterH, "BACK", true);
    pill(x + half + kGutter, barY, w - half - kGutter, kFooterH, "DOWNLOAD", true, true);
  } else if (gExpPages > 1) {
    const int half = (w - kGutter) / 2;
    char label[24];
    std::snprintf(label, sizeof(label), "%s %d/%d", gExpPage + 1 < gExpPages ? "MORE" : "TOP", gExpPage + 1, gExpPages);
    pill(x, barY, half, kFooterH, "BACK", true);
    pill(x + half + kGutter, barY, w - half - kGutter, kFooterH, label, true, true);
  } else {
    pill(x, barY, w, kFooterH, "BACK", true);
  }
  gfx_commit(XSLATE_REFRESH_FAST);
}

// ---- input -----------------------------------------------------------------------------------------------------------
void goMenu() {
  gView = View::Menu;
  gMessage = nullptr;
  sys_request_update();
}

void handleMenuTap(int tx, int ty) {
  const MenuGeo g = menuGeo();
  const int day = newestDay();
  if (day >= 0 && inside(tx, ty, g.bodyX, g.bodyY, g.bodyW, 96)) {
    openDay(day);
    return;
  }
  for (int i = 0; i < 3; ++i) {
    if (!inside(tx, ty, g.bodyX, g.listTop + i * (kRowHeight + 4), g.bodyW, kRowHeight)) continue;
    if (i == 0) gView = View::HowTo;
    else if (i == 1 && day >= 0) {
      showMonthOf(day);
      gView = View::Archive;
    } else if (i == 2 && day >= 0 && (!upToDate() || missingDefs() > 0)) {
      beginImport(Job::Puzzles, View::Menu);
    } else if (i == 2 && day < 0) {
      beginImport(Job::Puzzles, View::Menu);
    } else if (i == 2) {
      gPickDay = std::max(0, defaultMinDay() - 60);
      gView = View::Since;
    }
    return;
  }
}

void handleGameTap(int tx, int ty) {
  if (gGame.over()) {
    const int barW = sw() - 2 * kMargin;
    const int barY = sh() - kMargin - kFooterH;
    const int third = (barW - 2 * kGutter) / 3;
    if (!inside(tx, ty, kMargin, barY, barW, kFooterH)) return;
    if (tx < kMargin + third) {
      showMonthOf(gGame.day());
      gView = View::Archive;
    } else if (tx < kMargin + 2 * third + kGutter) {
      gExplainDay = gGame.day();
      gView = View::Explain;
    } else {
      const int next = nextUnfinished();
      if (next >= 0) openDay(next);
    }
    return;
  }
  const char key = keyAt(gKeys, tx, ty);
  if (key == 0) return;
  gMessage = nullptr;
  if (key == '\n') submit();
  else if (key == '\b') gGame.erase();
  else gGame.type(key);
}

void handleArchiveTap(int tx, int ty) {
  const ArchiveGeo g = archiveGeo();
  if (inside(tx, ty, g.x, g.pillY, g.w, kPillHeight)) {
    showMonthOf(newestDay());
    return;
  }
  for (int i = 0; i < 2; ++i) {
    const int y = g.stepY[i];
    const int bw = 52, vw = 150;
    const int right = g.x + g.w - kGutter;
    const int plusX = right - bw, minusX = plusX - 6 - vw - 6 - bw;
    if (inside(tx, ty, minusX, y + 6, bw, kRowHeight - 12)) stepMonths(i == 0 ? -12 : -1);
    else if (inside(tx, ty, plusX, y + 6, bw, kRowHeight - 12)) stepMonths(i == 0 ? 12 : 1);
  }
  // one region for the month, resolved against the numbers that drew it
  const int step = g.cell + g.gap;
  const int dx = tx - g.gridX, dy = ty - g.gridY;
  if (dx < 0 || dy < 0) return;
  const int col = dx / step, row = dy / step;
  if (col >= 7 || row >= 6 || dx % step >= g.cell || dy % step >= g.cell) return;
  const CalDay& d = gCells[row * 7 + col];
  if (d.day == 0 || !d.inArchive) return;
  openDay(wordle::dayIndex(gCalYear, gCalMonth, d.day));
}

void handleImportTap() {
  if (gStep == Step::Done || gStep == Step::Failed) {
    if (gStep == Step::Done && gJob == Job::OneExplanation) gView = View::Explain;
    else gView = gAfterImport;
    if (gView == View::Menu && gStep == Step::Done && newestDay() >= 0 && gJob == Job::Puzzles) {
      // the puzzles are there: stay on the menu, whose date is now today's
    }
    sys_request_update();
  }
}

void handleExplainTap(int tx, int ty) {
  const int w = sw() - 2 * kMargin;
  const int barY = sh() - kMargin - kFooterH;
  if (!inside(tx, ty, kMargin, barY, w, kFooterH)) return;
  const int half = (w - kGutter) / 2;
  if (gExpState == 0 && tx >= kMargin + half + kGutter) {
    beginImport(Job::OneExplanation, View::Explain);
    return;
  }
  if (gExpState == 1 && gExpPages > 1 && tx >= kMargin + half + kGutter) {
    gExpPage = (gExpPage + 1) % gExpPages;
    return;
  }
  gExpDayShown = -2;
  gView = View::Game;
}

}  // namespace

extern "C" {

XSLATE_EXPORT(app_init) void app_init(void) {
  readFileStr(kAnswersFile, gAnswers);
  readFileStr(kResultsFile, gResults);
  readFileStr(kGamesFile, gGames);
  if (fs_file_size(kDictFile) < 0) {
    // The old per-day files are cleared at the next download.
    gNeedClean = true;
    gDefIndex = "B";
  } else {
    readFileStr(kDefIndexFile, gDefIndex);
    if (gDefIndex.empty() || gDefIndex[0] != 'B') gDefIndex = "B";
  }
  gView = View::Menu;
}

XSLATE_EXPORT(app_loop) void app_loop(void) {
  if (gView == View::Import) {
    const bool working = gStep != Step::Done && gStep != Step::Failed;
    if (working) {
      // Back, the menu button, an edge swipe or the CANCEL pill all stop it. A step that is already on the wire
      // finishes first, so hold the press for a moment.
      int32_t cx = 0, cy = 0;
      const bool tapped = input_was_tapped(&cx, &cy);
      if (input_was_released(XSLATE_BTN_BACK) || input_was_released(XSLATE_BTN_CONFIRM) || input_was_swipe() != 0 ||
          (tapped && cy >= sh() - kMargin - kPillHeight)) {
        cancelImport();
        return;
      }
      importLoop();
      return;
    }
  }

  if (input_was_released(XSLATE_BTN_BACK)) {
    switch (gView) {
      case View::Menu:
        sys_leave();
        return;
      case View::Game:
        saveGame();
        goMenu();
        return;
      case View::Explain:
        gView = View::Game;
        sys_request_update();
        return;
      case View::Import:
        handleImportTap();
        return;
      default:
        goMenu();
        return;
    }
  }

  int32_t tx = 0, ty = 0;
  if (!input_was_tapped(&tx, &ty)) return;
  switch (gView) {
    case View::Menu: handleMenuTap(tx, ty); break;
    case View::Game: handleGameTap(tx, ty); break;
    case View::Archive: handleArchiveTap(tx, ty); break;
    case View::HowTo: gView = View::Menu; break;
    case View::Import: handleImportTap(); break;
    case View::Explain: handleExplainTap(tx, ty); break;
    case View::Since: handleSinceTap(tx, ty); break;
  }
  sys_request_update();
}

XSLATE_EXPORT(app_render) void app_render(void) {
  switch (gView) {
    case View::Menu: renderMenu(); break;
    case View::Game: renderGame(); break;
    case View::Archive: renderArchive(); break;
    case View::HowTo: renderHowTo(); break;
    case View::Import: renderImport(); break;
    case View::Explain: renderExplain(); break;
    case View::Since: renderSince(); break;
  }
}

XSLATE_EXPORT(app_on_exit) void app_on_exit(void) {
  // Nothing to write: every guess is saved the moment it is made. Writing here ran while the device was going to
  // sleep, with the card already being shut down.
}

}  // extern "C"
