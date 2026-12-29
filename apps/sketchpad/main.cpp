#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "../../sdk/xslate_api.h"
#include "../../sdk/xslate_ui.h"
#include "SketchCore.h"
#include "SketchExample.h"

namespace sk = sketch;

namespace {

enum class Mode : uint8_t { Draw = 0, Gallery = 1 };

constexpr int kMaxSketches = 16;
constexpr int kPerPage = 4;
constexpr size_t kMaxBmpBytes = 64 * 1024;
constexpr uint32_t kIndexMagic = 0x534B5431u;  // "SKT1"

struct SketchIndex {
  uint32_t magic = kIndexMagic;
  uint8_t used[kMaxSketches]{};
  uint8_t lastSlot = 0;
  uint8_t penSize = 1;  // 0=S(1px), 1=M(3px), 2=L(6px)
  uint8_t pad[2]{};
};

int gW = 480, gH = 800;
int gCanvasX = 12, gCanvasY = 64, gCanvasW = 456, gCanvasH = 636;
Mode gMode = Mode::Draw;
int gSlot = 0;
int gGalPage = 0;
bool gEraser = false;
int gPenIdx = 1;
constexpr int kBrushPx[3] = {1, 3, 6};

SketchIndex gIdx{};
sk::Canvas gCanvas;
sk::Canvas gUndo;
bool gHasUndo = false;
bool gDirty = false;
bool gDrawingStroke = false;
int gStrokeLastX = -1, gStrokeLastY = -1;
int32_t gLastStrokeCommitMs = 0;
int gRefreshMode = XSLATE_REFRESH_FULL;

uint8_t gBmpBuf[kMaxBmpBytes];
sk::Canvas gThumb;

void requestDraw(int mode = XSLATE_REFRESH_FAST) {
  if (mode > gRefreshMode) gRefreshMode = mode;
  sys_request_update();
}

void slotFile(int slot, char out[24]) {
  std::snprintf(out, 24, "sketch_%02d.bmp", slot);
}

void saveIndex() {
  gIdx.magic = kIndexMagic;
  gIdx.lastSlot = static_cast<uint8_t>(gSlot);
  gIdx.penSize = static_cast<uint8_t>(gPenIdx);
  fs_write("index.bin", &gIdx, static_cast<int32_t>(sizeof(gIdx)));
}

void loadIndex() {
  SketchIndex tmp{};
  if (fs_read("index.bin", &tmp, static_cast<int32_t>(sizeof(tmp))) == static_cast<int32_t>(sizeof(tmp)) &&
      tmp.magic == kIndexMagic) {
    gIdx = tmp;
    gSlot = gIdx.lastSlot % kMaxSketches;
    gPenIdx = gIdx.penSize % 3;
  }
}

void saveSketch(int slot) {
  if (!gCanvas.valid() || slot < 0 || slot >= kMaxSketches) return;
  uint8_t hdr[sk::kBmpHeaderSize];
  const size_t stride = sk::bmpRowStride(gCanvas.width());
  const size_t total = sk::kBmpHeaderSize + stride * static_cast<size_t>(gCanvas.height());
  if (total > sizeof(gBmpBuf)) return;
  sk::buildBmpHeader(gCanvas.width(), gCanvas.height(), hdr);
  std::memcpy(gBmpBuf, hdr, sk::kBmpHeaderSize);
  const size_t srcStride = static_cast<size_t>(gCanvas.rowBytes());
  for (int y = 0; y < gCanvas.height(); ++y) {
    const int srcRow = gCanvas.height() - 1 - y;
    uint8_t* dst = gBmpBuf + sk::kBmpHeaderSize + static_cast<size_t>(y) * stride;
    std::memcpy(dst, gCanvas.data() + static_cast<size_t>(srcRow) * srcStride, srcStride);
    if (stride > srcStride) std::memset(dst + srcStride, 0xFF, stride - srcStride);
  }
  char name[24];
  slotFile(slot, name);
  if (fs_write(name, gBmpBuf, static_cast<int32_t>(total))) {
    gIdx.used[slot] = gCanvas.isBlank() ? 0 : 1;
    saveIndex();
    gDirty = false;
  }
}

void loadSketch(int slot) {
  gSlot = slot;
  gHasUndo = false;
  gDirty = false;
  gCanvas.clear();
  char name[24];
  slotFile(slot, name);
  const int32_t n = fs_read(name, gBmpBuf, static_cast<int32_t>(sizeof(gBmpBuf)));
  if (n > 54) {
    sk::decodeBmp1Bit(gBmpBuf, static_cast<size_t>(n), gCanvas);
  }
  saveIndex();
}

void snapshotUndo() {
  if (!gUndo.valid() || !gCanvas.valid()) return;
  std::memcpy(gUndo.data(), gCanvas.data(), gCanvas.sizeBytes());
  gHasUndo = true;
}

void doUndo() {
  if (!gHasUndo || !gUndo.valid() || !gCanvas.valid()) return;
  std::memcpy(gCanvas.data(), gUndo.data(), gCanvas.sizeBytes());
  gHasUndo = false;
  gDirty = true;
  requestDraw(XSLATE_REFRESH_HALF);
}

bool hit(int x, int y, int rx, int ry, int rw, int rh) {
  return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

void stampStroke(int x0, int y0, int x1, int y1) {
  const int r = kBrushPx[gPenIdx];
  const bool ink = !gEraser;
  gCanvas.drawSegment(x0, y0, x1, y1, r, ink);
  gDirty = true;
}

void drawToolbar() {
  const int barY = gH - 76;
  gfx_fill_rect(0, barY - 2, gW, 2, 1);
  const int cols = 6;
  const int gap = 6;
  const int bw = (gW - 16 - gap * (cols - 1)) / cols;
  const int bh = 58;
  const int by = barY + 9;
  int x = 8;

  xui_draw_button(x, by, bw, bh, "PEN", !gEraser, XSLATE_FONT_TILE); x += bw + gap;
  xui_draw_button(x, by, bw, bh, "ERASE", gEraser, XSLATE_FONT_TILE); x += bw + gap;
  const char* szLbl = (gPenIdx == 0) ? "S" : (gPenIdx == 1) ? "M" : "L";
  xui_draw_button(x, by, bw, bh, szLbl, 0, XSLATE_FONT_UI); x += bw + gap;
  xui_draw_button(x, by, bw, bh, "UNDO", 0, XSLATE_FONT_TILE); x += bw + gap;
  xui_draw_button(x, by, bw, bh, "CLEAR", 0, XSLATE_FONT_TILE); x += bw + gap;
  xui_draw_button(x, by, bw, bh, "SAVE", gDirty ? 1 : 0, XSLATE_FONT_TILE);
}

void drawEditor() {
  gfx_clear(0);
  // Top chrome bar
  xui_draw_button(10, 10, 88, 40, "< ALL", 0, XSLATE_FONT_TILE);
  char title[32];
  std::snprintf(title, sizeof(title), "SKETCH %02d%s", gSlot + 1, gDirty ? " *" : "");
  xui_draw_fitted_centered(XSLATE_FONT_UI, 106, 10, gW - 212, 40, title, 1);
  xui_draw_button(gW - 98, 10, 88, 40, "NEW", 0, XSLATE_FONT_TILE);

  // Canvas border + fast 1bpp blit
  gfx_rect(gCanvasX - 2, gCanvasY - 2, gCanvasW + 4, gCanvasH + 4, 2, 1);
  // Canvas encodes 1=white, 0=black ink: fill black then blit white bits.
  gfx_fill_rect(gCanvasX, gCanvasY, gCanvasW, gCanvasH, 1);
  gfx_blit_1bpp(gCanvas.data(), gCanvasW, gCanvasH, gCanvasX, gCanvasY, 0);

  drawToolbar();
}

void drawGallery() {
  gfx_clear(0);
  xui_draw_button(10, 10, 88, 40, "< EXIT", 0, XSLATE_FONT_TILE);
  const int pages = (kMaxSketches + kPerPage - 1) / kPerPage;
  char hdr[40];
  std::snprintf(hdr, sizeof(hdr), "SKETCHES (%d/%d)", gGalPage + 1, pages);
  xui_draw_fitted_centered(XSLATE_FONT_UI, 106, 10, gW - 212, 40, hdr, 1);
  xui_draw_button(gW - 98, 10, 88, 40, "EDIT", 1, XSLATE_FONT_TILE);
  gfx_fill_rect(10, 58, gW - 20, 2, 1);

  const int gap = 14;
  const int cardW = (gW - 24 - gap) / 2;
  const int cardH = (gH - 152 - gap) / 2;
  for (int i = 0; i < kPerPage; ++i) {
    const int slot = gGalPage * kPerPage + i;
    if (slot >= kMaxSketches) break;
    const int col = i % 2;
    const int row = i / 2;
    const int cx = 12 + col * (cardW + gap);
    const int cy = 68 + row * (cardH + gap);
    gfx_rect(cx, cy, cardW, cardH, slot == gSlot ? 3 : 2, 1);

    const int tw = cardW - 16;
    const int th = cardH - 46;
    if (gIdx.used[slot]) {
      char name[24];
      slotFile(slot, name);
      const int32_t n = fs_read(name, gBmpBuf, static_cast<int32_t>(sizeof(gBmpBuf)));
      if (n > 54 && gThumb.init(tw, th) && sk::downsampleBmpToCanvas(gBmpBuf, static_cast<size_t>(n), gThumb)) {
        gfx_fill_rect(cx + 8, cy + 8, tw, th, 1);
        gfx_blit_1bpp(gThumb.data(), tw, th, cx + 8, cy + 8, 0);
      }
    } else {
      xui_draw_fitted_centered(XSLATE_FONT_TILE, cx + 8, cy + 8, tw, th, "(EMPTY)", 1);
    }

    char lbl[24];
    std::snprintf(lbl, sizeof(lbl), "#%02d", slot + 1);
    xui_draw_fitted_centered(XSLATE_FONT_TILE, cx + 8, cy + cardH - 34, cardW - 16, 26, lbl, 1);
  }

  const int ny = gH - 66;
  const int nw = (gW - 36) / 2;
  xui_draw_button(12, ny, nw, 52, "< PREV", 0, XSLATE_FONT_UI);
  xui_draw_button(24 + nw, ny, nw, 52, "NEXT >", 0, XSLATE_FONT_UI);
}

void handleEditorTap(int tx, int ty) {
  if (hit(tx, ty, 10, 10, 88, 40)) {
    if (gDirty) saveSketch(gSlot);
    gMode = Mode::Gallery;
    requestDraw(XSLATE_REFRESH_FULL);
    return;
  }
  if (hit(tx, ty, gW - 98, 10, 88, 40)) {
    if (gDirty) saveSketch(gSlot);
    int next = -1;
    for (int i = 0; i < kMaxSketches; ++i) {
      if (!gIdx.used[i]) { next = i; break; }
    }
    if (next < 0) next = (gSlot + 1) % kMaxSketches;
    loadSketch(next);
    requestDraw(XSLATE_REFRESH_FULL);
    return;
  }
  const int barY = gH - 76;
  if (ty >= barY) {
    const int cols = 6, gap = 6;
    const int bw = (gW - 16 - gap * (cols - 1)) / cols;
    const int idx = (tx - 8) / (bw + gap);
    if (idx == 0) { gEraser = false; requestDraw(); }
    else if (idx == 1) { gEraser = true; requestDraw(); }
    else if (idx == 2) { gPenIdx = (gPenIdx + 1) % 3; saveIndex(); requestDraw(); }
    else if (idx == 3) { doUndo(); }
    else if (idx == 4) { snapshotUndo(); gCanvas.clear(); gDirty = true; requestDraw(XSLATE_REFRESH_HALF); }
    else if (idx == 5) { saveSketch(gSlot); requestDraw(XSLATE_REFRESH_HALF); }
  }
}

void handleGalleryTap(int tx, int ty) {
  if (hit(tx, ty, 10, 10, 88, 40)) { sys_leave(); return; }
  if (hit(tx, ty, gW - 98, 10, 88, 40)) { gMode = Mode::Draw; requestDraw(XSLATE_REFRESH_FULL); return; }

  const int gap = 14;
  const int cardW = (gW - 24 - gap) / 2;
  const int cardH = (gH - 152 - gap) / 2;
  for (int i = 0; i < kPerPage; ++i) {
    const int slot = gGalPage * kPerPage + i;
    if (slot >= kMaxSketches) break;
    const int col = i % 2, row = i / 2;
    const int cx = 12 + col * (cardW + gap);
    const int cy = 68 + row * (cardH + gap);
    if (hit(tx, ty, cx, cy, cardW, cardH)) {
      loadSketch(slot);
      gMode = Mode::Draw;
      requestDraw(XSLATE_REFRESH_FULL);
      return;
    }
  }
  const int ny = gH - 66, nw = (gW - 36) / 2;
  const int pages = (kMaxSketches + kPerPage - 1) / kPerPage;
  if (hit(tx, ty, 12, ny, nw, 52) && gGalPage > 0) { --gGalPage; requestDraw(XSLATE_REFRESH_FULL); }
  else if (hit(tx, ty, 24 + nw, ny, nw, 52) && gGalPage + 1 < pages) { ++gGalPage; requestDraw(XSLATE_REFRESH_FULL); }
}

}  // namespace

extern "C" {

XSLATE_EXPORT(app_init) void app_init(void) {
  gW = gfx_screen_w();
  gH = gfx_screen_h();
  gCanvasX = 12;
  gCanvasY = 64;
  gCanvasW = ((gW - 24) / 8) * 8;
  gCanvasH = gH - 64 - 88;
  gCanvas.init(gCanvasW, gCanvasH);
  gUndo.init(gCanvasW, gCanvasH);
  loadIndex();

  // Seed starter example on very first launch.
  bool anyUsed = false;
  for (int i = 0; i < kMaxSketches; ++i) anyUsed |= (gIdx.used[i] != 0);
  if (!anyUsed) {
    sk::decodePackBitsIntoCanvas(sk::kExampleSketchRle, sk::kExampleSketchRleSize, sk::kExampleWidth,
                                 sk::kExampleHeight, gCanvas);
    saveSketch(0);
    gSlot = 0;
  } else {
    loadSketch(gSlot);
  }
  requestDraw(XSLATE_REFRESH_FULL);
}

XSLATE_EXPORT(app_loop) void app_loop(void) {
  // Drain lock-free touch sample stream captured outside RenderLock BEFORE
  // checking Back so a stroke near the left edge cannot abort drawing early.
  int32_t sx = 0, sy = 0, sf = 0;
  bool canvasChanged = false;
  bool sawCanvasTouch = false;
  bool hadStrokeEnd = false;
  while (input_pop_touch_sample(&sx, &sy, &sf)) {
    if (gMode != Mode::Draw) continue;
    const bool inCanvas = hit(sx, sy, gCanvasX, gCanvasY, gCanvasW, gCanvasH);
    const int cx = sx - gCanvasX;
    const int cy = sy - gCanvasY;
    if (sf & 1) {  // down
      if (inCanvas) {
        snapshotUndo();
        gDrawingStroke = true;
        sawCanvasTouch = true;
        gStrokeLastX = cx;
        gStrokeLastY = cy;
        stampStroke(cx, cy, cx, cy);
        canvasChanged = true;
      } else {
        handleEditorTap(sx, sy);
      }
    } else if ((sf & 2) && gDrawingStroke) {  // move
      sawCanvasTouch = true;
      const int clampedX = cx < 0 ? 0 : (cx >= gCanvasW ? gCanvasW - 1 : cx);
      const int clampedY = cy < 0 ? 0 : (cy >= gCanvasH ? gCanvasH - 1 : cy);
      stampStroke(gStrokeLastX, gStrokeLastY, clampedX, clampedY);
      gStrokeLastX = clampedX;
      gStrokeLastY = clampedY;
      canvasChanged = true;
    } else if (sf & 4) {  // up
      if (gDrawingStroke) {
        sawCanvasTouch = true;
        hadStrokeEnd = true;
      }
      gDrawingStroke = false;
      gStrokeLastX = -1;
      gStrokeLastY = -1;
    }
  }

  if (canvasChanged || hadStrokeEnd) {
    const int32_t now = sys_millis();
    if (!gDrawingStroke || now - gLastStrokeCommitMs >= 120) {
      gLastStrokeCommitMs = now;
      requestDraw(XSLATE_REFRESH_FAST);
    }
  }

  if (input_was_pressed(XSLATE_BTN_BACK)) {
    if (sawCanvasTouch || gDrawingStroke) {
      return;  // Suppress left-edge Back swipe synthesized from a canvas stroke.
    }
    if (gMode == Mode::Draw) {
      if (gDirty) saveSketch(gSlot);
      gMode = Mode::Gallery;
      requestDraw(XSLATE_REFRESH_FULL);
    } else {
      sys_leave();
    }
    return;
  }

  if (gMode == Mode::Gallery) {
    int32_t tx = 0, ty = 0;
    if (input_was_tapped(&tx, &ty)) {
      handleGalleryTap(tx, ty);
    }
  }
}

XSLATE_EXPORT(app_render) void app_render(void) {
  if (gMode == Mode::Draw) drawEditor();
  else drawGallery();
  gfx_commit(gRefreshMode);
  gRefreshMode = XSLATE_REFRESH_FAST;
}

XSLATE_EXPORT(app_on_exit) void app_on_exit(void) {
  if (gDirty) saveSketch(gSlot);
}

}  // extern "C"
