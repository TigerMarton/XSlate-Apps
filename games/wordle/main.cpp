#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "../../sdk/xslate_api.h"
#include "WordleCore.h"

namespace {

static constexpr const char* kAnswersFile = "wordle.ans";
static constexpr const char* kWordsFile = "wordle.words";
static constexpr const char* kResultsFile = "wordle.res";
static constexpr const char* kSaveFile = "wordle.sav";

static constexpr const char* kEra1Url = "https://raw.githubusercontent.com/mfilej/wrdl/main/solutions-era1.txt";
static constexpr const char* kRecentUrl = "https://raw.githubusercontent.com/mfilej/wrdl/main/solutions.txt";
static constexpr const char* kWordsUrl = "https://raw.githubusercontent.com/mfilej/wrdl/main/valid.txt";

static const char* kBuiltinWords[] = {
    "SLATE", "CRANE", "AUDIO", "RAISE", "STARE", "TRACE", "ALERT", "BOUND", "CHEST", "DREAM",
    "EARTH", "FLAME", "GHOST", "HEART", "INDEX", "JOLLY", "KNIFE", "LIGHT", "MAGIC", "NIGHT",
    "OCEAN", "PLANT", "QUILT", "RIVER", "STONE", "TRAIN", "UNITY", "VIVID", "WATER", "YOUTH",
    "BRAVE", "CLOUD", "DANCE", "EAGLE", "FROST", "GRAPE", "HOUSE", "IVORY", "JOKER", "KNOCK",
    "LEMON", "MAPLE", "NOBLE", "OLIVE", "PEARL", "QUEST", "ROBIN", "SOLAR", "TIGER", "URBAN",
    "VAULT", "WHALE", "ZEBRA", "AMBER", "BLOOM", "CEDAR", "DRIFT", "EMBER", "FLORA", "GLADE",
};
static constexpr int kNumBuiltin = (int)(sizeof(kBuiltinWords) / sizeof(kBuiltinWords[0]));
static const char* kMonths[12] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};

enum class Screen : uint8_t { Menu, Play, Archive, Stats, Rules, Sync };

static Screen gScreen = Screen::Menu;
static wordle::Game gGame;
static std::string gAnswers;
static std::string gWords;
static std::string gResults;
static int gTodayDay = -1;
static int gArchivePage = 0;
static int gMenuCursor = 0;
static int gSyncStep = 0;  // 0=idle, 1=era1, 2=recent, 3=valid words, 4=today NYT
static bool gSyncRenderedStep = false;
static char gNotice[64] = "";
static char gSyncStatus[128] = "TAP SYNC NOW TO DOWNLOAD THE NYT ARCHIVE AND FULL DICTIONARY.";
static uint32_t gRng = 0x574F5244u;

static inline uint32_t rngNext() {
  uint32_t x = gRng;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  gRng = x ? x : 0x12345678u;
  return gRng;
}

static bool readFileStr(const char* name, std::string& out) {
  out.clear();
  int32_t sz = fs_file_size(name);
  if (sz <= 0 || sz > 500000) return false;
  out.resize((size_t)sz);
  int32_t got = fs_read(name, &out[0], sz);
  if (got <= 0) {
    out.clear();
    return false;
  }
  out.resize((size_t)got);
  return true;
}

static void saveGameState() {
  if (gGame.day() < 0) return;
  std::string line = std::to_string(gGame.day()) + " " + gGame.save();
  fs_write(kSaveFile, line.data(), (int32_t)line.size());
}

static void saveResults() {
  if (!gResults.empty()) {
    fs_write(kResultsFile, gResults.data(), (int32_t)gResults.size());
  }
}

static void detectToday() {
  int32_t dt[6] = {};
  if (sys_local_date(dt) && dt[0] >= 2021) {
    gTodayDay = wordle::dayIndex(dt[0], dt[1], dt[2]);
  } else {
    gTodayDay = wordle::lastKnownDay(gAnswers);
  }
}

