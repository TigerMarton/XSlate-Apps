#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_ui.h"
#include "ConnectionsCore.h"

namespace cn = connections;

namespace {

static constexpr const char* kSyncUrl =
    "https://raw.githubusercontent.com/Eyefyre/NYT-Connections-Answers/main/connections.json";
static constexpr const char* kPackFile = "conn_pack.bin";
static constexpr const char* kSolvedFile = "conn_res.bin";
static constexpr int kMaxCachedPuzzles = 120;

enum class Screen : uint8_t { Menu, Play, Archive, Sync, HowTo };

static Screen gScreen = Screen::Menu;
static cn::Game gGame;
static std::vector<cn::Puzzle> gPuzzles;
static std::vector<uint8_t> gResults;  // 0=unplayed, 1=won, 2=lost
static int gCurIdx = 0;
static int gArchivePage = 0;
static int gSyncStep = 0;  // 0=idle, 1=wait_wifi, 2=downloading, 3=parsing
static bool gSyncRendered = false;
static char gNotice[64] = "";
static char gSyncStatus[128] = "TAP SYNC NOW TO DOWNLOAD THE LATEST NYT CONNECTIONS PUZZLES.";
static uint32_t gRng = 0x434F4E4Eu;

static uint32_t rngNext() {
  uint32_t x = gRng;
  x ^= x << 13; x ^= x >> 17; x ^= x << 5;
  gRng = x ? x : 0x13579BDFu;
  return gRng;
}

static void toUpperCopy(char* dst, size_t cap, const char* src) {
  size_t i = 0;
  for (; src[i] && i + 1 < cap; ++i) {
    unsigned char c = (unsigned char)src[i];
    dst[i] = (char)std::toupper(c);
  }
  dst[i] = '\0';
}

static cn::Puzzle makeBuiltin(uint16_t id, uint32_t date,
                              const char* g0, const char* a0, const char* a1, const char* a2, const char* a3,
                              const char* g1, const char* b0, const char* b1, const char* b2, const char* b3,
                              const char* g2, const char* c0, const char* c1, const char* c2, const char* c3,
                              const char* g3, const char* d0, const char* d1, const char* d2, const char* d3) {
  cn::Puzzle p{};
  p.id = id;
  p.date = date;
  const char* names[4] = {g0, g1, g2, g3};
  const char* words[4][4] = {{a0, a1, a2, a3}, {b0, b1, b2, b3}, {c0, c1, c2, c3}, {d0, d1, d2, d3}};
  for (int g = 0; g < 4; ++g) {
    p.groups[g].level = (uint8_t)g;
    toUpperCopy(p.groups[g].name, sizeof(p.groups[g].name), names[g]);
    for (int m = 0; m < 4; ++m) {
      toUpperCopy(p.groups[g].members[m], sizeof(p.groups[g].members[m]), words[g][m]);
    }
  }
  return p;
}

static void loadBuiltins() {
  gPuzzles.clear();
  gPuzzles.push_back(makeBuiltin(1, 20260101,
      "WET WEATHER", "HAIL", "RAIN", "SLEET", "SNOW",
      "NBA TEAMS", "BUCKS", "HEAT", "JAZZ", "NETS",
      "KEYBOARD KEYS", "OPTION", "RETURN", "SHIFT", "TAB",
      "PALINDROMES", "KAYAK", "LEVEL", "MOM", "RACECAR"));
  gPuzzles.push_back(makeBuiltin(2, 20260102,
      "FOOTWEAR", "BOOT", "LOAFER", "PUMP", "SNEAKER",
      "UNITS OF LENGTH", "FOOT", "LEAGUE", "MILE", "YARD",
      "MAGAZINES", "ESSENCE", "PEOPLE", "TIME", "US",
      "LETTER HOMOPHONES", "ARE", "QUEUE", "SEA", "WHY"));
  gPuzzles.push_back(makeBuiltin(3, 20260103,
      "FACIAL FEATURES", "CHEEK", "EYE", "MOUTH", "NOSE",
      "SYNONYMS FOR EAT", "CHOW", "GOBBLE", "SCARF", "WOLF",
      "DOG BREEDS, INFORMALLY", "LAB", "PEKE", "PIT", "POM",
      "MEMBERS OF A SEPTET", "SEA", "SIN", "SISTER", "WONDER"));
  gPuzzles.push_back(makeBuiltin(4, 20260104,
      "COFFEE DRINKS", "AMERICANO", "CAPPUCCINO", "ESPRESSO", "LATTE",
      "PLANETS", "MARS", "MERCURY", "SATURN", "VENUS",
      "CHESS PIECES", "BISHOP", "KNIGHT", "QUEEN", "ROOK",
      "___ BOARD", "CHALK", "DART", "KEY", "SURF"));
  gPuzzles.push_back(makeBuiltin(5, 20260105,
      "SHADES OF GREEN", "EMERALD", "FOREST", "KELLY", "OLIVE",
      "CARD GAMES", "BRIDGE", "HEARTS", "SPADES", "WAR",
      "TYPES OF PASTA", "PENNE", "RIGATONI", "SHELLS", "ZITI",
      "THINGS WITH KEYS", "FLORIDA", "LOCK", "MAP", "PIANO"));
  gPuzzles.push_back(makeBuiltin(6, 20260106,
      "FRUITS", "APPLE", "DATE", "FIG", "PEAR",
      "PARTS OF A BOOK", "COVER", "INDEX", "LEAF", "SPINE",
      "METALS", "COPPER", "GOLD", "IRON", "LEAD",
      "___ LIGHT", "FLASH", "HIGH", "MOON", "SPOT"));
}

static void saveResults() {
  if (!gResults.empty()) {
    fs_write(kSolvedFile, gResults.data(), (int32_t)gResults.size());
  }
}

static void loadAll() {
  loadBuiltins();
  int32_t sz = fs_file_size(kPackFile);
  if (sz >= (int32_t)sizeof(cn::Puzzle) && sz <= 500000) {
    int count = sz / (int)sizeof(cn::Puzzle);
    if (count > 0 && count <= kMaxCachedPuzzles) {
      std::vector<cn::Puzzle> loaded((size_t)count);
      if (fs_read(kPackFile, loaded.data(), count * (int32_t)sizeof(cn::Puzzle)) ==
          count * (int32_t)sizeof(cn::Puzzle)) {
        gPuzzles = std::move(loaded);
      }
    }
  }
  gResults.assign(gPuzzles.size(), 0);
  int32_t rsz = fs_file_size(kSolvedFile);
  if (rsz > 0 && rsz <= (int32_t)gResults.size()) {
    fs_read(kSolvedFile, gResults.data(), rsz);
  }
}

// Lightweight JSON string extractor for Eyefyre NYT Connections archive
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
      else if (e == 'n') out.push_back(' ');
      else out.push_back(e);
    } else if (c == '"') {
      return true;
    } else {
      out.push_back(c);
    }
  }
  return false;
}

