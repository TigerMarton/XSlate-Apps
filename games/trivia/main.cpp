#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_ui.h"

namespace {

enum class Screen : uint8_t { Menu, Play, Summary, Sync, HowTo };

struct Question {
  char category[32];
  char prompt[192];
  char choices[4][64];
  uint8_t correctIdx;
};

struct SaveStats {
  uint32_t magic;
  int32_t played;
  int32_t correct;
  int32_t bestRound;
  int32_t bestStreak;
  uint8_t catFilter;   // 0=Any, 1=General, 2=Science, 3=History, 4=Geo, 5=Film
  uint8_t diffFilter;  // 0=Any, 1=Easy, 2=Medium, 3=Hard
  uint8_t quizmaster;  // 0=Multiple Choice, 1=Quizmaster (Reveal)
  uint8_t pad;
};

static constexpr uint32_t kSaveMagic = 0x54525632u;  // "TRV2"
static constexpr const char* kPackFile = "trivia_pack.bin";
static constexpr const char* kStatsFile = "trivia_v2.sav";
static constexpr int kRoundLen = 10;

static const char* kCatNames[6] = {"ANY", "GENERAL", "SCIENCE", "HISTORY", "GEOGRAPHY", "FILM & TV"};
static const int kCatIds[6] = {0, 9, 17, 23, 22, 11};
static const char* kDiffNames[4] = {"ANY", "EASY", "MEDIUM", "HARD"};
static const char* kDiffParams[4] = {"", "easy", "medium", "hard"};

static Screen gScreen = Screen::Menu;
static std::vector<Question> gBank;
static std::vector<int> gRoundOrder;
static int gRoundPos = 0;
static int gRoundScore = 0;
static int gStreak = 0;
static int gPicked = -1;  // -1=unanswered, 0..3=choice, 4=revealed in quizmaster
static int gSyncStep = 0;  // 0=idle, 1=wait_wifi, 2=fetching
static bool gSyncRendered = false;
static char gSyncStatus[128] = "TAP FETCH LIVE PACK TO DOWNLOAD 30 FRESH QUESTIONS FROM OPENTDB.";
static uint32_t gRng = 0x54524956u;
static SaveStats gSave = {kSaveMagic, 0, 0, 0, 0, 0, 0, 0, 0};

static uint32_t rngNext() {
  uint32_t x = gRng;
  x ^= x << 13; x ^= x >> 17; x ^= x << 5;
  gRng = x ? x : 0x9E3779B9u;
  return gRng;
}

static void toUpperClean(char* dst, size_t cap, const std::string& src) {
  size_t w = 0;
  for (size_t i = 0; i < src.size() && w + 1 < cap; ++i) {
    if (src[i] == '&') {
      if (src.compare(i, 6, "&quot;") == 0) { dst[w++] = '"'; i += 5; continue; }
      if (src.compare(i, 6, "&#039;") == 0) { dst[w++] = '\''; i += 5; continue; }
      if (src.compare(i, 5, "&amp;") == 0) { dst[w++] = '&'; i += 4; continue; }
      if (src.compare(i, 4, "&lt;") == 0) { dst[w++] = '<'; i += 3; continue; }
      if (src.compare(i, 4, "&gt;") == 0) { dst[w++] = '>'; i += 3; continue; }
      if (src.compare(i, 7, "&rsquo;") == 0 || src.compare(i, 7, "&lsquo;") == 0) { dst[w++] = '\''; i += 6; continue; }
      if (src.compare(i, 7, "&ldquo;") == 0 || src.compare(i, 7, "&rdquo;") == 0) { dst[w++] = '"'; i += 6; continue; }
      if (src.compare(i, 7, "&ndash;") == 0 || src.compare(i, 7, "&mdash;") == 0) { dst[w++] = '-'; i += 6; continue; }
    }
    unsigned char c = (unsigned char)src[i];
    dst[w++] = (c >= 32 && c < 127) ? (char)std::toupper(c) : ' ';
  }
  dst[w] = '\0';
}

static Question makeQ(const char* cat, const char* q, const char* right, const char* w1, const char* w2, const char* w3) {
  Question out{};
  toUpperClean(out.category, sizeof(out.category), cat);
  toUpperClean(out.prompt, sizeof(out.prompt), q);
  const char* raw[4] = {right, w1, w2, w3};
  int perm[4] = {0, 1, 2, 3};
  for (int i = 3; i > 0; --i) {
    int j = (int)(rngNext() % (uint32_t)(i + 1));
    std::swap(perm[i], perm[j]);
  }
  for (int i = 0; i < 4; ++i) {
    toUpperClean(out.choices[i], sizeof(out.choices[i]), raw[perm[i]]);
    if (perm[i] == 0) out.correctIdx = (uint8_t)i;
  }
  return out;
}

static void loadBuiltins() {
  gBank.clear();
  gBank.push_back(makeQ("SCIENCE", "WHICH PLANET HAS THE MOST KNOWN MOONS IN OUR SOLAR SYSTEM?", "SATURN", "JUPITER", "URANUS", "NEPTUNE"));
  gBank.push_back(makeQ("SCIENCE", "WHAT IS THE CHEMICAL SYMBOL FOR TUNGSTEN?", "W", "TU", "TG", "WN"));
  gBank.push_back(makeQ("SCIENCE", "AT WHAT TEMPERATURE ARE CELSIUS AND FAHRENHEIT EQUAL?", "-40 DEGREES", "0 DEGREES", "-32 DEGREES", "-273 DEGREES"));
  gBank.push_back(makeQ("SCIENCE", "WHICH VITAMIN IS PRODUCED WHEN HUMAN SKIN IS EXPOSED TO SUNLIGHT?", "VITAMIN D", "VITAMIN C", "VITAMIN A", "VITAMIN K"));
  gBank.push_back(makeQ("HISTORY", "IN WHICH YEAR DID THE BERLIN WALL FALL?", "1989", "1985", "1991", "1987"));
  gBank.push_back(makeQ("HISTORY", "WHO WAS THE FIRST WOMAN TO WIN A NOBEL PRIZE?", "MARIE CURIE", "ROSALIND FRANKLIN", "ADA LOVELACE", "JANE ADDAMS"));
  gBank.push_back(makeQ("HISTORY", "WHICH ANCIENT WONDER STOOD IN THE HARBOR OF ALEXANDRIA?", "THE LIGHTHOUSE", "THE COLOSSUS", "HANGING GARDENS", "TEMPLE OF ARTEMIS"));
  gBank.push_back(makeQ("HISTORY", "THE MAGNA CARTA WAS SIGNED IN ENGLAND IN WHICH YEAR?", "1215", "1066", "1492", "1348"));
  gBank.push_back(makeQ("GEOGRAPHY", "WHICH COUNTRY HAS THE LONGEST COASTLINE IN THE WORLD?", "CANADA", "RUSSIA", "INDONESIA", "AUSTRALIA"));
  gBank.push_back(makeQ("GEOGRAPHY", "WHAT IS THE CAPITAL CITY OF AUSTRALIA?", "CANBERRA", "SYDNEY", "MELBOURNE", "PERTH"));
  gBank.push_back(makeQ("GEOGRAPHY", "WHICH RIVER FLOWS THROUGH CAIRO?", "NILE", "TIGRIS", "EUPHRATES", "CONGO"));
  gBank.push_back(makeQ("GEOGRAPHY", "WHICH DESERT COVERS MUCH OF NORTHERN CHILE?", "ATACAMA", "PATAGONIAN", "SONORAN", "KALAHARI"));
  gBank.push_back(makeQ("GENERAL", "HOW MANY SQUARES ARE ON A STANDARD CHESSBOARD?", "64", "49", "81", "100"));
  gBank.push_back(makeQ("GENERAL", "WHICH INSTRUMENT HAS 88 KEYS ON A STANDARD FULL-SIZE MODEL?", "PIANO", "HARPSICHORD", "ACCORDION", "CELESTA"));
  gBank.push_back(makeQ("GENERAL", "IN MORSE CODE, WHAT LETTER IS REPRESENTED BY THREE DOTS?", "S", "O", "E", "H"));
  gBank.push_back(makeQ("FILM & TV", "WHO DIRECTED THE 1993 FILM JURASSIC PARK?", "STEVEN SPIELBERG", "JAMES CAMERON", "GEORGE LUCAS", "RIDLEY SCOTT"));
  gBank.push_back(makeQ("FILM & TV", "WHAT WAS THE FIRST FEATURE-LENGTH ANIMATED FILM BY PIXAR?", "TOY STORY", "A BUG'S LIFE", "MONSTERS INC.", "FINDING NEMO"));
  gBank.push_back(makeQ("SCIENCE", "WHAT IS THE HARDEST NATURAL MINERAL ON THE MOHS SCALE?", "DIAMOND", "CORUNDUM", "TOPAZ", "QUARTZ"));
  gBank.push_back(makeQ("GEOGRAPHY", "MOUNT KILIMANJARO IS LOCATED IN WHICH AFRICAN COUNTRY?", "TANZANIA", "KENYA", "ETHIOPIA", "UGANDA"));
  gBank.push_back(makeQ("HISTORY", "WHICH SHIP FAMOUSLY SANK ON ITS MAIDEN VOYAGE IN APRIL 1912?", "RMS TITANIC", "RMS LUSITANIA", "HMHS BRITANNIC", "SS ANDREA DORIA"));
}

static void saveStats() { fs_write(kStatsFile, &gSave, (int32_t)sizeof(gSave)); }

static void loadAll() {
  SaveStats tmp{};
  if (fs_read(kStatsFile, &tmp, (int32_t)sizeof(tmp)) == (int32_t)sizeof(tmp) && tmp.magic == kSaveMagic) {
    gSave = tmp;
    if (gSave.catFilter >= 6) gSave.catFilter = 0;
    if (gSave.diffFilter >= 4) gSave.diffFilter = 0;
  }
  loadBuiltins();
  int32_t sz = fs_file_size(kPackFile);
  if (sz >= (int32_t)sizeof(Question) && sz <= 400000) {
    int n = sz / (int)sizeof(Question);
    std::vector<Question> loaded((size_t)n);
    if (fs_read(kPackFile, loaded.data(), n * (int32_t)sizeof(Question)) == n * (int32_t)sizeof(Question)) {
      gBank = std::move(loaded);
    }
  }
}

static bool readJsonStr(const std::string& s, size_t& pos, std::string& out) {
  out.clear();
  while (pos < s.size() && s[pos] != '"') ++pos;
  if (pos >= s.size()) return false;
  ++pos;
  while (pos < s.size()) {
    char c = s[pos++];
    if (c == '\\' && pos < s.size()) {
      char e = s[pos++];
      if (e == '"' || e == '\\' || e == '/') out.push_back(e);
      else out.push_back(' ');
    } else if (c == '"') {
      return true;
    } else {
      out.push_back(c);
    }
  }
  return false;
}

static bool fetchOpenTdb() {
  char url[160];
  int pos = std::snprintf(url, sizeof(url), "https://opentdb.com/api.php?amount=30&type=multiple");
  if (gSave.catFilter > 0 && gSave.catFilter < 6) {
    pos += std::snprintf(url + pos, sizeof(url) - (size_t)pos, "&category=%d", kCatIds[gSave.catFilter]);
  }
  if (gSave.diffFilter > 0 && gSave.diffFilter < 4) {
    std::snprintf(url + pos, sizeof(url) - (size_t)pos, "&difficulty=%s", kDiffParams[gSave.diffFilter]);
  }

  static char buf[32000];
  int32_t n = net_http_get(url, buf, (int32_t)sizeof(buf));
  if (n <= 40) return false;
  std::string raw(buf, (size_t)n);

  std::vector<Question> parsed;
  size_t p = 0;
  while (p < raw.size()) {
    size_t cPos = raw.find("\"category\":", p);
    if (cPos == std::string::npos) break;
    p = cPos + 11;
    std::string cat, q, ans, w1, w2, w3;
    if (!readJsonStr(raw, p, cat)) break;
    size_t qPos = raw.find("\"question\":", p);
    if (qPos == std::string::npos) break;
    p = qPos + 11;
    if (!readJsonStr(raw, p, q)) break;
    size_t aPos = raw.find("\"correct_answer\":", p);
    if (aPos == std::string::npos) break;
    p = aPos + 17;
    if (!readJsonStr(raw, p, ans)) break;
    size_t iPos = raw.find("\"incorrect_answers\":", p);
    if (iPos == std::string::npos) break;
    p = iPos + 20;
    if (!readJsonStr(raw, p, w1) || !readJsonStr(raw, p, w2) || !readJsonStr(raw, p, w3)) break;
    parsed.push_back(makeQ(cat.c_str(), q.c_str(), ans.c_str(), w1.c_str(), w2.c_str(), w3.c_str()));
  }
  if (parsed.empty()) return false;
  gBank = std::move(parsed);
  fs_write(kPackFile, gBank.data(), (int32_t)(gBank.size() * sizeof(Question)));
  return true;
}

static void startRound() {
  gRoundOrder.clear();
  for (int i = 0; i < (int)gBank.size(); ++i) gRoundOrder.push_back(i);
  for (int i = (int)gRoundOrder.size() - 1; i > 0; --i) {
    int j = (int)(rngNext() % (uint32_t)(i + 1));
    std::swap(gRoundOrder[(size_t)i], gRoundOrder[(size_t)j]);
  }
  if ((int)gRoundOrder.size() > kRoundLen) gRoundOrder.resize(kRoundLen);
  gRoundPos = 0;
  gRoundScore = 0;
  gStreak = 0;
  gPicked = -1;
  gScreen = Screen::Play;
}

// ---- Screens ----

static void renderMenu() {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  gfx_clear(0);
  gfx_header_band("TRIVIA");

  char sub[72];
  std::snprintf(sub, sizeof(sub), "BANK: %u QS  |  BEST: %d/%d  |  STREAK: %d", (unsigned)gBank.size(),
                (int)gSave.bestRound, kRoundLen, (int)gSave.bestStreak);
  xui_draw_fitted_centered(XSLATE_FONT_TILE, m, top + 6, full, 24, sub, 1);
  gfx_fill_rect(m, top + 34, full, 2, 1);

  char modeLbl[40], catLbl[40], diffLbl[40];
  std::snprintf(modeLbl, sizeof(modeLbl), "MODE: %s", gSave.quizmaster ? "QUIZMASTER" : "MULTIPLE CHOICE");
  std::snprintf(catLbl, sizeof(catLbl), "CATEGORY: %s", kCatNames[gSave.catFilter]);
  std::snprintf(diffLbl, sizeof(diffLbl), "DIFFICULTY: %s", kDiffNames[gSave.diffFilter]);

  int32_t rowH = 56, gap = 10, y = top + 48;
  xui_draw_button(m, y, full, rowH, "PLAY ROUND (10 QS)", 1, XSLATE_FONT_UI);
  y += rowH + gap;
  xui_draw_button(m, y, full, rowH, modeLbl, 0, XSLATE_FONT_UI);
  y += rowH + gap;
  xui_draw_button(m, y, full, rowH, catLbl, 0, XSLATE_FONT_UI);
  y += rowH + gap;
  xui_draw_button(m, y, full, rowH, diffLbl, 0, XSLATE_FONT_UI);
  y += rowH + gap;
  xui_draw_button(m, y, full, rowH, "FETCH LIVE QUESTIONS", 0, XSLATE_FONT_UI);
  y += rowH + gap;
  xui_draw_button(m, y, full, rowH, "HOW TO PLAY", 0, XSLATE_FONT_UI);

  xui_draw_button(m, sh - m - 50, full, 50, "EXIT", 0, XSLATE_FONT_UI);
  gfx_commit(XSLATE_REFRESH_FAST);
}

static void renderPlay() {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  gfx_clear(0);
  char hdr[40];
  std::snprintf(hdr, sizeof(hdr), "Q %d/%u   SCORE: %d", gRoundPos + 1, (unsigned)gRoundOrder.size(), gRoundScore);
  gfx_header_band(hdr);

  const Question& q = gBank[(size_t)gRoundOrder[(size_t)gRoundPos]];
  xui_draw_fitted_centered(XSLATE_FONT_TILE, m, top + 4, full, 22, q.category, 1);

  int32_t cardY = top + 30;
  int32_t cardH = 190;
  gfx_rect(m, cardY, full, cardH, 3, 1);
  xui_draw_wrapped(XSLATE_FONT_UI, m + 16, cardY + 12, full - 32, cardH - 24, q.prompt, 1, 1);

  int32_t btnY = sh - m - 50;
  if (gSave.quizmaster) {
    int32_t ansY = cardY + cardH + 24;
    int32_t ansH = 140;
    if (gPicked < 0) {
      xui_draw_button(m, ansY, full, 72, "REVEAL ANSWER", 1, XSLATE_FONT_UI);
    } else {
      xui_fill_dither(m, ansY, full, ansH, 0);
      gfx_rect(m, ansY, full, ansH, 3, 1);
      xui_draw_wrapped(XSLATE_FONT_UI, m + 16, ansY + 16, full - 32, ansH - 32, q.choices[q.correctIdx], 1, 1);
      int32_t half = (full - 10) / 2;
      xui_draw_button(m, btnY, half, 50, "GOT IT (+1)", 1, XSLATE_FONT_UI);
      xui_draw_button(m + half + 10, btnY, half, 50, "MISSED", 0, XSLATE_FONT_UI);
    }
  } else {
    int32_t optTop = cardY + cardH + 16;
    int32_t optAvail = btnY - optTop - 14;
    int32_t optGap = 10;
    int32_t optH = std::min<int32_t>(68, (optAvail - 3 * optGap) / 4);
    for (int i = 0; i < 4; ++i) {
      int32_t oy = optTop + i * (optH + optGap);
      bool inv = false;
      char lbl[80];
      if (gPicked >= 0) {
        if (i == q.correctIdx) {
          inv = true;
          std::snprintf(lbl, sizeof(lbl), "[OK] %s", q.choices[i]);
        } else if (i == gPicked) {
          std::snprintf(lbl, sizeof(lbl), "[X] %s", q.choices[i]);
        } else {
          std::snprintf(lbl, sizeof(lbl), "%s", q.choices[i]);
        }
      } else {
        std::snprintf(lbl, sizeof(lbl), "%c) %s", (char)('A' + i), q.choices[i]);
      }
      xui_draw_button(m, oy, full, optH, lbl, inv ? 1 : 0, XSLATE_FONT_TILE);
    }

    if (gPicked >= 0) {
      xui_draw_button(m, btnY, full, 50, gRoundPos + 1 < (int)gRoundOrder.size() ? "NEXT QUESTION" : "FINISH ROUND",
                      1, XSLATE_FONT_UI);
    } else {
      xui_draw_button(m, btnY, full, 50, "MENU", 0, XSLATE_FONT_TILE);
    }
  }
  gfx_commit(XSLATE_REFRESH_FAST);
}

static void renderSummary() {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  gfx_clear(0);
  gfx_header_band("ROUND COMPLETE");

  gfx_rect(m, top + 40, full, 240, 3, 1);
  char body[160];
  std::snprintf(body, sizeof(body), "SCORE: %d / %u\n\nBEST ROUND: %d / %d\nBEST STREAK: %d", gRoundScore,
                (unsigned)gRoundOrder.size(), (int)gSave.bestRound, kRoundLen, (int)gSave.bestStreak);
  xui_draw_wrapped(XSLATE_FONT_UI, m + 16, top + 56, full - 32, 208, body, 1, 1);

  int32_t btnH = 52;
  int32_t menuY = sh - m - btnH;
  int32_t playY = menuY - btnH - 10;
  xui_draw_button(m, playY, full, btnH, "PLAY AGAIN", 1, XSLATE_FONT_UI);
  xui_draw_button(m, menuY, full, btnH, "MENU", 0, XSLATE_FONT_UI);
  gfx_commit(XSLATE_REFRESH_FAST);
}

static void renderSync() {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  gfx_clear(0);
  gfx_header_band("FETCH LIVE TRIVIA");

  int32_t cardY = top + 36, cardH = 260;
  gfx_rect(m, cardY, full, cardH, 3, 1);
  xui_draw_wrapped(XSLATE_FONT_UI, m + 18, cardY + 20, full - 36, cardH - 96, gSyncStatus, 1, 1);

  int32_t barX = m + 28, barW = full - 56, barY = cardY + cardH - 64, barH = 28;
  gfx_rect(barX, barY, barW, barH, 2, 1);
  int pct = (gSyncStep == 0) ? (gBank.size() >= 30 ? 100 : 0) : (gSyncStep == 1 ? 20 : 55);
  if (pct > 0) gfx_fill_rect(barX + 3, barY + 3, ((barW - 6) * pct) / 100, barH - 6, 1);

  int32_t btnY = sh - m - 52, half = (full - 12) / 2;
  xui_draw_button(m, btnY, half, 52,
                  gSyncStep == 1 ? "JOINING..." : (gSyncStep > 0 ? "FETCHING..." : "FETCH LIVE PACK"),
                  gSyncStep == 0 ? 1 : 0, XSLATE_FONT_UI);
  xui_draw_button(m + half + 12, btnY, half, 52, "BACK", 0, XSLATE_FONT_UI);
  gfx_commit(XSLATE_REFRESH_FAST);
  if (gSyncStep == 2) gSyncRendered = true;
}

static void renderHowTo() {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  gfx_clear(0);
  gfx_header_band("HOW TO PLAY");
  static const char* kRules =
      "ANSWER 10 TRIVIA QUESTIONS PER ROUND IN MULTIPLE CHOICE OR QUIZMASTER (FLASHCARD REVEAL) MODE.\n\n"
      "CHOOSE A CATEGORY AND DIFFICULTY, THEN TAP FETCH LIVE QUESTIONS OVER WI-FI TO PULL 30 FRESH QUESTIONS FROM OPEN TRIVIA DB.";
  xui_draw_wrapped(XSLATE_FONT_TILE, m, top + 20, full, sh - m - 76 - (top + 20), kRules, 1, 0);
  xui_draw_button(m, sh - m - 52, full, 52, "BACK", 1, XSLATE_FONT_UI);
  gfx_commit(XSLATE_REFRESH_FAST);
}

static void advanceOrFinish() {
  if (gRoundPos + 1 < (int)gRoundOrder.size()) {
    gRoundPos++;
    gPicked = -1;
  } else {
    if (gRoundScore > gSave.bestRound) gSave.bestRound = gRoundScore;
    saveStats();
    gScreen = Screen::Summary;
  }
}

}  // namespace