static void formatDay(int day, char* out, size_t cap) {
  int y = 0, m = 0, d = 0;
  wordle::dateOfDay(day, y, m, d);
  if (m >= 1 && m <= 12) {
    std::snprintf(out, cap, "#%d  %d %s %d", day, d, kMonths[m - 1], y);
  } else {
    std::snprintf(out, cap, "PUZZLE #%d", day);
  }
}

static void startDay(int day) {
  char ans[wordle::kLetters + 1] = {};
  if (day >= 0 && wordle::answerFor(gAnswers, day, ans)) {
    ans[wordle::kLetters] = '\0';
    gGame.start(day, ans);
  } else {
    int idx = (day >= 0 ? day : (int)(rngNext())) % kNumBuiltin;
    if (idx < 0) idx = -idx;
    gGame.start(day >= 0 ? day : idx, kBuiltinWords[idx]);
  }
  gNotice[0] = '\0';
  gScreen = Screen::Play;
}

static void startRandom() {
  int last = wordle::lastKnownDay(gAnswers);
  if (last >= 10) {
    for (int tries = 0; tries < 60; ++tries) {
      int d = (int)(rngNext() % (uint32_t)(last + 1));
      char ans[wordle::kLetters + 1] = {};
      if (wordle::answerFor(gAnswers, d, ans) && (wordle::resultOf(gResults, d) & 0x7F) == 0) {
        startDay(d);
        return;
      }
    }
    startDay((int)(rngNext() % (uint32_t)(last + 1)));
  } else {
    startDay((int)(rngNext() % (uint32_t)kNumBuiltin));
  }
}

static void parseArchiveFileIntoAnswers(const char* tmpName) {
  std::string raw;
  if (!readFileStr(tmpName, raw)) return;
  size_t pos = 0;
  while (pos < raw.size()) {
    size_t nl = raw.find('\n', pos);
    if (nl == std::string::npos) nl = raw.size();
    int day = -1;
    char word[wordle::kLetters];
    if (wordle::parseAnswerLine(raw.data() + pos, nl - pos, day, word)) {
      wordle::putAnswer(gAnswers, day, word);
    }
    pos = nl + 1;
  }
  fs_delete(tmpName);
}

static void parseValidWordsFile(const char* tmpName) {
  std::string raw;
  if (!readFileStr(tmpName, raw)) return;
  std::vector<std::string> list;
  size_t pos = 0;
  while (pos < raw.size()) {
    size_t nl = raw.find('\n', pos);
    if (nl == std::string::npos) nl = raw.size();
    size_t len = nl - pos;
    while (len > 0 && (raw[pos + len - 1] == '\r' || raw[pos + len - 1] == ' ')) --len;
    if (len == 5) {
      std::string w;
      w.reserve(5);
      bool ok = true;
      for (size_t i = 0; i < 5; ++i) {
        char c = raw[pos + i];
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        if (c < 'A' || c > 'Z') { ok = false; break; }
        w.push_back(c);
      }
      if (ok) list.push_back(w);
    }
    pos = nl + 1;
  }
  fs_delete(tmpName);
  if (list.empty()) return;
  std::sort(list.begin(), list.end());
  list.erase(std::unique(list.begin(), list.end()), list.end());
  gWords.clear();
  gWords.reserve(list.size() * 5);
  for (const auto& w : list) gWords.append(w);
  fs_write(kWordsFile, gWords.data(), (int32_t)gWords.size());
}

static void startSync() {
  if (!net_is_connected()) {
    std::snprintf(gSyncStatus, sizeof(gSyncStatus), "WI-FI IS OFFLINE. CONNECT TO WI-FI IN SETTINGS FIRST.");
    gSyncStep = 0;
    return;
  }
  gSyncStep = 1;
  gSyncRenderedStep = false;
  std::snprintf(gSyncStatus, sizeof(gSyncStatus), "STEP 1/4: DOWNLOADING ERA 1 ARCHIVE...");
}

