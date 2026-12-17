#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_fmt.h"

namespace {

struct Question {
  const char* cat;
  const char* line1;
  const char* line2;
  const char* opts[4];
  uint8_t ans;
};

static const Question kQuestions[] = {
    {"SCIENCE", "WHICH PLANET HAS THE", "MOST MOONS?", {"JUPITER", "SATURN", "URANUS", "NEPTUNE"}, 1},
    {"SCIENCE", "CHEMICAL SYMBOL FOR", "GOLD IS?", {"GD", "GO", "AU", "AG"}, 2},
    {"SCIENCE", "SPEED OF LIGHT IN", "VACUUM (KM/S)?", {"150,000", "300,000", "450,000", "600,000"}, 1},
    {"SCIENCE", "POWERHOUSE OF THE", "EUKARYOTIC CELL?", {"NUCLEUS", "RIBOSOME", "MITOCHONDRIA", "GOLGI"}, 2},
    {"SCIENCE", "MOST ABUNDANT GAS IN", "EARTH'S ATMOSPHERE?", {"OXYGEN", "ARGON", "CO2", "NITROGEN"}, 3},
    {"SCIENCE", "WHAT IS THE HARDEST", "NATURAL MINERAL?", {"QUARTZ", "DIAMOND", "CORUNDUM", "TOPAZ"}, 1},
    {"HISTORY", "YEAR THE FIRST MOON", "LANDING OCCURRED?", {"1965", "1967", "1969", "1971"}, 2},
    {"HISTORY", "ANCIENT CITY BURIED", "BY MOUNT VESUVIUS?", {"SPARTA", "POMPEII", "CARTHAGE", "TROY"}, 1},
    {"HISTORY", "MAGNA CARTA WAS", "SIGNED IN WHICH YEAR?", {"1066", "1215", "1492", "1776"}, 1},
    {"HISTORY", "WHO INVENTED THE", "PRINTING PRESS?", {"GUTENBERG", "GALILEO", "DA VINCI", "NEWTON"}, 0},
    {"HISTORY", "WHICH EMPIRE BUILT", "MACHU PICCHU?", {"AZTEC", "MAYA", "INCA", "OLMEC"}, 2},
    {"HISTORY", "FALL OF THE BERLIN", "WALL TOOK PLACE IN?", {"1985", "1987", "1989", "1991"}, 2},
    {"GEOGRAPHY", "LONGEST RIVER IN", "SOUTH AMERICA?", {"PARANA", "ORINOCO", "AMAZON", "SAO FRANCISCO"}, 2},
    {"GEOGRAPHY", "CAPITAL CITY OF", "AUSTRALIA?", {"SYDNEY", "MELBOURNE", "CANBERRA", "PERTH"}, 2},
    {"GEOGRAPHY", "SMALLEST COUNTRY IN", "THE WORLD BY AREA?", {"MONACO", "NAURU", "SAN MARINO", "VATICAN CITY"}, 3},
    {"GEOGRAPHY", "WHICH DESERT COVERS", "MOST OF NORTH AFRICA?", {"GOBI", "SAHARA", "KALAHARI", "ATACAMA"}, 1},
    {"GEOGRAPHY", "STRAIT SEPARATING", "SPAIN AND MOROCCO?", {"HORMUZ", "MALACCA", "GIBRALTAR", "BOSPORUS"}, 2},
    {"GEOGRAPHY", "HIGHEST MOUNTAIN IN", "AFRICA?", {"KENYA", "ATLAS", "KILIMANJARO", "MERU"}, 2},
    {"LITERATURE", "AUTHOR OF THE NOVEL", "1984?", {"HUXLEY", "ORWELL", "BRADBURY", "WELLS"}, 1},
    {"LITERATURE", "WHO WROTE PRIDE", "AND PREJUDICE?", {"BRONTE", "SHELLEY", "AUSTEN", "ELIOT"}, 2},
    {"LITERATURE", "CAPTAIN AHAB HUNTS", "WHICH CREATURE?", {"KRAKEN", "MOBY DICK", "NESSIE", "LEVIATHAN"}, 1},
    {"LITERATURE", "HOMER'S EPIC ABOUT", "ODYSSEUS RETURNING?", {"ILIAD", "AENEID", "ODYSSEY", "THEOGONY"}, 2},
    {"LITERATURE", "DETECTIVE CREATED BY", "ARTHUR CONAN DOYLE?", {"POIROT", "MARPLE", "HOLMES", "DUPIN"}, 2},
    {"LITERATURE", "AUTHOR OF DUNE", "(1965)?", {"ASIMOV", "HERBERT", "CLARKE", "HEINLEIN"}, 1},
    {"TECH", "WHO CREATED THE", "LINUX KERNEL?", {"STALLMAN", "TORVALDS", "RITCHIE", "THOMPSON"}, 1},
    {"TECH", "BITS IN ONE", "STANDARD BYTE?", {"4", "8", "16", "32"}, 1},
    {"TECH", "HTTP STATUS CODE", "FOR NOT FOUND?", {"200", "301", "403", "404"}, 3},
    {"TECH", "FIRST PROGRAMMER IN", "HISTORY (1843)?", {"TURING", "LOVELACE", "HOPPER", "BABBAGE"}, 1},
    {"TECH", "PROTOCOL USED FOR", "SECURE WEB BROWSING?", {"FTP", "SSH", "HTTPS", "SMTP"}, 2},
    {"TECH", "YEAR THE FIRST", "IPHONE LAUNCHED?", {"2005", "2006", "2007", "2008"}, 2},
    {"ARTS", "WHO PAINTED THE", "STARRY NIGHT?", {"MONET", "VAN GOGH", "PICASSO", "REMBRANDT"}, 1},
    {"ARTS", "COMPOSER OF THE", "NINTH SYMPHONY?", {"MOZART", "BACH", "BEETHOVEN", "CHOPIN"}, 2},
    {"ARTS", "LOUVRE MUSEUM IS", "LOCATED IN?", {"ROME", "LONDON", "MADRID", "PARIS"}, 3},
    {"ARTS", "HOW MANY KEYS ON A", "STANDARD PIANO?", {"76", "84", "88", "92"}, 2},
    {"ARTS", "SCULPTOR OF THE", "MARBLE DAVID?", {"DONATELLO", "BERNINI", "RODIN", "MICHELANGELO"}, 3},
    {"ARTS", "JAPANESE ART OF", "PAPER FOLDING?", {"IKEBANA", "ORIGAMI", "BONSAI", "KINTSUGI"}, 1},
};

static constexpr int kNumQ = (int)(sizeof(kQuestions) / sizeof(kQuestions[0]));

struct SaveData {
  uint32_t magic;
  uint32_t bestStreak;
  uint32_t totalCorrect;
  uint32_t totalAnswered;
};

static uint32_t gRng = 0x54524956u;
static inline uint32_t rngNext() {
  uint32_t x = gRng;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  gRng = x ? x : 0x33445566u;
  return gRng;
}

static uint8_t gOrder[kNumQ];
static int gPos = 0;
static int gChosen = -1;
static int gStreak = 0;
static int gCursor = 0;
static SaveData gSave = {0x54524956u, 0, 0, 0};

static void saveStats() { fs_write("stats.bin", &gSave, (int32_t)sizeof(gSave)); }

static void loadStats() {
  SaveData tmp;
  if (fs_read("stats.bin", &tmp, (int32_t)sizeof(tmp)) == (int32_t)sizeof(tmp) && tmp.magic == 0x54524956u) {
    gSave = tmp;
  }
}

static void shuffleDeck() {
  for (int i = 0; i < kNumQ; ++i) gOrder[i] = (uint8_t)i;
  for (int i = kNumQ - 1; i > 0; --i) {
    int j = (int)(rngNext() % (uint32_t)(i + 1));
    uint8_t t = gOrder[i];
    gOrder[i] = gOrder[j];
    gOrder[j] = t;
  }
  gPos = 0;
}

static void nextQuestion() {
  gPos++;
  if (gPos >= kNumQ) shuffleDeck();
  gChosen = -1;
  gCursor = 0;
}

static void answer(int idx) {
  if (gChosen >= 0) {
    nextQuestion();
    return;
  }
  gChosen = idx;
  gSave.totalAnswered++;
  if (idx == kQuestions[gOrder[gPos]].ans) {
    gStreak++;
    gSave.totalCorrect++;
    if ((uint32_t)gStreak > gSave.bestStreak) gSave.bestStreak = (uint32_t)gStreak;
  } else {
    gStreak = 0;
  }
  saveStats();
}

static void drawButton(int32_t x, int32_t y, int32_t w, int32_t h, const char* label, bool inv, int32_t font = XSLATE_FONT_UI) {
  if (inv) {
    gfx_fill_rect(x, y, w, h, 1);
  } else {
    gfx_fill_rect(x, y, w, h, 0);
    gfx_rect(x, y, w, h, 2, 1);
  }
  int32_t tw = gfx_text_w(font, label);
  gfx_draw_caps_centered(font, x + (w - tw) / 2, y, h, label, inv ? 0 : 1);
}

struct Geom {
  int32_t sw, sh, margin, bodyTop, fullW;
  int32_t optTop, optH, optGap;
  int32_t btnY, btnH, btnW;
};

static Geom computeGeom() {
  Geom g;
  g.sw = gfx_screen_w();
  g.sh = gfx_screen_h();
  g.margin = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_MARGIN);
  g.bodyTop = gfx_font_metric(XSLATE_FONT_UI, XSLATE_METRIC_BODY_TOP);
  g.fullW = g.sw - 2 * g.margin;
  g.btnH = 52;
  g.btnY = g.sh - g.margin - g.btnH;
  g.btnW = (g.fullW - 10) / 2;
  g.optTop = g.bodyTop + 216;
  g.optH = 68;
  g.optGap = 14;
  return g;
}

}  // namespace

