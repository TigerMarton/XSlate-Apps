#include "tabletop_games_b.h"
#include "tabletop_sandbox.h"

namespace {

using namespace tt;

enum class Screen : uint8_t {
  Hub = 0,
  GameMenu,
  Playing,
  Sandbox,
  Rules,
  Searching,
  Disconnected,
};

Screen gScreen = Screen::Hub;
Screen gRulesBack = Screen::GameMenu;
int gHubPage = 0;  // 0 (games 0..4) or 1 (games 5..9)

const char* kDiffNames[3] = {"CASUAL", "STANDARD", "MASTER"};

void initCurrentGame() {
  gMySeat = (gMode == PlayMode::Link) ? (gLinkIsFirst ? 0 : 1) : 0;
  switch (gCurGame) {
    case kReversi: revInit(); break;
    case kMancala: manInit(); break;
    case kMorris: morInit(); break;
    case kOnitama: oniInit(); break;
    case kLiarsDice: liarInit(); break;
    case kDobutsu: dobInit(); break;
    case kBackgammon: bgInit(); break;
    case kSantorini: sanInit(); break;
    case kQuoridor: quoInit(); break;
    case kDominoes: domInit(); break;
  }
}

void sendCurrentState() {
  switch (gCurGame) {
    case kReversi: sendStateBuf(&gRev, sizeof(gRev)); break;
    case kMancala: sendStateBuf(&gMan, sizeof(gMan)); break;
    case kMorris: sendStateBuf(&gMor, sizeof(gMor)); break;
    case kOnitama: sendStateBuf(&gOni, sizeof(gOni)); break;
    case kLiarsDice: sendStateBuf(&gLiar, sizeof(gLiar)); break;
    case kDobutsu: sendStateBuf(&gDob, sizeof(gDob)); break;
    case kBackgammon: sendStateBuf(&gBg, sizeof(gBg)); break;
    case kSantorini: sendStateBuf(&gSan, sizeof(gSan)); break;
    case kQuoridor: sendStateBuf(&gQuo, sizeof(gQuo)); break;
    case kDominoes: sendStateBuf(&gDom, sizeof(gDom)); break;
  }
}

bool recvCurrentState() {
  switch (gCurGame) {
    case kReversi: return link_recv(&gRev, sizeof(gRev)) == static_cast<int32_t>(sizeof(gRev));
    case kMancala: return link_recv(&gMan, sizeof(gMan)) == static_cast<int32_t>(sizeof(gMan));
    case kMorris: return link_recv(&gMor, sizeof(gMor)) == static_cast<int32_t>(sizeof(gMor));
    case kOnitama: return link_recv(&gOni, sizeof(gOni)) == static_cast<int32_t>(sizeof(gOni));
    case kLiarsDice: return link_recv(&gLiar, sizeof(gLiar)) == static_cast<int32_t>(sizeof(gLiar));
    case kDobutsu: return link_recv(&gDob, sizeof(gDob)) == static_cast<int32_t>(sizeof(gDob));
    case kBackgammon: return link_recv(&gBg, sizeof(gBg)) == static_cast<int32_t>(sizeof(gBg));
    case kSantorini: return link_recv(&gSan, sizeof(gSan)) == static_cast<int32_t>(sizeof(gSan));
    case kQuoridor: return link_recv(&gQuo, sizeof(gQuo)) == static_cast<int32_t>(sizeof(gQuo));
    case kDominoes: return link_recv(&gDom, sizeof(gDom)) == static_cast<int32_t>(sizeof(gDom));
  }
  return false;
}

bool currentIsOver() {
  switch (gCurGame) {
    case kReversi: return gRev.isOver;
    case kMancala: return gMan.isOver;
    case kMorris: return gMor.isOver;
    case kOnitama: return gOni.isOver;
    case kLiarsDice: return gLiar.phase == liarsdice::Phase::GameOver;
    case kDobutsu: return gDob.isOver;
    case kBackgammon: return gBg.isOver;
    case kSantorini: return gSan.phase == santorini::Phase::GameOver;
    case kQuoridor: return gQuo.winner != quoridor::Player::None;
    case kDominoes: return gDom.roundOver || gDom.winner != dominoes::Player::None;
  }
  return false;
}

void drawCurrentGame() {
  gfx_clear(0);
  switch (gCurGame) {
    case kReversi: revDraw(); break;
    case kMancala: manDraw(); break;
    case kMorris: morDraw(); break;
    case kOnitama: oniDraw(); break;
    case kLiarsDice: liarDraw(); break;
    case kDobutsu: dobDraw(); break;
    case kBackgammon: bgDraw(); break;
    case kSantorini: sanDraw(); break;
    case kQuoridor: quoDraw(); break;
    case kDominoes: domDraw(); break;
  }
}

void tapCurrentGame(int x, int y) {
  switch (gCurGame) {
    case kReversi: revTap(x, y); break;
    case kMancala: manTap(x, y); break;
    case kMorris: morTap(x, y); break;
    case kOnitama: oniTap(x, y); break;
    case kLiarsDice: liarTap(x, y); break;
    case kDobutsu: dobTap(x, y); break;
    case kBackgammon: bgTap(x, y); break;
    case kSantorini: sanTap(x, y); break;
    case kQuoridor: quoTap(x, y); break;
    case kDominoes: domTap(x, y); break;
  }
}

void stepCurrentAi() {
  switch (gCurGame) {
    case kReversi: revAiStep(); break;
    case kMancala: manAiStep(); break;
    case kMorris: morAiStep(); break;
    case kOnitama: oniAiStep(); break;
    case kLiarsDice: liarAiStep(); break;
    case kDobutsu: dobAiStep(); break;
    case kBackgammon: bgAiStep(); break;
    case kSantorini: sanAiStep(); break;
    case kQuoridor: quoAiStep(); break;
    case kDominoes: domAiStep(); break;
  }
}

void stopLink() {
  if (gLinkActive) {
    link_stop();
    gLinkActive = false;
  }
  gLinkConnected = false;
  xlink_rematch_reset(&gRematch);
}

void startLink() {
  gMode = PlayMode::Link;
  gLinkConnected = false;
  gLinkIsFirst = false;
  gLinkActive = (link_start(kGames[gCurGame].linkId) != 0);
  xlink_rematch_reset(&gRematch);
  gScreen = Screen::Searching;
  requestDraw(XSLATE_REFRESH_FULL);
}

void pollLink() {
  if (!gLinkActive) return;
  const int32_t ph = link_update();
  if (gScreen == Screen::Searching) {
    if (ph == XSLATE_LINK_YOUR_TURN || ph == XSLATE_LINK_THEIR_TURN) {
      gLinkConnected = true;
      gLinkIsFirst = (link_is_first() != 0);
      xlink_rematch_reset(&gRematch);
      initCurrentGame();
      if (gLinkIsFirst) sendCurrentState();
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

  if (recvCurrentState()) {
    if (!currentIsOver()) xlink_rematch_reset(&gRematch);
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
      initCurrentGame();
      sendCurrentState();
    }
    requestDraw(XSLATE_REFRESH_FULL);
  } else if (rm == 2) {
    requestDraw();
  }
}

// ---------------------------------------------------------------------------
// Hub & Submenu Screens
// ---------------------------------------------------------------------------

void drawHub() {
  gfx_clear(0);
  xui_draw_fitted_centered(XSLATE_FONT_HUGE, 20, 18, gW - 40, 74, "TABLETOP", 1);
  char sub[48];
  std::snprintf(sub, sizeof(sub), "10 BOARD GAMES + SANDBOX · PAGE %d/2", gHubPage + 1);
  xui_draw_fitted_centered(XSLATE_FONT_TILE, 20, 96, gW - 40, 22, sub, 1);

  // Prominent Tabletop Sandbox button at top of Hub
  xui_draw_button(18, 124, gW - 36, 52, "TABLETOP SANDBOX (DICE / CARDS / BOARD)", 1, XSLATE_FONT_TILE);

  const int start = gHubPage * 5;
  const int listTop = 186;
  const int rowH = (gH - listTop - 82) / 5;
  for (int i = 0; i < 5; ++i) {
    const int gi = start + i;
    const int ry = listTop + i * rowH;
    gfx_fill_rect(18, ry, gW - 36, rowH - 8, 0);
    gfx_rect(18, ry, gW - 36, rowH - 8, 2, 1);
    xui_draw_fitted_centered(XSLATE_FONT_UI, 26, ry + 4, gW - 52, (rowH - 16) / 2, kGames[gi].name, 1);
    xui_draw_fitted_centered(XSLATE_FONT_TILE, 26, ry + 4 + (rowH - 16) / 2, gW - 52, (rowH - 16) / 2,
                             kGames[gi].subtitle, 1);
  }

  const int ny = gH - 70, bw = (gW - 44) / 2;
  xui_draw_button(18, ny, bw, 52, "< PAGE 1", gHubPage == 0 ? 1 : 0, XSLATE_FONT_UI);
  xui_draw_button(26 + bw, ny, bw, 52, "PAGE 2 >", gHubPage == 1 ? 1 : 0, XSLATE_FONT_UI);
}

void drawGameMenu() {
  gfx_clear(0);
  xui_draw_button(14, 14, 96, 40, "< ALL", 0, XSLATE_FONT_TILE);
  xui_draw_fitted_centered(XSLATE_FONT_LARGE, 20, 72, gW - 40, 62, kGames[gCurGame].name, 1);
  xui_draw_fitted_centered(XSLATE_FONT_UI, 20, 140, gW - 40, 30, kGames[gCurGame].subtitle, 1);
  gfx_fill_rect(48, 178, gW - 96, 2, 1);

  const int bx = 48, bw = gW - 96, bh = 56, gap = 14;
  int y = 206;
  char aiLbl[40];
  std::snprintf(aiLbl, sizeof(aiLbl), "PLAY VS AI (%s)", kDiffNames[gDiff]);
  xui_draw_button(bx, y, bw, bh, aiLbl, 1, XSLATE_FONT_UI);
  y += bh + gap;
  xui_draw_button(bx, y, bw, bh, "PASS & PLAY (2P)", 0, XSLATE_FONT_UI);
  y += bh + gap;
  xui_draw_button(bx, y, bw, bh, "PLAY NEARBY (LINK)", 0, XSLATE_FONT_UI);
  y += bh + gap;
  char dLbl[32];
  std::snprintf(dLbl, sizeof(dLbl), "AI LEVEL: %s", kDiffNames[gDiff]);
  xui_draw_button(bx, y, bw, bh, dLbl, 0, XSLATE_FONT_UI);
  y += bh + gap;
  xui_draw_button(bx, y, bw, bh, "HOW TO PLAY", 0, XSLATE_FONT_UI);
}

void drawRules() {
  gfx_clear(0);
  xui_draw_button(14, 14, 100, 40, "< BACK", 0, XSLATE_FONT_TILE);
  xui_draw_fitted_centered(XSLATE_FONT_UI, 120, 14, gW - 134, 40, kGames[gCurGame].name, 1);
  gfx_fill_rect(14, 62, gW - 28, 2, 1);
  xui_draw_wrapped(XSLATE_FONT_UI, 22, 92, gW - 44, gH - 140, kGames[gCurGame].rules, 1, 0);
}

}  // namespace

extern "C" {

XSLATE_EXPORT(app_init) void app_init(void) {
  gW = gfx_screen_w();
  gH = gfx_screen_h();
  requestDraw(XSLATE_REFRESH_FULL);
}

XSLATE_EXPORT(app_loop) void app_loop(void) {
  if (gLinkActive) pollLink();
  if (gAiPending && gScreen == Screen::Playing && sys_millis() >= gAiDueMs) {
    gAiPending = false;
    stepCurrentAi();
  }

  if (input_was_pressed(XSLATE_BTN_BACK)) {
    if (gScreen == Screen::Hub) {
      sys_leave();
      return;
    } else if (gScreen == Screen::Rules) {
      gScreen = gRulesBack;
      requestDraw(XSLATE_REFRESH_FULL);
    } else if (gScreen == Screen::GameMenu || gScreen == Screen::Sandbox) {
      gScreen = Screen::Hub;
      requestDraw(XSLATE_REFRESH_FULL);
    } else {
      if (gMode == PlayMode::Link) {
        link_say(XSLATE_LINK_NOTE_LEAVING);
        stopLink();
      }
      gAiPending = false;
      gScreen = Screen::GameMenu;
      requestDraw(XSLATE_REFRESH_FULL);
    }
    return;
  }

  int32_t tx = 0, ty = 0;
  if (!input_was_tapped(&tx, &ty)) return;

  if (gScreen == Screen::Hub) {
    if (hit(tx, ty, 18, 124, gW - 36, 52)) {
      gScreen = Screen::Sandbox;
      requestDraw(XSLATE_REFRESH_FULL);
      return;
    }
    const int start = gHubPage * 5;
    const int listTop = 186;
    const int rowH = (gH - listTop - 82) / 5;
    for (int i = 0; i < 5; ++i) {
      if (hit(tx, ty, 18, listTop + i * rowH, gW - 36, rowH - 8)) {
        gCurGame = start + i;
        gScreen = Screen::GameMenu;
        requestDraw(XSLATE_REFRESH_FULL);
        return;
      }
    }
    const int ny = gH - 70, bw = (gW - 44) / 2;
    if (hit(tx, ty, 18, ny, bw, 52) && gHubPage != 0) { gHubPage = 0; requestDraw(); }
    else if (hit(tx, ty, 26 + bw, ny, bw, 52) && gHubPage != 1) { gHubPage = 1; requestDraw(); }
  } else if (gScreen == Screen::Sandbox) {
    if (hit(tx, ty, 12, 10, 88, 38)) { gScreen = Screen::Hub; requestDraw(XSLATE_REFRESH_FULL); return; }
    sbxTap(tx, ty);
  } else if (gScreen == Screen::GameMenu) {
    if (hit(tx, ty, 14, 14, 96, 40)) { gScreen = Screen::Hub; requestDraw(XSLATE_REFRESH_FULL); return; }
    const int bx = 48, bw = gW - 96, bh = 56, gap = 14;
    int y = 206;
    if (hit(tx, ty, bx, y, bw, bh)) {
      gMode = PlayMode::Solo;
      initCurrentGame();
      gScreen = Screen::Playing;
      requestDraw(XSLATE_REFRESH_FULL);
      return;
    }
    y += bh + gap;
    if (hit(tx, ty, bx, y, bw, bh)) {
      gMode = PlayMode::PassPlay;
      initCurrentGame();
      gScreen = Screen::Playing;
      requestDraw(XSLATE_REFRESH_FULL);
      return;
    }
    y += bh + gap;
    if (hit(tx, ty, bx, y, bw, bh)) { startLink(); return; }
    y += bh + gap;
    if (hit(tx, ty, bx, y, bw, bh)) { gDiff = (gDiff + 1) % 3; requestDraw(); return; }
    y += bh + gap;
    if (hit(tx, ty, bx, y, bw, bh)) {
      gRulesBack = Screen::GameMenu;
      gScreen = Screen::Rules;
      requestDraw(XSLATE_REFRESH_FULL);
    }
  } else if (gScreen == Screen::Rules) {
    if (hit(tx, ty, 14, 14, 100, 40)) { gScreen = gRulesBack; requestDraw(XSLATE_REFRESH_FULL); }
  } else if (gScreen == Screen::Searching || gScreen == Screen::Disconnected) {
    if (ty > gH - 120) {
      stopLink();
      gScreen = Screen::GameMenu;
      requestDraw(XSLATE_REFRESH_FULL);
    }
  } else if (gScreen == Screen::Playing) {
    if (hit(tx, ty, 12, 10, 88, 38)) {
      if (gMode == PlayMode::Link) {
        link_say(XSLATE_LINK_NOTE_LEAVING);
        stopLink();
      }
      gAiPending = false;
      gScreen = Screen::GameMenu;
      requestDraw(XSLATE_REFRESH_FULL);
      return;
    }
    if (hit(tx, ty, gW - 90, 10, 78, 38)) {
      gRulesBack = Screen::Playing;
      gScreen = Screen::Rules;
      requestDraw(XSLATE_REFRESH_FULL);
      return;
    }
    if (currentIsOver()) {
      const int y = gH - 68, bw = (gW - 38) / 2;
      if (hit(tx, ty, 14, y, bw, 52)) {
        if (gMode == PlayMode::Link) {
          if (xlink_rematch_propose(&gRematch) && gLinkIsFirst) {
            initCurrentGame();
            sendCurrentState();
          }
          requestDraw();
        } else {
          initCurrentGame();
          requestDraw(XSLATE_REFRESH_FULL);
        }
        return;
      }
      if (hit(tx, ty, 24 + bw, y, bw, 52)) {
        if (gMode == PlayMode::Link) {
          link_say(XSLATE_LINK_NOTE_LEAVING);
          stopLink();
        }
        gScreen = Screen::GameMenu;
        requestDraw(XSLATE_REFRESH_FULL);
        return;
      }
    }
    tapCurrentGame(tx, ty);
  }
}

XSLATE_EXPORT(app_render) void app_render(void) {
  switch (gScreen) {
    case Screen::Hub: drawHub(); break;
    case Screen::GameMenu: drawGameMenu(); break;
    case Screen::Playing: drawCurrentGame(); break;
    case Screen::Sandbox: sbxDraw(); break;
    case Screen::Rules: drawRules(); break;
    case Screen::Searching:
      gfx_clear(0);
      gfx_header_band(kGames[gCurGame].name);
      xui_draw_link_searching(kGames[gCurGame].name);
      break;
    case Screen::Disconnected:
      gfx_clear(0);
      gfx_header_band(kGames[gCurGame].name);
      xui_draw_link_disconnected(gDiscReason);
      break;
  }
  gfx_commit(gRefreshMode);
  gRefreshMode = XSLATE_REFRESH_FAST;
}

XSLATE_EXPORT(app_on_exit) void app_on_exit(void) {
  if (gMode == PlayMode::Link) {
    link_say(XSLATE_LINK_NOTE_LEAVING);
    stopLink();
  }
}

}  // extern "C"