static bool parseSyncedJson(const char* tmpFile) {
  int32_t sz = fs_file_size(tmpFile);
  if (sz <= 64 || sz > 500000) {
    // Eyefyre archive can exceed 512KB; read what was downloaded
    if (sz <= 64) return false;
  }
  std::string raw((size_t)std::min<int32_t>(sz, 500000), '\0');
  int32_t got = fs_read(tmpFile, &raw[0], (int32_t)raw.size());
  fs_delete(tmpFile);
  if (got <= 64) return false;
  raw.resize((size_t)got);

  std::vector<cn::Puzzle> parsed;
  size_t pos = 0;
  while (pos < raw.size()) {
    size_t idPos = raw.find("\"id\":", pos);
    if (idPos == std::string::npos) break;
    pos = idPos + 5;
    while (pos < raw.size() && (raw[pos] == ' ' || raw[pos] == '\n')) ++pos;
    int id = 0;
    while (pos < raw.size() && raw[pos] >= '0' && raw[pos] <= '9') {
      id = id * 10 + (raw[pos++] - '0');
    }
    size_t ansPos = raw.find("\"answers\":", pos);
    if (ansPos == std::string::npos) break;
    pos = ansPos + 10;

    cn::Puzzle pz{};
    pz.id = (uint16_t)id;
    bool ok = true;
    for (int g = 0; g < 4; ++g) {
      size_t grpPos = raw.find("\"group\":", pos);
      if (grpPos == std::string::npos) { ok = false; break; }
      pos = grpPos + 8;
      std::string gName;
      if (!readJsonStr(raw, pos, gName)) { ok = false; break; }
      pz.groups[g].level = (uint8_t)g;
      toUpperCopy(pz.groups[g].name, sizeof(pz.groups[g].name), gName.c_str());

      size_t memPos = raw.find("\"members\":", pos);
      if (memPos == std::string::npos) { ok = false; break; }
      pos = memPos + 10;
      for (int m = 0; m < 4; ++m) {
        std::string w;
        if (!readJsonStr(raw, pos, w)) { ok = false; break; }
        toUpperCopy(pz.groups[g].members[m], sizeof(pz.groups[g].members[m]), w.c_str());
      }
      if (!ok) break;
    }
    if (ok) {
      parsed.push_back(pz);
    }
  }
  if (parsed.empty()) return false;
  // Keep latest kMaxCachedPuzzles (newest first)
  std::reverse(parsed.begin(), parsed.end());
  if ((int)parsed.size() > kMaxCachedPuzzles) parsed.resize((size_t)kMaxCachedPuzzles);
  gPuzzles = std::move(parsed);
  gResults.assign(gPuzzles.size(), 0);
  fs_write(kPackFile, gPuzzles.data(), (int32_t)(gPuzzles.size() * sizeof(cn::Puzzle)));
  saveResults();
  return true;
}

