// Chess Study — Native Extended-Dessen (RV32IMC) C++17 app for XSlate.
// Zero WASM shim, no exceptions/RTTI, fixed static buffers within 512 KB VM.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "builtin_engine.h"
#include "chess_board.h"
#include "chess_pieces.h"
#include "coach_analyzer.h"
#include "dessen.h"
#include "dessen_calls.h"
#include "lichess_json.h"
#include "puzzle_format.h"
#include "sha256.h"
#include "starter_puzzles.h"
#include "uci_parser.h"

namespace {

// ============================================================================
// Constants & Limits
// ============================================================================
constexpr int kMaxSavedGames = 50;
constexpr int kMaxInstalledPacks = 8;
constexpr int kMaxManifestPacks = 8;
constexpr int kMaxLichessGames = 20;
constexpr int kMaxLichessChallenges = 10;
constexpr int kMaxQueuedMoves = 32;
constexpr uint32_t kSf11ArenaKb = 3072;
constexpr uint32_t kWorkerStepBudget = 500000;
constexpr uint32_t kRefreshFullEvery = 10;

constexpr char kDefaultPacksManifestUrl[] =
    "https://raw.githubusercontent.com/glintux/XSlate-Apps/main/engines/stockfish-dvm/dist/packs_manifest.json";
constexpr char kFallbackPacksManifestUrl[] =
    "https://github.com/glintux/XSlate-Apps/releases/download/chess-study-packs-v1/packs_manifest.json";

enum class Screen : uint8_t {
  Menu = 0,
  Game,
  Puzzle,
  ReviewList,
  Review,
  LinkPlay,
  Lichess,
  Packs,
  Settings,
};

enum class GameMode : uint8_t {
  OfflineAi = 0,
  Study,
  LinkPlay,
  Lichess,
};

// ============================================================================
// Persistent Data Structs (flat files under /app/)
// ============================================================================
struct Settings {
  uint32_t magic = 0x31305343u;  // "CS01"
  uint8_t useSf11 = 0;           // 0 = Built-in, 1 = Stockfish 11 (if installed)
  uint8_t aiLevel = 3;           // 1..8
  uint8_t activeTutor = 1;       // 0/1
  uint8_t playWhite = 1;         // 0/1
  uint8_t flipBoard = 0;         // 0/1
  uint8_t reserved[3]{};
};

struct PuzzleProgress {
  uint32_t magic = 0x31305043u;  // "CP01"
  uint16_t rating = 1200;
  uint16_t streak = 0;
  uint32_t solved = 0;
  uint32_t nextIdx = 0;
};

struct InstalledPack {
  char id[24]{};
  char filename[32]{};
  char version[16]{};
  uint16_t arenaKb = 0;
  uint8_t isEngine = 0;
  uint8_t reserved = 0;
};

struct InstalledPacksFile {
  uint32_t magic = 0x31304b43u;  // "CK01"
  uint32_t count = 0;
  InstalledPack items[kMaxInstalledPacks]{};
};

struct GameIndexEntry {
  uint16_t slot = 0;       // 1..50 -> g_NNNN.pgn
  uint16_t plyCount = 0;
  char white[16]{};
  char black[16]{};
  char result[8]{};
  uint8_t reserved = 0;
};

struct GameIndexFile {
  uint32_t magic = 0x31304947u;  // "GI01"
  uint16_t count = 0;
  uint16_t nextSlot = 1;
  GameIndexEntry items[kMaxSavedGames]{};
};

struct QueuedLichessMove {
  char gameId[16]{};
  char uci[8]{};
  char fen[96]{};
};

struct LichessQueueFile {
  uint32_t magic = 0x3130514cu;  // "LQ01"
  uint32_t count = 0;
  QueuedLichessMove items[kMaxQueuedMoves]{};
};

struct ReviewPly {
  int16_t evalCp = 0;  // White's perspective
  int16_t mateIn = 0;  // White's perspective (+N white mates, -N black mates)
  cs::Move played{};
  cs::Move best{};
  uint8_t quality = 0;  // cs::MoveQuality
  uint8_t pad = 0;
};

struct Rect {
  int x = 0, y = 0, w = 0, h = 0;
  bool contains(int px, int py) const {
    return w > 0 && h > 0 && px >= x && py >= y && px < x + w && py < y + h;
  }
};

struct Btn {
  Rect r{};
  const char* label = "";
  int id = 0;
  bool enabled = true;
};

// ============================================================================
// Static Application State (BSS — keeps stack tiny)
// ============================================================================
static dsn_device_info gDev{};
static int gW = 480;
static int gH = 800;
static int gMinTouch = 48;
static int gHeaderH = 48;
static uint32_t gBoardDraws = 0;

static Screen gScreen = Screen::Menu;
static Screen gReturnScreen = Screen::Menu;
static GameMode gMode = GameMode::OfflineAi;

static Settings gSettings{};
static PuzzleProgress gPuzProg{};
static InstalledPacksFile gPacks{};
static GameIndexFile gGamesIdx{};
static LichessQueueFile gQueue{};

static cs::BuiltInEngine gEngine;
static cs::ChessBoard gBoard;
static cs::PgnGame gGame;
static cs::UciParser gUci;
static cs::PuzzlePack gCpzPack;
static cs::CoachHint gHint{};
static cs::SearchResult gLastSearch{};

static uint8_t gHttpBuf[16384];
static uint8_t gScratch[4096];
static char gPathBuf[256];
static char gStatusLine[128];
static char gStatusLine2[128];
static char gBanner[128];

// Game screen interactive state
static int gSelectedSq = -1;
static cs::Move gLastMove{};
static int gHintLevel = 0;  // 0=none, 1=nudge, 2=origin, 3=arrow+why
static bool gShowEval = false;
static int gLastEvalCp = 0;
static int gLastMateIn = 0;
static bool gGameOver = false;
static bool gGameArchived = false;
static bool gBoardFlipped = false;

// Promotion modal state
static bool gPromoOpen = false;
static int gPromoFrom = -1;
static int gPromoTo = -1;

// Active Tutor modal state
static bool gTutorOpen = false;
static cs::Move gTutorMove{};
static char gTutorMsg[128];

// LinkPlay state
static bool gLinkActive = false;
static bool gLinkIsWhite = true;
static bool gLinkMyTurn = false;
static int gLinkState = 0;
static char gLinkPeer[32];

// Lichess state
static char gLichessTok[96];
static char gLichessUser[32];
static cs::LichessGame gLichessGames[kMaxLichessGames];
static int gLichessGameCount = 0;
static cs::LichessChallenge gLichessChallenges[kMaxLichessChallenges];
static int gLichessChallengeCount = 0;
static char gActiveLichessId[16];
static bool gActiveLichessWhite = true;
static bool gActiveLichessMyTurn = false;
static int gLichessCursor = 0;

// Packs manager state
static cs::PackManifestEntry gManifestPacks[kMaxManifestPacks];
static int gManifestPackCount = 0;
static int gPacksCursor = 0;

// Puzzle trainer state
static cs::PuzzleRecord gCurPuzzle{};
static uint32_t gCurPuzzleIdx = 0;
static bool gPuzzleSetupDone = false;
static bool gPuzzleSolved = false;
static bool gPuzzleFailedOnce = false;
static int gPuzzleHintLevel = 0;
static bool gPuzzleUsingCpz = false;
static uint32_t gPuzzleCpzCount = 0;
static char gPuzzleCpzPath[256];
static int gActiveCpzPackIdx = -1;

// Review state
static ReviewPly gReviewPlies[cs::PgnGame::kMaxPlies];
static int gReviewPlyCount = 0;
static int gReviewCursor = 0;  // 0 = start position, k = after moves[k-1]
static int gReviewWhiteAcc = 0;
static int gReviewBlackAcc = 0;
static int gReviewInacc = 0;
static int gReviewMistake = 0;
static int gReviewBlunder = 0;
static bool gReviewSfDone = false;
static int gReviewListCursor = 0;
static bool gReviewScanning = false;

// Menu & Settings cursors
static int gMenuCursor = 0;
static int gSettingsCursor = 0;

// Worker state
static bool gWorkerOpen = false;
static bool gWorkerReady = false;

// Board layout geometry (computed dynamically per orientation)
static int gBoardX = 0, gBoardY = 0, gSqSize = 40;
static Rect gBackRect{};
static Btn gBtns[8];
static int gBtnCount = 0;
static Rect gMenuRows[10];
static int gMenuRowCount = 0;

// ============================================================================
// Tiny String Helpers (freestanding-safe)
// ============================================================================
static int slen(const char* s) {
  int n = 0;
  while (s && s[n]) ++n;
  return n;
}

static void scopy(char* dst, size_t cap, const char* src) {
  if (!dst || cap == 0) return;
  size_t i = 0;
  if (src) {
    while (src[i] && i + 1 < cap) {
      dst[i] = src[i];
      ++i;
    }
  }
  dst[i] = '\0';
}

static bool seq(const char* a, const char* b) {
  if (!a || !b) return false;
  while (*a && *b) {
    if (*a++ != *b++) return false;
  }
  return *a == *b;
}

static bool containsStr(const char* hay, const char* needle) {
  if (!hay || !needle || !*needle) return false;
  for (int i = 0; hay[i]; ++i) {
    int j = 0;
    while (needle[j] && hay[i + j] == needle[j]) ++j;
    if (!needle[j]) return true;
  }
  return false;
}

static void setStatus(const char* l1, const char* l2 = "") {
  scopy(gStatusLine, sizeof(gStatusLine), l1 ? l1 : "");
  scopy(gStatusLine2, sizeof(gStatusLine2), l2 ? l2 : "");
}

static void logMsg(const char* msg) {
  if (msg) dsn_xs_log(msg, slen(msg));
}

static int appPath(const char* name, char* out, int cap) {
  return dsn_config_path(name, out, cap);
}

static int readAppFile(const char* name, void* buf, int cap) {
  int n = appPath(name, gPathBuf, sizeof(gPathBuf));
  if (n < 0) return n;
  return dsn_fs_read(gPathBuf, n, buf, cap);
}

static int writeAppFile(const char* name, const void* buf, int len) {
  int n = appPath(name, gPathBuf, sizeof(gPathBuf));
  if (n < 0) return n;
  return dsn_fs_write(gPathBuf, n, buf, len);
}

static int deleteAppFile(const char* name) {
  int n = appPath(name, gPathBuf, sizeof(gPathBuf));
  if (n < 0) return n;
  return dsn_fs_delete(gPathBuf, n);
}

static int appFileSize(const char* name) {
  int n = appPath(name, gPathBuf, sizeof(gPathBuf));
  if (n < 0) return n;
  return dsn_xs_fs_size(gPathBuf, n);
}

// ============================================================================
// Drawing Helpers
// ============================================================================
static void refreshFast() { dsn_xs_refresh(DSN_REFRESH_FAST); }
static void refreshFull() {
  gBoardDraws = 0;
  dsn_xs_refresh(DSN_REFRESH_FULL);
}
static void refreshBoard() {
  ++gBoardDraws;
  if (gBoardDraws >= kRefreshFullEvery) {
    refreshFull();
  } else {
    refreshFast();
  }
}

static int textW(const char* s, int font) {
  if (!s || !*s) return 0;
  return (int)(dsn_measure_text(s, slen(s), font, 0) >> 16);
}

static void drawTextBox(int x, int y, int w, int h, const char* s, int font, int align, int maxLines, int flags = 0) {
  if (!s || !*s) return;
  dsn_text_box(x, y, w, h, s, slen(s), font, align, maxLines, flags);
}

static void drawBusyBanner(const char* msg) {
  if (!msg || !*msg) return;
  dsn_fill(0, gH - 42, gW, 42, DSN_BLACK);
  drawTextBox(8, gH - 40, gW - 16, 38, msg, DSN_FONT_SMALL, DSN_ALIGN_CENTER, 1,
              DSN_TEXT_INVERTED | DSN_TEXT_BOLD);
  refreshFast();
}

static void drawHeader(const char* title, const char* rightBadge = nullptr) {
  dsn_fill(0, 0, gW, gHeaderH, DSN_WHITE);
  dsn_fill(0, gHeaderH - 2, gW, 2, DSN_BLACK);

  const int bw = gMinTouch > 56 ? gMinTouch : 56;
  gBackRect = {4, 4, bw, gHeaderH - 8};
  dsn_back_button(gBackRect.x, gBackRect.y, gBackRect.w, gBackRect.h);
  dsn_stroke(gBackRect.x, gBackRect.y, gBackRect.w, gBackRect.h, DSN_BLACK, 2, 4, DSN_CORNERS_ALL);
  drawTextBox(gBackRect.x, gBackRect.y, gBackRect.w, gBackRect.h, "< BACK", DSN_FONT_SMALL, DSN_ALIGN_CENTER, 1,
              DSN_TEXT_BOLD);

  int badgeW = 0;
  if (rightBadge && rightBadge[0]) {
    badgeW = textW(rightBadge, DSN_FONT_SMALL) + 18;
    if (badgeW < 52) badgeW = 52;
    if (badgeW > gW / 3) badgeW = gW / 3;
    const int rx = gW - badgeW - 6;
    dsn_fill_round(rx, 6, badgeW, gHeaderH - 12, DSN_BLACK, 4, DSN_CORNERS_ALL);
    drawTextBox(rx, 6, badgeW, gHeaderH - 12, rightBadge, DSN_FONT_SMALL, DSN_ALIGN_CENTER, 1,
                DSN_TEXT_INVERTED | DSN_TEXT_BOLD);
    badgeW += 10;
  }

  const int tx = gBackRect.x + gBackRect.w + 6;
  const int tw = gW - tx - badgeW - 6;
  drawTextBox(tx, 2, tw, gHeaderH - 4, title, DSN_FONT_BODY, DSN_ALIGN_CENTER, 1, DSN_TEXT_BOLD);
}

static void addBtn(int idx, int x, int y, int w, int h, const char* label, int id, bool enabled = true) {
  if (idx < 0 || idx >= 8) return;
  gBtns[idx] = {{x, y, w, h}, label, id, enabled};
  if (idx + 1 > gBtnCount) gBtnCount = idx + 1;
}

static void drawBtn(const Btn& b, bool inverted = false) {
  const int bg = inverted ? DSN_BLACK : DSN_WHITE;
  const int fgFlags = inverted ? (DSN_TEXT_INVERTED | DSN_TEXT_BOLD) : DSN_TEXT_BOLD;
  dsn_fill_round(b.r.x, b.r.y, b.r.w, b.r.h, bg, 4, DSN_CORNERS_ALL);
  dsn_stroke(b.r.x, b.r.y, b.r.w, b.r.h, b.enabled ? DSN_BLACK : DSN_DARK_GRAY, 2, 4, DSN_CORNERS_ALL);
  drawTextBox(b.r.x + 2, b.r.y, b.r.w - 4, b.r.h, b.label, DSN_FONT_SMALL, DSN_ALIGN_CENTER, 1, fgFlags);
}

static void formatEval(int cp, int mateIn, char out[20]) {
  if (mateIn > 0) {
    snprintf(out, 20, "M+%d", mateIn);
  } else if (mateIn < 0) {
    snprintf(out, 20, "M%d", mateIn);
  } else {
    int absCp = cp < 0 ? -cp : cp;
    snprintf(out, 20, "%s%d.%d", cp >= 0 ? "+" : "-", absCp / 100, (absCp % 100) / 10);
  }
}

static void formatSq(int sq, char out[3]) {
  out[0] = (char)('a' + cs::sqFile(sq));
  out[1] = (char)('1' + cs::sqRank(sq));
  out[2] = '\0';
}

// ============================================================================
// Persistence
// ============================================================================
static void saveSettings() { writeAppFile("settings.bin", &gSettings, sizeof(gSettings)); }

static void loadSettings() {
  Settings tmp{};
  if (readAppFile("settings.bin", &tmp, sizeof(tmp)) == (int)sizeof(tmp) && tmp.magic == 0x31305343u) {
    gSettings = tmp;
    if (gSettings.aiLevel < 1) gSettings.aiLevel = 1;
    if (gSettings.aiLevel > 8) gSettings.aiLevel = 8;
  }
}

static void savePuzzleProgress() { writeAppFile("puzzles_prog.bin", &gPuzProg, sizeof(gPuzProg)); }

static void loadPuzzleProgress() {
  PuzzleProgress tmp{};
  if (readAppFile("puzzles_prog.bin", &tmp, sizeof(tmp)) == (int)sizeof(tmp) && tmp.magic == 0x31305043u) {
    gPuzProg = tmp;
  }
}

static void saveInstalledPacks() { writeAppFile("installed_packs.bin", &gPacks, sizeof(gPacks)); }

static void loadInstalledPacks() {
  InstalledPacksFile tmp{};
  if (readAppFile("installed_packs.bin", &tmp, sizeof(tmp)) == (int)sizeof(tmp) && tmp.magic == 0x31304b43u &&
      tmp.count <= kMaxInstalledPacks) {
    gPacks = tmp;
  }
}

static int findInstalledPack(const char* id) {
  for (uint32_t i = 0; i < gPacks.count; ++i) {
    if (seq(gPacks.items[i].id, id)) return (int)i;
  }
  return -1;
}

static bool hasSf11Installed() {
  const int idx = findInstalledPack("sf11-classic");
  if (idx < 0) return false;
  return appFileSize(gPacks.items[idx].filename) > 0;
}

static void saveGamesIndex() { writeAppFile("games.idx", &gGamesIdx, sizeof(gGamesIdx)); }

static void loadGamesIndex() {
  GameIndexFile tmp{};
  if (readAppFile("games.idx", &tmp, sizeof(tmp)) == (int)sizeof(tmp) && tmp.magic == 0x31304947u &&
      tmp.count <= kMaxSavedGames) {
    gGamesIdx = tmp;
    if (gGamesIdx.nextSlot < 1 || gGamesIdx.nextSlot > kMaxSavedGames) gGamesIdx.nextSlot = 1;
  }
}

static void saveCurrentPgn() {
  int n = gGame.exportPgn((char*)gScratch, sizeof(gScratch));
  if (n > 0) writeAppFile("current.pgn", gScratch, n);
}

static bool loadCurrentPgn() {
  int n = readAppFile("current.pgn", gScratch, (int)sizeof(gScratch) - 1);
  if (n <= 0) return false;
  gScratch[n] = '\0';
  return gGame.importPgn((const char*)gScratch);
}

static void archiveGame(const char* resultStr) {
  if (gGame.plyCount <= 0 || gGameArchived) return;
  if (resultStr && resultStr[0]) scopy(gGame.result, sizeof(gGame.result), resultStr);
  const uint16_t slot = gGamesIdx.nextSlot;
  gGamesIdx.nextSlot = (slot >= kMaxSavedGames) ? 1 : (uint16_t)(slot + 1);

  char fname[24];
  snprintf(fname, sizeof(fname), "g_%04u.pgn", (unsigned)slot);
  int n = gGame.exportPgn((char*)gScratch, sizeof(gScratch));
  if (n > 0) writeAppFile(fname, gScratch, n);

  GameIndexEntry e{};
  e.slot = slot;
  e.plyCount = (uint16_t)gGame.plyCount;
  scopy(e.white, sizeof(e.white), gGame.white[0] ? gGame.white : "White");
  scopy(e.black, sizeof(e.black), gGame.black[0] ? gGame.black : "Black");
  scopy(e.result, sizeof(e.result), gGame.result[0] ? gGame.result : "*");

  // Shift right so newest game is at index 0.
  int limit = gGamesIdx.count < kMaxSavedGames ? gGamesIdx.count : (kMaxSavedGames - 1);
  for (int i = limit; i > 0; --i) gGamesIdx.items[i] = gGamesIdx.items[i - 1];
  gGamesIdx.items[0] = e;
  if (gGamesIdx.count < kMaxSavedGames) ++gGamesIdx.count;
  saveGamesIndex();
  gGameArchived = true;
}

static void saveQueue() { writeAppFile("lichess_queue.bin", &gQueue, sizeof(gQueue)); }

static void loadQueue() {
  LichessQueueFile tmp{};
  if (readAppFile("lichess_queue.bin", &tmp, sizeof(tmp)) == (int)sizeof(tmp) && tmp.magic == 0x3130514cu &&
      tmp.count <= kMaxQueuedMoves) {
    gQueue = tmp;
  }
}

static void loadLichessToken() {
  gLichessTok[0] = '\0';
  int n = readAppFile("lichess.tok", gLichessTok, (int)sizeof(gLichessTok) - 1);
  if (n > 0) {
    while (n > 0 && (gLichessTok[n - 1] == '\n' || gLichessTok[n - 1] == '\r' || gLichessTok[n - 1] == ' ')) --n;
    gLichessTok[n] = '\0';
  }
}

static void loadCachedLichessGames() {
  int n = readAppFile("lichess_games.json", gHttpBuf, (int)sizeof(gHttpBuf) - 1);
  if (n > 0) {
    gHttpBuf[n] = '\0';
    gLichessGameCount = cs::parseLichessPlaying((const char*)gHttpBuf, gLichessGames, kMaxLichessGames);
  }
}

static void loadCachedManifest() {
  int n = readAppFile("packs_manifest.json", gHttpBuf, (int)sizeof(gHttpBuf) - 1);
  if (n > 0) {
    gHttpBuf[n] = '\0';
    gManifestPackCount = cs::parsePacksManifest((const char*)gHttpBuf, gManifestPacks, kMaxManifestPacks);
  }
}

// ============================================================================
// Worker Lifecycle (Stockfish 11 Classical sidecar in 3 MB PSRAM arena)
// ============================================================================
static void closeWorker() {
  if (gWorkerOpen) {
    dsn_xs_worker_close();
    gWorkerOpen = false;
    gWorkerReady = false;
  }
}

static bool sendWorkerLine(const char* s) {
  if (!gWorkerOpen || !s) return false;
  int len = slen(s);
  int sent = 0;
  uint32_t t0 = dsn_xs_millis();
  while (sent < len) {
    int n = dsn_xs_worker_send(s + sent, len - sent);
    if (n < 0) return false;
    sent += n;
    if (sent < len) {
      if (dsn_xs_millis() - t0 > 2000u) return false;
      dsn_xs_worker_step(50000, gScratch, 256);
    }
  }
  return true;
}

static bool ensureWorker() {
  if (gWorkerOpen && gWorkerReady) return true;
  closeWorker();
  const int idx = findInstalledPack("sf11-classic");
  if (idx < 0) return false;
  int pathLen = appPath(gPacks.items[idx].filename, gPathBuf, sizeof(gPathBuf));
  if (pathLen < 0) return false;
  if (dsn_xs_fs_size(gPathBuf, pathLen) <= 0) return false;

  const uint32_t arenaKb = gPacks.items[idx].arenaKb ? gPacks.items[idx].arenaKb : kSf11ArenaKb;
  drawBusyBanner("Loading Stockfish 11...");
  int rc = dsn_xs_worker_open(gPathBuf, pathLen, arenaKb);
  if (rc < 0) {
    logMsg("sf11 open failed");
    return false;
  }
  gWorkerOpen = true;
  gWorkerReady = false;
  gUci.reset();

  if (!sendWorkerLine("uci\n")) {
    closeWorker();
    return false;
  }

  uint32_t t0 = dsn_xs_millis();
  while (!gUci.gotUciOk) {
    for (int burst = 0; burst < 4 && !gUci.gotUciOk; ++burst) {
      int n = dsn_xs_worker_step(kWorkerStepBudget, gScratch, 512);
      if (n < 0) {
        closeWorker();
        return false;
      }
      if (n > 0) gUci.feed((const char*)gScratch, n, cs::kStartFen);
    }
    if (dsn_xs_millis() - t0 > 20000u) {
      closeWorker();
      return false;
    }
    unsigned ev = dsn_xs_wait_event_timeout(0);
    if (DSN_EV_TYPE(ev) == DSN_EV_BACK) {
      closeWorker();
      return false;
    }
  }

  if (!sendWorkerLine("setoption name Hash value 1\nsetoption name MultiPV value 1\nisready\n")) {
    closeWorker();
    return false;
  }
  t0 = dsn_xs_millis();
  while (!gUci.gotReadyOk) {
    for (int burst = 0; burst < 4 && !gUci.gotReadyOk; ++burst) {
      int n = dsn_xs_worker_step(kWorkerStepBudget, gScratch, 512);
      if (n < 0) {
        closeWorker();
        return false;
      }
      if (n > 0) gUci.feed((const char*)gScratch, n, cs::kStartFen);
    }
    if (dsn_xs_millis() - t0 > 12000u) {
      closeWorker();
      return false;
    }
  }
  gWorkerReady = true;
  logMsg("sf11 ready");
  return true;
}

static bool runWorkerSearch(const char* fen, int depth, int movetimeMs, int multiPv, cs::SearchResult& out,
                            bool drawProgress = true) {
  if (!ensureWorker()) return false;
  if (drawProgress) drawBusyBanner("Analyzing with SF11... (Back=Stop)");
  char cmd[220];
  snprintf(cmd, sizeof(cmd), "setoption name MultiPV value %d\nposition fen %s\n", multiPv, fen);
  if (!sendWorkerLine(cmd)) {
    closeWorker();
    return false;
  }
  if (movetimeMs > 0) {
    snprintf(cmd, sizeof(cmd), "go depth %d movetime %d\n", depth, movetimeMs);
  } else {
    snprintf(cmd, sizeof(cmd), "go depth %d\n", depth);
  }
  gUci.reset();
  if (!sendWorkerLine(cmd)) {
    closeWorker();
    return false;
  }

  bool cancelled = false;
  uint32_t cancelAt = 0;
  uint32_t t0 = dsn_xs_millis();
  uint32_t lastDraw = t0;
  int lastDepth = 0;
  const uint32_t hardLimit = (uint32_t)(movetimeMs > 0 ? movetimeMs + 2500 : 12000);

  while (!gUci.gotBestMove) {
    for (int burst = 0; burst < 4 && !gUci.gotBestMove; ++burst) {
      int n = dsn_xs_worker_step(kWorkerStepBudget, gScratch, 512);
      if (n < 0) {
        closeWorker();
        return false;
      }
      if (n > 0) gUci.feed((const char*)gScratch, n, fen);
    }

    uint32_t now = dsn_xs_millis();
    const int curDepth = (int)gUci.result.pvs[0].depth;
    if (drawProgress && curDepth > lastDepth && (now - lastDraw >= 2500u)) {
      lastDepth = curDepth;
      char evStr[20];
      formatEval(gUci.result.pvs[0].scoreCp, gUci.result.pvs[0].mateIn, evStr);
      char msg[64];
      snprintf(msg, sizeof(msg), "SF11 d%d  %s  (Back=Stop)", curDepth, evStr);
      drawBusyBanner(msg);
      lastDraw = dsn_xs_millis();  // measure AFTER e-ink refresh completes
    }

    unsigned ev = dsn_xs_wait_event_timeout(0);
    if (DSN_EV_TYPE(ev) == DSN_EV_BACK && !cancelled) {
      cancelled = true;
      cancelAt = now;
      sendWorkerLine("stop\n");
    }
    if (cancelled && (now - cancelAt > 2000u)) {
      closeWorker();
      out = gUci.result;
      out.cancelled = true;
      return false;
    }
    if (now - t0 > hardLimit && !cancelled) {
      cancelled = true;
      cancelAt = now;
      sendWorkerLine("stop\n");
    }
  }

  out = gUci.result;
  out.cancelled = cancelled;
  return !out.bestMove.isNull();
}

// ============================================================================
// Board Layout & Rendering
// ============================================================================
static void computeBoardLayout() {
  gHeaderH = gMinTouch > 46 ? gMinTouch : 46;
  if (gH >= gW) {
    // Portrait (X4 Pro, EEGO A4)
    const int footerH = 176;
    const int availW = gW - 36;
    const int availH = gH - gHeaderH - footerH - 22;
    const int side = availW < availH ? availW : availH;
    gSqSize = side / 8;
    if (gSqSize < 24) gSqSize = 24;
    gBoardX = (gW - gSqSize * 8) / 2 + 6;
    gBoardY = gHeaderH + 8;
  } else {
    // Landscape (Picco / desktop 800x480)
    const int availW = (gW * 56) / 100 - 30;
    const int availH = gH - gHeaderH - 30;
    const int side = availW < availH ? availW : availH;
    gSqSize = side / 8;
    if (gSqSize < 24) gSqSize = 24;
    gBoardX = 24;
    gBoardY = gHeaderH + (gH - gHeaderH - gSqSize * 8 - 16) / 2;
  }
}

static void sqToScreen(int sq, int& sx, int& sy) {
  int f = cs::sqFile(sq);
  int r = cs::sqRank(sq);
  int col = gBoardFlipped ? (7 - f) : f;
  int row = gBoardFlipped ? r : (7 - r);
  sx = gBoardX + col * gSqSize;
  sy = gBoardY + row * gSqSize;
}

static int screenToSq(int px, int py) {
  if (px < gBoardX || py < gBoardY) return -1;
  int col = (px - gBoardX) / gSqSize;
  int row = (py - gBoardY) / gSqSize;
  if (col < 0 || col > 7 || row < 0 || row > 7) return -1;
  int f = gBoardFlipped ? (7 - col) : col;
  int r = gBoardFlipped ? row : (7 - row);
  return cs::makeSq(f, r);
}

static void drawMoveArrow(cs::Move m) {
  if (m.isNull()) return;
  int x0, y0, x1, y1;
  sqToScreen(m.from(), x0, y0);
  sqToScreen(m.to(), x1, y1);
  x0 += gSqSize / 2;
  y0 += gSqSize / 2;
  x1 += gSqSize / 2;
  y1 += gSqSize / 2;

  const int dx = x1 - x0;
  const int dy = y1 - y0;
  int adx = dx < 0 ? -dx : dx;
  int ady = dy < 0 ? -dy : dy;
  int maxd = adx > ady ? adx : ady;
  if (maxd < 6) return;

  // Integer normalized direction scaled to arrowhead base.
  const int head = gSqSize / 4 > 8 ? gSqSize / 4 : 8;
  const int ex = x1 - (dx * head) / (maxd * 2);
  const int ey = y1 - (dy * head) / (maxd * 2);
  const int bx = x1 - (dx * head) / maxd;
  const int by = y1 - (dy * head) / maxd;
  const int px = (-dy * head) / (maxd * 2);
  const int py = (dx * head) / (maxd * 2);

  // White halo then crisp black shaft + arrowhead.
  dsn_line(x0, y0, ex, ey, 6, DSN_WHITE);
  dsn_line(x0, y0, ex, ey, 3, DSN_BLACK);
  dsn_triangle(x1, y1, bx + px, by + py, bx - px, by - py, DSN_BLACK);
}

static void drawBoard(cs::ChessBoard& b, int selSq, cs::Move lastMove, int hintOriginSq, cs::Move arrowMove) {
  const int bsz = gSqSize * 8;
  dsn_stroke(gBoardX - 2, gBoardY - 2, bsz + 4, bsz + 4, DSN_BLACK, 2, 0, 0);

  cs::MoveList legal;
  if (selSq >= 0) b.generateLegal(legal);

  for (int r = 0; r < 8; ++r) {
    for (int f = 0; f < 8; ++f) {
      int sq = cs::makeSq(f, r);
      int sx, sy;
      sqToScreen(sq, sx, sy);
      const bool light = ((f + r) & 1) == 1;
      dsn_fill(sx, sy, gSqSize, gSqSize, light ? DSN_WHITE : DSN_LIGHT_GRAY);

      if (!lastMove.isNull() && (sq == lastMove.from() || sq == lastMove.to())) {
        dsn_stroke(sx + 1, sy + 1, gSqSize - 2, gSqSize - 2, DSN_BLACK, 2, 0, 0);
      }
      if (sq == selSq) {
        dsn_stroke(sx, sy, gSqSize, gSqSize, DSN_BLACK, 3, 0, 0);
      }
      if (sq == hintOriginSq) {
        dsn_stroke(sx + 2, sy + 2, gSqSize - 4, gSqSize - 4, DSN_BLACK, 3, 4, DSN_CORNERS_ALL);
      }

      cs::Piece p = b.pieceAt(sq);
      if (p != cs::NO_PIECE) drawChessPiece(sx, sy, gSqSize, p);
    }
  }

  // Legal target dots / capture corner ticks
  if (selSq >= 0) {
    for (int i = 0; i < legal.count; ++i) {
      if (legal.moves[i].from() != selSq) continue;
      int to = legal.moves[i].to();
      int sx, sy;
      sqToScreen(to, sx, sy);
      if (b.pieceAt(to) != cs::NO_PIECE || legal.moves[i].isEnPassant()) {
        dsn_stroke(sx + 2, sy + 2, gSqSize - 4, gSqSize - 4, DSN_BLACK, 3, 0, 0);
      } else {
        int rad = gSqSize / 6;
        if (rad < 4) rad = 4;
        dsn_fill_round(sx + gSqSize / 2 - rad, sy + gSqSize / 2 - rad, rad * 2, rad * 2, DSN_BLACK, rad,
                       DSN_CORNERS_ALL);
      }
    }
  }

  // Compact file/rank labels along edge
  char lbl[2] = {0, 0};
  const int lh = dsn_line_height(DSN_FONT_SMALL);
  const int labelH = lh > 16 ? lh : 16;
  for (int i = 0; i < 8; ++i) {
    int fileIdx = gBoardFlipped ? (7 - i) : i;
    lbl[0] = (char)('a' + fileIdx);
    drawTextBox(gBoardX + i * gSqSize, gBoardY + bsz + 2, gSqSize, labelH, lbl, DSN_FONT_SMALL, DSN_ALIGN_CENTER, 1);

    int rankIdx = gBoardFlipped ? i : (7 - i);
    lbl[0] = (char)('1' + rankIdx);
    drawTextBox(gBoardX - 18, gBoardY + i * gSqSize + (gSqSize - labelH) / 2, 15, labelH, lbl, DSN_FONT_SMALL,
                DSN_ALIGN_RIGHT, 1);
  }

  if (!arrowMove.isNull()) drawMoveArrow(arrowMove);
}

// ============================================================================
// Game Logic Helpers
// ============================================================================
static void resetBoardToGame() {
  if (gGame.customStart && gGame.startFen[0]) {
    gBoard.setFen(gGame.startFen);
  } else {
    gBoard.reset();
  }
  gLastMove = cs::Move{};
  cs::UndoInfo u;
  for (int i = 0; i < gGame.plyCount; ++i) {
    if (!gBoard.isLegal(gGame.moves[i])) break;
    gBoard.makeMove(gGame.moves[i], u);
    gLastMove = gGame.moves[i];
  }
}

static void startNewOfflineGame() {
  gMode = GameMode::OfflineAi;
  gGame.clear();
  scopy(gGame.white, sizeof(gGame.white), gSettings.playWhite ? "You" : (gSettings.useSf11 ? "SF11" : "Built-in"));
  scopy(gGame.black, sizeof(gGame.black), gSettings.playWhite ? (gSettings.useSf11 ? "SF11" : "Built-in") : "You");
  gBoard.reset();
  gSelectedSq = -1;
  gLastMove = cs::Move{};
  gHintLevel = 0;
  gShowEval = false;
  gGameOver = false;
  gGameArchived = false;
  gBoardFlipped = !gSettings.playWhite;
  gPromoOpen = false;
  gTutorOpen = false;
  setStatus(gSettings.playWhite ? "Your move (White)" : "AI thinking...",
            gSettings.useSf11 && hasSf11Installed() ? "Engine: Stockfish 11" : "Engine: Built-in");
  saveCurrentPgn();
  gScreen = Screen::Game;
}

static bool isFairPlayLocked() {
  if (gMode == GameMode::LinkPlay) return !gGameOver;
  if (gMode == GameMode::Lichess) return !gGameOver;
  return false;
}

static void checkGameOver() {
  cs::GameStatus st = gBoard.status();
  if (st == cs::GameStatus::Playing) return;
  gGameOver = true;
  if (st == cs::GameStatus::CheckmateWhiteWon) {
    setStatus("Checkmate! White wins.", "Tap Review or New Game");
    archiveGame("1-0");
  } else if (st == cs::GameStatus::CheckmateBlackWon) {
    setStatus("Checkmate! Black wins.", "Tap Review or New Game");
    archiveGame("0-1");
  } else if (st == cs::GameStatus::Stalemate) {
    setStatus("Draw by stalemate.", "Tap Review or New Game");
    archiveGame("1/2-1/2");
  } else if (st == cs::GameStatus::DrawRepetition) {
    setStatus("Draw by repetition.", "Tap Review or New Game");
    archiveGame("1/2-1/2");
  } else if (st == cs::GameStatus::Draw50Move) {
    setStatus("Draw (50-move rule).", "Tap Review or New Game");
    archiveGame("1/2-1/2");
  } else {
    setStatus("Draw (insufficient material).", "Tap Review or New Game");
    archiveGame("1/2-1/2");
  }
}

static void commitMove(cs::Move m) {
  char san[16];
  gBoard.moveToSan(m, san, sizeof(san));
  cs::UndoInfo u;
  gBoard.makeMove(m, u);
  if (gGame.plyCount < cs::PgnGame::kMaxPlies) gGame.moves[gGame.plyCount++] = m;
  gLastMove = m;
  gSelectedSq = -1;
  gHintLevel = 0;
  gTutorOpen = false;
  gPromoOpen = false;
  saveCurrentPgn();
  checkGameOver();
  if (!gGameOver) {
    char msg[64];
    snprintf(msg, sizeof(msg), "Played %s - %s to move", san, gBoard.side == cs::WHITE ? "White" : "Black");
    setStatus(msg, "");
  }
}

static void runAiReply() {
  if (gMode != GameMode::OfflineAi || gGameOver) return;
  const cs::Color aiSide = gSettings.playWhite ? cs::BLACK : cs::WHITE;
  if (gBoard.side != aiSide) return;

  cs::SearchResult sr{};
  bool usedSf = false;
  if (gSettings.useSf11 && hasSf11Installed()) {
    char fen[96];
    gBoard.toFen(fen, sizeof(fen));
    const int d = gSettings.aiLevel <= 2 ? 2 : (gSettings.aiLevel <= 4 ? 3 : (gSettings.aiLevel <= 6 ? 4 : 5));
    const int mt = gSettings.aiLevel <= 4 ? 1200 : 2200;
    if (gWorkerReady) drawBusyBanner("SF11 thinking...");
    usedSf = runWorkerSearch(fen, d, mt, 1, sr, false);
  }
  if (!usedSf) {
    drawBusyBanner("Thinking...");
    uint32_t seed = dsn_random() ^ dsn_xs_millis();
    sr = gEngine.searchLevel(gBoard, gSettings.aiLevel, seed);
  }
  if (!sr.bestMove.isNull() && gBoard.isLegal(sr.bestMove)) {
    gLastEvalCp = (gBoard.side == cs::WHITE) ? sr.pvs[0].scoreCp : -sr.pvs[0].scoreCp;
    gLastMateIn = (gBoard.side == cs::WHITE) ? sr.pvs[0].mateIn : -sr.pvs[0].mateIn;
    gShowEval = true;
    commitMove(sr.bestMove);
  }
}

static void runCoachHint(bool forceSf11) {
  if (isFairPlayLocked() || gGameOver) return;
  if (!forceSf11 && gHintLevel > 0 && !gHint.bestMove.isNull()) {
    gHintLevel = (gHintLevel >= 3) ? 1 : (gHintLevel + 1);
    if (gHintLevel == 1) setStatus("Coach L1:", gHint.nudge);
    else if (gHintLevel == 2) setStatus("Coach L2:", gHint.highlight);
    else setStatus(gHint.why, gHint.pvSan);
    return;
  }

  cs::SearchResult sr{};
  bool gotSf = false;
  char fen[96];
  gBoard.toFen(fen, sizeof(fen));
  if ((forceSf11 || gSettings.useSf11) && hasSf11Installed()) {
    gotSf = runWorkerSearch(fen, 6, 4000, 1, sr, true);
  }
  if (!gotSf) {
    drawBusyBanner("Thinking...");
    cs::SearchOptions opts;
    opts.maxDepth = 3;
    opts.maxNodes = 4000;
    opts.multiPv = 1;
    opts.skillLevel = 8;
    sr = gEngine.search(gBoard, opts);
  }
  if (sr.bestMove.isNull()) {
    setStatus("No legal moves.", "");
    return;
  }
  gLastSearch = sr;
  gLastEvalCp = (gBoard.side == cs::WHITE) ? sr.pvs[0].scoreCp : -sr.pvs[0].scoreCp;
  gLastMateIn = (gBoard.side == cs::WHITE) ? sr.pvs[0].mateIn : -sr.pvs[0].mateIn;
  gShowEval = true;
  gHint = cs::CoachAnalyzer::buildHint(gBoard, sr);
  gHintLevel = forceSf11 ? 3 : 1;
  if (forceSf11 && !gotSf) {
    setStatus(gHint.why, "Install SF11 in Engines & Packs");
  } else if (gHintLevel == 1) {
    setStatus("Coach L1 (tap Hint):", gHint.nudge);
  } else {
    setStatus(gHint.why, gHint.pvSan);
  }
}

static bool tutorCheckMove(cs::Move userMove) {
  if (!gSettings.activeTutor || isFairPlayLocked() || gMode == GameMode::LinkPlay || gMode == GameMode::Lichess) {
    return true;  // allow immediately
  }
  drawBusyBanner("Checking move...");
  cs::SearchOptions opts;
  opts.maxDepth = 2;
  opts.maxNodes = 1500;
  opts.multiPv = 1;
  opts.skillLevel = 8;
  cs::SearchResult before = gEngine.search(gBoard, opts);
  if (before.bestMove.isNull() || before.bestMove == userMove) return true;

  cs::UndoInfo u;
  gBoard.makeMove(userMove, u);
  cs::SearchResult after = gEngine.search(gBoard, opts);
  gBoard.unmakeMove(userMove, u);

  int evalAfterForUser = -after.pvs[0].scoreCp;
  int cpLoss = before.pvs[0].scoreCp - evalAfterForUser;
  bool allowedMate = (after.pvs[0].mateIn > 0 && before.pvs[0].mateIn <= 0);
  cs::MoveQuality q = cs::CoachAnalyzer::classifyLoss(cpLoss, allowedMate);
  if (q == cs::MoveQuality::Mistake || q == cs::MoveQuality::Blunder) {
    cs::CoachAnalyzer::explainBlunder(gBoard, userMove, before.bestMove, cpLoss, after.bestMove, after.pvs[0].mateIn,
                                      gTutorMsg);
    gTutorMove = userMove;
    gTutorOpen = true;
    return false;
  }
  return true;
}

// ============================================================================
// Puzzle Loader & Logic
// ============================================================================
static int cpzReadAt(void*, uint32_t offset, uint8_t* out, uint32_t len) {
  return dsn_fs_read_at(gPuzzleCpzPath, slen(gPuzzleCpzPath), offset, out, (int)len);
}

static void openBestPuzzleSource() {
  gPuzzleUsingCpz = false;
  gCpzPack.close();
  gActiveCpzPackIdx = -1;
  for (uint32_t i = 0; i < gPacks.count; ++i) {
    if (!gPacks.items[i].isEngine) {
      int n = appPath(gPacks.items[i].filename, gPuzzleCpzPath, sizeof(gPuzzleCpzPath));
      if (n > 0 && dsn_xs_fs_size(gPuzzleCpzPath, n) > 0 && gCpzPack.openStream(cpzReadAt, nullptr)) {
        gPuzzleUsingCpz = true;
        gPuzzleCpzCount = gCpzPack.count();
        gActiveCpzPackIdx = (int)i;
        return;
      }
    }
  }
  gCpzPack.openMemory(kStarterPuzzles, kStarterPuzzlesLen);
  gPuzzleCpzCount = gCpzPack.count();
}

static void loadPuzzleAt(uint32_t idx) {
  openBestPuzzleSource();
  if (gPuzzleCpzCount == 0) {
    setStatus("No puzzles available.", "");
    return;
  }
  gCurPuzzleIdx = idx % gPuzzleCpzCount;
  if (!gCpzPack.readPuzzle(gCurPuzzleIdx, gCurPuzzle)) {
    setStatus("Puzzle read error.", "");
    return;
  }
  gBoard.setFen(gCurPuzzle.fen);
  gLastMove = cs::Move{};
  gSelectedSq = -1;
  gPuzzleSolved = false;
  gPuzzleFailedOnce = false;
  gPuzzleHintLevel = 0;
  gPuzzleSetupDone = false;
  if (gCurPuzzle.moveCount > 0 && gBoard.isLegal(gCurPuzzle.moves[0])) {
    cs::UndoInfo u;
    gBoard.makeMove(gCurPuzzle.moves[0], u);
    gLastMove = gCurPuzzle.moves[0];
    gPuzzleSetupDone = true;
  }
  gBoardFlipped = (gBoard.side == cs::BLACK);
  char l1[64];
  snprintf(l1, sizeof(l1), "Find best move for %s (%u)", gBoard.side == cs::WHITE ? "White" : "Black",
           (unsigned)gCurPuzzle.rating);
  setStatus(l1, cs::PuzzlePack::primaryThemeName(gCurPuzzle.themeBits));
}

static void updatePuzzleElo(bool solved) {
  if (solved) {
    int delta = (gCurPuzzle.rating >= gPuzProg.rating) ? 18 : 10;
    gPuzProg.rating = (uint16_t)(gPuzProg.rating + delta);
    ++gPuzProg.streak;
    ++gPuzProg.solved;
    gPuzProg.nextIdx = (gCurPuzzleIdx + 1) % (gPuzzleCpzCount ? gPuzzleCpzCount : 1);
  } else {
    int delta = 12;
    gPuzProg.rating = gPuzProg.rating > 400 + delta ? (uint16_t)(gPuzProg.rating - delta) : 400;
    gPuzProg.streak = 0;
  }
  savePuzzleProgress();
}

// ============================================================================
// Post-Game Review Logic
// ============================================================================
static void computeReviewStats() {
  int wAccSum = 0, wCnt = 0, bAccSum = 0, bCnt = 0;
  gReviewInacc = gReviewMistake = gReviewBlunder = 0;
  for (int i = 0; i < gReviewPlyCount; ++i) {
    int wpBefore = cs::CoachAnalyzer::winPct(i == 0 ? 20 : gReviewPlies[i - 1].evalCp);
    int wpAfter = cs::CoachAnalyzer::winPct(gReviewPlies[i].evalCp);
    const bool whiteMoved = (i % 2) == 0;
    if (!whiteMoved) {
      wpBefore = 100 - wpBefore;
      wpAfter = 100 - wpAfter;
    }
    int acc = cs::CoachAnalyzer::moveAccuracy(wpBefore, wpAfter);
    if (whiteMoved) {
      wAccSum += acc;
      ++wCnt;
    } else {
      bAccSum += acc;
      ++bCnt;
    }
    cs::MoveQuality q = (cs::MoveQuality)gReviewPlies[i].quality;
    if (q == cs::MoveQuality::Inaccuracy) ++gReviewInacc;
    else if (q == cs::MoveQuality::Mistake) ++gReviewMistake;
    else if (q == cs::MoveQuality::Blunder) ++gReviewBlunder;
  }
  gReviewWhiteAcc = wCnt ? (wAccSum / wCnt) : 0;
  gReviewBlackAcc = bCnt ? (bAccSum / bCnt) : 0;
}

static void runReviewScan(bool useSf11) {
  gReviewScanning = true;
  gReviewSfDone = false;
  cs::ChessBoard b;
  if (gGame.customStart && gGame.startFen[0]) b.setFen(gGame.startFen);
  else b.reset();

  gReviewPlyCount = gGame.plyCount;
  int prevEvalWhite = 20;

  for (int i = 0; i < gGame.plyCount; ++i) {
    if (i == 0 || (i % 4) == 0 || i + 1 == gGame.plyCount) {
      char msg[64];
      snprintf(msg, sizeof(msg), "%s scan %d/%d (Back=Stop)", useSf11 ? "SF11" : "Fast", i + 1, gGame.plyCount);
      drawBusyBanner(msg);
    }

    unsigned ev = dsn_xs_wait_event_timeout(0);
    if (DSN_EV_TYPE(ev) == DSN_EV_BACK) {
      setStatus("Scan cancelled.", "");
      break;
    }

    cs::SearchResult sr{};
    bool ok = false;
    if (useSf11 && hasSf11Installed()) {
      char fen[96];
      b.toFen(fen, sizeof(fen));
      ok = runWorkerSearch(fen, 5, 800, 1, sr, false);
    }
    if (!ok) {
      cs::SearchOptions opts;
      opts.maxDepth = 2;
      opts.maxNodes = 1500;
      opts.multiPv = 1;
      opts.skillLevel = 8;
      sr = gEngine.search(b, opts);
    }

    cs::Move played = gGame.moves[i];
    cs::UndoInfo u;
    b.makeMove(played, u);

    int evalAfterWhite = 0;
    int mateAfterWhite = 0;
    cs::SearchResult afterSr{};
    if (!useSf11 || i + 1 == gGame.plyCount) {
      cs::SearchOptions opts;
      opts.maxDepth = 1;
      opts.maxNodes = 400;
      opts.multiPv = 1;
      afterSr = gEngine.search(b, opts);
      evalAfterWhite = (b.side == cs::WHITE) ? afterSr.pvs[0].scoreCp : -afterSr.pvs[0].scoreCp;
      mateAfterWhite = (b.side == cs::WHITE) ? afterSr.pvs[0].mateIn : -afterSr.pvs[0].mateIn;
    } else {
      evalAfterWhite = (b.side == cs::WHITE) ? -sr.pvs[0].scoreCp : sr.pvs[0].scoreCp;
    }

    const bool whiteMoved = (i % 2) == 0;
    int cpLoss = whiteMoved ? (prevEvalWhite - evalAfterWhite) : (evalAfterWhite - prevEvalWhite);
    if (cpLoss < 0) cpLoss = 0;
    if (played == sr.bestMove) cpLoss = 0;

    ReviewPly& rp = gReviewPlies[i];
    rp.played = played;
    rp.best = sr.bestMove;
    rp.evalCp = (int16_t)(evalAfterWhite < -1500 ? -1500 : (evalAfterWhite > 1500 ? 1500 : evalAfterWhite));
    rp.mateIn = (int16_t)mateAfterWhite;
    rp.quality = (uint8_t)cs::CoachAnalyzer::classifyLoss(cpLoss, false);
    prevEvalWhite = evalAfterWhite;
  }

  gReviewSfDone = useSf11;
  gReviewScanning = false;
  computeReviewStats();
  gReviewCursor = 0;
  resetBoardToGame();
  char l1[64], l2[64];
  snprintf(l1, sizeof(l1), "W:%d%%  B:%d%%", gReviewWhiteAcc, gReviewBlackAcc);
  snprintf(l2, sizeof(l2), "?!:%d  ?:%d  ??:%d", gReviewInacc, gReviewMistake, gReviewBlunder);
  setStatus(l1, l2);
}

static void seekReviewTo(int ply) {
  if (ply < 0) ply = 0;
  if (ply > gGame.plyCount) ply = gGame.plyCount;
  gReviewCursor = ply;
  if (gGame.customStart && gGame.startFen[0]) gBoard.setFen(gGame.startFen);
  else gBoard.reset();
  gLastMove = cs::Move{};
  cs::UndoInfo u;
  for (int i = 0; i < ply; ++i) {
    if (!gBoard.isLegal(gGame.moves[i])) break;
    gBoard.makeMove(gGame.moves[i], u);
    gLastMove = gGame.moves[i];
  }
}

// ============================================================================
// Network Helpers (Wi-Fi Direct in Handler + Always Release!)
// ============================================================================
static int httpExchange(const char* method, const char* url, const char* authBearer, const void* body, int bodyLen,
                        int& statusOut) {
  statusOut = 0;
  char req[512];
  int n = seq(method, "POST") ? dsn_request_post(req, sizeof(req), url) : dsn_request_get(req, sizeof(req), url);
  if (authBearer && authBearer[0]) {
    char hdr[160];
    snprintf(hdr, sizeof(hdr), "Bearer %s", authBearer);
    n = dsn_request_header(req, sizeof(req), n, "Authorization", hdr);
  }
  if (n < 0) return n;
  const int respCap = (int)sizeof(gHttpBuf) - n;
  if (respCap < 64) return DSN_ERR_TOO_BIG;
  int r = dsn_net_request(req, n, body, bodyLen, gHttpBuf, sizeof(gHttpBuf) - 1);
  if (r < 0) return r;
  statusOut = ((int)gHttpBuf[0] << 8) | gHttpBuf[1];
  int hdrLen = ((int)gHttpBuf[2] << 8) | gHttpBuf[3];
  int off = 4 + hdrLen;
  if (off + r > (int)sizeof(gHttpBuf) - 1) r = (int)sizeof(gHttpBuf) - 1 - off;
  if (r < 0) r = 0;
  for (int i = 0; i < r; ++i) gHttpBuf[i] = gHttpBuf[off + i];
  gHttpBuf[r] = '\0';
  return r;
}

static bool joinWifiDirect() {
  // Mandatory mutual-exclusion: ALWAYS close worker before touching radio.
  closeWorker();
  // Call dsn_wifi_connect() directly inside the user tap/button handler (no refresh first!).
  int rc = dsn_wifi_connect();
  return rc == 0;
}

static void syncLichessNow() {
  loadLichessToken();
  if (!gLichessTok[0]) {
    setStatus("Set Lichess API token first.", "");
    return;
  }
  if (!joinWifiDirect()) {
    setStatus("Wi-Fi connection failed.", "");
    dsn_xs_wifi_release();
    return;
  }

  int st = 0;
  // 1. Flush any queued offline moves
  int flushed = 0;
  uint32_t kept = 0;
  for (uint32_t i = 0; i < gQueue.count; ++i) {
    char url[128];
    snprintf(url, sizeof(url), "https://lichess.org/api/board/game/%s/move/%s", gQueue.items[i].gameId,
             gQueue.items[i].uci);
    int r = httpExchange("POST", url, gLichessTok, "", 0, st);
    if (r >= 0 && (st == 200 || st == 201 || st == 400)) {
      ++flushed;
    } else {
      gQueue.items[kept++] = gQueue.items[i];
    }
  }
  gQueue.count = kept;
  saveQueue();

  // 2. Check account
  int r = httpExchange("GET", "https://lichess.org/api/account", gLichessTok, nullptr, 0, st);
  if (r > 0 && st == 200) {
    cs::parseLichessAccount((const char*)gHttpBuf, gLichessUser);
  }

  // 3. Remember previous game IDs to detect completed games
  char prevIds[kMaxLichessGames][16];
  int prevCount = gLichessGameCount;
  for (int i = 0; i < prevCount; ++i) scopy(prevIds[i], 16, gLichessGames[i].gameId);

  // 4. Fetch active games
  r = httpExchange("GET", "https://lichess.org/api/account/playing?nb=20", gLichessTok, nullptr, 0, st);
  if (r > 0 && st == 200) {
    writeAppFile("lichess_games.json", gHttpBuf, r);
    gLichessGameCount = cs::parseLichessPlaying((const char*)gHttpBuf, gLichessGames, kMaxLichessGames);
  } else {
    char msg[64];
    snprintf(msg, sizeof(msg), "Lichess HTTP %d", st);
    setStatus(msg, "Check token / connection");
    dsn_xs_wifi_release();
    return;
  }

  // 5. Fetch challenges
  r = httpExchange("GET", "https://lichess.org/api/challenge", gLichessTok, nullptr, 0, st);
  if (r > 0 && st == 200) {
    gLichessChallengeCount = cs::parseLichessChallenges((const char*)gHttpBuf, gLichessChallenges, kMaxLichessChallenges);
  }

  // 6. Archive any game that disappeared from playing list (at most 2 per burst)
  int archived = 0;
  for (int i = 0; i < prevCount && archived < 2; ++i) {
    bool still = false;
    for (int j = 0; j < gLichessGameCount; ++j) {
      if (seq(prevIds[i], gLichessGames[j].gameId)) {
        still = true;
        break;
      }
    }
    if (!still && prevIds[i][0]) {
      char url[128];
      snprintf(url, sizeof(url), "https://lichess.org/game/export/%s?evals=0&clocks=0&literate=0", prevIds[i]);
      int er = httpExchange("GET", url, gLichessTok, nullptr, 0, st);
      if (er > 0 && st == 200 && gGame.importPgn((const char*)gHttpBuf)) {
        gGameArchived = false;
        archiveGame(gGame.result);
        ++archived;
      }
    }
  }

  dsn_xs_wifi_release();
  char l1[64], l2[64];
  snprintf(l1, sizeof(l1), "Synced: %d games, %d sent", gLichessGameCount, flushed);
  snprintf(l2, sizeof(l2), "%d challenges, %d archived", gLichessChallengeCount, archived);
  setStatus(l1, l2);
}

static void fetchPacksManifest() {
  if (!joinWifiDirect()) {
    setStatus("Wi-Fi connection failed.", "");
    dsn_xs_wifi_release();
    return;
  }
  int st = 0;
  int r = httpExchange("GET", kDefaultPacksManifestUrl, nullptr, nullptr, 0, st);
  if (r <= 0 || st != 200) {
    r = httpExchange("GET", kFallbackPacksManifestUrl, nullptr, nullptr, 0, st);
  }
  dsn_xs_wifi_release();

  if (r > 0 && st == 200) {
    writeAppFile("packs_manifest.json", gHttpBuf, r);
    gManifestPackCount = cs::parsePacksManifest((const char*)gHttpBuf, gManifestPacks, kMaxManifestPacks);
    char msg[64];
    snprintf(msg, sizeof(msg), "Found %d pack(s).", gManifestPackCount);
    setStatus(msg, "Tap a pack to install");
  } else {
    char msg[64];
    snprintf(msg, sizeof(msg), "Manifest fetch failed (%d)", st);
    setStatus(msg, "Try again later");
  }
}

static bool verifyFileSha256(const char* filename, const char expectedHex[65]) {
  int pathLen = appPath(filename, gPathBuf, sizeof(gPathBuf));
  if (pathLen < 0) return false;
  int fsz = dsn_xs_fs_size(gPathBuf, pathLen);
  if (fsz <= 0) return false;

  cs::Sha256 sha;
  sha.init();
  uint32_t off = 0;
  while (off < (uint32_t)fsz) {
    int n = dsn_fs_read_at(gPathBuf, pathLen, off, gScratch, sizeof(gScratch));
    if (n <= 0) break;
    sha.update(gScratch, (size_t)n);
    off += (uint32_t)n;
  }
  if (off != (uint32_t)fsz) return false;
  uint8_t digest[32];
  char hex[65];
  sha.final(digest);
  cs::Sha256::toHex(digest, hex);
  return cs::Sha256::hexEqual(hex, expectedHex);
}

static void downloadAndInstallPack(const cs::PackManifestEntry& e) {
  if (!e.url[0] || !e.filename[0]) {
    setStatus("Invalid pack entry.", "");
    return;
  }
  if (!joinWifiDirect()) {
    setStatus("Wi-Fi connection failed.", "");
    dsn_xs_wifi_release();
    return;
  }

  dsn_clear();
  drawHeader("DOWNLOADING");
  drawTextBox(16, gH / 2 - 20, gW - 32, 40, e.name, DSN_FONT_BODY, DSN_ALIGN_CENTER, 2, DSN_TEXT_BOLD);
  drawTextBox(16, gH / 2 + 24, gW - 32, 24, "Please wait (Back=Cancel)", DSN_FONT_SMALL, DSN_ALIGN_CENTER, 1);
  refreshFast();

  char req[320];
  int rn = dsn_request_get(req, sizeof(req), e.url);
  int destLen = appPath(e.filename, gPathBuf, sizeof(gPathBuf));
  int rc = (rn > 0 && destLen > 0) ? dsn_fetch_to_sd(req, rn, gPathBuf, destLen) : DSN_ERR_INVALID;
  dsn_xs_wifi_release();

  if (rc < 0) {
    deleteAppFile(e.filename);
    setStatus("Download failed.", rc == DSN_ERR_CANCELLED ? "Cancelled" : "Check Wi-Fi / URL");
    return;
  }

  dsn_fill(0, gH / 2 + 20, gW, 30, DSN_WHITE);
  drawTextBox(16, gH / 2 + 24, gW - 32, 24, "Verifying SHA-256...", DSN_FONT_SMALL, DSN_ALIGN_CENTER, 1);
  refreshFast();

  if (!verifyFileSha256(e.filename, e.sha256)) {
    deleteAppFile(e.filename);
    setStatus("SHA-256 mismatch!", "Download deleted.");
    return;
  }

  int idx = findInstalledPack(e.id);
  if (idx < 0) {
    if (gPacks.count >= kMaxInstalledPacks) {
      setStatus("Pack list full.", "");
      return;
    }
    idx = (int)gPacks.count++;
  }
  InstalledPack& ip = gPacks.items[idx];
  scopy(ip.id, sizeof(ip.id), e.id);
  scopy(ip.filename, sizeof(ip.filename), e.filename);
  scopy(ip.version, sizeof(ip.version), e.version);
  ip.arenaKb = e.arenaKb;
  ip.isEngine = e.isEngine ? 1 : 0;
  saveInstalledPacks();
  if (e.isEngine) {
    gSettings.useSf11 = 1;
    saveSettings();
  }
  setStatus("Installed & verified!", e.name);
}

// ============================================================================
// Screen Renderers
// ============================================================================
static void renderMenu() {
  dsn_clear();
  char badge[20];
  snprintf(badge, sizeof(badge), "PUZ %u", (unsigned)gPuzProg.rating);
  drawHeader("CHESS STUDY", badge);

  static const char* kItems[8] = {
      "Continue Game",
      "New Offline Game",
      "Puzzles",
      "Review Saved Games",
      "Play Nearby (LinkPlay)",
      "Lichess Slow Play",
      "Engines & Packs",
      "Settings",
  };

  int y = gHeaderH + 10;
  const int rowH = (gH - gHeaderH - 44) / 8;
  const int useH = rowH < gMinTouch ? gMinTouch : (rowH > 62 ? 62 : rowH);
  gMenuRowCount = 8;

  for (int i = 0; i < 8; ++i) {
    Rect r = {16, y, gW - 32, useH - 6};
    gMenuRows[i] = r;
    const bool sel = (i == gMenuCursor);
    dsn_fill_round(r.x, r.y, r.w, r.h, sel ? DSN_BLACK : DSN_WHITE, 6, DSN_CORNERS_ALL);
    dsn_stroke(r.x, r.y, r.w, r.h, DSN_BLACK, 2, 6, DSN_CORNERS_ALL);
    drawTextBox(r.x + 14, r.y, r.w - 28, r.h, kItems[i], DSN_FONT_BODY, DSN_ALIGN_LEFT, 1,
                sel ? (DSN_TEXT_INVERTED | DSN_TEXT_BOLD) : DSN_TEXT_BOLD);
    y += useH;
  }

  const char* engLabel = (gSettings.useSf11 && hasSf11Installed()) ? "Engine: Stockfish 11" : "Engine: Built-in";
  drawTextBox(16, gH - 28, gW - 32, 22, engLabel, DSN_FONT_SMALL, DSN_ALIGN_CENTER, 1);
  gBtnCount = 0;
}

static void renderGameBoard() {
  dsn_clear();
  computeBoardLayout();

  const bool fairLock = isFairPlayLocked();
  char badge[24] = "";
  if (fairLock) {
    scopy(badge, sizeof(badge), gMode == GameMode::LinkPlay ? "LINK" : "LIVE");
  } else if (gShowEval) {
    formatEval(gLastEvalCp, gLastMateIn, badge);
  } else {
    scopy(badge, sizeof(badge), (gSettings.useSf11 && hasSf11Installed()) ? "SF11" : "ENG");
  }

  const char* title = gMode == GameMode::LinkPlay ? "LINKPLAY"
                      : gMode == GameMode::Lichess ? "LICHESS"
                      : gMode == GameMode::Study   ? "STUDY"
                                                   : "CHESS";
  drawHeader(title, badge);

  int hintOrigin = -1;
  cs::Move arrow{};
  if (!fairLock && gHintLevel >= 2 && !gHint.bestMove.isNull()) hintOrigin = gHint.bestMove.from();
  if (!fairLock && gHintLevel >= 3 && !gHint.bestMove.isNull()) arrow = gHint.bestMove;
  drawBoard(gBoard, gSelectedSq, gLastMove, hintOrigin, arrow);

  gBtnCount = 0;
  int px, py, pw;
  if (gH >= gW) {
    px = 10;
    py = gBoardY + gSqSize * 8 + 26;
    pw = gW - 20;
  } else {
    px = gBoardX + gSqSize * 8 + 18;
    py = gHeaderH + 12;
    pw = gW - px - 10;
  }

  // Coach / status strip
  const int stripH = (gH >= gW) ? 70 : 120;
  dsn_stroke(px, py, pw, stripH, DSN_BLACK, 1, 4, DSN_CORNERS_ALL);
  drawTextBox(px + 6, py + 4, pw - 12, stripH / 2 - 4, gStatusLine, DSN_FONT_SMALL, DSN_ALIGN_LEFT, 2, DSN_TEXT_BOLD);
  drawTextBox(px + 6, py + stripH / 2, pw - 12, stripH / 2 - 4, gStatusLine2, DSN_FONT_SMALL, DSN_ALIGN_LEFT, 2);

  // Action buttons
  const int by = py + stripH + 8;
  const int bh = gMinTouch > 44 ? gMinTouch : 44;
  if (gGameOver) {
    int bw = (pw - 8) / 2;
    addBtn(0, px, by, bw, bh, "Review", 10);
    addBtn(1, px + bw + 8, by, bw, bh, "New Game", 11);
  } else if (fairLock) {
    if (gMode == GameMode::Lichess) {
      int bw = (pw - 12) / 3;
      addBtn(0, px, by, bw, bh, "Sync", 20);
      addBtn(1, px + bw + 6, by, bw, bh, "Resign", 21);
      addBtn(2, px + (bw + 6) * 2, by, bw, bh, "Menu", 22);
    } else {
      int bw = (pw - 8) / 2;
      addBtn(0, px, by, bw, bh, "Resign", 21);
      addBtn(1, px + bw + 8, by, bw, bh, "Menu", 22);
    }
  } else if (gH >= gW) {
    int bw = (pw - 18) / 4;
    addBtn(0, px, by, bw, bh, "Undo", 1);
    addBtn(1, px + (bw + 6), by, bw, bh, "Hint", 2);
    addBtn(2, px + (bw + 6) * 2, by, bw, bh, "Ask SF", 3);
    addBtn(3, px + (bw + 6) * 3, by, bw, bh, "Menu", 4);
  } else {
    addBtn(0, px, by, pw, bh, "Undo", 1);
    addBtn(1, px, by + bh + 6, pw, bh, "Hint (Coach)", 2);
    addBtn(2, px, by + (bh + 6) * 2, pw, bh, "Ask SF11", 3);
    addBtn(3, px, by + (bh + 6) * 3, pw, bh, "Menu", 4);
  }
  for (int i = 0; i < gBtnCount; ++i) drawBtn(gBtns[i], i == 2 && !fairLock && !gGameOver);

  // Promotion modal overlay
  if (gPromoOpen) {
    const int mw = 260, mh = 96;
    const int mx = (gW - mw) / 2, my = (gH - mh) / 2;
    dsn_fill(mx, my, mw, mh, DSN_WHITE);
    dsn_stroke(mx, my, mw, mh, DSN_BLACK, 3, 6, DSN_CORNERS_ALL);
    drawTextBox(mx, my + 4, mw, 22, "Promote pawn to:", DSN_FONT_SMALL, DSN_ALIGN_CENTER, 1, DSN_TEXT_BOLD);
    static const char* kPLbl[4] = {"Q", "R", "B", "N"};
    for (int i = 0; i < 4; ++i) {
      Btn pb{{mx + 12 + i * 60, my + 32, 54, 52}, kPLbl[i], 100 + i, true};
      drawBtn(pb, i == 0);
    }
  }

  // Active Tutor warning modal
  if (gTutorOpen) {
    const int mw = gW - 44;
    const int mh = 154;
    const int mx = 22, my = (gH - mh) / 2;
    dsn_fill(mx, my, mw, mh, DSN_WHITE);
    dsn_stroke(mx, my, mw, mh, DSN_BLACK, 3, 6, DSN_CORNERS_ALL);
    drawTextBox(mx + 12, my + 8, mw - 24, 24, "Active Tutor: Are you sure?", DSN_FONT_BODY, DSN_ALIGN_CENTER, 1,
                DSN_TEXT_BOLD);
    drawTextBox(mx + 12, my + 36, mw - 24, 58, gTutorMsg, DSN_FONT_SMALL, DSN_ALIGN_LEFT, 3);
    Btn r1{{mx + 14, my + 100, (mw - 38) / 2, 44}, "Retry", 200, true};
    Btn r2{{mx + 24 + (mw - 38) / 2, my + 100, (mw - 38) / 2, 44}, "Play Anyway", 201, true};
    drawBtn(r1, true);
    drawBtn(r2, false);
  }
}

static void renderPuzzle() {
  dsn_clear();
  computeBoardLayout();

  char badge[24];
  snprintf(badge, sizeof(badge), "%u S%u", (unsigned)gPuzProg.rating, (unsigned)gPuzProg.streak);
  drawHeader("PUZZLES", badge);

  int hintOrigin = (gPuzzleHintLevel >= 1 && gCurPuzzle.moveCount > 1) ? gCurPuzzle.moves[1].from() : -1;
  cs::Move arrow = (gPuzzleHintLevel >= 2 && gCurPuzzle.moveCount > 1) ? gCurPuzzle.moves[1] : cs::Move{};
  drawBoard(gBoard, gSelectedSq, gLastMove, hintOrigin, arrow);

  gBtnCount = 0;
  int px, py, pw;
  if (gH >= gW) {
    px = 10; py = gBoardY + gSqSize * 8 + 26; pw = gW - 20;
  } else {
    px = gBoardX + gSqSize * 8 + 18; py = gHeaderH + 12; pw = gW - px - 10;
  }

  const int stripH = (gH >= gW) ? 66 : 110;
  dsn_stroke(px, py, pw, stripH, DSN_BLACK, 1, 4, DSN_CORNERS_ALL);
  drawTextBox(px + 6, py + 4, pw - 12, stripH / 2 - 4, gStatusLine, DSN_FONT_SMALL, DSN_ALIGN_LEFT, 2, DSN_TEXT_BOLD);
  drawTextBox(px + 6, py + stripH / 2, pw - 12, stripH / 2 - 4, gStatusLine2, DSN_FONT_SMALL, DSN_ALIGN_LEFT, 2);

  const int by = py + stripH + 8;
  const int bh = gMinTouch > 44 ? gMinTouch : 44;
  int bw = (pw - 12) / 3;
  if (gH >= gW) {
    addBtn(0, px, by, bw, bh, "Hint", 1);
    addBtn(1, px + bw + 6, by, bw, bh, "Next", 2);
    addBtn(2, px + (bw + 6) * 2, by, bw, bh, "Analyze", 3);
  } else {
    addBtn(0, px, by, pw, bh, "Hint", 1);
    addBtn(1, px, by + bh + 6, pw, bh, "Next Puzzle", 2);
    addBtn(2, px, by + (bh + 6) * 2, pw, bh, "Analyze", 3);
  }
  for (int i = 0; i < gBtnCount; ++i) drawBtn(gBtns[i], gPuzzleSolved && i == 1);
}

static void renderReviewList() {
  dsn_clear();
  drawHeader("SAVED GAMES");
  gBtnCount = 0;
  gMenuRowCount = 0;

  int y = gHeaderH + 10;
  const int rowH = 52;
  const int maxRows = (gH - gHeaderH - 36) / rowH;
  if (gGamesIdx.count == 0) {
    drawTextBox(16, gH / 2 - 20, gW - 32, 40, "No saved games yet.", DSN_FONT_BODY, DSN_ALIGN_CENTER, 2);
    return;
  }
  for (int i = 0; i < gGamesIdx.count && i < maxRows && i < 10; ++i) {
    const GameIndexEntry& e = gGamesIdx.items[i];
    Rect r = {14, y, gW - 28, rowH - 6};
    gMenuRows[gMenuRowCount++] = r;
    const bool sel = (i == gReviewListCursor);
    dsn_fill_round(r.x, r.y, r.w, r.h, sel ? DSN_BLACK : DSN_WHITE, 5, DSN_CORNERS_ALL);
    dsn_stroke(r.x, r.y, r.w, r.h, DSN_BLACK, 2, 5, DSN_CORNERS_ALL);
    char line[72];
    snprintf(line, sizeof(line), "%s vs %s  (%s, %up)", e.white, e.black, e.result, (unsigned)e.plyCount);
    drawTextBox(r.x + 12, r.y, r.w - 24, r.h, line, DSN_FONT_SMALL, DSN_ALIGN_LEFT, 1,
                sel ? (DSN_TEXT_INVERTED | DSN_TEXT_BOLD) : DSN_TEXT_BOLD);
    y += rowH;
  }
}

static void renderReview() {
  dsn_clear();
  computeBoardLayout();
  char badge[20];
  snprintf(badge, sizeof(badge), "%d/%d", gReviewCursor, gGame.plyCount);
  drawHeader("REVIEW", badge);

  cs::Move arrow{};
  if (gReviewCursor > 0 && gReviewCursor <= gReviewPlyCount) {
    const ReviewPly& rp = gReviewPlies[gReviewCursor - 1];
    if (rp.quality >= (uint8_t)cs::MoveQuality::Inaccuracy) arrow = rp.best;
  }
  drawBoard(gBoard, -1, gLastMove, -1, arrow);

  gBtnCount = 0;
  int px, py, pw;
  if (gH >= gW) {
    px = 10; py = gBoardY + gSqSize * 8 + 26; pw = gW - 20;
  } else {
    px = gBoardX + gSqSize * 8 + 18; py = gHeaderH + 10; pw = gW - px - 10;
  }

  // Eval sparkline (1-bit bar graph centered at 0 cp)
  const int sparkH = 42;
  dsn_stroke(px, py, pw, sparkH, DSN_BLACK, 1, 0, 0);
  dsn_line(px, py + sparkH / 2, px + pw, py + sparkH / 2, 1, DSN_DARK_GRAY);
  if (gReviewPlyCount > 0) {
    for (int i = 0; i < gReviewPlyCount; ++i) {
      int x = px + 2 + (i * (pw - 4)) / gReviewPlyCount;
      int e = gReviewPlies[i].evalCp;
      if (e > 800) e = 800;
      if (e < -800) e = -800;
      int bar = (e * (sparkH / 2 - 2)) / 800;
      if (bar > 0) dsn_fill(x, py + sparkH / 2 - bar, 2, bar, DSN_BLACK);
      else if (bar < 0) dsn_fill(x, py + sparkH / 2, 2, -bar, DSN_DARK_GRAY);
    }
    int cx = px + 2 + (gReviewCursor * (pw - 4)) / gReviewPlyCount;
    dsn_line(cx, py, cx, py + sparkH, 2, DSN_BLACK);
  }

  const int sy = py + sparkH + 6;
  drawTextBox(px + 2, sy, pw - 4, 22, gStatusLine, DSN_FONT_SMALL, DSN_ALIGN_LEFT, 1, DSN_TEXT_BOLD);
  drawTextBox(px + 2, sy + 20, pw - 4, 22, gStatusLine2, DSN_FONT_SMALL, DSN_ALIGN_LEFT, 1);

  const int by = sy + 46;
  const int bh = gMinTouch > 42 ? gMinTouch : 42;
  int bw = (pw - 18) / 4;
  if (gH >= gW) {
    addBtn(0, px, by, bw, bh, "< Prev", 1);
    addBtn(1, px + (bw + 6), by, bw, bh, "Next ?!", 2);
    addBtn(2, px + (bw + 6) * 2, by, bw, bh, "Retry", 3);
    addBtn(3, px + (bw + 6) * 3, by, bw, bh, "SF Scan", 4);
  } else {
    addBtn(0, px, by, (pw - 6) / 2, bh, "< Prev", 1);
    addBtn(1, px + (pw - 6) / 2 + 6, by, (pw - 6) / 2, bh, "Next ?!", 2);
    addBtn(2, px, by + bh + 6, (pw - 6) / 2, bh, "Retry", 3);
    addBtn(3, px + (pw - 6) / 2 + 6, by + bh + 6, (pw - 6) / 2, bh, "SF Scan", 4);
  }
  for (int i = 0; i < gBtnCount; ++i) drawBtn(gBtns[i], false);
}

static void renderLinkPlay() {
  dsn_clear();
  drawHeader("PLAY NEARBY");
  gBtnCount = 0;
  char line[80];
  if (gLinkState == 1) {
    drawTextBox(16, gH / 2 - 40, gW - 32, 32, "Searching for nearby XSlate...", DSN_FONT_BODY, DSN_ALIGN_CENTER, 2,
                DSN_TEXT_BOLD);
    drawTextBox(16, gH / 2, gW - 32, 26, "Open CHESS on the other device.", DSN_FONT_SMALL, DSN_ALIGN_CENTER, 1);
  } else {
    snprintf(line, sizeof(line), "Connected: %s", gLinkPeer[0] ? gLinkPeer : "Peer");
    drawTextBox(16, gH / 2 - 30, gW - 32, 32, line, DSN_FONT_BODY, DSN_ALIGN_CENTER, 2, DSN_TEXT_BOLD);
  }
  addBtn(0, gW / 2 - 70, gH - 80, 140, 48, "Cancel", 1);
  drawBtn(gBtns[0], false);
}

static void renderLichess() {
  dsn_clear();
  char badge[20];
  snprintf(badge, sizeof(badge), "Q:%u", (unsigned)gQueue.count);
  drawHeader("LICHESS SLOW PLAY", badge);

  int y = gHeaderH + 8;
  drawTextBox(14, y, gW - 28, 22, gStatusLine, DSN_FONT_SMALL, DSN_ALIGN_LEFT, 1, DSN_TEXT_BOLD);
  drawTextBox(14, y + 20, gW - 28, 22, gStatusLine2, DSN_FONT_SMALL, DSN_ALIGN_LEFT, 1);
  y += 48;

  gBtnCount = 0;
  const int bw = (gW - 36) / 2;
  const int bh = gMinTouch > 44 ? gMinTouch : 44;
  addBtn(0, 14, y, bw, bh, "Sync Now", 1);
  addBtn(1, 22 + bw, y, bw, bh, gLichessTok[0] ? "Update Token" : "Set Token", 2);
  drawBtn(gBtns[0], true);
  drawBtn(gBtns[1], false);
  y += bh + 12;

  gMenuRowCount = 0;
  if (gLichessGameCount == 0) {
    drawTextBox(16, y + 16, gW - 32, 40,
                gLichessTok[0] ? "Tap Sync Now to fetch active games." : "Set your Lichess API token to start.",
                DSN_FONT_SMALL, DSN_ALIGN_CENTER, 2);
    return;
  }
  const int rowH = 48;
  const int maxRows = (gH - y - 16) / rowH;
  for (int i = 0; i < gLichessGameCount && i < maxRows && i < 10; ++i) {
    const cs::LichessGame& g = gLichessGames[i];
    Rect r = {14, y, gW - 28, rowH - 6};
    gMenuRows[gMenuRowCount++] = r;
    const bool sel = (i == gLichessCursor);
    dsn_fill_round(r.x, r.y, r.w, r.h, sel ? DSN_BLACK : DSN_WHITE, 4, DSN_CORNERS_ALL);
    dsn_stroke(r.x, r.y, r.w, r.h, DSN_BLACK, 2, 4, DSN_CORNERS_ALL);
    char line[80];
    snprintf(line, sizeof(line), "%s (%u)  %s", g.opponent, (unsigned)g.opponentRating,
             g.myTurn ? "[YOUR TURN]" : "[waiting]");
    drawTextBox(r.x + 10, r.y, r.w - 20, r.h, line, DSN_FONT_SMALL, DSN_ALIGN_LEFT, 1,
                sel ? (DSN_TEXT_INVERTED | DSN_TEXT_BOLD) : DSN_TEXT_BOLD);
    y += rowH;
  }
}

static void renderPacks() {
  dsn_clear();
  drawHeader("ENGINES & PACKS");

  int y = gHeaderH + 8;
  drawTextBox(14, y, gW - 28, 22, gStatusLine, DSN_FONT_SMALL, DSN_ALIGN_LEFT, 1, DSN_TEXT_BOLD);
  drawTextBox(14, y + 20, gW - 28, 22, gStatusLine2, DSN_FONT_SMALL, DSN_ALIGN_LEFT, 1);
  y += 48;

  gBtnCount = 0;
  const int bh = gMinTouch > 44 ? gMinTouch : 44;
  addBtn(0, 14, y, gW - 28, bh, "Check / Refresh Packs Manifest", 1);
  drawBtn(gBtns[0], true);
  y += bh + 12;

  gMenuRowCount = 0;
  // Row 0: built-in engine
  {
    Rect r = {14, y, gW - 28, 46};
    gMenuRows[gMenuRowCount++] = r;
    const bool active = !gSettings.useSf11;
    dsn_fill_round(r.x, r.y, r.w, r.h, active ? DSN_BLACK : DSN_WHITE, 4, DSN_CORNERS_ALL);
    dsn_stroke(r.x, r.y, r.w, r.h, DSN_BLACK, 2, 4, DSN_CORNERS_ALL);
    drawTextBox(r.x + 12, r.y, r.w - 24, r.h, active ? "Built-in Engine  [ACTIVE]" : "Built-in Engine  [Built-in]",
                DSN_FONT_SMALL, DSN_ALIGN_LEFT, 1, active ? (DSN_TEXT_INVERTED | DSN_TEXT_BOLD) : DSN_TEXT_BOLD);
    y += 52;
  }

  for (int i = 0; i < gManifestPackCount && gMenuRowCount < 10; ++i) {
    const cs::PackManifestEntry& e = gManifestPacks[i];
    const bool installed = (findInstalledPack(e.id) >= 0) && (appFileSize(e.filename) > 0);
    const bool active = installed && e.isEngine && gSettings.useSf11;
    Rect r = {14, y, gW - 28, 48};
    gMenuRows[gMenuRowCount++] = r;
    const bool sel = (gPacksCursor == i + 1);
    dsn_fill_round(r.x, r.y, r.w, r.h, sel ? DSN_BLACK : DSN_WHITE, 4, DSN_CORNERS_ALL);
    dsn_stroke(r.x, r.y, r.w, r.h, DSN_BLACK, 2, 4, DSN_CORNERS_ALL);
    char line[80];
    snprintf(line, sizeof(line), "%s (%uKB) %s", e.name, (unsigned)(e.sizeBytes / 1024u),
             active ? "[ACTIVE]" : (installed ? "[INSTALLED]" : "[DOWNLOAD]"));
    drawTextBox(r.x + 10, r.y, r.w - 20, r.h, line, DSN_FONT_SMALL, DSN_ALIGN_LEFT, 1,
                sel ? (DSN_TEXT_INVERTED | DSN_TEXT_BOLD) : DSN_TEXT_BOLD);
    y += 54;
  }
}

static void renderSettings() {
  dsn_clear();
  drawHeader("SETTINGS");
  gBtnCount = 0;
  gMenuRowCount = 0;

  char labels[6][64];
  snprintf(labels[0], 64, "Engine: %s",
           (gSettings.useSf11 && hasSf11Installed()) ? "Stockfish 11" : "Built-in");
  snprintf(labels[1], 64, "AI Level: %d / 8", (int)gSettings.aiLevel);
  snprintf(labels[2], 64, "Active Tutor: %s", gSettings.activeTutor ? "ON" : "OFF");
  snprintf(labels[3], 64, "Play As: %s", gSettings.playWhite ? "White" : "Black");
  snprintf(labels[4], 64, "Flip Board: %s", gSettings.flipBoard ? "ON" : "OFF");
  snprintf(labels[5], 64, "Clear Lichess Token (%s)", gLichessTok[0] ? "Set" : "None");

  int y = gHeaderH + 14;
  const int rowH = 54;
  for (int i = 0; i < 6; ++i) {
    Rect r = {16, y, gW - 32, rowH - 8};
    gMenuRows[gMenuRowCount++] = r;
    const bool sel = (i == gSettingsCursor);
    dsn_fill_round(r.x, r.y, r.w, r.h, sel ? DSN_BLACK : DSN_WHITE, 5, DSN_CORNERS_ALL);
    dsn_stroke(r.x, r.y, r.w, r.h, DSN_BLACK, 2, 5, DSN_CORNERS_ALL);
    drawTextBox(r.x + 14, r.y, r.w - 28, r.h, labels[i], DSN_FONT_BODY, DSN_ALIGN_LEFT, 1,
                sel ? (DSN_TEXT_INVERTED | DSN_TEXT_BOLD) : DSN_TEXT_BOLD);
    y += rowH;
  }
}

static void renderCurrent() {
  switch (gScreen) {
    case Screen::Menu: renderMenu(); break;
    case Screen::Game: renderGameBoard(); break;
    case Screen::Puzzle: renderPuzzle(); break;
    case Screen::ReviewList: renderReviewList(); break;
    case Screen::Review: renderReview(); break;
    case Screen::LinkPlay: renderLinkPlay(); break;
    case Screen::Lichess: renderLichess(); break;
    case Screen::Packs: renderPacks(); break;
    case Screen::Settings: renderSettings(); break;
  }
}

// ============================================================================
// Screen Event Handlers
// ============================================================================
static void openMenuSelection(int idx) {
  switch (idx) {
    case 0:  // Continue Game
      if (!loadCurrentPgn() || gGame.plyCount == 0) {
        startNewOfflineGame();
      } else {
        gMode = GameMode::OfflineAi;
        resetBoardToGame();
        gSelectedSq = -1;
        gHintLevel = 0;
        gGameOver = false;
        gGameArchived = false;
        gBoardFlipped = gSettings.flipBoard ? true : !gSettings.playWhite;
        checkGameOver();
        if (!gGameOver) setStatus("Game resumed.", "");
        gScreen = Screen::Game;
      }
      break;
    case 1:  // New Offline Game
      startNewOfflineGame();
      break;
    case 2:  // Puzzles
      loadPuzzleAt(gPuzProg.nextIdx);
      gScreen = Screen::Puzzle;
      break;
    case 3:  // Review Saved Games
      loadGamesIndex();
      gReviewListCursor = 0;
      gScreen = Screen::ReviewList;
      break;
    case 4:  // Play Nearby (LinkPlay)
      closeWorker();
      if (dsn_xs_link_start(cs::kLinkGameIdChess) == 1) {
        gLinkActive = true;
        gLinkState = 1;
        gLinkPeer[0] = '\0';
        gScreen = Screen::LinkPlay;
      } else {
        setStatus("LinkPlay unavailable.", "");
      }
      break;
    case 5:  // Lichess Slow Play
      loadLichessToken();
      loadQueue();
      loadCachedLichessGames();
      setStatus(gLichessUser[0] ? gLichessUser : "Lichess Slow Play",
                gLichessTok[0] ? "Tap Sync Now to update" : "Set API token first");
      gScreen = Screen::Lichess;
      break;
    case 6:  // Engines & Packs
      loadCachedManifest();
      setStatus(gManifestPackCount ? "Cached manifest loaded." : "Tap Check to load packs.", "");
      gScreen = Screen::Packs;
      break;
    case 7:  // Settings
      gSettingsCursor = 0;
      gScreen = Screen::Settings;
      break;
  }
}

static void handleBoardTap(int px, int py) {
  int sq = screenToSq(px, py);
  if (sq < 0 || gGameOver) return;

  if (gMode == GameMode::LinkPlay && !gLinkMyTurn) return;
  if (gMode == GameMode::Lichess && !gActiveLichessMyTurn) return;

  if (gSelectedSq < 0) {
    cs::Piece p = gBoard.pieceAt(sq);
    if (p != cs::NO_PIECE && cs::pieceColor(p) == gBoard.side) {
      gSelectedSq = sq;
    }
    return;
  }
  if (sq == gSelectedSq) {
    gSelectedSq = -1;
    return;
  }

  // Check if tapping another friendly piece switches selection
  cs::Piece tp = gBoard.pieceAt(sq);
  if (tp != cs::NO_PIECE && cs::pieceColor(tp) == gBoard.side) {
    gSelectedSq = sq;
    return;
  }

  cs::MoveList legal;
  gBoard.generateLegal(legal);
  int matchIdx = -1;
  bool isPromo = false;
  for (int i = 0; i < legal.count; ++i) {
    if (legal.moves[i].from() == gSelectedSq && legal.moves[i].to() == sq) {
      matchIdx = i;
      if (legal.moves[i].promo() != 0) isPromo = true;
    }
  }
  if (matchIdx < 0) {
    gSelectedSq = -1;
    return;
  }

  if (isPromo) {
    gPromoFrom = gSelectedSq;
    gPromoTo = sq;
    gPromoOpen = true;
    return;
  }

  cs::Move m = legal.moves[matchIdx];
  if (gMode == GameMode::LinkPlay) {
    char san[16];
    gBoard.moveToSan(m, san, sizeof(san));
    commitMove(m);
    cs::ChessWire wire{};
    gBoard.toFen(wire.fen, sizeof(wire.fen));
    scopy(wire.lastMove, sizeof(wire.lastMove), san);
    dsn_xs_link_send(&wire, sizeof(wire));
    gLinkMyTurn = false;
    setStatus("Sent move. Waiting for opponent...", "");
    return;
  }

  if (gMode == GameMode::Lichess) {
    char uci[6];
    gBoard.moveToUci(m, uci);
    commitMove(m);
    if (gQueue.count < kMaxQueuedMoves) {
      QueuedLichessMove& qm = gQueue.items[gQueue.count++];
      scopy(qm.gameId, sizeof(qm.gameId), gActiveLichessId);
      scopy(qm.uci, sizeof(qm.uci), uci);
      gBoard.toFen(qm.fen, sizeof(qm.fen));
      saveQueue();
    }
    gActiveLichessMyTurn = false;
    setStatus("Move queued offline.", "Tap Sync to send to Lichess");
    return;
  }

  // Offline / Study: optional Active Tutor check
  if (!tutorCheckMove(m)) return;
  commitMove(m);
  if (gMode == GameMode::OfflineAi && !gGameOver) {
    scopy(gStatusLine2, sizeof(gStatusLine2), "AI thinking...");
    renderGameBoard();
    refreshFast();
    runAiReply();
  }
}

static void handleGameEvent(unsigned ev) {
  const int ty = DSN_EV_TYPE(ev);
  const int px = DSN_EV_X(ev);
  const int py = DSN_EV_Y(ev);

  if (ty == DSN_EV_BACK) {
    if (gPromoOpen) { gPromoOpen = false; return; }
    if (gTutorOpen) { gTutorOpen = false; return; }
    if (gMode == GameMode::LinkPlay && gLinkActive) {
      dsn_xs_link_stop();
      gLinkActive = false;
    }
    gScreen = Screen::Menu;
    refreshFull();
    return;
  }

  if (ty != DSN_EV_TAP) return;

  if (gPromoOpen) {
    const int mw = 260, mh = 96;
    const int mx = (gW - mw) / 2, my = (gH - mh) / 2;
    const int promos[4] = {4, 3, 2, 1};  // Q, R, B, N
    for (int i = 0; i < 4; ++i) {
      Rect pr{mx + 12 + i * 60, my + 32, 54, 52};
      if (pr.contains(px, py)) {
        cs::Move m(gPromoFrom, gPromoTo, promos[i]);
        gPromoOpen = false;
        if (gBoard.isLegal(m)) {
          commitMove(m);
          if (gMode == GameMode::OfflineAi && !gGameOver) runAiReply();
        }
        return;
      }
    }
    return;
  }

  if (gTutorOpen) {
    const int mw = gW - 44, mh = 154;
    const int mx = 22, my = (gH - mh) / 2;
    Rect r1{mx + 14, my + 100, (mw - 38) / 2, 44};
    Rect r2{mx + 24 + (mw - 38) / 2, my + 100, (mw - 38) / 2, 44};
    if (r1.contains(px, py)) {
      gTutorOpen = false;
      gSelectedSq = -1;
      setStatus("Move cancelled. Try again.", "");
    } else if (r2.contains(px, py)) {
      cs::Move m = gTutorMove;
      gTutorOpen = false;
      commitMove(m);
      if (gMode == GameMode::OfflineAi && !gGameOver) runAiReply();
    }
    return;
  }

  if (gBackRect.contains(px, py)) {
    if (gMode == GameMode::LinkPlay && gLinkActive) {
      dsn_xs_link_stop();
      gLinkActive = false;
    }
    gScreen = Screen::Menu;
    refreshFull();
    return;
  }

  for (int i = 0; i < gBtnCount; ++i) {
    if (!gBtns[i].r.contains(px, py)) continue;
    int id = gBtns[i].id;
    if (id == 1) {  // Undo
      if (gGame.plyCount >= 2 && gMode == GameMode::OfflineAi) gGame.plyCount -= 2;
      else if (gGame.plyCount >= 1) --gGame.plyCount;
      resetBoardToGame();
      gHintLevel = 0;
      gSelectedSq = -1;
      gGameOver = false;
      saveCurrentPgn();
      setStatus("Undid move.", "");
    } else if (id == 2) {  // Hint
      runCoachHint(false);
    } else if (id == 3) {  // Ask SF
      runCoachHint(true);
    } else if (id == 4 || id == 22) {  // Menu
      if (gMode == GameMode::LinkPlay && gLinkActive) {
        dsn_xs_link_stop();
        gLinkActive = false;
      }
      gScreen = Screen::Menu;
      refreshFull();
    } else if (id == 10) {  // Review Game
      runReviewScan(false);
      gScreen = Screen::Review;
      refreshFull();
    } else if (id == 11) {  // New Game
      startNewOfflineGame();
      refreshFull();
    } else if (id == 20) {  // Sync (Lichess)
      syncLichessNow();
    } else if (id == 21) {  // Resign
      gGameOver = true;
      archiveGame(gBoard.side == cs::WHITE ? "0-1" : "1-0");
      setStatus("You resigned.", "Saved for Review");
    }
    return;
  }

  handleBoardTap(px, py);
}

static void handlePuzzleEvent(unsigned ev) {
  const int ty = DSN_EV_TYPE(ev);
  const int px = DSN_EV_X(ev);
  const int py = DSN_EV_Y(ev);

  if (ty == DSN_EV_BACK || (ty == DSN_EV_TAP && gBackRect.contains(px, py))) {
    gScreen = Screen::Menu;
    refreshFull();
    return;
  }
  if (ty != DSN_EV_TAP) return;

  for (int i = 0; i < gBtnCount; ++i) {
    if (!gBtns[i].r.contains(px, py)) continue;
    if (gBtns[i].id == 1) {  // Hint
      gPuzzleHintLevel = (gPuzzleHintLevel >= 2) ? 1 : (gPuzzleHintLevel + 1);
      if (gCurPuzzle.moveCount > 1) {
        char sqStr[3];
        formatSq(gCurPuzzle.moves[1].from(), sqStr);
        char msg[48];
        snprintf(msg, sizeof(msg), gPuzzleHintLevel == 1 ? "Look at piece on %s" : "Follow the arrow!", sqStr);
        setStatus(msg, cs::PuzzlePack::primaryThemeName(gCurPuzzle.themeBits));
      }
    } else if (gBtns[i].id == 2) {  // Next
      loadPuzzleAt(gCurPuzzleIdx + 1);
      refreshFull();
    } else if (gBtns[i].id == 3) {  // Analyze
      gMode = GameMode::Study;
      gGame.clear();
      gGame.customStart = true;
      gBoard.toFen(gGame.startFen, sizeof(gGame.startFen));
      gGameOver = false;
      gHintLevel = 0;
      gScreen = Screen::Game;
      refreshFull();
    }
    return;
  }

  if (gPuzzleSolved) return;
  int sq = screenToSq(px, py);
  if (sq < 0) return;
  if (gSelectedSq < 0) {
    cs::Piece p = gBoard.pieceAt(sq);
    if (p != cs::NO_PIECE && cs::pieceColor(p) == gBoard.side) gSelectedSq = sq;
    return;
  }
  if (sq == gSelectedSq) { gSelectedSq = -1; return; }
  cs::Piece tp = gBoard.pieceAt(sq);
  if (tp != cs::NO_PIECE && cs::pieceColor(tp) == gBoard.side) { gSelectedSq = sq; return; }

  cs::MoveList legal;
  gBoard.generateLegal(legal);
  cs::Move chosen{};
  for (int i = 0; i < legal.count; ++i) {
    if (legal.moves[i].from() == gSelectedSq && legal.moves[i].to() == sq) {
      chosen = legal.moves[i];
      if (chosen.promo() == 4) break;
    }
  }
  gSelectedSq = -1;
  if (chosen.isNull()) return;

  cs::UndoInfo u;
  gBoard.makeMove(chosen, u);
  bool isMate = gBoard.status() == cs::GameStatus::CheckmateWhiteWon ||
                gBoard.status() == cs::GameStatus::CheckmateBlackWon;
  bool expected = (gCurPuzzle.moveCount > 1 && chosen == gCurPuzzle.moves[1]);
  if (isMate || expected) {
    gLastMove = chosen;
    gPuzzleSolved = true;
    gPuzzleHintLevel = 0;
    if (!gPuzzleFailedOnce) updatePuzzleElo(true);
    char l1[48];
    snprintf(l1, sizeof(l1), "Solved! Rating: %u", (unsigned)gPuzProg.rating);
    setStatus(l1, "Tap Next for another puzzle");
  } else {
    gBoard.unmakeMove(chosen, u);
    if (!gPuzzleFailedOnce) {
      gPuzzleFailedOnce = true;
      updatePuzzleElo(false);
    }
    setStatus("Not the best move. Try again!", "Tap Hint if stuck");
  }
}

static void handleReviewListEvent(unsigned ev) {
  const int ty = DSN_EV_TYPE(ev);
  if (ty == DSN_EV_BACK) { gScreen = Screen::Menu; refreshFull(); return; }
  if (ty == DSN_EV_PREV && gReviewListCursor > 0) --gReviewListCursor;
  if (ty == DSN_EV_NEXT && gReviewListCursor + 1 < gGamesIdx.count) ++gReviewListCursor;

  int pick = -1;
  if (ty == DSN_EV_CONFIRM && gGamesIdx.count > 0) pick = gReviewListCursor;
  if (ty == DSN_EV_TAP) {
    int px = DSN_EV_X(ev), py = DSN_EV_Y(ev);
    if (gBackRect.contains(px, py)) { gScreen = Screen::Menu; refreshFull(); return; }
    for (int i = 0; i < gMenuRowCount; ++i) {
      if (gMenuRows[i].contains(px, py)) { pick = i; break; }
    }
  }
  if (pick >= 0 && pick < gGamesIdx.count) {
    char fname[24];
    snprintf(fname, sizeof(fname), "g_%04u.pgn", (unsigned)gGamesIdx.items[pick].slot);
    int n = readAppFile(fname, gScratch, (int)sizeof(gScratch) - 1);
    if (n > 0) {
      gScratch[n] = '\0';
      if (gGame.importPgn((const char*)gScratch)) {
        runReviewScan(false);
        gScreen = Screen::Review;
        refreshFull();
      }
    }
  }
}

static void handleReviewEvent(unsigned ev) {
  const int ty = DSN_EV_TYPE(ev);
  if (ty == DSN_EV_BACK) { gScreen = Screen::ReviewList; refreshFull(); return; }
  if (ty == DSN_EV_PREV) { seekReviewTo(gReviewCursor - 1); return; }
  if (ty == DSN_EV_NEXT) { seekReviewTo(gReviewCursor + 1); return; }
  if (ty != DSN_EV_TAP) return;
  int px = DSN_EV_X(ev), py = DSN_EV_Y(ev);
  if (gBackRect.contains(px, py)) { gScreen = Screen::ReviewList; refreshFull(); return; }

  for (int i = 0; i < gBtnCount; ++i) {
    if (!gBtns[i].r.contains(px, py)) continue;
    int id = gBtns[i].id;
    if (id == 1) {  // Prev
      seekReviewTo(gReviewCursor - 1);
    } else if (id == 2) {  // Next ?!
      for (int k = gReviewCursor; k < gReviewPlyCount; ++k) {
        if (gReviewPlies[k].quality >= (uint8_t)cs::MoveQuality::Inaccuracy) {
          seekReviewTo(k + 1);
          char msg[64];
          snprintf(msg, sizeof(msg), "Ply %d %s", k + 1,
                   cs::CoachAnalyzer::qualityBadge((cs::MoveQuality)gReviewPlies[k].quality));
          setStatus(msg, "Arrow shows better move");
          break;
        }
      }
    } else if (id == 3) {  // Retry in Study mode
      gMode = GameMode::Study;
      gGame.customStart = true;
      gBoard.toFen(gGame.startFen, sizeof(gGame.startFen));
      gGame.plyCount = 0;
      gGameOver = false;
      gHintLevel = 0;
      setStatus("Study mode from here.", "");
      gScreen = Screen::Game;
      refreshFull();
    } else if (id == 4) {  // SF Scan
      if (hasSf11Installed()) {
        runReviewScan(true);
      } else {
        setStatus("SF11 not installed.", "Open Engines & Packs");
      }
    }
    return;
  }
}

static void handleLichessEvent(unsigned ev) {
  const int ty = DSN_EV_TYPE(ev);
  if (ty == DSN_EV_BACK) { gScreen = Screen::Menu; refreshFull(); return; }
  if (ty == DSN_EV_PREV && gLichessCursor > 0) --gLichessCursor;
  if (ty == DSN_EV_NEXT && gLichessCursor + 1 < gLichessGameCount) ++gLichessCursor;
  if (ty != DSN_EV_TAP) return;

  int px = DSN_EV_X(ev), py = DSN_EV_Y(ev);
  if (gBackRect.contains(px, py)) { gScreen = Screen::Menu; refreshFull(); return; }

  for (int i = 0; i < gBtnCount; ++i) {
    if (!gBtns[i].r.contains(px, py)) continue;
    if (gBtns[i].id == 1) {  // Sync Now — calls dsn_wifi_connect() directly in tap handler!
      syncLichessNow();
    } else if (gBtns[i].id == 2) {  // Set Token via shared keyboard
      char tok[96] = "";
      int n = dsn_xs_text_input("Lichess API Token", 17, "", 0, tok, sizeof(tok), DSN_XS_KB_PASSWORD);
      if (n > 0) {
        tok[n] = '\0';
        writeAppFile("lichess.tok", tok, n);
        scopy(gLichessTok, sizeof(gLichessTok), tok);
        setStatus("Token saved.", "Tap Sync Now to connect");
      }
    }
    return;
  }

  for (int i = 0; i < gMenuRowCount; ++i) {
    if (!gMenuRows[i].contains(px, py)) continue;
    const cs::LichessGame& g = gLichessGames[i];
    scopy(gActiveLichessId, sizeof(gActiveLichessId), g.gameId);
    gActiveLichessWhite = g.playWhite;
    gActiveLichessMyTurn = g.myTurn;
    gMode = GameMode::Lichess;
    gGame.clear();
    gGame.customStart = true;
    scopy(gGame.startFen, sizeof(gGame.startFen), g.fen);
    gBoard.setFen(g.fen);
    gBoardFlipped = !g.playWhite;
    gSelectedSq = -1;
    gGameOver = false;
    setStatus(g.myTurn ? "Your turn (Fair-Play locked)" : "Waiting for opponent", g.opponent);
    gScreen = Screen::Game;
    refreshFull();
    return;
  }
}

static void handlePacksEvent(unsigned ev) {
  const int ty = DSN_EV_TYPE(ev);
  if (ty == DSN_EV_BACK) { gScreen = Screen::Menu; refreshFull(); return; }
  if (ty == DSN_EV_PREV && gPacksCursor > 0) --gPacksCursor;
  if (ty == DSN_EV_NEXT && gPacksCursor < gManifestPackCount) ++gPacksCursor;
  if (ty != DSN_EV_TAP) return;

  int px = DSN_EV_X(ev), py = DSN_EV_Y(ev);
  if (gBackRect.contains(px, py)) { gScreen = Screen::Menu; refreshFull(); return; }

  if (gBtnCount > 0 && gBtns[0].r.contains(px, py)) {
    fetchPacksManifest();
    return;
  }

  for (int i = 0; i < gMenuRowCount; ++i) {
    if (!gMenuRows[i].contains(px, py)) continue;
    if (i == 0) {
      gSettings.useSf11 = 0;
      saveSettings();
      setStatus("Selected Built-in Engine.", "");
      return;
    }
    const cs::PackManifestEntry& e = gManifestPacks[i - 1];
    const int inst = findInstalledPack(e.id);
    if (inst >= 0 && appFileSize(e.filename) > 0) {
      if (e.isEngine) {
        gSettings.useSf11 = 1;
        saveSettings();
        setStatus("Selected engine:", e.name);
      } else {
        setStatus("Pack installed:", e.name);
      }
    } else {
      downloadAndInstallPack(e);
    }
    return;
  }
}

static void toggleSetting(int idx) {
  switch (idx) {
    case 0:
      if (!gSettings.useSf11 && hasSf11Installed()) gSettings.useSf11 = 1;
      else gSettings.useSf11 = 0;
      break;
    case 1:
      gSettings.aiLevel = (gSettings.aiLevel >= 8) ? 1 : (uint8_t)(gSettings.aiLevel + 1);
      break;
    case 2: gSettings.activeTutor = !gSettings.activeTutor; break;
    case 3: gSettings.playWhite = !gSettings.playWhite; break;
    case 4: gSettings.flipBoard = !gSettings.flipBoard; break;
    case 5:
      deleteAppFile("lichess.tok");
      gLichessTok[0] = '\0';
      break;
  }
  saveSettings();
}

static void handleSettingsEvent(unsigned ev) {
  const int ty = DSN_EV_TYPE(ev);
  if (ty == DSN_EV_BACK) { gScreen = Screen::Menu; refreshFull(); return; }
  if (ty == DSN_EV_PREV && gSettingsCursor > 0) --gSettingsCursor;
  if (ty == DSN_EV_NEXT && gSettingsCursor < 5) ++gSettingsCursor;
  if (ty == DSN_EV_CONFIRM) toggleSetting(gSettingsCursor);
  if (ty == DSN_EV_TAP) {
    int px = DSN_EV_X(ev), py = DSN_EV_Y(ev);
    if (gBackRect.contains(px, py)) { gScreen = Screen::Menu; refreshFull(); return; }
    for (int i = 0; i < gMenuRowCount; ++i) {
      if (gMenuRows[i].contains(px, py)) {
        gSettingsCursor = i;
        toggleSetting(i);
        break;
      }
    }
  }
}

static void tickLinkPlay() {
  int st = dsn_xs_link_update();
  if (st == 1) {
    gLinkState = 1;
    return;
  }
  if ((st == 2 || st == 3) && gScreen == Screen::LinkPlay) {
    gLinkIsWhite = (dsn_xs_link_is_first() == 1);
    gLinkMyTurn = (st == 2);
    dsn_xs_link_peer_name(gLinkPeer, sizeof(gLinkPeer));
    gMode = GameMode::LinkPlay;
    gGame.clear();
    scopy(gGame.white, sizeof(gGame.white), gLinkIsWhite ? "You" : (gLinkPeer[0] ? gLinkPeer : "Peer"));
    scopy(gGame.black, sizeof(gGame.black), gLinkIsWhite ? (gLinkPeer[0] ? gLinkPeer : "Peer") : "You");
    gBoard.reset();
    gBoardFlipped = !gLinkIsWhite;
    gSelectedSq = -1;
    gGameOver = false;
    gGameArchived = false;
    setStatus(gLinkMyTurn ? "Your turn!" : "Opponent's turn...", gLinkPeer);
    gScreen = Screen::Game;
    refreshFull();
    return;
  }
  if (st == 2 || st == 3) {
    gLinkMyTurn = (st == 2);
    cs::ChessWire wire{};
    if (dsn_xs_link_recv(&wire, sizeof(wire)) == (int)sizeof(wire)) {
      wire.fen[89] = '\0';
      wire.lastMove[9] = '\0';
      if (gBoard.setFen(wire.fen)) {
        if (wire.lastMove[0]) {
          // Record incoming move if valid SAN
          setStatus("Opponent played:", wire.lastMove);
        }
        checkGameOver();
        renderGameBoard();
        refreshBoard();
      }
    }
    return;
  }
  if (st == 4) {
    gGameOver = true;
    archiveGame("*");
    dsn_xs_link_stop();
    gLinkActive = false;
    setStatus("LinkPlay ended.", "Saved for Review");
    renderGameBoard();
    refreshFull();
  }
}

}  // namespace

