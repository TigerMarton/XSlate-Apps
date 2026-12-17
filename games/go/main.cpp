#include <algorithm>
#include <cstdio>
#include <cstring>

#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_link.h"
#include "../../sdk/xslate_ui.h"
#include "GoCore.h"
#include "GoEngine.h"

static_assert(sizeof(go::Game) == 192, "go::Game must be 192 bytes for CrossPlay LinkPlay parity");

namespace {

enum class Screen : uint8_t { Menu, Play, Result, HowTo };
enum class Mode : uint8_t { Solo, PassAndPlay, Nearby };

struct SaveData {
  uint32_t magic;
  int32_t wins;
  int32_t losses;
  uint8_t boardSize;  // 9, 13, 19
  uint8_t handicap;   // 0, 2..5
  uint8_t hasSavedSolo;
  uint8_t pad;
  go::Game savedSolo;
};

static constexpr uint32_t kSaveMagic = 0x474F5632u;  // "GOV2"

static Screen gScreen = Screen::Menu;
static Mode gMode = Mode::Solo;
static go::Game gGame{};
static uint8_t gSeat = go::kBlack;
static int gAimPoint = -1;
static bool gResultRecorded = false;
static bool gAiPending = false;
static bool gAiRendered = false;

static int gLinkPhase = XSLATE_LINK_OFF;
static char gPeerName[24] = "";
static XSlateRematch gRematch = {0, 0, 0};

static uint32_t gRng = 0x474F3939u;
static SaveData gSave{};

static void saveAll() {
  gSave.magic = kSaveMagic;
  if (gMode == Mode::Solo && gGame.stage != (uint8_t)go::Stage::Over && gGame.moveNumber > 0) {
    gSave.hasSavedSolo = 1;
    gSave.savedSolo = gGame;
  } else if (gMode == Mode::Solo && gGame.stage == (uint8_t)go::Stage::Over) {
    gSave.hasSavedSolo = 0;
  }
  fs_write("go_v2.sav", &gSave, (int32_t)sizeof(gSave));
}

static void loadAll() {
  SaveData tmp{};
  if (fs_read("go_v2.sav", &tmp, (int32_t)sizeof(tmp)) == (int32_t)sizeof(tmp) && tmp.magic == kSaveMagic &&
      go::isBoardSize(tmp.boardSize)) {
    gSave = tmp;
    if (gSave.handicap == 1 || gSave.handicap > go::kMaxHandicap) gSave.handicap = 0;
  } else {
    std::memset(&gSave, 0, sizeof(gSave));
    gSave.magic = kSaveMagic;
    gSave.boardSize = go::kSmallSize;
    gSave.handicap = 0;
  }
}

static bool plausibleGoGame(const go::Game& g) {
  if (!go::isBoardSize(g.size)) return false;
  if (g.toMove != go::kBlack && g.toMove != go::kWhite) return false;
  if (g.stage > (uint8_t)go::Stage::Over) return false;
  return true;
}

static void recordResult() {
  if (gResultRecorded || gGame.stage != (uint8_t)go::Stage::Over) return;
  gResultRecorded = true;
  if (gMode != Mode::PassAndPlay) {
    auto out = go::outcome(gGame);
    bool won = (gSeat == go::kBlack && out == go::Outcome::BlackWins) ||
               (gSeat == go::kWhite && out == go::Outcome::WhiteWins);
    if (won) gSave.wins++;
    else gSave.losses++;
  }
  saveAll();
}

static void enterScoring() {
  gGame.stage = (uint8_t)go::Stage::Scoring;
  go::withdrawAcceptance(gGame);
  goengine::opinionOnDead(gGame, gGame.dead);
  gAimPoint = -1;
}

// Fast Monte-Carlo move chooser using GoEngine::playoutOnce + Leela Zero pass rule
static int chooseAiMove() {
  uint8_t side = gGame.toMove;
  if (gGame.passes >= 1 && goengine::passingWins(gGame, side)) return go::kPass;

  int nPts = gGame.points();
  int cands[go::kMaxPoints];
  int nCand = 0;
  for (int p = 0; p < nPts; ++p) {
    if (gGame.at(p) != go::kEmpty) continue;
    if (go::isEye(gGame, p, side)) continue;
    if (!go::legal(gGame, p, side)) continue;
    if (go::libertiesAfter(gGame, p, side) <= 1) continue;
    cands[nCand++] = p;
  }
  if (nCand == 0) {
    // Allow self-atari if no other legal non-eye move exists
    for (int p = 0; p < nPts; ++p) {
      if (gGame.at(p) == go::kEmpty && !go::isEye(gGame, p, side) && go::legal(gGame, p, side)) {
        cands[nCand++] = p;
      }
    }
  }
  if (nCand == 0) return go::kPass;

  // Cap candidates evaluated on larger boards so each move stays under ~600ms
  int evalCount = std::min(nCand, gGame.size == 9 ? 28 : 18);
  int playoutsPer = (gGame.size == 9) ? 8 : 4;
  int32_t startMs = sys_millis();

  // Shuffle top evalCount candidates
  for (int i = 0; i < evalCount; ++i) {
    gRng ^= gRng << 13; gRng ^= gRng >> 17; gRng ^= gRng << 5;
    int j = i + (int)(gRng % (uint32_t)(nCand - i));
    std::swap(cands[i], cands[j]);
  }

  int bestMove = cands[0];
  int bestWins = -1;
  for (int i = 0; i < evalCount; ++i) {
    if (i > 4 && sys_millis() - startMs > 650) break;
    go::Game next = gGame;
    if (!go::play(next, cands[i])) continue;
    int wins = 0;
    for (int k = 0; k < playoutsPer; ++k) {
      int diff = goengine::playoutOnce(next, gRng, true);
      if ((side == go::kBlack && diff > 0) || (side == go::kWhite && diff < 0)) wins++;
    }
    if (wins > bestWins) {
      bestWins = wins;
      bestMove = cands[i];
    }
  }
  return bestMove;
}

static void startRematchInLink() {
  gSeat = link_is_first() ? go::kBlack : go::kWhite;
  go::reset(gGame, gSave.boardSize, 0, go::kDefaultKomiHalves);
  gAimPoint = -1;
  gResultRecorded = false;
  xlink_rematch_reset(&gRematch);
  gScreen = Screen::Play;
}

static void startMatch(Mode mode, bool resumeSolo = false) {
  if (gMode == Mode::Nearby) xlink_leave();
  else link_stop();
  gMode = mode;
  gAimPoint = -1;
  gResultRecorded = false;
  gAiPending = false;
  gAiRendered = false;
  gLinkPhase = XSLATE_LINK_OFF;
  gPeerName[0] = '\0';
  xlink_rematch_reset(&gRematch);

  if (mode == Mode::Solo && resumeSolo && gSave.hasSavedSolo && plausibleGoGame(gSave.savedSolo)) {
    gGame = gSave.savedSolo;
    gSeat = go::kBlack;
  } else {
    int h = (mode == Mode::Nearby) ? 0 : gSave.handicap;
    go::reset(gGame, gSave.boardSize, h, go::komiForHandicap(h));
    gSeat = go::kBlack;
  }
  if (mode == Mode::Nearby) {
    if (link_start(XSLATE_GAME_ID_GO)) {
      gLinkPhase = XSLATE_LINK_SEARCHING;
    }
  } else if (mode == Mode::Solo && gGame.toMove != gSeat && gGame.stage == (uint8_t)go::Stage::Playing) {
    gAiPending = true;
    gAiRendered = false;
  }
  gScreen = Screen::Play;
}

// ---- Board Geometry ----
struct GoGeom {
  int32_t pitch;
  int32_t boardPx;
  int32_t originX;
  int32_t originY;
};

static GoGeom computeGoGeom(bool isResult) {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  int n = gGame.size;
  int32_t bottomReserve = isResult ? 132 : 84;
  int32_t availH = sh - m - bottomReserve - (top + 34);
  int32_t maxSpan = std::min(full - 24, availH - 24);
  GoGeom g{};
  g.pitch = maxSpan / (n - 1);
  if (g.pitch < 20) g.pitch = 20;
  g.boardPx = g.pitch * (n - 1);
  g.originX = (sw - g.boardPx) / 2;
  g.originY = top + 34 + (availH - g.boardPx) / 2;
  return g;
}

static void drawGoBoard(const GoGeom& g, bool showTerritory) {
  int n = gGame.size;
  int32_t pad = std::max<int32_t>(10, g.pitch / 2);
  gfx_rect(g.originX - pad, g.originY - pad, g.boardPx + 2 * pad, g.boardPx + 2 * pad, 3, 1);

  for (int i = 0; i < n; ++i) {
    int32_t x = g.originX + i * g.pitch;
    int32_t y = g.originY + i * g.pitch;
    gfx_line(x, g.originY, x, g.originY + g.boardPx, 1);
    gfx_line(g.originX, y, g.originX + g.boardPx, y, 1);
  }

  // Star points (hoshi)
  int sl = go::starLine(n);
  int mid = n / 2;
  int stars[9][2] = {{sl, sl}, {sl, n - 1 - sl}, {n - 1 - sl, sl}, {n - 1 - sl, n - 1 - sl}, {mid, mid},
                     {sl, mid}, {n - 1 - sl, mid}, {mid, sl}, {mid, n - 1 - sl}};
  int starCount = (n == 19) ? 9 : 5;
  for (int i = 0; i < starCount; ++i) {
    gfx_fill_circle(g.originX + stars[i][1] * g.pitch, g.originY + stars[i][0] * g.pitch, 3, 1);
  }

  uint8_t owner[go::kMaxPoints] = {};
  if (showTerritory) go::territory(gGame, owner);

  int32_t stoneR = std::max<int32_t>(7, (g.pitch * 44) / 100);
  int32_t ringW = (n == 19) ? 2 : 3;

  for (int r = 0; r < n; ++r) {
    for (int c = 0; c < n; ++c) {
      int p = go::pointAt(n, r, c);
      int32_t cx = g.originX + c * g.pitch;
      int32_t cy = g.originY + r * g.pitch;
      uint8_t v = gGame.at(p);
      if (v != go::kEmpty) {
        if (showTerritory && go::marked(gGame.dead, p)) {
          xui_draw_dimmed_disc(cx, cy, stoneR - 1);
        } else {
          xui_draw_ring_disc(cx, cy, stoneR, ringW, v == go::kBlack ? 1 : 0);
          if (!showTerritory && p == gGame.lastMove) {
            gfx_fill_circle(cx, cy, std::max<int32_t>(3, stoneR / 3), v == go::kBlack ? 0 : 1);
          }
        }
      } else if (showTerritory && owner[p] != go::kEmpty) {
        int32_t sq = std::max<int32_t>(4, g.pitch / 4);
        if (owner[p] == go::kBlack) gfx_fill_rect(cx - sq / 2, cy - sq / 2, sq, sq, 1);
        else gfx_rect(cx - sq / 2, cy - sq / 2, sq, sq, 2, 1);
      }
    }
  }

  // Aim crosshair on 13x13 / 19x19
  if (!showTerritory && gAimPoint >= 0 && gAimPoint < gGame.points()) {
    int r = go::rowOf(n, gAimPoint);
    int c = go::colOf(n, gAimPoint);
    int32_t cx = g.originX + c * g.pitch;
    int32_t cy = g.originY + r * g.pitch;
    gfx_circle(cx, cy, stoneR + 2, 1);
    gfx_circle(cx, cy, stoneR + 3, 1);
  }
}

// ---- Screens ----

static void renderMenu() {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  gfx_clear(0);
  gfx_header_band("GO");

  char rec[64];
  std::snprintf(rec, sizeof(rec), "%d PLAYED   %d WON  |  CHINESE RULES", (int)(gSave.wins + gSave.losses),
                (int)gSave.wins);
  xui_draw_fitted_centered(XSLATE_FONT_TILE, m, top + 6, full, 24, rec, 1);
  gfx_fill_rect(m, top + 34, full, 2, 1);

  bool hasResume = (gSave.hasSavedSolo != 0);
  char szLbl[32], hLbl[32];
  std::snprintf(szLbl, sizeof(szLbl), "BOARD SIZE: %dX%d", gSave.boardSize, gSave.boardSize);
  if (gSave.handicap == 0) std::snprintf(hLbl, sizeof(hLbl), "HANDICAP: EVEN (7.5 KOMI)");
  else std::snprintf(hLbl, sizeof(hLbl), "HANDICAP: %d STONES", gSave.handicap);

  int32_t rowH = hasResume ? 50 : 56;
  int32_t gap = 8;
  int32_t y = top + 46;
  if (hasResume) {
    xui_draw_button(m, y, full, rowH, "RESUME GAME", 1, XSLATE_FONT_UI);
    y += rowH + gap;
  }
  xui_draw_button(m, y, full, rowH, hasResume ? "NEW SOLO GAME" : "PLAY VS AI", hasResume ? 0 : 1, XSLATE_FONT_UI);
  y += rowH + gap;
  xui_draw_button(m, y, full, rowH, szLbl, 0, XSLATE_FONT_UI);
  y += rowH + gap;
  xui_draw_button(m, y, full, rowH, hLbl, 0, XSLATE_FONT_UI);
  y += rowH + gap;
  xui_draw_button(m, y, full, rowH, "PLAY NEARBY", 0, XSLATE_FONT_UI);
  y += rowH + gap;
  xui_draw_button(m, y, full, rowH, "PASS & PLAY (2P)", 0, XSLATE_FONT_UI);
  y += rowH + gap;
  xui_draw_button(m, y, full, rowH, "HOW TO PLAY", 0, XSLATE_FONT_UI);

  xui_draw_button(m, sh - m - 48, full, 48, "EXIT", 0, XSLATE_FONT_UI);
  gfx_commit(XSLATE_REFRESH_FAST);
}

static void renderPlay() {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  gfx_clear(0);
  bool scoring = (gGame.stage == (uint8_t)go::Stage::Scoring);
  char hdr[40];
  if (scoring) std::snprintf(hdr, sizeof(hdr), "GO - MARK DEAD STONES");
  else std::snprintf(hdr, sizeof(hdr), gMode == Mode::Nearby ? "GO %dX%d - NEARBY" : "GO %dX%d", gGame.size, gGame.size);
  gfx_header_band(hdr);

  if (gMode == Mode::Nearby && gLinkPhase == XSLATE_LINK_SEARCHING) {
    xui_draw_link_searching("GO");
    gfx_commit(XSLATE_REFRESH_FAST);
    return;
  }
  if (gMode == Mode::Nearby && (gLinkPhase == XSLATE_LINK_OVER || gRematch.peer_left)) {
    xui_draw_link_disconnected(gRematch.peer_left ? "OPPONENT LEFT THE MATCH." : "OPPONENT DISCONNECTED.");
    gfx_commit(XSLATE_REFRESH_FAST);
    return;
  }

  char info[72];
  if (scoring) {
    go::Score sc = go::score(gGame);
    std::snprintf(info, sizeof(info), "B: %d.%d   W: %d.%d   (TAP DEAD GROUPS)", sc.blackHalves / 2,
                  (sc.blackHalves & 1) * 5, sc.whiteHalves / 2, (sc.whiteHalves & 1) * 5);
  } else {
    std::snprintf(info, sizeof(info), "CAPTURES B:%u  W:%u  |  %s", gGame.capturedBy[go::kBlack],
                  gGame.capturedBy[go::kWhite], gGame.toMove == go::kBlack ? "BLACK TURN" : "WHITE TURN");
  }
  xui_draw_fitted_centered(XSLATE_FONT_TILE, m, top + 4, full, 22, info, 1);

  GoGeom gg = computeGoGeom(false);
  drawGoBoard(gg, scoring);

  int32_t btnH = 50;
  int32_t btnY = sh - m - btnH;
  int32_t bw = (full - 16) / 3;
  if (scoring) {
    xui_draw_button(m, btnY, bw, btnH, "ACCEPT", 1, XSLATE_FONT_TILE);
    xui_draw_button(m + bw + 8, btnY, bw, btnH, "PLAY ON", 0, XSLATE_FONT_TILE);
    xui_draw_button(m + 2 * (bw + 8), btnY, bw, btnH, "MENU", 0, XSLATE_FONT_TILE);
  } else {
    xui_draw_button(m, btnY, bw, btnH, gAimPoint >= 0 ? "PLACE" : "PASS", gAimPoint >= 0 ? 1 : 0, XSLATE_FONT_TILE);
    xui_draw_button(m + bw + 8, btnY, bw, btnH, "PASS", 0, XSLATE_FONT_TILE);
    xui_draw_button(m + 2 * (bw + 8), btnY, bw, btnH, "MENU", 0, XSLATE_FONT_TILE);
  }

  gfx_commit(XSLATE_REFRESH_FAST);
  if (gAiPending) gAiRendered = true;
}

static void renderResult() {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  gfx_clear(0);
  auto out = go::outcome(gGame);
  int16_t mh = go::marginHalves(gGame);
  char hdr[48];
  std::snprintf(hdr, sizeof(hdr), "%s WINS BY %d.%d", out == go::Outcome::BlackWins ? "BLACK" : "WHITE", mh / 2,
                (mh & 1) * 5);
  gfx_header_band(hdr);

  go::Score sc = go::score(gGame);
  char sub[64];
  std::snprintf(sub, sizeof(sub), "BLACK: %d.%d    |    WHITE: %d.%d", sc.blackHalves / 2, (sc.blackHalves & 1) * 5,
                sc.whiteHalves / 2, (sc.whiteHalves & 1) * 5);
  xui_draw_fitted_centered(XSLATE_FONT_TILE, m, top + 4, full, 22, sub, 1);

  GoGeom gg = computeGoGeom(true);
  drawGoBoard(gg, true);

  int32_t btnH = 50;
  int32_t doneY = sh - m - btnH;
  int32_t againY = doneY - btnH - 10;
  const char* againLbl = "PLAY AGAIN";
  if (gMode == Mode::Nearby) {
    if (gRematch.peer_left || gLinkPhase == XSLATE_LINK_OVER) againLbl = "OPPONENT LEFT";
    else if (gRematch.we_asked) againLbl = "WAITING FOR REMATCH...";
    else if (gRematch.they_asked) againLbl = "ACCEPT REMATCH";
  }
  xui_draw_button(m, againY, full, btnH, againLbl,
                  (gMode == Mode::Nearby && (gRematch.we_asked || gRematch.peer_left)) ? 0 : 1, XSLATE_FONT_UI);
  xui_draw_button(m, doneY, full, btnH, "DONE", 0, XSLATE_FONT_UI);
  gfx_commit(XSLATE_REFRESH_FAST);
}

static void renderHowTo() {
  int32_t sw = gfx_screen_w();
  int32_t sh = gfx_screen_h();
  int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  int32_t full = sw - 2 * m;

  gfx_clear(0);
  gfx_header_band("HOW TO PLAY GO");
  static const char* kRules =
      "PLACE STONES ON INTERSECTIONS TO SURROUND TERRITORY AND CAPTURE GROUPS WITH NO LIBERTIES.\n\n"
      "CHINESE AREA SCORING: YOUR SCORE IS YOUR LIVE STONES PLUS SURROUNDED EMPTY POINTS (WHITE GETS 7.5 KOMI).\n\n"
      "ON 13X13 AND 19X19, TAP ONCE TO AIM AND TAP AGAIN (OR PRESS PLACE) TO COMMIT. TWO CONSECUTIVE PASSES ENTER DEAD-STONE SCORING.";
  xui_draw_wrapped(XSLATE_FONT_TILE, m, top + 20, full, sh - m - 76 - (top + 20), kRules, 1, 0);
  xui_draw_button(m, sh - m - 52, full, 52, "BACK", 1, XSLATE_FONT_UI);
  gfx_commit(XSLATE_REFRESH_FAST);
}

static void commitPoint(int pt) {
  if (!go::play(gGame, pt)) return;
  gAimPoint = -1;
  if (gGame.stage == (uint8_t)go::Stage::Scoring) {
    enterScoring();
  }
  if (gMode == Mode::Nearby) {
    link_send(&gGame, (int32_t)sizeof(gGame));
    gLinkPhase = XSLATE_LINK_THEIR_TURN;
  } else if (gMode == Mode::Solo) {
    saveAll();
    if (gGame.stage == (uint8_t)go::Stage::Playing && gGame.toMove != gSeat) {
      gAiPending = true;
      gAiRendered = false;
    }
  }
}

}  // namespace

