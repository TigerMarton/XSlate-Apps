#include <cstdio>
#include <cstring>
#include <cstdlib>
#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_ui.h"
#include "../../sdk/xslate_link.h"
#include "ToyBattleCore.h"
#include "ToyBattleBrain.h"

namespace tb = toybattle;

static_assert(sizeof(tb::Game) == 148, "Toy Battle wire struct must be 148 bytes");

namespace {

enum class Screen : uint8_t {
  Title = 0,
  Playing,
  Handoff,
  Rules,
  Searching,
  Disconnected,
};

enum class Mode : uint8_t {
  Solo = 0,
  PassPlay,
  Link,
};

enum class SubState : uint8_t {
  None = 0,
  PickJumbo,
  PickCapn,
  PickRecall,
  PickShoveFrom,
  PickShoveTo,
  PickExhume,
};

struct SaveBlob {
  uint32_t magic;
  uint8_t mode;
  uint8_t skill;
  uint8_t terrainChoice;
  uint8_t specialBases;
  tb::Game game;
};
constexpr uint32_t kSaveMagic = 0x54424C32u;  // "TBL2"

const char* kTroopShort[tb::kTroopKinds] = {"*", "1", "2", "3", "4", "5", "6", "7"};
const char* kTroopDesc[tb::kTroopKinds] = {
    "KWAK (*): JOKER - COVERS ANY TROOP",
    "SKULLY (1): DRAW 2 TROOPS",
    "CAP'N (2): PLACE AN EXTRA TROOP",
    "JUMBO (3): KO AN ADJACENT ENEMY",
    "HOOK (4): PLACE ANYWHERE ON BOARD",
    "XB-42 (5): SNIPE RANDOM ENEMY RACK",
    "STAR (6): DRAW 1 TROOP",
    "ROXY (7): STRONGEST TROOP",
};
const char* kSkillNames[tb::kSkillCount] = {"RECRUIT", "SERGEANT", "GENERAL"};

int gW = 480, gH = 800;
Screen gScreen = Screen::Title;
Screen gRulesBack = Screen::Title;
Mode gMode = Mode::Solo;
tb::Skill gSkill = tb::Skill::Sergeant;
int gTerrainChoice = 0;  // 0..kPlayableTerrainCount-1
bool gSpecialBases = true;

tb::Game gGame{};
bool gHasSave = false;
int gMySeat = 0;

int gSelTroop = -1;  // 0..7
SubState gSub = SubState::None;
tb::Move gPending{};
int gPendingBaseIdx = 0;
int gShoveFromSlot = tb::kNoSlot;
char gToast[72] = "";
int32_t gToastUntil = 0;

bool gLinkActive = false;
bool gLinkConnected = false;
bool gLinkIsFirst = false;
XSlateRematch gRematch{};
char gDiscReason[64] = "OPPONENT DISCONNECTED.";

bool gAiPending = false;
int32_t gAiDueMs = 0;
int gRefreshMode = XSLATE_REFRESH_FULL;

uint32_t gSeedState = 0x9E3779B9u;
uint32_t nextSeed() {
  gSeedState ^= static_cast<uint32_t>(sys_millis()) ^ static_cast<uint32_t>(sys_seed()) ^ 0x7F4A7C15u;
  gSeedState ^= gSeedState << 13;
  gSeedState ^= gSeedState >> 17;
  gSeedState ^= gSeedState << 5;
  return gSeedState ? gSeedState : 1u;
}

void requestDraw(int mode = XSLATE_REFRESH_FAST) {
  if (mode > gRefreshMode) gRefreshMode = mode;
  sys_request_update();
}

void setToast(const char* msg, int32_t dur = 2600) {
  std::snprintf(gToast, sizeof(gToast), "%s", msg);
  gToastUntil = sys_millis() + dur;
}

void saveState() {
  if (gMode == Mode::Link) return;
  SaveBlob b{};
  b.magic = kSaveMagic;
  b.mode = static_cast<uint8_t>(gMode);
  b.skill = static_cast<uint8_t>(gSkill);
  b.terrainChoice = static_cast<uint8_t>(gTerrainChoice);
  b.specialBases = gSpecialBases ? 1 : 0;
  b.game = gGame;
  fs_write("save.bin", &b, static_cast<int32_t>(sizeof(b)));
  gHasSave = (gGame.currentPhase() == tb::Phase::Playing);
}

void loadState() {
  SaveBlob b{};
  if (fs_read("save.bin", &b, static_cast<int32_t>(sizeof(b))) == static_cast<int32_t>(sizeof(b)) &&
      b.magic == kSaveMagic && b.game.isWellFormed()) {
    gMode = (b.mode <= 1) ? static_cast<Mode>(b.mode) : Mode::Solo;
    gSkill = (b.skill < tb::kSkillCount) ? static_cast<tb::Skill>(b.skill) : tb::Skill::Sergeant;
    gTerrainChoice = b.terrainChoice % tb::kPlayableTerrainCount;
    gSpecialBases = b.specialBases != 0;
    gGame = b.game;
    gHasSave = (gGame.currentPhase() == tb::Phase::Playing);
  }
}

void resetTurnUi() {
  gSelTroop = -1;
  gSub = SubState::None;
  gPending = tb::Move{};
  gPendingBaseIdx = 0;
  gShoveFromSlot = tb::kNoSlot;
}

int activeSeat() {
  if (gMode == Mode::PassPlay) return gGame.turn;
  return gMySeat;
}

bool isMyTurn() {
  if (gGame.currentPhase() != tb::Phase::Playing) return false;
  if (gMode == Mode::PassPlay) return true;
  return gGame.turn == gMySeat;
}

void sendLinkState() {
  if (gMode == Mode::Link && gLinkConnected) {
    link_send(&gGame, static_cast<int32_t>(sizeof(gGame)));
  }
}

void startLocalGame(Mode m) {
  gMode = m;
  gMySeat = 0;
  gGame.newGame(nextSeed(), tb::playableTerrainAt(gTerrainChoice), 0, gSpecialBases);
  resetTurnUi();
  gAiPending = false;
  gScreen = Screen::Playing;
  saveState();
}

void startLinkSearch() {
  gMode = Mode::Link;
  gLinkConnected = false;
  gLinkIsFirst = false;
  gLinkActive = (link_start(XSLATE_GAME_ID_TOY_BATTLE) != 0);
  xlink_rematch_reset(&gRematch);
  resetTurnUi();
  gScreen = Screen::Searching;
}

void stopLink() {
  if (gLinkActive) {
    link_stop();
    gLinkActive = false;
  }
  gLinkConnected = false;
  xlink_rematch_reset(&gRematch);
}

// Geometry helpers
struct BoardGeom {
  int x, y, w, h;
  int nodeR;
};

BoardGeom boardGeom() {
  const int topY = 98;
  const int botY = gH - 188;
  const int padX = 36;
  const int padY = 26;
  BoardGeom bg{};
  bg.x = padX;
  bg.y = topY + padY;
  bg.w = gW - padX * 2;
  bg.h = (botY - topY) - padY * 2;
  if (bg.h < 180) bg.h = 180;
  bg.nodeR = (gW >= 520) ? 22 : 19;
  return bg;
}

void slotPos(const BoardGeom& bg, const tb::Terrain& b, int slot, int& sx, int& sy) {
  sx = bg.x + (static_cast<int>(b.x[slot]) * bg.w) / 1000;
  sy = bg.y + (static_cast<int>(b.y[slot]) * bg.h) / 1000;
}

void regionPos(const BoardGeom& bg, const tb::Region& r, int& rx, int& ry) {
  rx = bg.x + (static_cast<int>(r.x) * bg.w) / 1000;
  ry = bg.y + (static_cast<int>(r.y) * bg.h) / 1000;
}

const char* specialLetter(tb::Special sp) {
  switch (sp) {
    case tb::Special::Recall: return "R";
    case tb::Special::Draw: return "+";
    case tb::Special::Shove: return "S";
    case tb::Special::Exhume: return "E";
    case tb::Special::Suppress: return "X";
    case tb::Special::Gate: return "G";
    case tb::Special::Nullify: return "0";
    default: return "";
  }
}

bool baseFiresAfter(tb::Special sp) {
  return sp == tb::Special::Recall || sp == tb::Special::Draw || sp == tb::Special::Shove ||
         sp == tb::Special::Exhume || sp == tb::Special::Suppress;
}

bool hasAdjacentEnemy(const tb::Game& g, int slot, int seat) {
  const tb::Terrain& b = g.board();
  const int foe = 1 - seat;
  for (int i = 0; i < b.baseCount; ++i) {
    if ((b.adj[slot] & (uint64_t{1} << i)) && g.occupantSeat(i) == foe) return true;
  }
  return false;
}

bool hasOwnOtherBase(const tb::Game& g, int placedSlot, int seat) {
  const tb::Terrain& b = g.board();
  for (int i = 0; i < b.baseCount; ++i) {
    if (i != placedSlot && g.occupantSeat(i) == seat) return true;
  }
  return false;
}

bool hasAnyDiscarded(const tb::Game& g, int seat) {
  for (int k = 0; k < tb::kTroopKinds; ++k) {
    if (g.discarded[seat][k] > 0) return true;
  }
  return false;
}

void advancePendingBases();

void commitPendingMove() {
  if (gGame.apply(gPending)) {
    resetTurnUi();
    if (gMode == Mode::Link) {
      sendLinkState();
    } else {
      saveState();
      if (gGame.currentPhase() == tb::Phase::Playing) {
        if (gMode == Mode::Solo && gGame.turn != gMySeat) {
          gAiPending = true;
          gAiDueMs = sys_millis() + 280;
        } else if (gMode == Mode::PassPlay) {
          gScreen = Screen::Handoff;
        }
      }
    }
  } else {
    setToast("MOVE NOT LEGAL");
    resetTurnUi();
  }
}

void advancePendingBases() {
  if (!gGame.specialBases) {
    commitPendingMove();
    return;
  }
  const tb::Terrain& b = gGame.board();
  const int seat = gGame.turn;

  while (gPendingBaseIdx < gPending.stepCount) {
    tb::Step& s = gPending.steps[gPendingBaseIdx];
    const tb::Special sp = b.specialAt(s.slot);
    if (!baseFiresAfter(sp)) {
      ++gPendingBaseIdx;
      continue;
    }

    // Check if the game would already end before bases fire
    tb::Game check = gGame;
    tb::Move noBases = gPending;
    for (int i = gPendingBaseIdx; i < noBases.stepCount; ++i) noBases.steps[i].useBase = false;
    if (!check.apply(noBases) || check.currentPhase() != tb::Phase::Playing) {
      commitPendingMove();
      return;
    }

    // Auto-apply Draw & Suppress if legal
    if (sp == tb::Special::Draw || sp == tb::Special::Suppress) {
      s.useBase = true;
      tb::Game trial = gGame;
      tb::Move m = gPending;
      for (int i = gPendingBaseIdx + 1; i < m.stepCount; ++i) m.steps[i].useBase = false;
      if (!trial.apply(m)) s.useBase = false;
      ++gPendingBaseIdx;
      continue;
    }

    if (sp == tb::Special::Recall) {
      if (hasOwnOtherBase(gGame, s.slot, seat) && gGame.rackSize(seat) < tb::kRackLimit) {
        gSub = SubState::PickRecall;
        setToast("BASE: TAP OWN TROOP TO RECALL OR SKIP");
        return;
      }
      ++gPendingBaseIdx;
      continue;
    }
    if (sp == tb::Special::Shove) {
      if (hasAdjacentEnemy(gGame, s.slot, seat)) {
        gSub = SubState::PickShoveFrom;
        setToast("BASE: TAP ADJ ENEMY TO SHOVE OR SKIP");
        return;
      }
      ++gPendingBaseIdx;
      continue;
    }
    if (sp == tb::Special::Exhume) {
      if (hasAnyDiscarded(gGame, seat) && gGame.rackSize(seat) < tb::kRackLimit) {
        gSub = SubState::PickExhume;
        setToast("BASE: PICK DISCARDED TROOP OR SKIP");
        return;
      }
      ++gPendingBaseIdx;
      continue;
    }
    ++gPendingBaseIdx;
  }

  commitPendingMove();
}

void beginPlacementStep(int slot, tb::Troop kind) {
  const int seat = gGame.turn;
  const tb::Terrain& b = gGame.board();
  const bool nullified = gGame.specialBases && b.specialAt(slot) == tb::Special::Nullify;

  tb::Step st{};
  st.slot = static_cast<uint8_t>(slot);
  st.kind = static_cast<uint8_t>(kind);

  if (kind == tb::Troop::Hook) {
    bool normalOk = gGame.canPlaceHere(seat, slot, kind, false);
    bool waiverOk = !nullified && gGame.canPlaceHere(seat, slot, kind, true);
    if (!normalOk && waiverOk) {
      st.useEffect = true;
    } else if (!normalOk && !waiverOk) {
      setToast("CANNOT PLACE HERE");
      return;
    }
  } else {
    if (!gGame.canPlaceHere(seat, slot, kind, false)) {
      setToast("CANNOT PLACE HERE");
      return;
    }
  }

  if (!nullified && (kind == tb::Troop::Skully || kind == tb::Troop::Star || kind == tb::Troop::XB42)) {
    st.useEffect = true;
  }

  if (gPending.stepCount == 0) {
    gPending.kind = tb::Move::Kind::Place;
    gPending.stepCount = 1;
    gPending.steps[0] = st;
  } else {
    if (gPending.stepCount >= tb::kMaxChain) return;
    gPending.steps[gPending.stepCount - 1].useEffect = true;  // previous Cap'n
    gPending.steps[gPending.stepCount++] = st;
  }

  if (b.isHq(slot)) {
    commitPendingMove();
    return;
  }

  if (!nullified && kind == tb::Troop::Jumbo && hasAdjacentEnemy(gGame, slot, seat)) {
    gSub = SubState::PickJumbo;
    setToast("JUMBO: TAP ADJ ENEMY TO KO OR SKIP");
    return;
  }

  if (!nullified && kind == tb::Troop::Capn && gPending.stepCount < tb::kMaxChain) {
    int left = gGame.rackSize(seat) - gPending.stepCount;
    if (left > 0) {
      gSub = SubState::PickCapn;
      gSelTroop = -1;
      setToast("CAP'N: PLACE EXTRA TROOP OR DONE");
      return;
    }
  }

  gPendingBaseIdx = 0;
  advancePendingBases();
}

// ---------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------

void drawTitle() {
  gfx_clear(0);
  xui_draw_fitted_centered(XSLATE_FONT_HUGE, 20, 46, gW - 40, 88, "TOY BATTLE", 1);
  xui_draw_fitted_centered(XSLATE_FONT_UI, 24, 142, gW - 48, 30, "TERRITORY DUEL - 9 TERRAINS", 1);
  gfx_fill_rect(60, 180, gW - 120, 2, 1);

  const int bx = 48, bw = gW - 96, bh = 52, gap = 12;
  int y = 200;

  if (gHasSave) {
    xui_draw_button(bx, y, bw, bh, "RESUME GAME", 1, XSLATE_FONT_UI);
    y += bh + gap;
  }

  char aiLabel[48];
  std::snprintf(aiLabel, sizeof(aiLabel), "PLAY VS AI (%s)", kSkillNames[static_cast<int>(gSkill)]);
  xui_draw_button(bx, y, bw, bh, aiLabel, !gHasSave ? 1 : 0, XSLATE_FONT_UI);
  y += bh + gap;

  xui_draw_button(bx, y, bw, bh, "PASS & PLAY (2P)", 0, XSLATE_FONT_UI);
  y += bh + gap;

  xui_draw_button(bx, y, bw, bh, "PLAY NEARBY (LINK)", 0, XSLATE_FONT_UI);
  y += bh + gap;

  const tb::Terrain& curMap = tb::terrainAt(tb::playableTerrainAt(gTerrainChoice));
  char mapLabel[56];
  std::snprintf(mapLabel, sizeof(mapLabel), "MAP: %s", curMap.name);
  xui_draw_button(bx, y, bw, bh, mapLabel, 0, XSLATE_FONT_UI);
  y += bh + gap;

  const int halfW = (bw - 10) / 2;
  char diffBtn[32];
  std::snprintf(diffBtn, sizeof(diffBtn), "AI: %s", kSkillNames[static_cast<int>(gSkill)]);
  xui_draw_button(bx, y, halfW, 46, diffBtn, 0, XSLATE_FONT_TILE);
  xui_draw_button(bx + halfW + 10, y, halfW, 46, gSpecialBases ? "BASES: ON" : "BASES: OFF", 0, XSLATE_FONT_TILE);
  y += 46 + gap;

  xui_draw_button(bx, y, bw, 46, "HOW TO PLAY", 0, XSLATE_FONT_UI);

  xui_draw_fitted_centered(XSLATE_FONT_TILE, 20, gH - 36, gW - 40, 24, "BACK TO EXIT", 1);
}

void drawRules() {
  gfx_clear(0);
  xui_draw_button(14, 14, 100, 40, "< BACK", 0, XSLATE_FONT_TILE);
  xui_draw_fitted_centered(XSLATE_FONT_UI, 120, 14, gW - 134, 40, "HOW TO PLAY", 1);
  gfx_fill_rect(14, 62, gW - 28, 2, 1);

  xui_draw_wrapped(
      XSLATE_FONT_TILE, 18, 74, gW - 36, 92,
      "WIN BY CAPTURING AN ENEMY H.Q. OR BANKING THE MEDAL OBJECTIVE BY CONTROLLING ALL BASES AROUND A REGION.",
      1, 0);
  xui_draw_wrapped(
      XSLATE_FONT_TILE, 18, 170, gW - 36, 92,
      "ON YOUR TURN: DRAW 2 TROOPS (MAX 8 IN RACK) OR PLACE A TROOP ON A CONNECTED BASE. STRONGER TROOPS COVER WEAKER ENEMIES.",
      1, 0);
  gfx_fill_rect(18, 268, gW - 36, 1, 1);

  int y = 280;
  for (int k = 0; k < tb::kTroopKinds; ++k) {
    xui_draw_wrapped(XSLATE_FONT_TILE, 18, y, gW - 36, 36, kTroopDesc[k], 1, 0);
    y += 40;
  }

  gfx_fill_rect(18, y + 6, gW - 36, 1, 1);
  xui_draw_wrapped(
      XSLATE_FONT_TILE, 18, y + 16, gW - 36, 100,
      "SPECIAL BASES: R=RECALL  +=DRAW 1  S=SHOVE ENEMY  E=EXHUME DISCARD  X=SUPPRESS  G=GATED  0=NULLIFY EFFECT",
      1, 0);
}

void drawHandoff() {
  gfx_clear(0);
  char title[40];
  std::snprintf(title, sizeof(title), "PLAYER %d TURN", gGame.turn + 1);
  xui_draw_fitted_centered(XSLATE_FONT_LARGE, 20, gH / 2 - 100, gW - 40, 64, title, 1);
  xui_draw_wrapped(XSLATE_FONT_UI, 40, gH / 2 - 20, gW - 80, 90,
                   "PASS THE DEVICE TO THE NEXT PLAYER, THEN TAP CONTINUE.", 1, 1);
  xui_draw_button(gW / 2 - 110, gH / 2 + 86, 220, 54, "CONTINUE", 1, XSLATE_FONT_UI);
}

void drawPlaying() {
  gfx_clear(0);
  const tb::Terrain& b = gGame.board();
  const int seat = activeSeat();
  const int foe = 1 - seat;

  // Header bar
  xui_draw_button(12, 10, 88, 38, "< MENU", 0, XSLATE_FONT_TILE);
  xui_draw_button(gW - 90, 10, 78, 38, "RULES", 0, XSLATE_FONT_TILE);

  char head[48];
  if (gGame.currentPhase() == tb::Phase::GameOver) {
    if (gMode == Mode::PassPlay) {
      std::snprintf(head, sizeof(head), "PLAYER %d WINS!", gGame.winner + 1);
    } else {
      std::snprintf(head, sizeof(head), "%s", gGame.winner == gMySeat ? "YOU WIN!" : "DEFEAT");
    }
  } else if (gMode == Mode::PassPlay) {
    std::snprintf(head, sizeof(head), "P%d - %s", gGame.turn + 1, b.name);
  } else if (gGame.turn == gMySeat) {
    std::snprintf(head, sizeof(head), "YOUR TURN - %s", b.name);
  } else {
    std::snprintf(head, sizeof(head), "%s - %s", gMode == Mode::Link ? "PEER" : "AI", b.name);
  }
  xui_draw_fitted_centered(XSLATE_FONT_UI, 104, 10, gW - 200, 38, head, 1);

  // Score strip
  gfx_fill_rect(12, 54, gW - 24, 34, 0);
  gfx_rect(12, 54, gW - 24, 34, 2, 1);
  char sLeft[40], sRight[40];
  std::snprintf(sLeft, sizeof(sLeft), "%s M:%d/%d R:%d", (gMode == Mode::PassPlay ? "P1" : "YOU"),
                gGame.medals[seat], b.medalsObjective, gGame.reserveRemaining(seat));
  std::snprintf(sRight, sizeof(sRight), "%s M:%d/%d R:%d", (gMode == Mode::PassPlay ? "P2" : "FOE"),
                gGame.medals[foe], b.medalsObjective, gGame.reserveRemaining(foe));

  gfx_fill_rect(20, 64, 14, 14, seat == 0 ? 1 : 0);
  gfx_rect(20, 64, 14, 14, 2, 1);
  xui_draw_fitted_centered(XSLATE_FONT_TILE, 38, 56, (gW - 40) / 2 - 24, 30, sLeft, 1);

  gfx_fill_rect(gW / 2 + 8, 64, 14, 14, foe == 0 ? 1 : 0);
  gfx_rect(gW / 2 + 8, 64, 14, 14, 2, 1);
  xui_draw_fitted_centered(XSLATE_FONT_TILE, gW / 2 + 26, 56, (gW - 40) / 2 - 24, 30, sRight, 1);

  // Board frame
  const BoardGeom bg = boardGeom();
  gfx_rect(12, 92, gW - 24, (gH - 188) - 92, 2, 1);

  // Edges
  for (int i = 0; i < b.edgeCount; ++i) {
    int x1, y1, x2, y2;
    slotPos(bg, b, b.edges[i].a, x1, y1);
    slotPos(bg, b, b.edges[i].b, x2, y2);
    gfx_line(x1, y1, x2, y2, 1);
  }

  // Region medal badges
  for (int r = 0; r < b.regionCount; ++r) {
    int rx, ry;
    regionPos(bg, b.regions[r], rx, ry);
    const bool taken = (gGame.regionsTaken & (1u << r)) != 0;
    if (!taken) {
      char mb[8];
      std::snprintf(mb, sizeof(mb), "+%d", b.regions[r].medals);
      gfx_fill_rect(rx - 14, ry - 10, 28, 20, 0);
      gfx_rect(rx - 14, ry - 10, 28, 20, 1, 1);
      xui_draw_fitted_centered(XSLATE_FONT_TILE, rx - 14, ry - 10, 28, 20, mb, 1);
    } else {
      gfx_line(rx - 6, ry - 6, rx + 6, ry + 6, 1);
      gfx_line(rx - 6, ry + 6, rx + 6, ry - 6, 1);
    }
  }

  const uint64_t reach = isMyTurn() ? gGame.reachable(seat) : 0;
  const bool canPlaceCheck = isMyTurn() && gSelTroop >= 0 && (gSub == SubState::None || gSub == SubState::PickCapn);

  // Slots
  for (int s = 0; s < b.slotCount(); ++s) {
    int sx, sy;
    slotPos(bg, b, s, sx, sy);
    const int r = bg.nodeR;

    bool highlight = false;
    if (canPlaceCheck) {
      const tb::Troop k = static_cast<tb::Troop>(gSelTroop);
      const bool nullified = gGame.specialBases && b.specialAt(s) == tb::Special::Nullify;
      const bool okNormal = gGame.placeableWith(seat, s, k, false, reach);
      const bool okHook = (k == tb::Troop::Hook && !nullified && gGame.placeableWith(seat, s, k, true, reach));
      highlight = okNormal || okHook;
    } else if (gSub == SubState::PickJumbo && gPending.stepCount > 0) {
      const int lastSlot = gPending.steps[gPending.stepCount - 1].slot;
      highlight = b.isBase(s) && ((b.adj[lastSlot] & (uint64_t{1} << s)) != 0) && gGame.occupantSeat(s) == foe;
    } else if (gSub == SubState::PickRecall && gPendingBaseIdx < gPending.stepCount) {
      const int placed = gPending.steps[gPendingBaseIdx].slot;
      highlight = b.isBase(s) && s != placed && gGame.occupantSeat(s) == seat;
    } else if (gSub == SubState::PickShoveFrom && gPendingBaseIdx < gPending.stepCount) {
      const int placed = gPending.steps[gPendingBaseIdx].slot;
      highlight = b.isBase(s) && ((b.adj[placed] & (uint64_t{1} << s)) != 0) && gGame.occupantSeat(s) == foe;
    } else if (gSub == SubState::PickShoveTo && gShoveFromSlot != tb::kNoSlot) {
      highlight = b.isBase(s) && ((b.adj[gShoveFromSlot] & (uint64_t{1} << s)) != 0);
    }

    if (highlight) {
      gfx_circle(sx, sy, r + 5, 1);
      gfx_circle(sx, sy, r + 4, 1);
    }

    if (b.isHq(s)) {
      const int owner = b.hqOwner(s);
      const bool dark = (owner == 0);
      gfx_fill_rect(sx - r, sy - r, r * 2, r * 2, dark ? 1 : 0);
      gfx_rect(sx - r, sy - r, r * 2, r * 2, 2, 1);
      gfx_rect(sx - r + 3, sy - r + 3, r * 2 - 6, r * 2 - 6, 1, dark ? 0 : 1);
      xui_draw_fitted_centered(XSLATE_FONT_TILE, sx - r, sy - r, r * 2, r * 2, "HQ", dark ? 0 : 1);
    } else {
      const int occ = gGame.occupantSeat(s);
      if (occ != tb::kNoSeat) {
        const tb::Troop tk = gGame.occupantTroop(s);
        const bool dark = (occ == 0);
        xui_draw_ring_disc(sx, sy, r, 3, dark ? 1 : 0);
        xui_draw_fitted_centered(XSLATE_FONT_UI, sx - r, sy - r, r * 2, r * 2,
                                 kTroopShort[static_cast<int>(tk)], dark ? 0 : 1);
        if (gGame.stackDepth(s) > 1) {
          gfx_fill_circle(sx + r - 5, sy - r + 5, 4, dark ? 0 : 1);
        }
      } else {
        gfx_fill_circle(sx, sy, r - 2, 0);
        gfx_circle(sx, sy, r - 2, 1);
        if (gGame.specialBases && b.specialAt(s) != tb::Special::None) {
          xui_draw_fitted_centered(XSLATE_FONT_TILE, sx - r, sy - r, r * 2, r * 2,
                                   specialLetter(b.specialAt(s)), 1);
        }
      }
    }
  }

  // Bottom tray
  const int trayY = gH - 182;
  const char* info = "";
  if (gToast[0] && sys_millis() < gToastUntil) {
    info = gToast;
  } else if (gGame.currentPhase() == tb::Phase::GameOver) {
    const tb::Ending end = gGame.endedBy();
    if (end == tb::Ending::HqCaptured)
      info = "ENDED BY H.Q. CAPTURE";
    else if (end == tb::Ending::MedalsObjective)
      info = "ENDED BY MEDAL OBJECTIVE";
    else
      info = "ENDED: NO LEGAL MOVES";
  } else if (gSub == SubState::PickExhume) {
    info = "TAP A DISCARDED TROOP BELOW TO EXHUME";
  } else if (gSelTroop >= 0) {
    info = kTroopDesc[gSelTroop];
  } else if (isMyTurn()) {
    info = "SELECT A TROOP TO PLACE OR TAP DRAW 2";
  } else {
    info = gMode == Mode::Link ? "WAITING FOR OPPONENT..." : "AI IS THINKING...";
  }
  xui_draw_fitted_centered(XSLATE_FONT_TILE, 12, trayY, gW - 24, 22, info, 1);

  // 8-slot troop rack
  const int rackY = trayY + 24;
  const int rackH = 74;
  const int margin = 12;
  const int gap = 4;
  const int cellW = (gW - margin * 2 - gap * 7) / 8;

  for (int k = 0; k < tb::kTroopKinds; ++k) {
    const int cx = margin + k * (cellW + gap);
    const int count = (gSub == SubState::PickExhume) ? gGame.discarded[seat][k] : gGame.rack[seat][k];
    const bool frozen = (gSub != SubState::PickExhume) && (gGame.frozenKind[seat] == k);
    const bool sel = (gSelTroop == k);
    const bool avail = (count > 0 && !frozen);

    if (!avail) {
      xui_fill_dither(cx, rackY, cellW, rackH, 0);
    } else {
      gfx_fill_rect(cx, rackY, cellW, rackH, sel ? 1 : 0);
    }
    gfx_rect(cx, rackY, cellW, rackH, sel ? 3 : 2, 1);

    const int fg = sel ? 0 : 1;
    xui_draw_fitted_centered(XSLATE_FONT_UI, cx + 2, rackY + 4, cellW - 4, 36, kTroopShort[k], fg);
    char cnt[8];
    if (frozen) {
      std::snprintf(cnt, sizeof(cnt), "FRZ");
    } else {
      std::snprintf(cnt, sizeof(cnt), "x%d", count);
    }
    xui_draw_fitted_centered(XSLATE_FONT_TILE, cx + 2, rackY + 44, cellW - 4, 24, cnt, fg);
  }

  // Action row
  const int actY = rackY + rackH + 10;
  const int actH = 54;
  if (gGame.currentPhase() == tb::Phase::GameOver) {
    if (gMode == Mode::Link) {
      const char* remLbl = gRematch.we_asked ? "WAITING..." : (gRematch.they_asked ? "ACCEPT REMATCH" : "PLAY AGAIN");
      xui_draw_button(12, actY, (gW - 34) / 2, actH, remLbl, !gRematch.we_asked ? 1 : 0, XSLATE_FONT_UI);
      xui_draw_button(22 + (gW - 34) / 2, actY, (gW - 34) / 2, actH, "LEAVE", 0, XSLATE_FONT_UI);
    } else {
      xui_draw_button(12, actY, (gW - 34) / 2, actH, "PLAY AGAIN", 1, XSLATE_FONT_UI);
      xui_draw_button(22 + (gW - 34) / 2, actY, (gW - 34) / 2, actH, "MAIN MENU", 0, XSLATE_FONT_UI);
    }
  } else if (gSub == SubState::PickJumbo || gSub == SubState::PickRecall || gSub == SubState::PickShoveFrom ||
             gSub == SubState::PickShoveTo || gSub == SubState::PickExhume) {
    xui_draw_button(12, actY, gW - 24, actH, "SKIP EFFECT", 0, XSLATE_FONT_UI);
  } else if (gSub == SubState::PickCapn) {
    xui_draw_button(12, actY, gW - 24, actH, "DONE (END TURN)", 1, XSLATE_FONT_UI);
  } else {
    const bool canDrawNow = isMyTurn() && gGame.canDraw(seat);
    char drawLbl[32];
    std::snprintf(drawLbl, sizeof(drawLbl), "DRAW 2 (RACK %d/8)", gGame.rackSize(seat));
    xui_draw_button(12, actY, gW - 24, actH, drawLbl, canDrawNow ? 1 : 0, XSLATE_FONT_UI);
  }
}

// ---------------------------------------------------------------------------
// Input handling
// ---------------------------------------------------------------------------

bool hit(int x, int y, int rx, int ry, int rw, int rh) {
  return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

void handleTitleTap(int x, int y) {
  const int bx = 48, bw = gW - 96, bh = 52, gap = 12;
  int cy = 200;

  if (gHasSave) {
    if (hit(x, y, bx, cy, bw, bh)) {
      gScreen = Screen::Playing;
      requestDraw(XSLATE_REFRESH_FULL);
      return;
    }
    cy += bh + gap;
  }
  if (hit(x, y, bx, cy, bw, bh)) {
    startLocalGame(Mode::Solo);
    requestDraw(XSLATE_REFRESH_FULL);
    return;
  }
  cy += bh + gap;
  if (hit(x, y, bx, cy, bw, bh)) {
    startLocalGame(Mode::PassPlay);
    requestDraw(XSLATE_REFRESH_FULL);
    return;
  }
  cy += bh + gap;
  if (hit(x, y, bx, cy, bw, bh)) {
    startLinkSearch();
    requestDraw(XSLATE_REFRESH_FULL);
    return;
  }
  cy += bh + gap;
  if (hit(x, y, bx, cy, bw, bh)) {
    gTerrainChoice = (gTerrainChoice + 1) % tb::kPlayableTerrainCount;
    requestDraw();
    return;
  }
  cy += bh + gap;
  const int halfW = (bw - 10) / 2;
  if (hit(x, y, bx, cy, halfW, 46)) {
    gSkill = static_cast<tb::Skill>((static_cast<int>(gSkill) + 1) % tb::kSkillCount);
    requestDraw();
    return;
  }
  if (hit(x, y, bx + halfW + 10, cy, halfW, 46)) {
    gSpecialBases = !gSpecialBases;
    requestDraw();
    return;
  }
  cy += 46 + gap;
  if (hit(x, y, bx, cy, bw, 46)) {
    gRulesBack = Screen::Title;
    gScreen = Screen::Rules;
    requestDraw(XSLATE_REFRESH_FULL);
  }
}

void handlePlayingTap(int x, int y) {
  if (hit(x, y, 12, 10, 88, 38)) {
    if (gMode == Mode::Link) {
      link_say(XSLATE_LINK_NOTE_LEAVING);
      stopLink();
    } else {
      saveState();
    }
    gScreen = Screen::Title;
    requestDraw(XSLATE_REFRESH_FULL);
    return;
  }
  if (hit(x, y, gW - 90, 10, 78, 38)) {
    gRulesBack = Screen::Playing;
    gScreen = Screen::Rules;
    requestDraw(XSLATE_REFRESH_FULL);
    return;
  }

  const int trayY = gH - 182;
  const int rackY = trayY + 24;
  const int rackH = 74;
  const int actY = rackY + rackH + 10;
  const int actH = 54;

  if (gGame.currentPhase() == tb::Phase::GameOver) {
    if (hit(x, y, 12, actY, (gW - 34) / 2, actH)) {
      if (gMode == Mode::Link) {
        if (xlink_rematch_propose(&gRematch) && gLinkIsFirst) {
          gGame.newGame(nextSeed(), tb::playableTerrainAt(gTerrainChoice), 1 - gGame.winner, gSpecialBases);
          resetTurnUi();
          sendLinkState();
        }
        requestDraw();
      } else {
        startLocalGame(gMode);
        requestDraw(XSLATE_REFRESH_FULL);
      }
      return;
    }
    if (hit(x, y, 22 + (gW - 34) / 2, actY, (gW - 34) / 2, actH)) {
      if (gMode == Mode::Link) {
        link_say(XSLATE_LINK_NOTE_LEAVING);
        stopLink();
      }
      gScreen = Screen::Title;
      requestDraw(XSLATE_REFRESH_FULL);
      return;
    }
    return;
  }

  if (!isMyTurn()) return;
  const int seat = activeSeat();

  if (hit(x, y, 12, actY, gW - 24, actH)) {
    if (gSub == SubState::PickJumbo) {
      gPending.steps[gPending.stepCount - 1].useEffect = false;
      gSub = SubState::None;
      gPendingBaseIdx = 0;
      advancePendingBases();
      requestDraw();
      return;
    }
    if (gSub == SubState::PickCapn) {
      gPending.steps[gPending.stepCount - 1].useEffect = false;
      gSub = SubState::None;
      gPendingBaseIdx = 0;
      advancePendingBases();
      requestDraw();
      return;
    }
    if (gSub == SubState::PickRecall || gSub == SubState::PickShoveFrom || gSub == SubState::PickShoveTo ||
        gSub == SubState::PickExhume) {
      gPending.steps[gPendingBaseIdx].useBase = false;
      ++gPendingBaseIdx;
      gSub = SubState::None;
      advancePendingBases();
      requestDraw();
      return;
    }
    if (gGame.canDraw(seat)) {
      gPending = tb::Move::draw();
      commitPendingMove();
      requestDraw();
    } else {
      setToast("CANNOT DRAW (RACK FULL OR RESERVE EMPTY)");
      requestDraw();
    }
    return;
  }

  // Rack tap
  const int margin = 12, gap = 4;
  const int cellW = (gW - margin * 2 - gap * 7) / 8;
  if (y >= rackY && y < rackY + rackH) {
    for (int k = 0; k < tb::kTroopKinds; ++k) {
      const int cx = margin + k * (cellW + gap);
      if (x >= cx && x < cx + cellW) {
        if (gSub == SubState::PickExhume) {
          if (gGame.discarded[seat][k] > 0) {
            gPending.steps[gPendingBaseIdx].useBase = true;
            gPending.steps[gPendingBaseIdx].baseKind = static_cast<uint8_t>(k);
            ++gPendingBaseIdx;
            gSub = SubState::None;
            advancePendingBases();
            requestDraw();
          }
          return;
        }
        if (gSub == SubState::None || gSub == SubState::PickCapn) {
          if (gGame.rack[seat][k] > 0 && gGame.frozenKind[seat] != k) {
            gSelTroop = (gSelTroop == k) ? -1 : k;
            requestDraw();
          }
        }
        return;
      }
    }
  }

  // Board slot tap
  const BoardGeom bg = boardGeom();
  const tb::Terrain& b = gGame.board();
  int bestSlot = -1;
  int bestDist2 = (bg.nodeR + 14) * (bg.nodeR + 14);
  for (int s = 0; s < b.slotCount(); ++s) {
    int sx, sy;
    slotPos(bg, b, s, sx, sy);
    int dx = x - sx, dy = y - sy;
    int d2 = dx * dx + dy * dy;
    if (d2 < bestDist2) {
      bestDist2 = d2;
      bestSlot = s;
    }
  }
  if (bestSlot < 0) return;

  if (gSub == SubState::PickJumbo) {
    const int lastSlot = gPending.steps[gPending.stepCount - 1].slot;
    if (b.isBase(bestSlot) && (b.adj[lastSlot] & (uint64_t{1} << bestSlot)) &&
        gGame.occupantSeat(bestSlot) == (1 - seat)) {
      gPending.steps[gPending.stepCount - 1].useEffect = true;
      gPending.steps[gPending.stepCount - 1].target = static_cast<uint8_t>(bestSlot);
      gSub = SubState::None;
      gPendingBaseIdx = 0;
      advancePendingBases();
      requestDraw();
    }
    return;
  }

  if (gSub == SubState::PickRecall) {
    const int placed = gPending.steps[gPendingBaseIdx].slot;
    if (b.isBase(bestSlot) && bestSlot != placed && gGame.occupantSeat(bestSlot) == seat) {
      gPending.steps[gPendingBaseIdx].useBase = true;
      gPending.steps[gPendingBaseIdx].baseFrom = static_cast<uint8_t>(bestSlot);
      ++gPendingBaseIdx;
      gSub = SubState::None;
      advancePendingBases();
      requestDraw();
    }
    return;
  }

  if (gSub == SubState::PickShoveFrom) {
    const int placed = gPending.steps[gPendingBaseIdx].slot;
    if (b.isBase(bestSlot) && (b.adj[placed] & (uint64_t{1} << bestSlot)) &&
        gGame.occupantSeat(bestSlot) == (1 - seat)) {
      gShoveFromSlot = bestSlot;
      gSub = SubState::PickShoveTo;
      setToast("SHOVE: TAP DESTINATION BASE");
      requestDraw();
    }
    return;
  }

  if (gSub == SubState::PickShoveTo) {
    if (b.isBase(bestSlot) && (b.adj[gShoveFromSlot] & (uint64_t{1} << bestSlot))) {
      gPending.steps[gPendingBaseIdx].useBase = true;
      gPending.steps[gPendingBaseIdx].baseFrom = static_cast<uint8_t>(gShoveFromSlot);
      gPending.steps[gPendingBaseIdx].baseTo = static_cast<uint8_t>(bestSlot);
      gShoveFromSlot = tb::kNoSlot;
      ++gPendingBaseIdx;
      gSub = SubState::None;
      advancePendingBases();
      requestDraw();
    }
    return;
  }

  if ((gSub == SubState::None || gSub == SubState::PickCapn) && gSelTroop >= 0) {
    beginPlacementStep(bestSlot, static_cast<tb::Troop>(gSelTroop));
    requestDraw();
  }
}

void pollLink() {
  if (!gLinkActive) return;
  const int32_t ph = link_update();

  if (gScreen == Screen::Searching) {
    if (ph == XSLATE_LINK_YOUR_TURN || ph == XSLATE_LINK_THEIR_TURN) {
      gLinkConnected = true;
      gLinkIsFirst = (link_is_first() != 0);
      gMySeat = gLinkIsFirst ? 0 : 1;
      xlink_rematch_reset(&gRematch);
      if (gLinkIsFirst) {
        gGame.newGame(nextSeed(), tb::playableTerrainAt(gTerrainChoice), 0, gSpecialBases);
        sendLinkState();
      }
      gScreen = Screen::Playing;
      requestDraw(XSLATE_REFRESH_FULL);
    }
    return;
  }

  if (ph == XSLATE_LINK_OFF || ph == XSLATE_LINK_OVER) {
    if (gLinkConnected) {
      gLinkConnected = false;
      std::snprintf(gDiscReason, sizeof(gDiscReason), "OPPONENT DISCONNECTED.");
      gScreen = Screen::Disconnected;
      requestDraw(XSLATE_REFRESH_FULL);
    }
    return;
  }

  tb::Game rx{};
  if (link_recv(&rx, static_cast<int32_t>(sizeof(rx))) == static_cast<int32_t>(sizeof(rx)) && rx.isWellFormed()) {
    gGame = rx;
    resetTurnUi();
    if (gGame.currentPhase() == tb::Phase::Playing) xlink_rematch_reset(&gRematch);
    requestDraw();
  }

  const int32_t rm = xlink_rematch_poll(&gRematch);
  if (rm == 3) {
    gLinkConnected = false;
    std::snprintf(gDiscReason, sizeof(gDiscReason), "OPPONENT LEFT THE MATCH.");
    gScreen = Screen::Disconnected;
    requestDraw(XSLATE_REFRESH_FULL);
  } else if (rm == 1) {
    if (gLinkIsFirst) {
      gGame.newGame(nextSeed(), tb::playableTerrainAt(gTerrainChoice), 1 - gGame.winner, gSpecialBases);
      resetTurnUi();
      sendLinkState();
    }
    requestDraw();
  } else if (rm == 2) {
    requestDraw();
  }
}

void pollAi() {
  if (!gAiPending || gScreen != Screen::Playing || gMode != Mode::Solo) return;
  if (sys_millis() < gAiDueMs) return;
  gAiPending = false;
  if (gGame.currentPhase() != tb::Phase::Playing || gGame.turn == gMySeat) return;

  const tb::Observation obs = tb::observe(gGame, gGame.turn);
  const tb::Move mv = tb::chooseMove(obs, gSkill);
  if (gGame.apply(mv)) {
    setToast(mv.kind == tb::Move::Kind::Draw ? "AI DREW 2 TROOPS" : "AI DEPLOYED", 1800);
    saveState();
    requestDraw();
  }
}

}  // namespace

extern "C" {

XSLATE_EXPORT(app_init) void app_init(void) {
  gW = gfx_screen_w();
  gH = gfx_screen_h();
  loadState();
  requestDraw(XSLATE_REFRESH_FULL);
}

XSLATE_EXPORT(app_loop) void app_loop(void) {
  if (gLinkActive) pollLink();
  pollAi();

  if (input_was_pressed(XSLATE_BTN_BACK)) {
    if (gScreen == Screen::Title) {
      sys_leave();
      return;
    } else if (gScreen == Screen::Rules) {
      gScreen = gRulesBack;
      requestDraw(XSLATE_REFRESH_FULL);
    } else {
      if (gMode == Mode::Link) {
        link_say(XSLATE_LINK_NOTE_LEAVING);
        stopLink();
      } else {
        saveState();
      }
      gScreen = Screen::Title;
      requestDraw(XSLATE_REFRESH_FULL);
    }
    return;
  }

  int32_t tx = 0, ty = 0;
  if (input_was_tapped(&tx, &ty)) {
    switch (gScreen) {
      case Screen::Title: handleTitleTap(tx, ty); break;
      case Screen::Playing: handlePlayingTap(tx, ty); break;
      case Screen::Handoff:
        gScreen = Screen::Playing;
        requestDraw(XSLATE_REFRESH_FULL);
        break;
      case Screen::Rules:
        if (hit(tx, ty, 14, 14, 100, 40)) {
          gScreen = gRulesBack;
          requestDraw(XSLATE_REFRESH_FULL);
        }
        break;
      case Screen::Searching:
      case Screen::Disconnected:
        if (ty > gH - 120) {
          stopLink();
          gScreen = Screen::Title;
          requestDraw(XSLATE_REFRESH_FULL);
        }
        break;
    }
  }
}

XSLATE_EXPORT(app_render) void app_render(void) {
  switch (gScreen) {
    case Screen::Title: drawTitle(); break;
    case Screen::Playing: drawPlaying(); break;
    case Screen::Handoff: drawHandoff(); break;
    case Screen::Rules: drawRules(); break;
    case Screen::Searching:
      gfx_clear(0);
      gfx_header_band("TOY BATTLE");
      xui_draw_link_searching("TOY BATTLE");
      break;
    case Screen::Disconnected:
      gfx_clear(0);
      gfx_header_band("TOY BATTLE");
      xui_draw_link_disconnected(gDiscReason);
      break;
  }
  gfx_commit(gRefreshMode);
  gRefreshMode = XSLATE_REFRESH_FAST;
}

XSLATE_EXPORT(app_on_exit) void app_on_exit(void) {
  if (gMode == Mode::Link) {
    link_say(XSLATE_LINK_NOTE_LEAVING);
    stopLink();
  } else {
    saveState();
  }
}

}  // extern "C"
