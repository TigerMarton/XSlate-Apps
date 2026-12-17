#include <cstdio>
#include <cstring>
#include <cstdlib>
#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_ui.h"
#include "UnderhandCards.h"
#include "UnderhandEngine.h"
#include "UnderhandOriginalData.h"

namespace uh = underhand;

namespace {

enum class Screen : uint8_t {
  Title = 0,
  Playing,
  Gods,
  Rules,
};

struct SaveBlob {
  uint32_t magic;
  uint8_t hasRun;
  uint8_t pad[3];
  uint64_t rngState;
  uh::Profile profile;
  uh::Game game;
};
constexpr uint32_t kSaveMagic = 0x554E4432u;  // "UND2"

const char* kResShort[uh::kResources] = {"REL", "MON", "CUL", "FOD", "PRS", "SUS"};

int gW = 480, gH = 800;
Screen gScreen = Screen::Title;
Screen gRulesBack = Screen::Title;

uh::Cards gCards;
bool gCardsLoaded = false;
uh::Profile gProfile{};
uh::Game gGame{};
bool gHasRun = false;
uh::Rng gRng(0x554E44455248414EULL);
int gRefreshMode = XSLATE_REFRESH_FULL;

void requestDraw(int mode = XSLATE_REFRESH_FAST) {
  if (mode > gRefreshMode) gRefreshMode = mode;
  sys_request_update();
}

void saveState() {
  SaveBlob b{};
  b.magic = kSaveMagic;
  b.hasRun = (gHasRun && (gGame.phase == uh::Phase::Choosing || gGame.phase == uh::Phase::Foresight)) ? 1 : 0;
  b.rngState = gRng.state();
  b.profile = gProfile;
  b.game = gGame;
  fs_write("save.bin", &b, static_cast<int32_t>(sizeof(b)));
}

void loadState() {
  SaveBlob b{};
  if (fs_read("save.bin", &b, static_cast<int32_t>(sizeof(b))) == static_cast<int32_t>(sizeof(b)) &&
      b.magic == kSaveMagic) {
    gProfile = b.profile;
    if (b.rngState) gRng = uh::Rng(b.rngState);
    if (b.hasRun && uh::valid(b.game, gCards)) {
      gGame = b.game;
      gHasRun = true;
    }
  }
}

void startNewRun() {
  gRng = uh::Rng(gRng.state() ^ static_cast<uint64_t>(sys_millis()) ^
                 (static_cast<uint64_t>(sys_seed()) << 32));
  uh::start(gGame, gCards, gProfile, gRng);
  gHasRun = true;
  gScreen = Screen::Playing;
  saveState();
  requestDraw(XSLATE_REFRESH_FULL);
}

void formatCounts(const uh::Counts& c, const char* prefix, char* out, size_t cap) {
  out[0] = '\0';
  size_t pos = 0;
  for (int i = 0; i < uh::kResources; ++i) {
    if (c[i] <= 0) continue;
    int w = std::snprintf(out + pos, cap - pos, "%s%s%d %s", pos > 0 ? " " : "", prefix,
                          static_cast<int>(c[i]), kResShort[i]);
    if (w > 0 && pos + static_cast<size_t>(w) < cap) pos += static_cast<size_t>(w);
  }
}

void formatOptionCostGain(int k, char* out, size_t cap) {
  char cBuf[96], gBuf[96];
  formatCounts(gGame.cost[k], "-", cBuf, sizeof(cBuf));
  formatCounts(gGame.gain[k], "+", gBuf, sizeof(gBuf));
  const uh::Card* card = gCards.card(gGame.card);
  const bool randCost = card && k < card->optionCount && card->option[k].randomCost > 0;

  if (cBuf[0] && gBuf[0]) {
    std::snprintf(out, cap, "%s  ->  %s", cBuf, gBuf);
  } else if (cBuf[0]) {
    std::snprintf(out, cap, "COST: %s", cBuf);
  } else if (gBuf[0]) {
    std::snprintf(out, cap, "GAIN: %s", gBuf);
  } else if (randCost) {
    std::snprintf(out, cap, "LOSE %d RANDOM", static_cast<int>(card->option[k].randomCost));
  } else if (card && k < card->optionCount && card->option[k].foresight) {
    std::snprintf(out, cap, card->option[k].foresightDiscard ? "FORESIGHT (MAY DISCARD)" : "FORESIGHT");
  } else if (card && k < card->optionCount && card->option[k].win >= 0) {
    std::snprintf(out, cap, "SUMMON ELDER GOD!");
  } else if (card && k < card->optionCount && card->option[k].lose) {
    std::snprintf(out, cap, "ENDS THE RUN");
  } else {
    std::snprintf(out, cap, "FREE");
  }
}

bool hit(int x, int y, int rx, int ry, int rw, int rh) {
  return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

void drawTitle() {
  gfx_clear(0);
  xui_draw_fitted_centered(XSLATE_FONT_HUGE, 20, 44, gW - 40, 88, "UNDERHAND", 1);
  xui_draw_fitted_centered(XSLATE_FONT_UI, 24, 140, gW - 48, 30, "CULTIST CARD STRATEGY", 1);
  gfx_fill_rect(60, 178, gW - 120, 2, 1);

  char stat[48];
  std::snprintf(stat, sizeof(stat), "GODS SUMMONED: %d / %d", gProfile.summonedCount(), gCards.godCount());
  xui_draw_fitted_centered(XSLATE_FONT_TILE, 20, 192, gW - 40, 24, stat, 1);

  const int bx = 48, bw = gW - 96, bh = 54, gap = 14;
  int y = 230;
  if (gHasRun && (gGame.phase == uh::Phase::Choosing || gGame.phase == uh::Phase::Foresight)) {
    xui_draw_button(bx, y, bw, bh, "RESUME RUN", 1, XSLATE_FONT_UI);
    y += bh + gap;
  }
  xui_draw_button(bx, y, bw, bh, "NEW RUN",
                  !(gHasRun && (gGame.phase == uh::Phase::Choosing || gGame.phase == uh::Phase::Foresight)) ? 1 : 0,
                  XSLATE_FONT_UI);
  y += bh + gap;

  xui_draw_button(bx, y, bw, bh, "ELDER GODS (7)", 0, XSLATE_FONT_UI);
  y += bh + gap;

  xui_draw_button(bx, y, bw, bh, "REPLAY TUTORIAL", 0, XSLATE_FONT_UI);
  y += bh + gap;

  xui_draw_button(bx, y, bw, bh, "HOW TO PLAY", 0, XSLATE_FONT_UI);

  xui_draw_fitted_centered(XSLATE_FONT_TILE, 20, gH - 36, gW - 40, 24, "BACK TO EXIT", 1);
}

void drawGods() {
  gfx_clear(0);
  xui_draw_button(14, 14, 96, 40, "< BACK", 0, XSLATE_FONT_TILE);
  xui_draw_fitted_centered(XSLATE_FONT_UI, 118, 14, gW - 132, 40, "ELDER GODS", 1);
  gfx_fill_rect(14, 62, gW - 28, 2, 1);

  const int count = gCards.godCount();
  const int rowH = (gH - 120) / (count > 0 ? count : 1);
  for (int i = 0; i < count; ++i) {
    const int ry = 76 + i * rowH;
    const bool done = (gProfile.summoned & (1u << i)) != 0;
    char lbl[64];
    std::snprintf(lbl, sizeof(lbl), "%s%s", done ? "[SUMMONED] " : "[UNSUMMONED] ",
                  gCards.text(gCards.god(i).name));
    xui_draw_button(20, ry, gW - 40, rowH - 10, lbl, done ? 1 : 0, XSLATE_FONT_UI);
  }
}

void drawRules() {
  gfx_clear(0);
  xui_draw_button(14, 14, 100, 40, "< BACK", 0, XSLATE_FONT_TILE);
  xui_draw_fitted_centered(XSLATE_FONT_UI, 120, 14, gW - 134, 40, "HOW TO PLAY", 1);
  gfx_fill_rect(14, 62, gW - 28, 2, 1);

  xui_draw_wrapped(
      XSLATE_FONT_TILE, 18, 76, gW - 36, 92,
      "LEAD A SECRET CULT! MANAGE 6 RESOURCES: RELICS (WILD), MONEY, CULTISTS, FOOD, PRISONERS, AND SUSPICION.",
      1, 0);
  xui_draw_wrapped(
      XSLATE_FONT_TILE, 18, 178, gW - 36, 100,
      "EACH TURN, AN EVENT CARD APPEARS WITH 1-3 CHOICES. RELICS CAN STAND IN FOR ANY RESOURCE COST. SOME OPTIONS LET PRISONERS STAND IN FOR CULTISTS.",
      1, 0);
  xui_draw_wrapped(
      XSLATE_FONT_TILE, 18, 288, gW - 36, 110,
      "WATCH PUNISHMENT RISKS: 16+ TOTAL RESOURCES RISKS GREED, 5+ SUSPICION RISKS A POLICE RAID, AND 0 FOOD RISKS DESPERATE MEASURES.",
      1, 0);
  xui_draw_wrapped(
      XSLATE_FONT_TILE, 18, 408, gW - 36, 110,
      "COMPLETE QUEST CHAINS TO SUMMON ALL 7 ELDER GODS. EACH SUMMONED GOD UNLOCKS NEW QUEST CARDS FOR YOUR NEXT RUN!",
      1, 0);
}

void drawResourceBar() {
  const int barY = 54;
  const int cellW = (gW - 24) / uh::kResources;
  for (int i = 0; i < uh::kResources; ++i) {
    const int cx = 12 + i * cellW;
    const bool warn = (i == uh::Suspicion && gGame.held[i] >= 5) || (i == uh::Food && gGame.held[i] == 0);
    gfx_fill_rect(cx, barY, cellW - 2, 46, warn ? 1 : 0);
    gfx_rect(cx, barY, cellW - 2, 46, 2, 1);
    char num[12];
    std::snprintf(num, sizeof(num), "%d", static_cast<int>(gGame.held[i]));
    xui_draw_fitted_centered(XSLATE_FONT_TILE, cx + 2, barY + 2, cellW - 6, 18, kResShort[i], warn ? 0 : 1);
    xui_draw_fitted_centered(XSLATE_FONT_UI, cx + 2, barY + 20, cellW - 6, 24, num, warn ? 0 : 1);
  }

  // Punishment odds strip
  const uh::Odds odds = uh::punishmentOdds(gGame);
  int totalHeld = 0;
  for (int i = 0; i < uh::kResources; ++i) totalHeld += gGame.held[i];
  char risk[72];
  if (odds.greed > 0 || odds.police > 0 || odds.desperate > 0) {
    std::snprintf(risk, sizeof(risk), "RISK · GREED %d%%  RAID %d%%  STARVE %d%%",
                  odds.greed, odds.police, odds.desperate);
  } else {
    std::snprintf(risk, sizeof(risk), "HAND: %d/15  DRAW: %d  DISCARD: %d",
                  totalHeld, gGame.draw.size, gGame.discard.size);
  }
  xui_draw_fitted_centered(XSLATE_FONT_TILE, 12, 104, gW - 24, 22, risk, 1);
}

void drawPlaying() {
  gfx_clear(0);
  xui_draw_button(12, 10, 88, 38, "< MENU", 0, XSLATE_FONT_TILE);
  xui_draw_button(gW - 90, 10, 78, 38, "RULES", 0, XSLATE_FONT_TILE);
  char hdr[40];
  std::snprintf(hdr, sizeof(hdr), "TURN %d%s", gGame.turn + 1, gGame.tutorial ? " (TUTORIAL)" : "");
  xui_draw_fitted_centered(XSLATE_FONT_UI, 104, 10, gW - 200, 38, hdr, 1);

  drawResourceBar();

  if (gGame.phase == uh::Phase::Won || gGame.phase == uh::Phase::Lost) {
    const bool won = (gGame.phase == uh::Phase::Won);
    gfx_fill_rect(20, 160, gW - 40, 84, won ? 1 : 0);
    gfx_rect(20, 160, gW - 40, 84, 3, 1);
    xui_draw_fitted_centered(XSLATE_FONT_HUGE, 28, 166, gW - 56, 72, won ? "SUMMONED!" : "CULT FALLEN", won ? 0 : 1);

    char detail[96];
    if (won && gGame.god >= 0 && gGame.god < gCards.godCount()) {
      std::snprintf(detail, sizeof(detail), "YOU SUMMONED %s IN %d TURNS!",
                    gCards.text(gCards.god(gGame.god).name), gGame.turn);
    } else if (gGame.loss == uh::LossReason::Stuck) {
      std::snprintf(detail, sizeof(detail), "NO OPTION COULD BE PAID ON TURN %d.", gGame.turn);
    } else if (gGame.loss == uh::LossReason::NoCards) {
      std::snprintf(detail, sizeof(detail), "THE DECK RAN DRY ON TURN %d.", gGame.turn);
    } else {
      std::snprintf(detail, sizeof(detail), "YOUR CULT COLLAPSED ON TURN %d.", gGame.turn);
    }
    xui_draw_wrapped(XSLATE_FONT_UI, 28, 276, gW - 56, 120, detail, 1, 1);

    const int by = gH - 86, bw = (gW - 42) / 2;
    xui_draw_button(16, by, bw, 58, "NEW RUN", 1, XSLATE_FONT_UI);
    xui_draw_button(26 + bw, by, bw, 58, "MENU", 0, XSLATE_FONT_UI);
    return;
  }

  if (gGame.phase == uh::Phase::Foresight) {
    xui_draw_fitted_centered(XSLATE_FONT_LARGE, 20, 138, gW - 40, 54, "FORESIGHT", 1);
    xui_draw_fitted_centered(XSLATE_FONT_TILE, 20, 194, gW - 40, 26,
                             gGame.mayDiscard ? "TAP UPCOMING CARDS TO DISCARD, THEN CONTINUE"
                                              : "THE NEXT CARDS IN THE DECK:",
                             1);
    int y = 232;
    for (int i = 0; i < gGame.seenCount; ++i) {
      const uh::Card* c = gCards.card(gGame.seen[i]);
      const bool disc = (gGame.discardMask & (1u << i)) != 0;
      char lbl[64];
      std::snprintf(lbl, sizeof(lbl), "%s#%d: %s", disc ? "[DISCARD] " : "", i + 1,
                    c ? gCards.text(c->title) : "UNKNOWN");
      xui_draw_button(20, y, gW - 40, 72, lbl, disc ? 1 : 0, XSLATE_FONT_UI);
      y += 86;
    }
    xui_draw_button(24, gH - 78, gW - 48, 58, "CONTINUE", 1, XSLATE_FONT_UI);
    return;
  }

  // Event card
  const uh::Card* card = gCards.card(gGame.card);
  if (!card) return;

  const int cardY = 132;
  const int cardH = 216;
  gfx_rect(14, cardY, gW - 28, cardH, 3, 1);
  gfx_fill_rect(14, cardY, gW - 28, 44, 1);
  xui_draw_fitted_centered(XSLATE_FONT_UI, 22, cardY + 2, gW - 44, 40, gCards.text(card->title), 0);
  xui_draw_wrapped(XSLATE_FONT_TILE, 24, cardY + 52, gW - 48, cardH - 60, gCards.text(card->flavor), 1, 0);

  // Options (1 to 3)
  const int optTop = cardY + cardH + 14;
  const int availH = gH - optTop - 16;
  const int n = card->optionCount > 0 ? card->optionCount : 1;
  const int optH = (availH - (n - 1) * 10) / n;

  for (int k = 0; k < card->optionCount; ++k) {
    const int oy = optTop + k * (optH + 10);
    const bool locked = (gGame.lockedMask & (1u << k)) != 0;
    const bool ok = !locked && uh::affordable(gGame, gCards, k);

    if (!ok) {
      xui_fill_dither(14, oy, gW - 28, optH, 0);
    } else {
      gfx_fill_rect(14, oy, gW - 28, optH, 0);
    }
    gfx_rect(14, oy, gW - 28, optH, ok ? 3 : 1, 1);

    const int textH = (optH * 58) / 100;
    xui_draw_wrapped(XSLATE_FONT_TILE, 24, oy + 6, gW - 48, textH, gCards.text(card->option[k].text), 1, 0);

    char cg[96];
    if (locked) {
      std::snprintf(cg, sizeof(cg), "LOCKED (ANOTHER OPTION AVAILABLE)");
    } else {
      formatOptionCostGain(k, cg, sizeof(cg));
    }
    gfx_fill_rect(22, oy + optH - 32, gW - 44, 24, ok ? 1 : 0);
    if (!ok) gfx_rect(22, oy + optH - 32, gW - 44, 24, 1, 1);
    xui_draw_fitted_centered(XSLATE_FONT_TILE, 26, oy + optH - 32, gW - 52, 24, cg, ok ? 0 : 1);
  }
}

}  // namespace

extern "C" {

XSLATE_EXPORT(app_init) void app_init(void) {
  gW = gfx_screen_w();
  gH = gfx_screen_h();
  const char* err = nullptr;
  gCardsLoaded = uh::CardsReader::read(gCards, uh::CardsReader::File::Gods, uh::kGodsJson,
                                       sizeof(uh::kGodsJson) - 1, &err) &&
                 uh::CardsReader::read(gCards, uh::CardsReader::File::Cards, uh::kCardsJson,
                                       sizeof(uh::kCardsJson) - 1, &err);
  if (gCardsLoaded) loadState();
  requestDraw(XSLATE_REFRESH_FULL);
}

XSLATE_EXPORT(app_loop) void app_loop(void) {
  if (input_was_pressed(XSLATE_BTN_BACK)) {
    if (gScreen == Screen::Title) {
      sys_leave();
      return;
    } else if (gScreen == Screen::Rules) {
      gScreen = gRulesBack;
      requestDraw(XSLATE_REFRESH_FULL);
    } else {
      saveState();
      gScreen = Screen::Title;
      requestDraw(XSLATE_REFRESH_FULL);
    }
    return;
  }

  int32_t tx = 0, ty = 0;
  if (!input_was_tapped(&tx, &ty) || !gCardsLoaded) return;

  if (gScreen == Screen::Title) {
    const int bx = 48, bw = gW - 96, bh = 54, gap = 14;
    int y = 230;
    const bool canResume = gHasRun && (gGame.phase == uh::Phase::Choosing || gGame.phase == uh::Phase::Foresight);
    if (canResume) {
      if (hit(tx, ty, bx, y, bw, bh)) { gScreen = Screen::Playing; requestDraw(XSLATE_REFRESH_FULL); return; }
      y += bh + gap;
    }
    if (hit(tx, ty, bx, y, bw, bh)) { startNewRun(); return; }
    y += bh + gap;
    if (hit(tx, ty, bx, y, bw, bh)) { gScreen = Screen::Gods; requestDraw(XSLATE_REFRESH_FULL); return; }
    y += bh + gap;
    if (hit(tx, ty, bx, y, bw, bh)) {
      uh::replayTutorial(gProfile);
      startNewRun();
      return;
    }
    y += bh + gap;
    if (hit(tx, ty, bx, y, bw, bh)) { gRulesBack = Screen::Title; gScreen = Screen::Rules; requestDraw(XSLATE_REFRESH_FULL); return; }
  } else if (gScreen == Screen::Gods) {
    if (hit(tx, ty, 14, 14, 96, 40)) { gScreen = Screen::Title; requestDraw(XSLATE_REFRESH_FULL); }
  } else if (gScreen == Screen::Rules) {
    if (hit(tx, ty, 14, 14, 100, 40)) { gScreen = gRulesBack; requestDraw(XSLATE_REFRESH_FULL); }
  } else if (gScreen == Screen::Playing) {
    if (hit(tx, ty, 12, 10, 88, 38)) { saveState(); gScreen = Screen::Title; requestDraw(XSLATE_REFRESH_FULL); return; }
    if (hit(tx, ty, gW - 90, 10, 78, 38)) { gRulesBack = Screen::Playing; gScreen = Screen::Rules; requestDraw(XSLATE_REFRESH_FULL); return; }

    if (gGame.phase == uh::Phase::Won || gGame.phase == uh::Phase::Lost) {
      const int by = gH - 86, bw = (gW - 42) / 2;
      if (hit(tx, ty, 16, by, bw, 58)) { startNewRun(); }
      else if (hit(tx, ty, 26 + bw, by, bw, 58)) { gScreen = Screen::Title; requestDraw(XSLATE_REFRESH_FULL); }
      return;
    }

    if (gGame.phase == uh::Phase::Foresight) {
      if (gGame.mayDiscard) {
        int y = 232;
        for (int i = 0; i < gGame.seenCount; ++i) {
          if (hit(tx, ty, 20, y, gW - 40, 72)) {
            uh::toggleDiscard(gGame, i);
            saveState();
            requestDraw();
            return;
          }
          y += 86;
        }
      }
      if (hit(tx, ty, 24, gH - 78, gW - 48, 58)) {
        uh::endForesight(gGame, gCards, gRng);
        if (gGame.phase == uh::Phase::Won || gGame.phase == uh::Phase::Lost) {
          uh::finish(gProfile, gGame);
          gHasRun = false;
        }
        saveState();
        requestDraw();
      }
      return;
    }

    const uh::Card* card = gCards.card(gGame.card);
    if (!card) return;
    const int optTop = 132 + 216 + 14;
    const int availH = gH - optTop - 16;
    const int n = card->optionCount > 0 ? card->optionCount : 1;
    const int optH = (availH - (n - 1) * 10) / n;

    for (int k = 0; k < card->optionCount; ++k) {
      const int oy = optTop + k * (optH + 10);
      if (hit(tx, ty, 14, oy, gW - 28, optH)) {
        const bool locked = (gGame.lockedMask & (1u << k)) != 0;
        if (locked || !uh::affordable(gGame, gCards, k)) return;
        uh::Counts offer{};
        if (uh::suggest(gGame, gCards, k, offer) && uh::choose(gGame, gCards, k, offer, gRng)) {
          if (gGame.phase == uh::Phase::Won || gGame.phase == uh::Phase::Lost) {
            uh::finish(gProfile, gGame);
            gHasRun = false;
          }
          saveState();
          requestDraw();
        }
        return;
      }
    }
  }
}

XSLATE_EXPORT(app_render) void app_render(void) {
  switch (gScreen) {
    case Screen::Title: drawTitle(); break;
    case Screen::Playing: drawPlaying(); break;
    case Screen::Gods: drawGods(); break;
    case Screen::Rules: drawRules(); break;
  }
  gfx_commit(gRefreshMode);
  gRefreshMode = XSLATE_REFRESH_FAST;
}

XSLATE_EXPORT(app_on_exit) void app_on_exit(void) {
  saveState();
}

}  // extern "C"