static void startPuzzle(int idx) {
  if (idx < 0 || idx >= (int)gPuzzles.size()) idx = 0;
  gCurIdx = idx;
  gGame.start(gPuzzles[(size_t)idx], rngNext());
  gNotice[0] = '\0';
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
  gfx_header_band("CONNECTIONS");

  int won = 0;
  for (uint8_t r : gResults) if (r == 1) won++;
  char sub[64];
  std::snprintf(sub, sizeof(sub), "%u PUZZLES READY   |   %d SOLVED", (unsigned)gPuzzles.size(), won);
  xui_draw_fitted_centered(XSLATE_FONT_TILE, m, top + 6, full, 24, sub, 1);
  gfx_fill_rect(m, top + 34, full, 2, 1);

  int32_t rowH = 66, gap = 12, y = top + 50;
  xui_draw_button(m, y, full, rowH, "PLAY LATEST", 1, XSLATE_FONT_UI);
  y += rowH + gap;
  xui_draw_button(m, y, full, rowH, "ARCHIVE", 0, XSLATE_FONT_UI);
  y += rowH + gap;
  xui_draw_button(m, y, full, rowH, "RANDOM PUZZLE", 0, XSLATE_FONT_UI);
  y += rowH + gap;
  xui_draw_button(m, y, full, rowH, "SYNC NYT ARCHIVE", 0, XSLATE_FONT_UI);
  y += rowH + gap;
  xui_draw_button(m, y, full, rowH, "HOW TO PLAY", 0, XSLATE_FONT_UI);

  xui_draw_button(m, sh - m - 52, full, 52, "EXIT", 0, XSLATE_FONT_UI);
  gfx_commit(XSLATE_REFRESH_FAST);
}

