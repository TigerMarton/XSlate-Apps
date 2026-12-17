#include <cstdio>
#include <cstring>
#include <cstdlib>
#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_ui.h"
#include "InsiderCore.h"

namespace in = insider;

namespace {

enum class Screen : uint8_t {
  Title = 0,
  PassDevice,
  PeekRole,
  Questioning,
  Vote,
  Reveal,
  Rules,
};

struct SaveBlob {
  uint32_t magic;
  uint8_t players;
  uint8_t pad[3];
  in::Record record;
  uint8_t mask[in::Deck::kMaskBytes];
};
constexpr uint32_t kSaveMagic = 0x494E5332u;  // "INS2"

int gW = 480, gH = 800;
Screen gScreen = Screen::Title;
int gPlayers = 5;
int gPeekSeat = 0;

in::Deck gDeck;
in::Record gRec{};
in::Round gRound;
in::Rng gRng(0x494E5349u);

int32_t gEndMs = 0;
int gLastTick = -1;
int gRemSecDisplay = in::kQuestionSeconds;
int gAccused = in::kNoInsider;
in::Outcome gOutcome = in::Outcome::Unplayed;
int gRefreshMode = XSLATE_REFRESH_FULL;

void requestDraw(int mode = XSLATE_REFRESH_FAST) {
  if (mode > gRefreshMode) gRefreshMode = mode;
  sys_request_update();
}

void saveState() {
  SaveBlob b{};
  b.magic = kSaveMagic;
  b.players = static_cast<uint8_t>(gPlayers);
  b.record = gRec;
  std::memcpy(b.mask, gDeck.mask(), sizeof(b.mask));
  fs_write("save.bin", &b, static_cast<int32_t>(sizeof(b)));
}

void loadState() {
  SaveBlob b{};
  if (fs_read("save.bin", &b, static_cast<int32_t>(sizeof(b))) == static_cast<int32_t>(sizeof(b)) &&
      b.magic == kSaveMagic) {
    if (b.players >= in::kMinPlayers && b.players <= in::kMaxPlayers) gPlayers = b.players;
    gRec = b.record;
    gDeck.setMask(b.mask);
  }
}

void startRound() {
  gRng = in::Rng(static_cast<uint32_t>(sys_millis()) ^ static_cast<uint32_t>(sys_seed()) ^ gRng.state());
  const int wordIdx = gDeck.draw(gRng);
  gRound.deal(gPlayers, wordIdx, gRng);
  gPeekSeat = 0;
  gScreen = Screen::PassDevice;
  saveState();
  requestDraw(XSLATE_REFRESH_FULL);
}

void beginQuestioning() {
  gEndMs = sys_millis() + in::kQuestionSeconds * 1000;
  gRemSecDisplay = in::kQuestionSeconds;
  gLastTick = in::clockTick(in::kQuestionSeconds);
  sys_prevent_sleep(1);
  gScreen = Screen::Questioning;
  requestDraw(XSLATE_REFRESH_FULL);
}

bool hit(int x, int y, int rx, int ry, int rw, int rh) {
  return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

void drawTitle() {
  gfx_clear(0);
  xui_draw_fitted_centered(XSLATE_FONT_HUGE, 20, 44, gW - 40, 88, "INSIDER", 1);
  xui_draw_fitted_centered(XSLATE_FONT_UI, 24, 140, gW - 48, 30, "SOCIAL DEDUCTION PARTY GAME", 1);
  gfx_fill_rect(60, 178, gW - 120, 2, 1);

  char stat[64];
  std::snprintf(stat, sizeof(stat), "WON: %d  LOST: %d  TIME: %d  DECK: %d",
                gRec.won, gRec.lost, gRec.outOfTime, gDeck.remaining());
  xui_draw_fitted_centered(XSLATE_FONT_TILE, 14, 192, gW - 28, 24, stat, 1);

  const int bx = 48, bw = gW - 96, bh = 56, gap = 14;
  int y = 236;
  xui_draw_button(bx, y, bw, bh, "DEAL NEW ROUND", 1, XSLATE_FONT_UI);
  y += bh + gap;

  char pLbl[40];
  std::snprintf(pLbl, sizeof(pLbl), "PLAYERS: %d (4 - 8)", gPlayers);
  xui_draw_button(bx, y, bw, bh, pLbl, 0, XSLATE_FONT_UI);
  y += bh + gap;

  xui_draw_button(bx, y, bw, bh, "HOW TO PLAY", 0, XSLATE_FONT_UI);

  xui_draw_fitted_centered(XSLATE_FONT_TILE, 20, gH - 36, gW - 40, 24, "BACK TO EXIT", 1);
}

void drawPassDevice() {
  gfx_clear(0);
  xui_draw_button(14, 14, 96, 40, "< MENU", 0, XSLATE_FONT_TILE);
  char hdr[32];
  std::snprintf(hdr, sizeof(hdr), "PLAYER %d OF %d", gPeekSeat + 1, gRound.players());
  xui_draw_fitted_centered(XSLATE_FONT_LARGE, 20, 160, gW - 40, 64, hdr, 1);
  xui_draw_wrapped(XSLATE_FONT_UI, 36, 248, gW - 72, 100,
                   "HAND THE DEVICE TO THIS PLAYER. MAKE SURE NOBODY ELSE CAN SEE THE SCREEN.", 1, 1);
  xui_draw_button(48, gH - 130, gW - 96, 66, "TAP TO SEE MY ROLE", 1, XSLATE_FONT_UI);
}

void drawPeekRole() {
  gfx_clear(0);
  const in::Role role = gRound.roleOf(gPeekSeat);
  char pHdr[32];
  std::snprintf(pHdr, sizeof(pHdr), "PLAYER %d", gPeekSeat + 1);
  xui_draw_fitted_centered(XSLATE_FONT_UI, 20, 48, gW - 40, 36, pHdr, 1);

  const char* roleName = (role == in::Role::Master) ? "MASTER" : (role == in::Role::Insider ? "INSIDER" : "CITIZEN");
  gfx_fill_rect(32, 108, gW - 64, 92, 1);
  xui_draw_fitted_centered(XSLATE_FONT_HUGE, 40, 114, gW - 80, 80, roleName, 0);

  if (role == in::Role::Master || role == in::Role::Insider) {
    gfx_rect(32, 232, gW - 64, 150, 3, 1);
    xui_draw_fitted_centered(XSLATE_FONT_TILE, 40, 246, gW - 80, 26, "SECRET WORD", 1);
    xui_draw_fitted_centered(XSLATE_FONT_LARGE, 40, 286, gW - 80, 74, gRound.secretWord(), 1);
  }

  const char* tip = "";
  if (role == in::Role::Master) {
    tip = "ANSWER YES / NO / DON'T KNOW TO THE TABLE'S QUESTIONS UNTIL THEY GUESS THE WORD.";
  } else if (role == in::Role::Insider) {
    tip = "STEER THE GROUP TO THE SECRET WORD WITHOUT LOOKING SUSPICIOUS!";
  } else {
    tip = "ASK THE MASTER YES/NO QUESTIONS TO FIND THE SECRET WORD, THEN CATCH THE INSIDER.";
  }
  xui_draw_wrapped(XSLATE_FONT_UI, 36, 412, gW - 72, 160, tip, 1, 1);

  const bool last = (gPeekSeat + 1 >= gRound.players());
  xui_draw_button(48, gH - 110, gW - 96, 64, last ? "HIDE & START TIMER" : "HIDE & PASS NEXT", 1, XSLATE_FONT_UI);
}

void drawQuestioning() {
  gfx_clear(0);
  xui_draw_button(14, 14, 96, 40, "< MENU", 0, XSLATE_FONT_TILE);
  char mHdr[40];
  std::snprintf(mHdr, sizeof(mHdr), "MASTER: PLAYER %d", gRound.masterSeat() + 1);
  xui_draw_fitted_centered(XSLATE_FONT_UI, 118, 14, gW - 132, 40, mHdr, 1);

  const int mins = gRemSecDisplay / 60;
  const int secs = gRemSecDisplay % 60;
  char clk[16];
  std::snprintf(clk, sizeof(clk), "%d:%02d", mins, secs);
  gfx_rect(36, 128, gW - 72, 180, 3, 1);
  xui_draw_fitted_centered(XSLATE_FONT_HUGE, 44, 150, gW - 88, 136, clk, 1);

  xui_draw_wrapped(XSLATE_FONT_UI, 36, 344, gW - 72, 120,
                   "QUESTION THE MASTER! WHEN SOMEONE SAYS THE SECRET WORD OUT LOUD, TAP BELOW.", 1, 1);

  xui_draw_button(40, gH - 130, gW - 80, 74, "WORD GUESSED!", 1, XSLATE_FONT_LARGE);
}

void drawVote() {
  gfx_clear(0);
  xui_draw_fitted_centered(XSLATE_FONT_LARGE, 20, 26, gW - 40, 56, "WHO IS THE INSIDER?", 1);
  char wHdr[48];
  std::snprintf(wHdr, sizeof(wHdr), "WORD: %s", gRound.secretWord());
  xui_draw_fitted_centered(XSLATE_FONT_UI, 20, 88, gW - 40, 34, wHdr, 1);
  gfx_fill_rect(20, 128, gW - 40, 2, 1);

  // List every non-Master player + NO INSIDER button
  int seats[in::kMaxPlayers];
  int n = 0;
  for (int s = 0; s < gRound.players(); ++s) {
    if (s != gRound.masterSeat()) seats[n++] = s;
  }

  const int cols = 2;
  const int bw = (gW - 44) / 2;
  const int bh = 62;
  const int gap = 12;
  int y = 148;
  for (int i = 0; i < n; ++i) {
    const int r = i / cols, c = i % cols;
    char lbl[24];
    std::snprintf(lbl, sizeof(lbl), "PLAYER %d", seats[i] + 1);
    xui_draw_button(16 + c * (bw + 12), y + r * (bh + gap), bw, bh, lbl, 0, XSLATE_FONT_UI);
  }

  xui_draw_button(16, gH - 86, gW - 32, 64, "NO INSIDER AT THE TABLE!", 1, XSLATE_FONT_UI);
}

void drawReveal() {
  gfx_clear(0);
  const char* banner = (gOutcome == in::Outcome::Won)
                           ? "TABLE WINS!"
                           : (gOutcome == in::Outcome::OutOfTime ? "OUT OF TIME!" : "INSIDER WINS!");
  gfx_fill_rect(20, 44, gW - 40, 88, gOutcome == in::Outcome::Won ? 1 : 0);
  gfx_rect(20, 44, gW - 40, 88, 3, 1);
  xui_draw_fitted_centered(XSLATE_FONT_HUGE, 28, 50, gW - 56, 76, banner, gOutcome == in::Outcome::Won ? 0 : 1);

  char line1[64], line2[64], line3[64];
  std::snprintf(line1, sizeof(line1), "SECRET WORD: %s", gRound.secretWord());
  std::snprintf(line2, sizeof(line2), "MASTER: PLAYER %d", gRound.masterSeat() + 1);
  if (gRound.hasInsider()) {
    std::snprintf(line3, sizeof(line3), "THE INSIDER WAS: PLAYER %d", gRound.insiderSeat() + 1);
  } else {
    std::snprintf(line3, sizeof(line3), "THERE WAS NO INSIDER!");
  }

  gfx_rect(24, 166, gW - 48, 240, 2, 1);
  xui_draw_fitted_centered(XSLATE_FONT_UI, 32, 188, gW - 64, 48, line1, 1);
  xui_draw_fitted_centered(XSLATE_FONT_UI, 32, 252, gW - 64, 48, line2, 1);
  xui_draw_fitted_centered(XSLATE_FONT_UI, 32, 316, gW - 64, 54, line3, 1);

  const int by = gH - 82, bw = (gW - 42) / 2;
  xui_draw_button(16, by, bw, 58, "NEXT ROUND", 1, XSLATE_FONT_UI);
  xui_draw_button(26 + bw, by, bw, 58, "MENU", 0, XSLATE_FONT_UI);
}

void drawRules() {
  gfx_clear(0);
  xui_draw_button(14, 14, 100, 40, "< BACK", 0, XSLATE_FONT_TILE);
  xui_draw_fitted_centered(XSLATE_FONT_UI, 120, 14, gW - 134, 40, "HOW TO PLAY", 1);
  gfx_fill_rect(14, 62, gW - 28, 2, 1);

  xui_draw_wrapped(
      XSLATE_FONT_TILE, 18, 80, gW - 36, 110,
      "ONE PLAYER IS THE MASTER AND KNOWS THE SECRET WORD. ONE OTHER PLAYER MAY BE THE INSIDER AND ALSO KNOWS IT (1-IN-N CHANCE THERE IS NO INSIDER!).",
      1, 0);
  xui_draw_wrapped(
      XSLATE_FONT_TILE, 18, 200, gW - 36, 100,
      "PASS THE DEVICE SO EACH PLAYER SEES THEIR ROLE. THEN THE TABLE HAS 5 MINUTES TO ASK THE MASTER YES/NO QUESTIONS.",
      1, 0);
  xui_draw_wrapped(
      XSLATE_FONT_TILE, 18, 310, gW - 36, 120,
      "IF THE WORD IS GUESSED IN TIME, DISCUSS AND VOTE ON WHO THE INSIDER WAS — OR VOTE 'NO INSIDER'. CATCH THEM TO WIN!",
      1, 0);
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
  if (gScreen == Screen::Questioning) {
    const int32_t remMs = gEndMs - sys_millis();
    if (remMs <= 0) {
      sys_prevent_sleep(0);
      gOutcome = in::Outcome::OutOfTime;
      gRec.push(gOutcome);
      gScreen = Screen::Reveal;
      saveState();
      requestDraw(XSLATE_REFRESH_FULL);
      return;
    }
    const int remSec = (remMs + 999) / 1000;
    const int tick = in::clockTick(remSec);
    if (tick != gLastTick) {
      gLastTick = tick;
      gRemSecDisplay = remSec;
      requestDraw();
    }
  }

  if (input_was_pressed(XSLATE_BTN_BACK)) {
    if (gScreen == Screen::Title) {
      sys_leave();
      return;
    }
    sys_prevent_sleep(0);
    gScreen = Screen::Title;
    requestDraw(XSLATE_REFRESH_FULL);
    return;
  }

  int32_t tx = 0, ty = 0;
  if (!input_was_tapped(&tx, &ty)) return;

  if (gScreen == Screen::Title) {
    const int bx = 48, bw = gW - 96, bh = 56, gap = 14;
    int y = 236;
    if (hit(tx, ty, bx, y, bw, bh)) { startRound(); return; }
    y += bh + gap;
    if (hit(tx, ty, bx, y, bw, bh)) {
      gPlayers = (gPlayers >= in::kMaxPlayers) ? in::kMinPlayers : (gPlayers + 1);
      saveState();
      requestDraw();
      return;
    }
    y += bh + gap;
    if (hit(tx, ty, bx, y, bw, bh)) { gScreen = Screen::Rules; requestDraw(XSLATE_REFRESH_FULL); return; }
  } else if (gScreen == Screen::PassDevice) {
    if (hit(tx, ty, 14, 14, 96, 40)) { gScreen = Screen::Title; requestDraw(XSLATE_REFRESH_FULL); return; }
    if (hit(tx, ty, 48, gH - 130, gW - 96, 66)) { gScreen = Screen::PeekRole; requestDraw(XSLATE_REFRESH_FULL); return; }
  } else if (gScreen == Screen::PeekRole) {
    if (hit(tx, ty, 48, gH - 110, gW - 96, 64)) {
      ++gPeekSeat;
      if (gPeekSeat >= gRound.players()) {
        beginQuestioning();
      } else {
        gScreen = Screen::PassDevice;
        requestDraw(XSLATE_REFRESH_FULL);
      }
      return;
    }
  } else if (gScreen == Screen::Questioning) {
    if (hit(tx, ty, 14, 14, 96, 40)) {
      sys_prevent_sleep(0);
      gScreen = Screen::Title;
      requestDraw(XSLATE_REFRESH_FULL);
      return;
    }
    if (hit(tx, ty, 40, gH - 130, gW - 80, 74)) {
      sys_prevent_sleep(0);
      gScreen = Screen::Vote;
      requestDraw(XSLATE_REFRESH_FULL);
      return;
    }
  } else if (gScreen == Screen::Vote) {
    if (hit(tx, ty, 16, gH - 86, gW - 32, 64)) {
      gAccused = in::kNoInsider;
      gOutcome = gRound.judge(gAccused);
      gRec.push(gOutcome);
      gScreen = Screen::Reveal;
      saveState();
      requestDraw(XSLATE_REFRESH_FULL);
      return;
    }
    int seats[in::kMaxPlayers];
    int n = 0;
    for (int s = 0; s < gRound.players(); ++s) {
      if (s != gRound.masterSeat()) seats[n++] = s;
    }
    const int bw = (gW - 44) / 2, bh = 62, gap = 12;
    for (int i = 0; i < n; ++i) {
      const int r = i / 2, c = i % 2;
      if (hit(tx, ty, 16 + c * (bw + 12), 148 + r * (bh + gap), bw, bh)) {
        gAccused = seats[i];
        gOutcome = gRound.judge(gAccused);
        gRec.push(gOutcome);
        gScreen = Screen::Reveal;
        saveState();
        requestDraw(XSLATE_REFRESH_FULL);
        return;
      }
    }
  } else if (gScreen == Screen::Reveal) {
    const int by = gH - 82, bw = (gW - 42) / 2;
    if (hit(tx, ty, 16, by, bw, 58)) { startRound(); }
    else if (hit(tx, ty, 26 + bw, by, bw, 58)) { gScreen = Screen::Title; requestDraw(XSLATE_REFRESH_FULL); }
  } else if (gScreen == Screen::Rules) {
    if (hit(tx, ty, 14, 14, 100, 40)) { gScreen = Screen::Title; requestDraw(XSLATE_REFRESH_FULL); }
  }
}

XSLATE_EXPORT(app_render) void app_render(void) {
  switch (gScreen) {
    case Screen::Title: drawTitle(); break;
    case Screen::PassDevice: drawPassDevice(); break;
    case Screen::PeekRole: drawPeekRole(); break;
    case Screen::Questioning: drawQuestioning(); break;
    case Screen::Vote: drawVote(); break;
    case Screen::Reveal: drawReveal(); break;
    case Screen::Rules: drawRules(); break;
  }
  gfx_commit(gRefreshMode);
  gRefreshMode = XSLATE_REFRESH_FAST;
}

XSLATE_EXPORT(app_on_exit) void app_on_exit(void) {
  sys_prevent_sleep(0);
  saveState();
}

}  // extern "C"