extern "C" {

XSLATE_EXPORT(app_init) void app_init(void) {
  gRng = (uint32_t)sys_seed() ^ 0x474F3939u;
  if (gRng == 0) gRng = 0x9E3779B9u;
  loadAll();
  gScreen = Screen::Menu;
}

XSLATE_EXPORT(app_loop) void app_loop(void) {
  if (input_was_pressed(XSLATE_BTN_BACK)) {
    if (gScreen == Screen::Menu) {
      sys_leave();
      return;
    }
    if (gMode == Mode::Nearby) xlink_leave();
    else { saveAll(); link_stop(); }
    gAiPending = false;
    gScreen = Screen::Menu;
    sys_request_update();
    return;
  }

  bool dirty = false;

  if (gScreen == Screen::Play && gMode == Mode::Solo && gAiPending && gAiRendered) {
    gAiPending = false;
    gAiRendered = false;
    if (gGame.stage == (uint8_t)go::Stage::Playing && gGame.toMove != gSeat) {
      int mv = chooseAiMove();
      if (go::play(gGame, mv)) {
        if (gGame.stage == (uint8_t)go::Stage::Scoring) enterScoring();
        saveAll();
        dirty = true;
      }
    }
  }

  if ((gScreen == Screen::Play || gScreen == Screen::Result) && gMode == Mode::Nearby) {
    int32_t prev = gLinkPhase;
    gLinkPhase = link_update();
    if (gLinkPhase != prev) {
      if (prev == XSLATE_LINK_SEARCHING &&
          (gLinkPhase == XSLATE_LINK_YOUR_TURN || gLinkPhase == XSLATE_LINK_THEIR_TURN)) {
        gSeat = link_is_first() ? go::kBlack : go::kWhite;
        go::reset(gGame, gSave.boardSize, 0, go::kDefaultKomiHalves);
        gResultRecorded = false;
        link_peer_name(gPeerName, (int32_t)sizeof(gPeerName));
        gScreen = Screen::Play;
      }
      dirty = true;
    }

    go::Game arriving{};
    if (link_recv(&arriving, (int32_t)sizeof(arriving)) == (int32_t)sizeof(arriving)) {
      if (plausibleGoGame(arriving)) {
        gGame = arriving;
        if (gGame.stage == (uint8_t)go::Stage::Over) {
          recordResult();
          gScreen = Screen::Result;
        }
        dirty = true;
      }
    }

    int32_t rm = xlink_rematch_poll(&gRematch);
    if (rm == 1) { startRematchInLink(); dirty = true; }
    else if (rm == 2 || rm == 3) { dirty = true; }
  }

  int32_t tx = 0, ty = 0;
  if (input_was_touch_down(&tx, &ty)) {
    int32_t sw = gfx_screen_w();
    int32_t sh = gfx_screen_h();
    int32_t m = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
    int32_t top = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
    int32_t full = sw - 2 * m;

    if (gScreen == Screen::Menu) {
      if (ty >= sh - m - 48) { sys_leave(); return; }
      bool hasResume = (gSave.hasSavedSolo != 0);
      int32_t rowH = hasResume ? 50 : 56, gap = 8, y = top + 46;
      if (ty >= y) {
        int idx = (ty - y) / (rowH + gap);
        int base = hasResume ? 1 : 0;
        if (hasResume && idx == 0) startMatch(Mode::Solo, true);
        else if (idx == base) startMatch(Mode::Solo, false);
        else if (idx == base + 1) {
          gSave.boardSize = (gSave.boardSize == 9) ? 13 : (gSave.boardSize == 13 ? 19 : 9);
          saveAll();
        } else if (idx == base + 2) {
          gSave.handicap = (gSave.handicap == 0) ? 2 : (gSave.handicap < 5 ? (uint8_t)(gSave.handicap + 1) : 0);
          saveAll();
        } else if (idx == base + 3) startMatch(Mode::Nearby);
        else if (idx == base + 4) startMatch(Mode::PassAndPlay);
        else if (idx == base + 5) gScreen = Screen::HowTo;
        dirty = true;
      }
    } else if (gScreen == Screen::Play) {
      int32_t btnY = sh - m - 50;
      if (gMode == Mode::Nearby &&
          (gLinkPhase == XSLATE_LINK_SEARCHING || gLinkPhase == XSLATE_LINK_OVER || gRematch.peer_left)) {
        if (ty >= sh - m - 52) { xlink_leave(); gScreen = Screen::Menu; dirty = true; }
      } else if (ty >= btnY) {
        int32_t bw = (full - 16) / 3;
        bool scoring = (gGame.stage == (uint8_t)go::Stage::Scoring);
        if (tx < m + bw) {
          if (scoring) {
            if (gMode == Mode::Nearby) {
              if (go::accept(gGame, gSeat)) {
                gGame.stage = (uint8_t)go::Stage::Over;
                recordResult();
                gScreen = Screen::Result;
              }
              link_send(&gGame, (int32_t)sizeof(gGame));
              gLinkPhase = XSLATE_LINK_THEIR_TURN;
            } else {
              gGame.stage = (uint8_t)go::Stage::Over;
              recordResult();
              gScreen = Screen::Result;
            }
          } else if (gAimPoint >= 0) {
            commitPoint(gAimPoint);
          } else {
            commitPoint(go::kPass);
          }
        } else if (tx < m + 2 * bw + 8) {
          if (scoring) {
            gGame.stage = (uint8_t)go::Stage::Playing;
            gGame.passes = 0;
            go::withdrawAcceptance(gGame);
            if (gMode == Mode::Nearby) {
              link_send(&gGame, (int32_t)sizeof(gGame));
              gLinkPhase = XSLATE_LINK_THEIR_TURN;
            }
          } else {
            commitPoint(go::kPass);
          }
        } else {
          if (gMode == Mode::Nearby) xlink_leave();
          else { saveAll(); link_stop(); }
          gAiPending = false;
          gScreen = Screen::Menu;
        }
        dirty = true;
      } else {
        bool yourTurn = (gMode == Mode::Nearby) ? (gLinkPhase == XSLATE_LINK_YOUR_TURN)
                        : (gMode == Mode::PassAndPlay ? true : (gGame.toMove == gSeat));
        bool scoring = (gGame.stage == (uint8_t)go::Stage::Scoring);
        if (yourTurn || scoring) {
          GoGeom gg = computeGoGeom(false);
          int n = gGame.size;
          int c = (tx - gg.originX + gg.pitch / 2) / gg.pitch;
          int r = (ty - gg.originY + gg.pitch / 2) / gg.pitch;
          if (r >= 0 && r < n && c >= 0 && c < n) {
            int pt = go::pointAt(n, r, c);
            if (scoring) {
              if (gGame.at(pt) != go::kEmpty) {
                uint8_t grpMask[go::kMaskBytes] = {};
                int gsz = 0, glib = 0;
                go::group(gGame, pt, grpMask, gsz, glib);
                bool nowDead = !go::marked(gGame.dead, pt);
                for (int p = 0; p < gGame.points(); ++p) {
                  if (go::marked(grpMask, p)) {
                    if (nowDead) go::mark(gGame.dead, p);
                    else go::unmark(gGame.dead, p);
                  }
                }
                go::withdrawAcceptance(gGame);
                if (gMode == Mode::Nearby && yourTurn) {
                  link_send(&gGame, (int32_t)sizeof(gGame));
                  gLinkPhase = XSLATE_LINK_THEIR_TURN;
                }
                dirty = true;
              }
            } else if (go::legal(gGame, pt, gGame.toMove)) {
              if (n == 9 || gAimPoint == pt) {
                commitPoint(pt);
              } else {
                gAimPoint = pt;
              }
              dirty = true;
            }
          }
        }
      }
    } else if (gScreen == Screen::Result) {
      int32_t btnH = 50;
      int32_t doneY = sh - m - btnH;
      int32_t againY = doneY - btnH - 10;
      if (ty >= doneY) {
        if (gMode == Mode::Nearby) xlink_leave();
        else link_stop();
        gScreen = Screen::Menu;
        dirty = true;
      } else if (ty >= againY && ty < doneY) {
        if (gMode == Mode::Nearby) {
          if (!gRematch.peer_left && gLinkPhase != XSLATE_LINK_OVER && !gRematch.we_asked) {
            if (xlink_rematch_propose(&gRematch)) startRematchInLink();
          }
        } else {
          startMatch(gMode, false);
        }
        dirty = true;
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
    case Screen::Result: renderResult(); break;
    case Screen::HowTo: renderHowTo(); break;
  }
}

XSLATE_EXPORT(app_on_exit) void app_on_exit(void) {
  if (gMode == Mode::Nearby) xlink_leave();
  else link_stop();
  saveAll();
}

}  // extern "C"