static void stepSync() {
  if (gSyncStep == 1) {
    if (net_download_file(kEra1Url, "tmp_e1.txt") > 0) {
      parseArchiveFileIntoAnswers("tmp_e1.txt");
    }
    gSyncStep = 2;
    gSyncRenderedStep = false;
    std::snprintf(gSyncStatus, sizeof(gSyncStatus), "STEP 2/4: DOWNLOADING RECENT SOLUTIONS...");
  } else if (gSyncStep == 2) {
    if (net_download_file(kRecentUrl, "tmp_rec.txt") > 0) {
      parseArchiveFileIntoAnswers("tmp_rec.txt");
    }
    gSyncStep = 3;
    gSyncRenderedStep = false;
    std::snprintf(gSyncStatus, sizeof(gSyncStatus),
                  gWords.empty() ? "STEP 3/4: DOWNLOADING 12,900 VALID WORDS..." : "STEP 3/4: WORD LIST ALREADY CACHED...");
  } else if (gSyncStep == 3) {
    if (gWords.empty() && net_download_file(kWordsUrl, "tmp_w.txt") > 0) {
      parseValidWordsFile("tmp_w.txt");
    }
    gSyncStep = 4;
    gSyncRenderedStep = false;
    std::snprintf(gSyncStatus, sizeof(gSyncStatus), "STEP 4/4: FETCHING TODAY'S NYT PUZZLE...");
  } else if (gSyncStep == 4) {
    int32_t dt[6] = {};
    if (sys_local_date(dt) && dt[0] >= 2021) {
      char url[96];
      std::snprintf(url, sizeof(url), "https://www.nytimes.com/svc/wordle/v2/%04d-%02d-%02d.json", dt[0], dt[1],
                    dt[2]);
      char jsonBuf[1024];
      int32_t n = net_http_get(url, jsonBuf, (int32_t)sizeof(jsonBuf));
      if (n > 0) {
        int day = -1;
        char word[wordle::kLetters];
        if (wordle::parseDailyJson(std::string(jsonBuf, (size_t)n), day, word)) {
          wordle::putAnswer(gAnswers, day, word);
        }
      }
    }
    if (!gAnswers.empty()) {
      fs_write(kAnswersFile, gAnswers.data(), (int32_t)gAnswers.size());
    }
    detectToday();
    gSyncStep = 0;
    gSyncRenderedStep = false;
    std::snprintf(gSyncStatus, sizeof(gSyncStatus), "SYNC COMPLETE! %d PUZZLES AND %u VALID WORDS READY.",
                  wordle::lastKnownDay(gAnswers) + 1, (unsigned)(gWords.size() / 5));
  }
}

static bool checkValidWord(void*, const char* word) {
  if (gWords.empty()) return true;  // offline fallback before wordlist download
  return wordle::isWord(gWords.data(), gWords.size() / 5, word) ||
         wordle::isWord(gAnswers.data(), gAnswers.size() / 5, word);
}

static void submitRow() {
  auto res = gGame.submit(checkValidWord, nullptr);
  if (res == wordle::Game::Submit::Short) {
    std::snprintf(gNotice, sizeof(gNotice), "NEED 5 LETTERS");
  } else if (res == wordle::Game::Submit::NotAWord) {
    std::snprintf(gNotice, sizeof(gNotice), "NOT IN WORD LIST");
  } else if (res == wordle::Game::Submit::Won) {
    std::snprintf(gNotice, sizeof(gNotice), "SOLVED IN %d!", gGame.guesses());
    uint8_t val = (uint8_t)gGame.guesses();
    if (gGame.day() == gTodayDay) val |= wordle::kOnTheDay;
    wordle::putResult(gResults, gGame.day(), val);
    saveResults();
    saveGameState();
  } else if (res == wordle::Game::Submit::Lost) {
    std::snprintf(gNotice, sizeof(gNotice), "WORD WAS %s", gGame.answer());
    uint8_t val = wordle::kLost;
    if (gGame.day() == gTodayDay) val |= wordle::kOnTheDay;
    wordle::putResult(gResults, gGame.day(), val);
    saveResults();
    saveGameState();
  } else {
    gNotice[0] = '\0';
    saveGameState();
  }
}