extern "C" {

XSLATE_EXPORT(app_init) void app_init(void) {
  gRng = (uint32_t)sys_seed() ^ 0x54524956u;
  if (gRng == 0) gRng = 0x9E3779B9u;
  loadAll();
  gScreen = Screen::Menu;
}

XSLATE_EXPORT(app_loop) void app_loop(void) {
  if (gScreen == Screen::Sync && gSyncStep == 1) {
    int32_t r = net_poll();
    if (r == 1) {
      gSyncStep = 2;
      gSyncRendered = false;
      std::snprintf(gSyncStatus, sizeof(gSyncStatus), "FETCHING 30 %s QUESTIONS FROM OPENTDB...",
                    kCatNames[gSave.catFilter]);
      sys_request_update();
    } else if (r < 0) {
      gSyncStep = 0;
      std::snprintf(gSyncStatus, sizeof(gSyncStatus), "WI-FI NOT CONNECTED. TAP FETCH LIVE PACK TO TRY AGAIN.");
      sys_request_update();
    }
    return;
  }

  if (gScreen == Screen::Sync && gSyncStep == 2 && gSyncRendered) {
    if (fetchOpenTdb()) {
      std::snprintf(gSyncStatus, sizeof(gSyncStatus), "READY! DOWNLOADED %u FRESH %s QUESTIONS.",
                    (unsigned)gBank.size(), kCatNames[gSave.catFilter]);
    } else {
      std::snprintf(gSyncStatus, sizeof(gSyncStatus), "FETCH FAILED. CHECK WI-FI CONNECTION AND TRY AGAIN.");
    }
    gSyncStep = 0;
    sys_request_update();
    return;
  }

  if (input_was_pressed(XSLATE_BTN_BACK)) {
    if (gScreen == Screen::Menu) { sys_leave(); return; }
    gSyncStep = 0;
    gScreen = Screen::Menu;
    sys_request_update();
    return;
  }

  bool dirty = false;
  int32_t tx = 0, ty = 0;
  if (input_was_touch_down(&tx, &ty)) {
    int32_t sw = gfx_screen_w();
    int32_t sh = gfx_screen_h();
    int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
    int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
    int32_t full = sw - 2 * m;

    if (gScreen == Screen::Menu) {
      if (ty >= sh - m - 50) { sys_leave(); return; }
      int32_t y = top + 48, rowH = 56, gap = 10;
      if (ty >= y) {
        int idx = (ty - y) / (rowH + gap);
        if (idx == 0) startRound();
        else if (idx == 1) { gSave.quizmaster = gSave.quizmaster ? 0 : 1; saveStats(); }
        else if (idx == 2) { gSave.catFilter = (uint8_t)((gSave.catFilter + 1) % 6); saveStats(); }
        else if (idx == 3) { gSave.diffFilter = (uint8_t)((gSave.diffFilter + 1) % 4); saveStats(); }
        else if (idx == 4) gScreen = Screen::Sync;
        else if (idx == 5) gScreen = Screen::HowTo;
        dirty = true;
      }
    } else if (gScreen == Screen::Play) {
      int32_t cardY = top + 30, cardH = 190, btnY = sh - m - 50;
      if (gSave.quizmaster) {
        int32_t ansY = cardY + cardH + 24;
        if (gPicked < 0) {
          if (ty >= ansY && ty < ansY + 72) { gPicked = 4; dirty = true; }
        } else if (ty >= btnY) {
          int32_t half = (full - 10) / 2;
          gSave.played++;
          if (tx < m + half) {
            gRoundScore++; gSave.correct++; gStreak++;
            if (gStreak > gSave.bestStreak) gSave.bestStreak = gStreak;
          } else {
            gStreak = 0;
          }
          advanceOrFinish();
          dirty = true;
        }
      } else {
        if (ty >= btnY) {
          if (gPicked >= 0) advanceOrFinish();
          else gScreen = Screen::Menu;
          dirty = true;
        } else if (gPicked < 0) {
          int32_t optTop = cardY + cardH + 16;
          int32_t optAvail = btnY - optTop - 14;
          int32_t optGap = 10;
          int32_t optH = std::min<int32_t>(68, (optAvail - 3 * optGap) / 4);
          if (ty >= optTop) {
            int idx = (ty - optTop) / (optH + optGap);
            if (idx >= 0 && idx < 4) {
              gPicked = idx;
              gSave.played++;
              const Question& q = gBank[(size_t)gRoundOrder[(size_t)gRoundPos]];
              if (idx == q.correctIdx) {
                gRoundScore++; gSave.correct++; gStreak++;
                if (gStreak > gSave.bestStreak) gSave.bestStreak = gStreak;
              } else {
                gStreak = 0;
              }
              saveStats();
              dirty = true;
            }
          }
        }
      }
    } else if (gScreen == Screen::Summary) {
      int32_t btnH = 52, menuY = sh - m - btnH, playY = menuY - btnH - 10;
      if (ty >= menuY) { gScreen = Screen::Menu; dirty = true; }
      else if (ty >= playY) { startRound(); dirty = true; }
    } else if (gScreen == Screen::Sync) {
      int32_t btnY = sh - m - 52, half = (full - 12) / 2;
      if (ty >= btnY) {
        if (tx < m + half && gSyncStep == 0) {
          int32_t r = net_connect();
          if (r == 1) {
            gSyncStep = 2;
            gSyncRendered = false;
            std::snprintf(gSyncStatus, sizeof(gSyncStatus), "FETCHING 30 %s QUESTIONS FROM OPENTDB...",
                          kCatNames[gSave.catFilter]);
            dirty = true;
          } else if (r == 0) {
            gSyncStep = 1;
            gSyncRendered = false;
            std::snprintf(gSyncStatus, sizeof(gSyncStatus), "CONNECTING TO WI-FI...");
          } else {
            std::snprintf(gSyncStatus, sizeof(gSyncStatus), "WI-FI NOT CONNECTED. TAP FETCH LIVE PACK TO TRY AGAIN.");
            dirty = true;
          }
        } else if (tx >= m + half) {
          gSyncStep = 0;
          gScreen = Screen::Menu;
          dirty = true;
        }
      }
    } else if (gScreen == Screen::HowTo) {
      if (ty >= sh - m - 52) { gScreen = Screen::Menu; dirty = true; }
    }
  }

  if (dirty) sys_request_update();
}

XSLATE_EXPORT(app_render) void app_render(void) {
  switch (gScreen) {
    case Screen::Menu: renderMenu(); break;
    case Screen::Play: renderPlay(); break;
    case Screen::Summary: renderSummary(); break;
    case Screen::Sync: renderSync(); break;
    case Screen::HowTo: renderHowTo(); break;
  }
}

XSLATE_EXPORT(app_on_exit) void app_on_exit(void) { saveStats(); }

}  // extern "C"
