#include <cstdio>
#include <cstring>
#include <cstdlib>
#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_ui.h"
#include "WavelengthCore.h"
#include "WavelengthPairs.h"

namespace wl = wavelength;

namespace {

enum class Screen : uint8_t {
  Title = 0,
  PickPair,
  PsychicPeek,
  Guess,
  EndCall,
  Reveal,
  Rules,
};

struct SaveBlob {
  uint32_t magic;
  uint8_t mode;
  uint8_t pad[3];
  wl::Record record;
  uint8_t seenBits[(wl::kPairCountEn + 7) / 8];
};
constexpr uint32_t kSaveMagic = 0x57564C32u;  // "WVL2"

int gW = 480, gH = 800;
Screen gScreen = Screen::Title;
wl::Mode gMode = wl::Mode::CoOp;

wl::Deck gDeck(wl::kPairCountEn);
wl::Record gRec{};
wl::Session gSess{};
wl::Rng gRng(0x57415645u);

int gChoices[2] = {0, 1};
int gChoiceCount = 0;
int gPairIdx = 0;
int gTarget = 10;
int gGuess = 10;
wl::Call gCall = wl::Call::TowardTop;
int gLastPts = 0;
int gRefreshMode = XSLATE_REFRESH_FULL;

void requestDraw(int mode = XSLATE_REFRESH_FAST) {
  if (mode > gRefreshMode) gRefreshMode = mode;
  sys_request_update();
}

void saveState() {
  SaveBlob b{};
  b.magic = kSaveMagic;
  b.mode = static_cast<uint8_t>(gMode);
  b.record = gRec;
  for (int i = 0; i < wl::kPairCountEn; ++i) {
    if (gDeck.isSeen(i)) b.seenBits[i / 8] |= static_cast<uint8_t>(1u << (i % 8));
  }
  fs_write("save.bin", &b, static_cast<int32_t>(sizeof(b)));
}

void loadState() {
  SaveBlob b{};
  if (fs_read("save.bin", &b, static_cast<int32_t>(sizeof(b))) == static_cast<int32_t>(sizeof(b)) &&
      b.magic == kSaveMagic) {
    gMode = (b.mode == 1) ? wl::Mode::Teams : wl::Mode::CoOp;
    gRec = b.record;
    gDeck.forgetSeen();
    for (int i = 0; i < wl::kPairCountEn; ++i) {
      if (b.seenBits[i / 8] & (1u << (i % 8))) gDeck.markSeen(i);
    }
  }
}

void dealNextRound() {
  gRng = wl::Rng(static_cast<uint32_t>(sys_millis()) ^ static_cast<uint32_t>(sys_seed()) ^ gRng.next());
  if (gDeck.unseenCount() == 0) gDeck.forgetSeen();
  gChoiceCount = gDeck.dealChoice(gRng, gChoices);
  gTarget = wl::drawTarget(gRng);
  gGuess = 10;
  gScreen = Screen::PickPair;
  requestDraw(XSLATE_REFRESH_FULL);
}

void startSession() {
  gSess = wl::Session{};
  dealNextRound();
}

bool hit(int x, int y, int rx, int ry, int rw, int rh) {
  return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

// Vertical 20-slot spectrum strip (slot 20 at top, slot 1 at bottom)
struct StripGeom {
  int x, y, w, h, slotH;
};

StripGeom stripGeom() {
  StripGeom sg{};
  sg.w = 180;
  sg.x = (gW - sg.w) / 2;
  sg.y = 124;
  sg.h = gH - 270;
  sg.slotH = sg.h / wl::kSlots;
  sg.h = sg.slotH * wl::kSlots;
  return sg;
}

void drawStrip(bool showTarget, bool showGuess) {
  const wl::Pair& pr = wl::kPairsEn[gPairIdx];
  const StripGeom sg = stripGeom();

  xui_draw_fitted_centered(XSLATE_FONT_UI, 16, sg.y - 44, gW - 32, 36, pr.top, 1);
  xui_draw_fitted_centered(XSLATE_FONT_UI, 16, sg.y + sg.h + 8, gW - 32, 36, pr.bottom, 1);

  for (int slot = wl::kSlots; slot >= 1; --slot) {
    const int idx = wl::kSlots - slot;
    const int sy = sg.y + idx * sg.slotH;
    const int dist = slot > gTarget ? (slot - gTarget) : (gTarget - slot);

    if (showTarget && dist == 0) {
      gfx_fill_rect(sg.x, sy, sg.w, sg.slotH, 1);
    } else if (showTarget && dist <= wl::kBandRadius) {
      xui_fill_dither(sg.x, sy, sg.w, sg.slotH, dist == 1 ? 1 : 0);
    } else {
      gfx_fill_rect(sg.x, sy, sg.w, sg.slotH, 0);
    }
    gfx_rect(sg.x, sy, sg.w, sg.slotH, 1, 1);

    char num[8];
    std::snprintf(num, sizeof(num), "%d", slot);
    const int fg = (showTarget && dist == 0) ? 0 : 1;
    xui_draw_fitted_centered(XSLATE_FONT_TILE, sg.x + 6, sy, 34, sg.slotH, num, fg);

    if (showTarget && dist <= wl::kBandRadius) {
      const char* pts = (dist == 0) ? "5 PTS" : (dist == 1 ? "3 PTS" : "1 PT");
      xui_draw_fitted_centered(XSLATE_FONT_TILE, sg.x + 44, sy, sg.w - 50, sg.slotH, pts, fg);
    }

    if (showGuess && slot == gGuess) {
      // Draw bold pointer arrows on both sides of the guessed slot
      const int midY = sy + sg.slotH / 2;
      gfx_fill_rect(sg.x - 28, midY - 6, 24, 12, 1);
      gfx_fill_rect(sg.x + sg.w + 4, midY - 6, 24, 12, 1);
      gfx_rect(sg.x - 2, sy - 1, sg.w + 4, sg.slotH + 2, 3, 1);
    }
  }
  gfx_rect(sg.x, sg.y, sg.w, sg.h, 2, 1);
}

void drawTitle() {
  gfx_clear(0);
  xui_draw_fitted_centered(XSLATE_FONT_HUGE, 20, 44, gW - 40, 88, "WAVELENGTH", 1);
  xui_draw_fitted_centered(XSLATE_FONT_UI, 24, 140, gW - 48, 30, "245 SPECTRUM PAIRS", 1);
  gfx_fill_rect(60, 178, gW - 120, 2, 1);

  const int avg = gRec.averageTenths();
  char stat[64];
  std::snprintf(stat, sizeof(stat), "ROUNDS: %d  AVG: %d.%d  UNSEEN: %d",
                gRec.rounds, avg / 10, avg % 10, gDeck.unseenCount());
  xui_draw_fitted_centered(XSLATE_FONT_TILE, 14, 192, gW - 28, 24, stat, 1);

  const int bx = 48, bw = gW - 96, bh = 56, gap = 14;
  int y = 236;
  xui_draw_button(bx, y, bw, bh, "START SESSION", 1, XSLATE_FONT_UI);
  y += bh + gap;

  xui_draw_button(bx, y, bw, bh, gMode == wl::Mode::CoOp ? "MODE: CO-OP" : "MODE: TEAMS (END-CALL)", 0, XSLATE_FONT_UI);
  y += bh + gap;

  xui_draw_button(bx, y, bw, bh, "HOW TO PLAY", 0, XSLATE_FONT_UI);

  xui_draw_fitted_centered(XSLATE_FONT_TILE, 20, gH - 36, gW - 40, 24, "BACK TO EXIT", 1);
}

void drawPickPair() {
  gfx_clear(0);
  xui_draw_button(14, 14, 96, 40, "< MENU", 0, XSLATE_FONT_TILE);
  char hdr[40];
  if (gSess.isPractice()) {
    std::snprintf(hdr, sizeof(hdr), "PRACTICE ROUND");
  } else {
    std::snprintf(hdr, sizeof(hdr), "ROUND %d · PTS %d", gSess.round, gSess.total);
  }
  xui_draw_fitted_centered(XSLATE_FONT_UI, 118, 14, gW - 132, 40, hdr, 1);

  xui_draw_wrapped(XSLATE_FONT_UI, 28, 86, gW - 56, 70,
                   "PSYCHIC: PICK ONE SPECTRUM CARD (KEEP SCREEN HIDDEN FROM THE TABLE).", 1, 1);

  int y = 180;
  for (int i = 0; i < gChoiceCount; ++i) {
    const wl::Pair& pr = wl::kPairsEn[gChoices[i]];
    gfx_rect(32, y, gW - 64, 150, 3, 1);
    xui_draw_fitted_centered(XSLATE_FONT_UI, 44, y + 18, gW - 88, 42, pr.top, 1);
    xui_draw_fitted_centered(XSLATE_FONT_TILE, 44, y + 66, gW - 88, 20, "VS", 1);
    xui_draw_fitted_centered(XSLATE_FONT_UI, 44, y + 92, gW - 88, 42, pr.bottom, 1);
    y += 176;
  }
}

void drawPsychicPeek() {
  gfx_clear(0);
  xui_draw_fitted_centered(XSLATE_FONT_UI, 16, 14, gW - 32, 34, "PSYCHIC ONLY: YOUR TARGET", 1);
  drawStrip(true, false);
  xui_draw_button(36, gH - 76, gW - 72, 58, "HIDE TARGET & PASS", 1, XSLATE_FONT_UI);
}

void drawGuess() {
  gfx_clear(0);
  char hdr[48];
  std::snprintf(hdr, sizeof(hdr), "TAP STRIP TO AIM · SLOT %d", gGuess);
  xui_draw_fitted_centered(XSLATE_FONT_UI, 16, 14, gW - 32, 34, hdr, 1);
  drawStrip(false, true);
  xui_draw_button(36, gH - 76, gW - 72, 58, "LOCK IN GUESS", 1, XSLATE_FONT_UI);
}

void drawEndCall() {
  gfx_clear(0);
  const wl::Pair& pr = wl::kPairsEn[gPairIdx];
  xui_draw_fitted_centered(XSLATE_FONT_LARGE, 20, 44, gW - 40, 60, "OTHER TEAM CALL", 1);
  char sub[64];
  std::snprintf(sub, sizeof(sub), "LOCKED AT SLOT %d. IS THE TARGET CLOSER TO...", gGuess);
  xui_draw_wrapped(XSLATE_FONT_UI, 32, 126, gW - 64, 80, sub, 1, 1);

  xui_draw_button(36, 250, gW - 72, 92, pr.top, 0, XSLATE_FONT_LARGE);
  xui_draw_fitted_centered(XSLATE_FONT_TILE, 20, 366, gW - 40, 26, "OR", 1);
  xui_draw_button(36, 416, gW - 72, 92, pr.bottom, 0, XSLATE_FONT_LARGE);
}

void drawReveal() {
  gfx_clear(0);
  char hdr[64];
  if (gSess.round == 2 && gSess.scoredRounds == 0) {
    std::snprintf(hdr, sizeof(hdr), "PRACTICE: TARGET %d (GUESS %d)", gTarget, gGuess);
  } else {
    std::snprintf(hdr, sizeof(hdr), "+%d PTS! TARGET %d (GUESS %d)", gLastPts, gTarget, gGuess);
  }
  xui_draw_fitted_centered(XSLATE_FONT_UI, 14, 14, gW - 28, 34, hdr, 1);
  drawStrip(true, true);

  const int by = gH - 74, bw = (gW - 42) / 2;
  xui_draw_button(16, by, bw, 56, "NEXT ROUND", 1, XSLATE_FONT_UI);
  xui_draw_button(26 + bw, by, bw, 56, "END SESSION", 0, XSLATE_FONT_UI);
}

void drawRules() {
  gfx_clear(0);
  xui_draw_button(14, 14, 100, 40, "< BACK", 0, XSLATE_FONT_TILE);
  xui_draw_fitted_centered(XSLATE_FONT_UI, 120, 14, gW - 134, 40, "HOW TO PLAY", 1);
  gfx_fill_rect(14, 62, gW - 28, 2, 1);

  xui_draw_wrapped(
      XSLATE_FONT_TILE, 18, 80, gW - 36, 110,
      "THE PSYCHIC PICKS ONE OF TWO SPECTRUM CARDS, SEES A SECRET TARGET SLOT (1 TO 20), AND SAYS ONE CLUE OUT LOUD THAT SITS AT THAT SPOT.",
      1, 0);
  xui_draw_wrapped(
      XSLATE_FONT_TILE, 18, 200, gW - 36, 110,
      "THE TABLE DISCUSSES AND LOCKS IN A SLOT ON THE 20-SLOT STRIP. EXACT HIT = 5 PTS, OFF BY 1 = 3 PTS, OFF BY 2 = 1 PT.",
      1, 0);
  xui_draw_wrapped(
      XSLATE_FONT_TILE, 18, 320, gW - 36, 110,
      "IN TEAMS MODE, THE OPPOSING TEAM ALSO BETS WHETHER THE TARGET IS TOWARD THE TOP OR BOTTOM WORD FOR +1 BONUS POINT. ROUND 1 IS PRACTICE.",
      1, 0);
}

void finalizeRound() {
  const bool wasPractice = gSess.isPractice();
  gLastPts = gSess.record(gGuess, gTarget, gCall, gMode);
  if (!wasPractice) {
    gRec.add(gGuess, gTarget, gCall, gMode);
  }
  saveState();
  gScreen = Screen::Reveal;
  requestDraw(XSLATE_REFRESH_FULL);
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
  if (input_was_pressed(XSLATE_BTN_BACK)) {
    if (gScreen == Screen::Title) {
      sys_leave();
      return;
    }
    gScreen = Screen::Title;
    requestDraw(XSLATE_REFRESH_FULL);
    return;
  }

  int32_t tx = 0, ty = 0;
  if (!input_was_tapped(&tx, &ty)) return;

  if (gScreen == Screen::Title) {
    const int bx = 48, bw = gW - 96, bh = 56, gap = 14;
    int y = 236;
    if (hit(tx, ty, bx, y, bw, bh)) { startSession(); return; }
    y += bh + gap;
    if (hit(tx, ty, bx, y, bw, bh)) {
      gMode = (gMode == wl::Mode::CoOp) ? wl::Mode::Teams : wl::Mode::CoOp;
      saveState();
      requestDraw();
      return;
    }
    y += bh + gap;
    if (hit(tx, ty, bx, y, bw, bh)) { gScreen = Screen::Rules; requestDraw(XSLATE_REFRESH_FULL); return; }
  } else if (gScreen == Screen::PickPair) {
    if (hit(tx, ty, 14, 14, 96, 40)) { gScreen = Screen::Title; requestDraw(XSLATE_REFRESH_FULL); return; }
    int y = 180;
    for (int i = 0; i < gChoiceCount; ++i) {
      if (hit(tx, ty, 32, y, gW - 64, 150)) {
        gPairIdx = gChoices[i];
        gDeck.markSeen(gPairIdx);
        saveState();
        gScreen = Screen::PsychicPeek;
        requestDraw(XSLATE_REFRESH_FULL);
        return;
      }
      y += 176;
    }
  } else if (gScreen == Screen::PsychicPeek) {
    if (hit(tx, ty, 36, gH - 76, gW - 72, 58)) {
      gScreen = Screen::Guess;
      requestDraw(XSLATE_REFRESH_FULL);
    }
  } else if (gScreen == Screen::Guess) {
    const StripGeom sg = stripGeom();
    if (ty >= sg.y && ty < sg.y + sg.h) {
      const int idx = (ty - sg.y) / sg.slotH;
      const int slot = wl::kSlots - idx;
      if (slot >= 1 && slot <= wl::kSlots) {
        gGuess = slot;
        requestDraw();
      }
      return;
    }
    if (hit(tx, ty, 36, gH - 76, gW - 72, 58)) {
      if (gMode == wl::Mode::Teams) {
        gScreen = Screen::EndCall;
        requestDraw(XSLATE_REFRESH_FULL);
      } else {
        finalizeRound();
      }
    }
  } else if (gScreen == Screen::EndCall) {
    if (hit(tx, ty, 36, 250, gW - 72, 92)) {
      gCall = wl::Call::TowardTop;
      finalizeRound();
    } else if (hit(tx, ty, 36, 416, gW - 72, 92)) {
      gCall = wl::Call::TowardBottom;
      finalizeRound();
    }
  } else if (gScreen == Screen::Reveal) {
    const int by = gH - 74, bw = (gW - 42) / 2;
    if (hit(tx, ty, 16, by, bw, 56)) { dealNextRound(); }
    else if (hit(tx, ty, 26 + bw, by, bw, 56)) { gScreen = Screen::Title; requestDraw(XSLATE_REFRESH_FULL); }
  } else if (gScreen == Screen::Rules) {
    if (hit(tx, ty, 14, 14, 100, 40)) { gScreen = Screen::Title; requestDraw(XSLATE_REFRESH_FULL); }
  }
}

XSLATE_EXPORT(app_render) void app_render(void) {
  switch (gScreen) {
    case Screen::Title: drawTitle(); break;
    case Screen::PickPair: drawPickPair(); break;
    case Screen::PsychicPeek: drawPsychicPeek(); break;
    case Screen::Guess: drawGuess(); break;
    case Screen::EndCall: drawEndCall(); break;
    case Screen::Reveal: drawReveal(); break;
    case Screen::Rules: drawRules(); break;
  }
  gfx_commit(gRefreshMode);
  gRefreshMode = XSLATE_REFRESH_FAST;
}

XSLATE_EXPORT(app_on_exit) void app_on_exit(void) {
  saveState();
}

}  // extern "C"