static void drawButton(int32_t x, int32_t y, int32_t w, int32_t h, const char* label, bool inv,
                       int32_t font = XSLATE_FONT_UI) {
  if (inv) {
    gfx_fill_rect(x, y, w, h, 1);
  } else {
    gfx_fill_rect(x, y, w, h, 0);
    gfx_rect(x, y, w, h, 2, 1);
  }
  int32_t tw = gfx_text_w(font, label);
  gfx_draw_caps_centered(font, x + (w - tw) / 2, y, h, label, inv ? 0 : 1);
}

static const char* kKbRows[3] = {"QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM"};

static void renderMenu() {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  gfx_clear(0);
  gfx_header_band("WORDLE");

  char sub[64];
  int last = wordle::lastKnownDay(gAnswers);
  if (last >= 0) {
    std::snprintf(sub, sizeof(sub), "ARCHIVE: %d PUZZLES  |  %u WORDS", last + 1, (unsigned)(gWords.size() / 5));
  } else {
    std::snprintf(sub, sizeof(sub), "OFFLINE PACK (%d WORDS) - SYNC FOR NYT", kNumBuiltin);
  }
  int32_t stw = gfx_text_w(XSLATE_FONT_TILE, sub);
  gfx_draw_caps_centered(XSLATE_FONT_TILE, (sw - stw) / 2, top + 6, 24, sub, 1);

  static const char* kItems[6] = {"TODAY'S PUZZLE", "ARCHIVE", "RANDOM PUZZLE", "STATISTICS", "SYNC NYT ARCHIVE", "RULES"};
  int32_t rowH = 66;
  int32_t gap = 12;
  int32_t y = top + 44;
  for (int i = 0; i < 6; ++i) {
    drawButton(m, y + i * (rowH + gap), full, rowH, kItems[i], i == gMenuCursor);
  }

  int32_t btnH = 52;
  drawButton(m, sh - m - btnH, full, btnH, "EXIT", false);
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
  formatDay(gGame.day(), hdr, sizeof(hdr));
  gfx_header_band(hdr);

  if (gNotice[0]) {
    int32_t nw = gfx_text_w(XSLATE_FONT_UI, gNotice);
    gfx_draw_caps_centered(XSLATE_FONT_UI, (sw - nw) / 2, top + 4, 26, gNotice, 1);
  }

  // 6x5 Board
  int32_t kbH = 3 * 52 + 2 * 6 + 52 + 12;
  int32_t availH = sh - m - kbH - (top + 36) - 10;
  int32_t cell = std::min((full - 4 * 8) / 5, (availH - 5 * 8) / 6);
  if (cell < 38) cell = 38;
  int32_t gridW = cell * 5 + 4 * 8;
  int32_t gx0 = (sw - gridW) / 2;
  int32_t gy0 = top + 36;

  for (int r = 0; r < wordle::kRows; ++r) {
    for (int c = 0; c < wordle::kLetters; ++c) {
      int32_t x = gx0 + c * (cell + 8);
      int32_t y = gy0 + r * (cell + 8);
      char ch[2] = {'\0', '\0'};
      wordle::Mark mk = wordle::Mark::Empty;
      if (r < gGame.guesses()) {
        ch[0] = gGame.guess(r)[c];
        mk = gGame.marks(r)[c];
      } else if (r == gGame.guesses() && c < gGame.typed()) {
        ch[0] = gGame.typing()[c];
        mk = wordle::Mark::Typed;
      }

      if (mk == wordle::Mark::Correct) {
        gfx_fill_rect(x, y, cell, cell, 1);
      } else if (mk == wordle::Mark::Present) {
        gfx_rect(x, y, cell, cell, 4, 1);
        gfx_rect(x + 6, y + 6, cell - 12, cell - 12, 1, 1);
      } else if (mk == wordle::Mark::Absent) {
        gfx_rect(x, y, cell, cell, 1, 1);
        gfx_line(x + 4, y + cell - 4, x + cell - 4, y + 4, 1);
      } else {
        gfx_rect(x, y, cell, cell, mk == wordle::Mark::Typed ? 3 : 2, 1);
      }

      if (ch[0]) {
        int32_t tw = gfx_text_w(XSLATE_FONT_LARGE, ch);
        gfx_draw_caps_centered(XSLATE_FONT_LARGE, x + (cell - tw) / 2, y, cell, ch, mk != wordle::Mark::Correct);
      }
    }
  }

  // On-screen QWERTY keyboard
  int32_t keyH = 50;
  int32_t kbTop = sh - m - 52 - 12 - (3 * keyH + 12);
  for (int row = 0; row < 3; ++row) {
    const char* keys = kKbRows[row];
    int n = (int)std::strlen(keys);
    int32_t kw = (full - (n - 1) * 4) / n;
    int32_t rowW = n * kw + (n - 1) * 4;
    int32_t x0 = (sw - rowW) / 2;
    int32_t y = kbTop + row * (keyH + 6);
    for (int i = 0; i < n; ++i) {
      int32_t kx = x0 + i * (kw + 4);
      wordle::Mark km = gGame.key(keys[i]);
      bool inv = (km == wordle::Mark::Correct);
      if (inv) gfx_fill_rect(kx, y, kw, keyH, 1);
      else gfx_rect(kx, y, kw, keyH, km == wordle::Mark::Present ? 3 : 1, 1);
      if (km == wordle::Mark::Absent) gfx_line(kx + 3, y + keyH - 3, kx + kw - 3, y + 3, 1);
      char s[2] = {keys[i], '\0'};
      int32_t tw = gfx_text_w(XSLATE_FONT_TILE, s);
      gfx_draw_caps_centered(XSLATE_FONT_TILE, kx + (kw - tw) / 2, y, keyH, s, !inv);
    }
  }

  // Bottom bar: [ENTER/NEXT] [DEL] [MENU]
  int32_t btnY = sh - m - 52;
  int32_t bw = (full - 16) / 3;
  drawButton(m, btnY, bw, 52, gGame.over() ? "NEW" : "ENTER", true, XSLATE_FONT_TILE);
  drawButton(m + bw + 8, btnY, bw, 52, "DEL", false, XSLATE_FONT_TILE);
  drawButton(m + 2 * (bw + 8), btnY, bw, 52, "MENU", false, XSLATE_FONT_TILE);

  gfx_commit(XSLATE_REFRESH_FAST);
}