static void renderPlay() {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  gfx_clear(0);
  char hdr[32];
  std::snprintf(hdr, sizeof(hdr), "CONNECTIONS #%u", gGame.puzzle().id);
  gfx_header_band(hdr);

  // Notice / Mistakes dots line
  if (gNotice[0]) {
    xui_draw_fitted_centered(XSLATE_FONT_TILE, m, top + 4, full, 24, gNotice, 1);
  } else {
    char mLine[48];
    std::snprintf(mLine, sizeof(mLine), "MISTAKES REMAINING: %d / %d", gGame.mistakesLeft(), cn::kMaxMistakes);
    xui_draw_fitted_centered(XSLATE_FONT_TILE, m, top + 4, full, 24, mLine, 1);
  }

  int32_t btnH = 50;
  int32_t btnY = sh - m - btnH;
  int32_t boardTop = top + 34;
  int32_t boardH = btnY - boardTop - 12;
  int32_t rowGap = 8;
  int32_t rowH = (boardH - 3 * rowGap) / 4;
  if (rowH > 120) rowH = 120;

  int revealed = gGame.revealedCount();
  int curRow = 0;

  // Solved / Revealed group banners
  for (int g = 0; g < revealed && curRow < 4; ++g, ++curRow) {
    const auto& grp = gGame.solvedGroup(g);
    int32_t y = boardTop + curRow * (rowH + rowGap);
    if (g == 0) {
      gfx_rect(m, y, full, rowH, 3, 1);
    } else if (g == 1) {
      xui_fill_dither(m, y, full, rowH, 0);
      gfx_rect(m, y, full, rowH, 2, 1);
    } else if (g == 2) {
      gfx_rect(m, y, full, rowH, 4, 1);
      gfx_rect(m + 6, y + 6, full - 12, rowH - 12, 1, 1);
    } else {
      gfx_fill_rect(m, y, full, rowH, 1);
    }
    int32_t ink = (g == 3) ? 0 : 1;
    xui_draw_fitted_centered(XSLATE_FONT_UI, m + 10, y + 6, full - 20, rowH / 2 - 4, grp.name, ink);
    char mems[160];
    std::snprintf(mems, sizeof(mems), "%s, %s, %s, %s", grp.members[0], grp.members[1], grp.members[2], grp.members[3]);
    xui_draw_fitted_centered(XSLATE_FONT_TILE, m + 10, y + rowH / 2, full - 20, rowH / 2 - 6, mems, ink);
  }

  // Remaining unsolved tiles (4 columns)
  if (gGame.result() == cn::Result::Playing) {
    int nTiles = gGame.tileCount();
    int32_t colGap = 6;
    int32_t tileW = (full - 3 * colGap) / 4;
    for (int i = 0; i < nTiles; ++i) {
      int r = curRow + (i / 4);
      int c = i % 4;
      int32_t tx = m + c * (tileW + colGap);
      int32_t ty = boardTop + r * (rowH + rowGap);
      bool sel = gGame.isSelected(i);
      xui_draw_button(tx, ty, tileW, rowH, gGame.tileWord(i), sel ? 1 : 0, XSLATE_FONT_TILE);
    }
  }

  // Bottom controls
  if (gGame.result() == cn::Result::Playing) {
    int32_t bw = (full - 24) / 4;
    xui_draw_button(m, btnY, bw, btnH, "SHUFFLE", 0, XSLATE_FONT_TILE);
    xui_draw_button(m + bw + 8, btnY, bw, btnH, "CLEAR", 0, XSLATE_FONT_TILE);
    bool canSub = gGame.canSubmit() && !gGame.selectionAlreadyGuessed();
    xui_draw_button(m + 2 * (bw + 8), btnY, bw, btnH, "SUBMIT", canSub ? 1 : 0, XSLATE_FONT_TILE);
    xui_draw_button(m + 3 * (bw + 8), btnY, bw, btnH, "MENU", 0, XSLATE_FONT_TILE);
  } else {
    int32_t half = (full - 10) / 2;
    xui_draw_button(m, btnY, half, btnH, "NEXT PUZZLE", 1, XSLATE_FONT_UI);
    xui_draw_button(m + half + 10, btnY, half, btnH, "MENU", 0, XSLATE_FONT_UI);
  }

  gfx_commit(XSLATE_REFRESH_FAST);
}