// ============================================================================
// Entry Point
// ============================================================================
int main() {
  dsn_require(DSN_NEED_PSRAM);
  cs::initZobrist();

  dsn_device(&gDev, sizeof(gDev));
  gW = gDev.width > 0 ? gDev.width : 480;
  gH = gDev.height > 0 ? gDev.height : 800;
  gMinTouch = gDev.min_touch > 0 ? gDev.min_touch : 48;
  gHeaderH = gMinTouch > 46 ? gMinTouch : 46;

  loadSettings();
  loadPuzzleProgress();
  loadInstalledPacks();
  loadGamesIndex();
  loadQueue();
  loadLichessToken();

  gBoard.reset();
  gGame.clear();
  setStatus("Ready.", "");

  renderCurrent();
  refreshFull();

  for (;;) {
    unsigned ev = 0;
    if (gLinkActive) {
      ev = dsn_xs_wait_event_timeout(120);
      tickLinkPlay();
      if (ev == 0) continue;
    } else {
      ev = dsn_wait_event();
    }

    const int ty = DSN_EV_TYPE(ev);
    if (gScreen == Screen::Menu) {
      if (ty == DSN_EV_BACK || (ty == DSN_EV_TAP && gBackRect.contains(DSN_EV_X(ev), DSN_EV_Y(ev)))) {
        closeWorker();
        return 0;
      }
      if (ty == DSN_EV_PREV) {
        gMenuCursor = (gMenuCursor + 7) % 8;
      } else if (ty == DSN_EV_NEXT) {
        gMenuCursor = (gMenuCursor + 1) % 8;
      } else if (ty == DSN_EV_CONFIRM) {
        openMenuSelection(gMenuCursor);
        refreshFull();
        renderCurrent();
        refreshFull();
        continue;
      } else if (ty == DSN_EV_TAP) {
        int px = DSN_EV_X(ev), py = DSN_EV_Y(ev);
        for (int i = 0; i < gMenuRowCount; ++i) {
          if (gMenuRows[i].contains(px, py)) {
            gMenuCursor = i;
            openMenuSelection(i);
            renderCurrent();
            refreshFull();
            goto next_iter;
          }
        }
      }
      renderCurrent();
      refreshFast();
    } else if (gScreen == Screen::Game) {
      handleGameEvent(ev);
      renderCurrent();
      refreshBoard();
    } else if (gScreen == Screen::Puzzle) {
      handlePuzzleEvent(ev);
      renderCurrent();
      refreshBoard();
    } else if (gScreen == Screen::ReviewList) {
      handleReviewListEvent(ev);
      renderCurrent();
      refreshFast();
    } else if (gScreen == Screen::Review) {
      handleReviewEvent(ev);
      renderCurrent();
      refreshBoard();
    } else if (gScreen == Screen::LinkPlay) {
      if (ty == DSN_EV_BACK || (ty == DSN_EV_TAP && (gBackRect.contains(DSN_EV_X(ev), DSN_EV_Y(ev)) ||
                                                     (gBtnCount > 0 && gBtns[0].r.contains(DSN_EV_X(ev), DSN_EV_Y(ev)))))) {
        dsn_xs_link_stop();
        gLinkActive = false;
        gScreen = Screen::Menu;
        renderCurrent();
        refreshFull();
        continue;
      }
      renderCurrent();
      refreshFast();
    } else if (gScreen == Screen::Lichess) {
      handleLichessEvent(ev);
      renderCurrent();
      refreshFast();
    } else if (gScreen == Screen::Packs) {
      handlePacksEvent(ev);
      renderCurrent();
      refreshFast();
    } else if (gScreen == Screen::Settings) {
      handleSettingsEvent(ev);
      renderCurrent();
      refreshFast();
    }
  next_iter:
    continue;
  }
}