static void renderArchive() {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  gfx_clear(0);
  gfx_header_band("WORDLE ARCHIVE");

  int last = std::max(kNumBuiltin - 1, wordle::lastKnownDay(gAnswers));
  const int perPage = 7;
  int startDayNum = last - gArchivePage * perPage;
  int32_t rowH = 62;
  int32_t y = top + 12;

  for (int i = 0; i < perPage; ++i) {
    int d = startDayNum - i;
    if (d < 0) break;
    char lbl[48];
    formatDay(d, lbl, sizeof(lbl));
    uint8_t r = wordle::resultOf(gResults, d) & 0x7F;
    char badge[16] = "PLAY";
    if (r >= 1 && r <= 6) std::snprintf(badge, sizeof(badge), "WON %d/6", r);
    else if (r == wordle::kLost) std::snprintf(badge, sizeof(badge), "MISSED");

    gfx_rect(m, y, full, rowH, 2, 1);
    gfx_draw_caps_centered(XSLATE_FONT_UI, m + 12, y, rowH, lbl, 1);
    int32_t bw = gfx_text_w(XSLATE_FONT_TILE, badge);
    gfx_draw_caps_centered(XSLATE_FONT_TILE, m + full - bw - 12, y, rowH, badge, 1);
    y += rowH + 8;
  }

  int32_t btnY = sh - m - 52;
  int32_t bw = (full - 16) / 3;
  drawButton(m, btnY, bw, 52, "OLDER", false, XSLATE_FONT_TILE);
  drawButton(m + bw + 8, btnY, bw, 52, "NEWER", false, XSLATE_FONT_TILE);
  drawButton(m + 2 * (bw + 8), btnY, bw, 52, "BACK", true, XSLATE_FONT_TILE);
  gfx_commit(XSLATE_REFRESH_FAST);
}