static void renderArchive() {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  gfx_clear(0);
  gfx_header_band("CONNECTIONS ARCHIVE");

  const int perPage = 7;
  int total = (int)gPuzzles.size();
  int start = gArchivePage * perPage;
  int32_t rowH = 60;
  int32_t y = top + 12;

  for (int i = 0; i < perPage && start + i < total; ++i) {
    int idx = start + i;
    char lbl[40];
    std::snprintf(lbl, sizeof(lbl), "PUZZLE #%u", gPuzzles[(size_t)idx].id);
    const char* badge = gResults[(size_t)idx] == 1 ? "SOLVED" : (gResults[(size_t)idx] == 2 ? "MISSED" : "PLAY");
    gfx_rect(m, y, full, rowH, 2, 1);
    gfx_draw_caps_centered(XSLATE_FONT_UI, m + 12, y, rowH, lbl, 1);
    int32_t bw = gfx_text_w(XSLATE_FONT_TILE, badge);
    gfx_draw_caps_centered(XSLATE_FONT_TILE, m + full - bw - 12, y, rowH, badge, 1);
    y += rowH + 8;
  }

  int32_t btnY = sh - m - 52;
  int32_t bw = (full - 16) / 3;
  xui_draw_button(m, btnY, bw, 52, "OLDER", 0, XSLATE_FONT_TILE);
  xui_draw_button(m + bw + 8, btnY, bw, 52, "NEWER", 0, XSLATE_FONT_TILE);
  xui_draw_button(m + 2 * (bw + 8), btnY, bw, 52, "BACK", 1, XSLATE_FONT_TILE);
  gfx_commit(XSLATE_REFRESH_FAST);
}

static void renderSync() {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  gfx_clear(0);
  gfx_header_band("SYNC CONNECTIONS");

  int32_t cardY = top + 36, cardH = 260;
  gfx_rect(m, cardY, full, cardH, 3, 1);
  xui_draw_wrapped(XSLATE_FONT_UI, m + 18, cardY + 20, full - 36, cardH - 96, gSyncStatus, 1, 1);

  int32_t barX = m + 28, barW = full - 56, barY = cardY + cardH - 64, barH = 28;
  gfx_rect(barX, barY, barW, barH, 2, 1);
  int pct = (gSyncStep == 0) ? (gPuzzles.size() > 6 ? 100 : 0) : (gSyncStep == 1 ? 15 : (gSyncStep == 2 ? 45 : 80));
  if (pct > 0) gfx_fill_rect(barX + 3, barY + 3, ((barW - 6) * pct) / 100, barH - 6, 1);

  int32_t btnY = sh - m - 52;
  int32_t half = (full - 12) / 2;
  xui_draw_button(m, btnY, half, 52, gSyncStep == 1 ? "JOINING..." : (gSyncStep > 0 ? "SYNCING..." : "SYNC NOW"),
                  gSyncStep == 0 ? 1 : 0, XSLATE_FONT_UI);
  xui_draw_button(m + half + 12, btnY, half, 52, "BACK", 0, XSLATE_FONT_UI);
  gfx_commit(XSLATE_REFRESH_FAST);
  if (gSyncStep >= 2) gSyncRendered = true;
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
      "FIND FOUR GROUPS OF FOUR WORDS THAT SHARE A COMMON THREAD.\n\n"
      "SELECT FOUR TILES AND TAP SUBMIT. YOU HAVE 4 MISTAKES PER PUZZLE. A NEAR MISS OF 3 OUT OF 4 TELLS YOU 'ONE AWAY!'\n\n"
      "USE SYNC NYT ARCHIVE OVER WI-FI TO DOWNLOAD UP TO 120 REAL NYT CONNECTIONS PUZZLES.";
  xui_draw_wrapped(XSLATE_FONT_TILE, m, top + 20, full, sh - m - 76 - (top + 20), kRules, 1, 0);
  xui_draw_button(m, sh - m - 52, full, 52, "BACK", 1, XSLATE_FONT_UI);
  gfx_commit(XSLATE_REFRESH_FAST);
}

}  // namespace