extern "C" {

XSLATE_EXPORT(app_init) void app_init(void) {
  gRng = (uint32_t)sys_seed() ^ 0x54524956u;
  if (gRng == 0) gRng = 0x90807060u;
  loadStats();
  shuffleDeck();
  gChosen = -1;
}

XSLATE_EXPORT(app_loop) void app_loop(void) {
  if (input_was_pressed(XSLATE_BTN_BACK)) {
    sys_leave();
    return;
  }

  bool dirty = false;
  if (input_was_pressed(XSLATE_BTN_UP)) {
    gCursor = (gCursor + 3) % 4;
    dirty = true;
  }
  if (input_was_pressed(XSLATE_BTN_DOWN)) {
    gCursor = (gCursor + 1) % 4;
    dirty = true;
  }
  if (input_was_pressed(XSLATE_BTN_CONFIRM)) {
    answer(gCursor);
    dirty = true;
  }

  int32_t tx = 0, ty = 0;
  if (input_was_touch_down(&tx, &ty)) {
    Geom gm = computeGeom();
    if (ty >= gm.btnY && ty <= gm.btnY + gm.btnH) {
      if (tx >= gm.margin && tx < gm.margin + gm.btnW) {
        nextQuestion();
        dirty = true;
      } else if (tx >= gm.margin + gm.btnW + 10 && tx < gm.margin + gm.fullW) {
        sys_leave();
        return;
      }
    } else if (gChosen >= 0) {
      nextQuestion();
      dirty = true;
    } else {
      for (int i = 0; i < 4; ++i) {
        int32_t oy = gm.optTop + i * (gm.optH + gm.optGap);
        if (tx >= gm.margin && tx < gm.margin + gm.fullW && ty >= oy && ty < oy + gm.optH) {
          gCursor = i;
          answer(i);
          dirty = true;
          break;
        }
      }
    }
  }

  if (dirty) sys_request_update();
}

XSLATE_EXPORT(app_render) void app_render(void) {
  Geom gm = computeGeom();
  const Question& q = kQuestions[gOrder[gPos]];
  gfx_clear(0);
  gfx_header_band("TRIVIA");

  // Stats strip
  char st[80];
  size_t p = 0;
  p = x_append_str(st, p, sizeof(st), "STREAK:");
  p = x_append_int(st, p, sizeof(st), gStreak, 0);
  p = x_append_str(st, p, sizeof(st), "  BEST:");
  p = x_append_int(st, p, sizeof(st), (int32_t)gSave.bestStreak, 0);
  p = x_append_str(st, p, sizeof(st), "  SCORE:");
  p = x_append_int(st, p, sizeof(st), (int32_t)gSave.totalCorrect, 0);
  p = x_append_str(st, p, sizeof(st), "/");
  p = x_append_int(st, p, sizeof(st), (int32_t)gSave.totalAnswered, 0);
  int32_t sw = gfx_text_w(XSLATE_FONT_TILE, st);
  gfx_draw_caps_centered(XSLATE_FONT_TILE, (gm.sw - sw) / 2, gm.bodyTop + 6, 24, st, 1);

  // Question card
  gfx_rect(gm.margin, gm.bodyTop + 40, gm.fullW, 152, 3, 1);
  gfx_fill_rect(gm.margin, gm.bodyTop + 40, gm.fullW, 34, 1);
  int32_t cw = gfx_text_w(XSLATE_FONT_TILE, q.cat);
  gfx_draw_caps_centered(XSLATE_FONT_TILE, gm.margin + (gm.fullW - cw) / 2, gm.bodyTop + 40, 34, q.cat, 0);

  int32_t l1w = gfx_text_w(XSLATE_FONT_UI, q.line1);
  gfx_draw_caps_centered(XSLATE_FONT_UI, gm.margin + (gm.fullW - l1w) / 2, gm.bodyTop + 90, 34, q.line1, 1);
  int32_t l2w = gfx_text_w(XSLATE_FONT_UI, q.line2);
  gfx_draw_caps_centered(XSLATE_FONT_UI, gm.margin + (gm.fullW - l2w) / 2, gm.bodyTop + 132, 34, q.line2, 1);

  // 4 Options
  for (int i = 0; i < 4; ++i) {
    int32_t oy = gm.optTop + i * (gm.optH + gm.optGap);
    char lbl[48];
    size_t lp = 0;
    char prefix[4] = {(char)('A' + i), '.', ' ', '\0'};
    lp = x_append_str(lbl, lp, sizeof(lbl), prefix);
    lp = x_append_str(lbl, lp, sizeof(lbl), q.opts[i]);
    if (gChosen >= 0 && i == q.ans) lp = x_append_str(lbl, lp, sizeof(lbl), "  [OK]");
    if (gChosen == i && i != q.ans) lp = x_append_str(lbl, lp, sizeof(lbl), "  [X]");

    bool inv = (gChosen >= 0) ? (i == q.ans) : (i == gCursor);
    drawButton(gm.margin, oy, gm.fullW, gm.optH, lbl, inv);
  }

  // Feedback line
  if (gChosen >= 0) {
    const char* fb = (gChosen == q.ans) ? "CORRECT! TAP FOR NEXT" : "WRONG! TAP FOR NEXT";
    int32_t fw = gfx_text_w(XSLATE_FONT_UI, fb);
    gfx_draw_caps_centered(XSLATE_FONT_UI, (gm.sw - fw) / 2, gm.btnY - 40, 28, fb, 1);
  }

  drawButton(gm.margin, gm.btnY, gm.btnW, gm.btnH, gChosen >= 0 ? "NEXT" : "SKIP", gChosen >= 0, XSLATE_FONT_TILE);
  drawButton(gm.margin + gm.btnW + 10, gm.btnY, gm.btnW, gm.btnH, "EXIT", false, XSLATE_FONT_TILE);

  gfx_commit(XSLATE_REFRESH_FAST);
}

XSLATE_EXPORT(app_on_exit) void app_on_exit(void) { saveStats(); }

}  // extern "C"