static void renderStats() {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  gfx_clear(0);
  gfx_header_band("WORDLE STATS");

  wordle::Stats st = wordle::statsFor(gResults, gTodayDay >= 0 ? gTodayDay : 0);
  int pct = st.played > 0 ? (st.won * 100) / st.played : 0;

  char summary[80];
  std::snprintf(summary, sizeof(summary), "PLAYED: %d   WIN: %d%%   STREAK: %d", st.played, pct, st.streak);
  int32_t sw2 = gfx_text_w(XSLATE_FONT_UI, summary);
  gfx_draw_caps_centered(XSLATE_FONT_UI, (sw - sw2) / 2, top + 20, 32, summary, 1);

  int maxW = 1;
  for (int i = 0; i < wordle::kRows; ++i) maxW = std::max(maxW, st.wins[i]);

  int32_t y = top + 92;
  for (int i = 0; i < wordle::kRows; ++i) {
    char idx[4];
    std::snprintf(idx, sizeof(idx), "%d", i + 1);
    gfx_draw_caps_centered(XSLATE_FONT_UI, m, y, 44, idx, 1);
    int32_t barMax = full - 80;
    int32_t barW = st.wins[i] > 0 ? std::max<int32_t>(36, (st.wins[i] * barMax) / maxW) : 28;
    gfx_fill_rect(m + 36, y + 6, barW, 32, 1);
    char cnt[12];
    std::snprintf(cnt, sizeof(cnt), "%d", st.wins[i]);
    gfx_draw_caps_centered(XSLATE_FONT_TILE, m + 44, y + 6, 32, cnt, 0);
    y += 56;
  }

  drawButton(m, sh - m - 52, full, 52, "BACK", true);
  gfx_commit(XSLATE_REFRESH_FAST);
}

static void renderRules() {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  gfx_clear(0);
  gfx_header_band("WORDLE RULES");

  static const char* kLines[] = {
      "GUESS THE 5-LETTER WORD IN 6 TRIES.",
      "",
      "SOLID BLACK TILE: RIGHT LETTER, RIGHT SPOT.",
      "DOUBLE BORDER TILE: RIGHT LETTER, WRONG SPOT.",
      "CROSSED OUT TILE: LETTER NOT IN WORD.",
      "",
      "USE SYNC NYT ARCHIVE TO DOWNLOAD OVER",
      "1,500 REAL NYT PUZZLES AND 12,900 VALID",
      "GUESSES FOR FULL DICTIONARY CHECKING.",
  };
  int32_t y = top + 24;
  for (const char* line : kLines) {
    if (line[0]) gfx_draw_caps_centered(XSLATE_FONT_TILE, m, y, 32, line, 1);
    y += 38;
  }

  drawButton(m, sh - m - 52, full, 52, "BACK", true);
  gfx_commit(XSLATE_REFRESH_FAST);
}

static void drawWrappedCentered(int32_t x, int32_t y, int32_t maxW, int32_t lineH, int32_t font, const char* text) {
  char line[96];
  size_t pos = 0;
  int32_t curY = y;
  int lines = 0;
  while (text[pos] && lines < 5) {
    while (text[pos] == ' ') ++pos;
    if (!text[pos]) break;
    size_t len = 0, lastSpace = 0;
    while (text[pos + len] && len + 1 < sizeof(line)) {
      line[len] = text[pos + len];
      line[len + 1] = '\0';
      if (text[pos + len] == ' ') lastSpace = len;
      if (gfx_text_w(font, line) > maxW) {
        if (lastSpace > 0) len = lastSpace;
        break;
      }
      ++len;
    }
    line[len] = '\0';
    int32_t lw = gfx_text_w(font, line);
    gfx_draw_caps_centered(font, x + (maxW - lw) / 2, curY, lineH, line, 1);
    curY += lineH;
    pos += len;
    lines++;
  }
}