extern "C" {

XSLATE_EXPORT(app_init) void app_init(void) {
  gRng = (uint32_t)sys_seed() ^ 0x434F4E4Eu;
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
      std::snprintf(gSyncStatus, sizeof(gSyncStatus), "STEP 1/2: DOWNLOADING NYT CONNECTIONS ARCHIVE...");
      sys_request_update();
    } else if (r < 0) {
      gSyncStep = 0;
      std::snprintf(gSyncStatus, sizeof(gSyncStatus), "WI-FI NOT CONNECTED. TAP SYNC NOW TO TRY AGAIN.");
      sys_request_update();
    }
    return;
  }

  if (gScreen == Screen::Sync && gSyncStep >= 2 && gSyncRendered) {
    if (gSyncStep == 2) {
      int32_t got = net_download_file(kSyncUrl, "tmp_conn.json");
      if (got > 0) {
        gSyncStep = 3;
        gSyncRendered = false;
        std::snprintf(gSyncStatus, sizeof(gSyncStatus), "STEP 2/2: PARSING NYT PUZZLES...");
      } else {
        gSyncStep = 0;
        std::snprintf(gSyncStatus, sizeof(gSyncStatus), "DOWNLOAD FAILED. CHECK WI-FI AND TRY AGAIN.");
      }
    } else if (gSyncStep == 3) {
      if (parseSyncedJson("tmp_conn.json")) {
        std::snprintf(gSyncStatus, sizeof(gSyncStatus), "SYNC COMPLETE! %u NYT PUZZLES READY.",
                      (unsigned)gPuzzles.size());
      } else {
        std::snprintf(gSyncStatus, sizeof(gSyncStatus), "COULD NOT PARSE ARCHIVE. OFFLINE PACK KEPT.");
      }
      gSyncStep = 0;
    }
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
  if (gScreen == Screen::Archive) {
    int32_t swp = input_was_swipe();
    int maxPg = std::max(0, ((int)gPuzzles.size() - 1) / 7);
    if ((swp == 1 || input_was_pressed(XSLATE_BTN_DOWN)) && gArchivePage < maxPg) { gArchivePage++; dirty = true; }
    if ((swp == 2 || input_was_pressed(XSLATE_BTN_UP)) && gArchivePage > 0) { gArchivePage--; dirty = true; }
  }

  int32_t tx = 0, ty = 0;
  if (input_was_touch_down(&tx, &ty)) {
    int32_t sw = gfx_screen_w();
    int32_t sh = gfx_screen_h();
    int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
    int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
    int32_t full = sw - 2 * m;

    if (gScreen == Screen::Menu) {
      if (ty >= sh - m - 52) { sys_leave(); return; }
      int32_t y = top + 50, rowH = 66, gap = 12;
      if (ty >= y) {
        int idx = (ty - y) / (rowH + gap);
        if (idx == 0) startPuzzle(0);
        else if (idx == 1) { gArchivePage = 0; gScreen = Screen::Archive; }
        else if (idx == 2) startPuzzle((int)(rngNext() % (uint32_t)gPuzzles.size()));
        else if (idx == 3) gScreen = Screen::Sync;
        else if (idx == 4) gScreen = Screen::HowTo;
        dirty = true;
      }
    } else if (gScreen == Screen::Play) {
      int32_t btnH = 50, btnY = sh - m - btnH;
      if (ty >= btnY) {
        if (gGame.result() == cn::Result::Playing) {
          int32_t bw = (full - 24) / 4;
          int idx = (tx - m) / (bw + 8);
          if (idx == 0) { gGame.shuffle(rngNext()); gNotice[0] = '\0'; }
          else if (idx == 1) { gGame.deselectAll(); gNotice[0] = '\0'; }
          else if (idx == 2) {
            auto res = gGame.submit();
            if (res == cn::Guess::OneAway) std::snprintf(gNotice, sizeof(gNotice), "ONE AWAY!");
            else if (res == cn::Guess::AlreadyGuessed) std::snprintf(gNotice, sizeof(gNotice), "ALREADY GUESSED!");
            else if (res == cn::Guess::Wrong) std::snprintf(gNotice, sizeof(gNotice), "NOT A GROUP");
            else if (res == cn::Guess::Solved) std::snprintf(gNotice, sizeof(gNotice), "GROUP FOUND!");
            if (gGame.result() != cn::Result::Playing) {
              gResults[(size_t)gCurIdx] = (gGame.result() == cn::Result::Won) ? 1 : 2;
              saveResults();
              std::snprintf(gNotice, sizeof(gNotice),
                            gGame.result() == cn::Result::Won ? "PUZZLE SOLVED!" : "OUT OF MISTAKES");
            }
          } else {
            gScreen = Screen::Menu;
          }
        } else {
          int32_t half = (full - 10) / 2;
          if (tx < m + half) startPuzzle((gCurIdx + 1) % (int)gPuzzles.size());
          else gScreen = Screen::Menu;
        }
        dirty = true;
      } else if (gGame.result() == cn::Result::Playing) {
        int32_t boardTop = top + 34;
        int32_t boardH = btnY - boardTop - 12;
        int32_t rowGap = 8;
        int32_t rowH = std::min<int32_t>(120, (boardH - 3 * rowGap) / 4);
        int revealed = gGame.revealedCount();
        int r = (ty - boardTop) / (rowH + rowGap);
        if (ty >= boardTop && r >= revealed && r < 4 && tx >= m && tx < m + full) {
          int32_t colGap = 6;
          int32_t tileW = (full - 3 * colGap) / 4;
          int c = (tx - m) / (tileW + colGap);
          int tileIdx = (r - revealed) * 4 + c;
          if (c >= 0 && c < 4 && tileIdx >= 0 && tileIdx < gGame.tileCount()) {
            gGame.toggleTile(tileIdx);
            gNotice[0] = '\0';
            dirty = true;
          }
        }
      }
    } else if (gScreen == Screen::Archive) {
      int32_t btnY = sh - m - 52;
      int maxPg = std::max(0, ((int)gPuzzles.size() - 1) / 7);
      if (ty >= btnY) {
        int32_t bw = (full - 16) / 3;
        if (tx < m + bw) { if (gArchivePage < maxPg) gArchivePage++; }
        else if (tx < m + 2 * bw + 8) { if (gArchivePage > 0) gArchivePage--; }
        else gScreen = Screen::Menu;
        dirty = true;
      } else {
        int row = (ty - (top + 12)) / 68;
        int idx = gArchivePage * 7 + row;
        if (row >= 0 && row < 7 && idx < (int)gPuzzles.size()) {
          startPuzzle(idx);
          dirty = true;
        }
      }
    } else if (gScreen == Screen::Sync) {
      int32_t btnY = sh - m - 52, half = (full - 12) / 2;
      if (ty >= btnY) {
        if (tx < m + half && gSyncStep == 0) {
          int32_t r = net_connect();
          if (r == 1) {
            gSyncStep = 2;
            gSyncRendered = false;
            std::snprintf(gSyncStatus, sizeof(gSyncStatus), "STEP 1/2: DOWNLOADING NYT CONNECTIONS ARCHIVE...");
            dirty = true;
          } else if (r == 0) {
            gSyncStep = 1;
            gSyncRendered = false;
            std::snprintf(gSyncStatus, sizeof(gSyncStatus), "CONNECTING TO WI-FI...");
          } else {
            std::snprintf(gSyncStatus, sizeof(gSyncStatus), "WI-FI NOT CONNECTED. TAP SYNC NOW TO TRY AGAIN.");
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
    case Screen::Archive: renderArchive(); break;
    case Screen::Sync: renderSync(); break;
    case Screen::HowTo: renderHowTo(); break;
  }
}

XSLATE_EXPORT(app_on_exit) void app_on_exit(void) { saveResults(); }

}  // extern "C"