static void renderSync() {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  gfx_clear(0);
  gfx_header_band("SYNC NYT ARCHIVE");

  int32_t cardY = top + 36;
  int32_t cardH = 260;
  gfx_rect(m, cardY, full, cardH, 3, 1);

  drawWrappedCentered(m + 20, cardY + 34, full - 40, 36, XSLATE_FONT_UI, gSyncStatus);

  // Progress bar inside card
  int32_t barX = m + 28;
  int32_t barW = full - 56;
  int32_t barY = cardY + cardH - 64;
  int32_t barH = 28;
  gfx_rect(barX, barY, barW, barH, 2, 1);
  int pct = (gSyncStep == 0) ? (wordle::lastKnownDay(gAnswers) >= 0 ? 100 : 0) : ((gSyncStep - 1) * 25 + 10);
  if (pct > 0) {
    gfx_fill_rect(barX + 3, barY + 3, ((barW - 6) * pct) / 100, barH - 6, 1);
  }

  int32_t btnY = sh - m - 52;
  int32_t half = (full - 12) / 2;
  drawButton(m, btnY, half, 52, gSyncStep > 0 ? "SYNCING..." : "SYNC NOW", gSyncStep == 0);
  drawButton(m + half + 12, btnY, half, 52, "BACK", false);
  gfx_commit(XSLATE_REFRESH_FAST);
  if (gSyncStep > 0) gSyncRenderedStep = true;
}

}  // namespace

extern "C" {

XSLATE_EXPORT(app_init) void app_init(void) {
  gRng = (uint32_t)sys_seed() ^ 0x574F5244u;
  readFileStr(kAnswersFile, gAnswers);
  readFileStr(kWordsFile, gWords);
  readFileStr(kResultsFile, gResults);
  detectToday();
  gScreen = Screen::Menu;
}

XSLATE_EXPORT(app_loop) void app_loop(void) {
  if (gScreen == Screen::Sync && gSyncStep > 0 && gSyncRenderedStep) {
    stepSync();
    sys_request_update();
    return;
  }

  if (input_was_pressed(XSLATE_BTN_BACK)) {
    if (gScreen == Screen::Menu) {
      sys_leave();
      return;
    }
    gSyncStep = 0;
    gScreen = Screen::Menu;
    sys_request_update();
    return;
  }

  bool dirty = false;
  int32_t swipe = input_was_swipe();
  if (gScreen == Screen::Archive) {
    if (swipe == 1 || input_was_pressed(XSLATE_BTN_DOWN)) { gArchivePage++; dirty = true; }
    if ((swipe == 2 || input_was_pressed(XSLATE_BTN_UP)) && gArchivePage > 0) { gArchivePage--; dirty = true; }
  } else if (gScreen == Screen::Menu) {
    if (input_was_pressed(XSLATE_BTN_UP)) { gMenuCursor = (gMenuCursor + 5) % 6; dirty = true; }
    if (input_was_pressed(XSLATE_BTN_DOWN)) { gMenuCursor = (gMenuCursor + 1) % 6; dirty = true; }
    if (input_was_pressed(XSLATE_BTN_CONFIRM)) {
      if (gMenuCursor == 0) startDay(gTodayDay >= 0 ? gTodayDay : 0);
      else if (gMenuCursor == 1) { gArchivePage = 0; gScreen = Screen::Archive; }
      else if (gMenuCursor == 2) startRandom();
      else if (gMenuCursor == 3) gScreen = Screen::Stats;
      else if (gMenuCursor == 4) gScreen = Screen::Sync;
      else gScreen = Screen::Rules;
      dirty = true;
    }
  }

  int32_t tx = 0, ty = 0;
  if (input_was_touch_down(&tx, &ty)) {
    int32_t sw = gfx_screen_w();
    int32_t sh = gfx_screen_h();
    int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
    int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
    int32_t full = sw - 2 * m;
    int32_t btnY = sh - m - 52;

    if (gScreen == Screen::Menu) {
      if (ty >= btnY) {
        sys_leave();
        return;
      }
      int32_t y = top + 44;
      int32_t rowH = 66, gap = 12;
      int idx = (ty - y) / (rowH + gap);
      if (ty >= y && idx >= 0 && idx < 6) {
        gMenuCursor = idx;
        if (idx == 0) startDay(gTodayDay >= 0 ? gTodayDay : 0);
        else if (idx == 1) { gArchivePage = 0; gScreen = Screen::Archive; }
        else if (idx == 2) startRandom();
        else if (idx == 3) gScreen = Screen::Stats;
        else if (idx == 4) gScreen = Screen::Sync;
        else gScreen = Screen::Rules;
        dirty = true;
      }
    } else if (gScreen == Screen::Play) {
      int32_t bw = (full - 16) / 3;
      if (ty >= btnY) {
        if (tx < m + bw) {
          if (gGame.over()) startRandom();
          else submitRow();
        } else if (tx < m + 2 * bw + 8) {
          gGame.erase();
          gNotice[0] = '\0';
        } else {
          gScreen = Screen::Menu;
        }
        dirty = true;
      } else {
        int32_t keyH = 50;
        int32_t kbTop = btnY - 12 - (3 * keyH + 12);
        if (ty >= kbTop && ty < btnY - 6) {
          int row = (ty - kbTop) / (keyH + 6);
          if (row >= 0 && row < 3) {
            const char* keys = kKbRows[row];
            int n = (int)std::strlen(keys);
            int32_t kw = (full - (n - 1) * 4) / n;
            int32_t rowW = n * kw + (n - 1) * 4;
            int32_t x0 = (sw - rowW) / 2;
            int col = (tx - x0) / (kw + 4);
            if (tx >= x0 && col >= 0 && col < n) {
              gGame.type(keys[col]);
              gNotice[0] = '\0';
              dirty = true;
            }
          }
        }
      }
    } else if (gScreen == Screen::Archive) {
      int32_t bw = (full - 16) / 3;
      if (ty >= btnY) {
        if (tx < m + bw) gArchivePage++;
        else if (tx < m + 2 * bw + 8 && gArchivePage > 0) gArchivePage--;
        else gScreen = Screen::Menu;
        dirty = true;
      } else {
        int last = std::max(kNumBuiltin - 1, wordle::lastKnownDay(gAnswers));
        int row = (ty - (top + 12)) / 70;
        int d = last - gArchivePage * 7 - row;
        if (row >= 0 && row < 7 && d >= 0) {
          startDay(d);
          dirty = true;
        }
      }
    } else if (gScreen == Screen::Sync) {
      int32_t half = (full - 12) / 2;
      if (ty >= btnY) {
        if (tx < m + half && gSyncStep == 0) {
          startSync();
        } else if (tx >= m + half) {
          gSyncStep = 0;
          gScreen = Screen::Menu;
        }
        dirty = true;
      }
    } else {
      if (ty >= btnY) {
        gScreen = Screen::Menu;
        dirty = true;
      }
    }
  }

  if (dirty) sys_request_update();
}

XSLATE_EXPORT(app_render) void app_render(void) {
  switch (gScreen) {
    case Screen::Menu: renderMenu(); break;
    case Screen::Play: renderPlay(); break;
    case Screen::Archive: renderArchive(); break;
    case Screen::Stats: renderStats(); break;
    case Screen::Rules: renderRules(); break;
    case Screen::Sync: renderSync(); break;
  }
}

XSLATE_EXPORT(app_on_exit) void app_on_exit(void) {
  saveGameState();
  saveResults();
}

}  // extern "C"
