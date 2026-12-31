#pragma once

// The screens that show things: the month, the upcoming list, a day, an event or a
// task, the to-do lists, search and settings. Drawing registers hit rectangles;
// dbroute.h turns the taps into changes.

#include "dbdata.h"

namespace app {

// The "select several" symbol on the header band: two ticked lines, in white.
inline void selectIcon(const int x, const int y) {
  for (int r = 0; r < 3; ++r) {
    const int yy = y + r * 15;
    gfx_rounded_rect(x, yy, 13, 13, 2, 2, 0);
    if (r < 2) tick(x, yy, 13, false);
    gfx_fill_rect(x + 20, yy + 5, 28, 3, 0);
  }
}

// ---- rows ---------------------------------------------------------------------------------

struct Row {
  uint8_t kind = 0;  // 0 heading, 1 event, 2 task
  int idx = 0;       // index into S.events / S.tasks
  cal::Day day = 0;  // the day it is shown under
  cal::Day oStart = 0, oEnd = 0;
  int h = 56;
  std::string label;  // a heading's text
};

inline std::vector<Row> g_rows;

constexpr int kHeadH = 36;
constexpr int kRowH = 58;

// Opens an event from a hit value: the event index and the day it was shown on.
inline int32_t evValue(const int idx, const cal::Day day) { return (idx << 17) | (day & 0x1FFFF); }

inline void addDayRows(const cal::Day day, const bool withHead, std::vector<Row>& out, const int rowH = kRowH) {
  std::vector<cal::Occurrence> occ;
  cal::occurrencesOn(S.events, day, occ);
  std::vector<size_t> due;
  cal::tasksDueOn(S.tasks, day, due);
  if (withHead && (!occ.empty() || !due.empty())) {
    Row h;
    h.kind = 0;
    h.day = day;
    h.h = kHeadH;
    h.label = day == S.today ? "Today  " + niceDay(day) : (day == S.today + 1 ? "Tomorrow  " + niceDay(day) : niceDay(day));
    out.push_back(h);
  }
  for (const cal::Occurrence& o : occ) {
    Row r;
    r.kind = 1;
    r.idx = static_cast<int>(o.event);
    r.day = day;
    r.oStart = o.start;
    r.oEnd = o.end;
    r.h = rowH;
    out.push_back(r);
  }
  for (const size_t i : due) {
    Row r;
    r.kind = 2;
    r.idx = static_cast<int>(i);
    r.day = day;
    r.h = rowH;
    out.push_back(r);
  }
}

inline std::string eventSub(const cal::Event& e, const Row& r) {
  std::string s;
  const auto add = [&s](const std::string& part) {
    if (part.empty()) return;
    if (!s.empty()) s += "   ";
    s += part;
  };
  add(show(e.location));
  if (r.oEnd > r.oStart) add(cal::formatSpan(r.oStart, r.oEnd));
  if (e.repeat != cal::Repeat::None) add(repeatLabel(e.repeat, e.every, e.dates.size()));
  return s;
}

inline std::string taskSub(const cal::Task& t, const bool withList) {
  std::string s;
  const auto add = [&s](const std::string& part) {
    if (part.empty()) return;
    if (!s.empty()) s += "   ";
    s += part;
  };
  if (t.done) {
    add("done " + niceDay(t.doneOn, false) + (t.doneMin >= 0 ? " " + clockText(t.doneMin) : std::string()));
  } else if (t.hasDue) {
    add(cal::isOverdue(t, S.today) ? "overdue " + niceDay(t.due) : "due " + niceDay(t.due));
  }
  if (withList) add(show(listName(t.list)));
  if (t.repeat != cal::Repeat::None) add(repeatLabel(t.repeat, t.every, t.dates.size()));
  return s;
}

// `pick`: -1 normal row; 0, 1 (this showing) or 2 (every repeat) draws a small tick box for Send multiple.
inline void drawEventRow(const Row& r, const int x0, const int y, const int w0, const int h, const bool opensDay = false, const int pick = -1, const Act pickAct = Act::MultiEv) {
  if (r.idx < 0 || static_cast<size_t>(r.idx) >= S.events.size()) return;
  const cal::Event& e = S.events[static_cast<size_t>(r.idx)];
  int x = x0, w = w0;
  if (pick >= 0) {
    checkBox(x0 + 6, y + (h - 24) / 2, 24, pick > 0);
    x += 36;
    w -= 36;
  }
  const int tc = S.clock12 ? 84 : 66;
  const std::string when = e.allDay ? std::string("All day") : (r.oStart < r.day ? std::string("cont.") : clockText(e.startMin));
  const bool two = h >= 52;
  text(kT, x + 2, y, tc, two ? h - 2 : h, when, 0);
  const int tx = x + tc + 6;
  const std::string pickTag = pick > 0 && e.repeat != cal::Repeat::None ? (pick == 2 ? "all" : "this") : "";
  const std::string tag = pickTag.empty() ? tagOf(e.from) : pickTag;
  const int tagW = tag.empty() ? 0 : tw(kT, tag) + 8;
  const int room = w - tc - 6 - tagW;
  if (two) {
    text(kU, tx, y + 2, room, 30, show(e.title), 0);
    std::string sub = eventSub(e, r);
    if (!sub.empty()) text(kT, tx, y + 32, w - tc - 6, 20, sub, 0);
  } else {
    text(kU, tx, y, room, h, show(e.title), 0);
  }
  if (!tag.empty()) text(kT, x + w - tagW + 4, y + (two ? 2 : 0), tagW, two ? 30 : h, tag, 2);
  if (pick >= 0) {
    addHit(x0, y, w0, h, pickAct, pickAct == Act::MultiEv ? evValue(r.idx, r.oStart) : r.idx);
  } else if (opensDay) {
    addHit(x, y, w, h, Act::OpenDay, r.day);
  } else {
    addHit(x, y, w, h, Act::OpenEvent, evValue(r.idx, r.day));
  }
}

inline void drawTaskRow(const Row& r, const int x, const int y, const int w, const int h, const bool withList = false, const bool opensDay = false, const int pick = -1, const Act pickAct = Act::MultiTask) {
  if (r.idx < 0 || static_cast<size_t>(r.idx) >= S.tasks.size()) return;
  const cal::Task& t = S.tasks[static_cast<size_t>(r.idx)];
  const int cb = 34;
  const int cy = y + (h - cb) / 2;
  checkBox(x + 4, cy, cb, pick >= 0 ? pick > 0 : t.done);
  if (pick < 0) addHit(x, y, cb + 14, h, Act::ToggleTask, r.idx);
  const int tx = x + cb + 18;
  const std::string tag = tagOf(t.from);
  const int tagW = tag.empty() ? 0 : tw(kT, tag) + 8;
  const int room = w - (tx - x) - tagW;
  const bool two = h >= 52;
  const std::string title = (t.star ? "* " : "") + show(t.title);
  if (two) {
    text(kU, tx, y + 2, room, 30, title, 0);
    const std::string sub = taskSub(t, withList);
    if (!sub.empty()) text(kT, tx, y + 32, w - (tx - x), 20, sub, 0);
    if (t.done) gfx_line(tx, y + 17, tx + std::min(room, tw(kU, title)), y + 17, 1);
  } else {
    text(kU, tx, y, room, h, title, 0);
    if (t.done) gfx_line(tx, y + h / 2, tx + std::min(room, tw(kU, title)), y + h / 2, 1);
  }
  if (!tag.empty()) text(kT, x + w - tagW + 4, y + (two ? 2 : 0), tagW, two ? 30 : h, tag, 2);
  if (pick >= 0) {
    addHit(x, y, w, h, pickAct, r.idx);
  } else if (opensDay) {
    addHit(x + cb + 14, y, w - cb - 14, h, Act::OpenDay, r.day);
  } else {
    addHit(x + cb + 14, y, w - cb - 14, h, Act::OpenTask, r.idx);
  }
}

// Draws g_rows from page S.page inside [y0, y1); sets S.pages. Room for the pager is kept when there is more than one page.
// `pick`: 0 plain, 1 tick boxes for Send multiple, 2 tick boxes of the task list's select mode, 3 of a day's select mode.
inline void drawRows(const int y0, const int y1, const bool withList = false, const int pick = 0) {
  const auto paginate = [&](const int avail, std::vector<size_t>& starts) {
    starts.clear();
    starts.push_back(0);
    int used = 0;
    for (size_t i = 0; i < g_rows.size(); ++i) {
      if (used > 0 && used + g_rows[i].h > avail) {
        if (i > 0 && (g_rows[i - 1].kind == 0 || g_rows[i - 1].kind == 3) && starts.back() < i - 1) {  // a heading never ends a page
          starts.push_back(i - 1);
          used = g_rows[i - 1].h;
        } else {
          starts.push_back(i);
          used = 0;
        }
      }
      used += g_rows[i].h;
    }
  };
  std::vector<size_t> starts;
  int avail = y1 - y0;
  paginate(avail, starts);
  if (starts.size() > 1) {
    avail -= 52;
    paginate(avail, starts);
  }
  S.pages = static_cast<int>(starts.size());
  S.page = std::clamp(S.page, 0, S.pages - 1);
  const size_t from = starts[static_cast<size_t>(S.page)];
  const size_t to = S.page + 1 < S.pages ? starts[static_cast<size_t>(S.page) + 1] : g_rows.size();
  int y = y0;
  for (size_t i = from; i < to; ++i) {
    const Row& r = g_rows[i];
    const bool sep = i + 1 < to && g_rows[i + 1].kind != 0 && g_rows[i + 1].kind != 3;
    if (r.kind == 0) {
      gfx_fill_rect(S.M, y + 2, S.W - 2 * S.M, r.h - 4, 1);
      text(kT, S.M + 8, y + 2, S.W - 2 * S.M - 16, r.h - 4, r.label, 0, false);
    } else if (r.kind == 3) {  // a whole list, with a tick box (Send multiple)
      const bool on = r.idx >= 0 && static_cast<size_t>(r.idx) < S.lists.size() && multiListOn(S.lists[static_cast<size_t>(r.idx)].id);
      gfx_fill_rect(S.M, y + 2, S.W - 2 * S.M, r.h - 4, 1);
      checkBox(S.M + 8, y + (r.h - 30) / 2, 30, on, false);
      text(kU, S.M + 50, y + 2, S.W - 2 * S.M - 60, r.h - 4, r.label, 0, false);
      addHit(S.M, y, S.W - 2 * S.M, r.h, Act::MultiList, r.idx);
    } else if (r.kind == 1) {
      int evPick = -1;
      if (pick == 1) evPick = multiEvState(r.idx, r.oStart);
      if (pick == 3) evPick = !dayEvOn(r.idx) ? 0 : (S.events[static_cast<size_t>(r.idx)].repeat != cal::Repeat::None ? 2 : 1);  // 2 = the whole series
      drawEventRow(r, S.M, y, S.W - 2 * S.M, r.h, false, evPick, pick == 3 ? Act::DayEv : Act::MultiEv);
      if (sep) gfx_line(S.M + 8, y + r.h - 1, S.W - S.M - 8, y + r.h - 1, 1);
    } else {
      const bool on = pick == 3 ? dayTaskOn(r.idx) : (pick == 2 ? selOn(r.idx) : multiTaskOn(r.idx));
      drawTaskRow(r, S.M, y, S.W - 2 * S.M, r.h, withList, false, pick == 0 ? -1 : (on ? 1 : 0),
                  pick == 3 ? Act::DayTask : (pick == 2 ? Act::SelTask : Act::MultiTask));
      if (sep) gfx_line(S.M + 8, y + r.h - 1, S.W - S.M - 8, y + r.h - 1, 1);
    }
    y += r.h;
  }
  if (S.pages > 1) pager(y1);
}

// ---- undo bar and messages -----------------------------------------------------------------

// A bar above `bottom` offering Undo (or showing a message); returns the new bottom edge.
inline int drawNotice(const int bottom) {
  if (S.trash.kind != Trash::Kind::None) {
    const int h = 46;
    const int y = bottom - h - 4;
    rbox(S.M, y, S.W - 2 * S.M, h);
    text(kT, S.M + 10, y, S.W - 2 * S.M - 120, h, "Deleted " + show(S.trash.label), 0);
    button(S.W - S.M - 100, y + 3, 96, h - 6, "Undo", Act::Undo, 0, true);
    return y - 4;
  }
  if (!S.message.empty()) {
    const int h = 40;
    const int y = bottom - h - 4;
    rbox(S.M, y, S.W - 2 * S.M, h);
    text(kT, S.M + 10, y, S.W - 2 * S.M - 20, h, S.message, 1);
    return y - 4;
  }
  if (g_loadFailed) {  // nothing is saved over a file that could not be read
    const int h = 40;
    const int y = bottom - h - 4;
    rbox(S.M, y, S.W - 2 * S.M, h);
    text(kT, S.M + 10, y, S.W - 2 * S.M - 20, h, g_lockedOld ? "Locked by an old Daybook: unlock in the web page" : "Card read failed: nothing is saved", 1);
    return y - 4;
  }
  return bottom;
}

// ---- the home screens ------------------------------------------------------------------------

// Two rows of buttons: [Today] [List/Month] [+ Event] and [Tasks] [Find] [Settings]; returns the top edge.
inline int homeBar() {
  const int gap = 8;
  const int bw = (S.W - 2 * S.M - 2 * gap) / 3;
  const int y2 = S.H - S.BH - S.M;
  const int y1 = y2 - S.BH - gap;
  button(S.M, y1, bw, S.BH, "Today", Act::Today);
  button(S.M + bw + gap, y1, bw, S.BH, S.homeList ? "Month" : "List", Act::ToggleHome);
  button(S.M + 2 * (bw + gap), y1, bw, S.BH, "+ Event", Act::AddEvent);
  button(S.M, y2, bw, S.BH, "Tasks", Act::OpenTodo);
  button(S.M + bw + gap, y2, bw, S.BH, "Find", Act::OpenSearch);
  button(S.M + 2 * (bw + gap), y2, bw, S.BH, "Settings", Act::OpenSettings);
  return y1;
}

// Send multiple never sends done tasks: drop them from g_rows, and headings left with nothing under them.
inline void dropDoneRows() {
  std::vector<Row> keep;
  for (const Row& r : g_rows) {
    if (r.kind == 2 && r.idx >= 0 && static_cast<size_t>(r.idx) < S.tasks.size() && S.tasks[static_cast<size_t>(r.idx)].done) continue;
    keep.push_back(r);
  }
  g_rows.clear();
  for (size_t i = 0; i < keep.size(); ++i) {
    if (keep[i].kind == 0 && (i + 1 >= keep.size() || keep[i + 1].kind == 0)) continue;
    g_rows.push_back(keep[i]);
  }
}

// Send multiple, the calendar picker's bottom: [Today] [Month/List] [Clear] over [Cancel] [Send (n)]; or the
// repeating-event question while one is waiting. Returns the top edge.
inline int multiBar(const bool withView) {
  const int gap = 8;
  const int y2 = S.H - S.BH - S.M;
  const int y1 = y2 - S.BH - gap;
  if (M.askIdx >= 0 && static_cast<size_t>(M.askIdx) < S.events.size()) {
    const int bw = (S.W - 2 * S.M - gap) / 2;
    const int ty = y1 - 100;
    rbox(S.M, ty, S.W - 2 * S.M, 92);
    text(kU, S.M + 10, ty + 4, S.W - 2 * S.M - 20, 40, show(S.events[static_cast<size_t>(M.askIdx)].title), 1);
    text(kT, S.M + 10, ty + 48, S.W - 2 * S.M - 20, 38, "A repeating event: send which?", 1);
    button(S.M, y1, bw, S.BH, "All repeats", Act::MultiAsk, 0, true);
    button(S.M + bw + gap, y1, bw, S.BH, "Only this one", Act::MultiAsk, 1, true);
    button(S.M, y2, S.W - 2 * S.M, S.BH, "Cancel", Act::MultiAsk, 2);
    return ty;
  }
  const int bw = (S.W - 2 * S.M - 2 * gap) / 3;
  if (withView) {
    button(S.M, y1, bw, S.BH, "Today", Act::Today);
    button(S.M + bw + gap, y1, bw, S.BH, M.list ? "Month" : "List", Act::MultiView);
    button(S.M + 2 * (bw + gap), y1, bw, S.BH, "Clear", Act::MultiClear);
  } else {
    button(S.M, y1, S.W - 2 * S.M, S.BH, "Clear", Act::MultiClear);
  }
  const int hw = (S.W - 2 * S.M - gap) / 2;
  const size_t n = multiCount();
  button(S.M, y2, hw, S.BH, "Cancel", Act::MultiCancel);
  button(S.M + hw + gap, y2, hw, S.BH, n ? ("Send (" + std::to_string(n) + ")").c_str() : "Send", Act::MultiSend, 0, n > 0);
  return y1;
}

// Month grid lines: 1 = light (fine dashes), 2 = dark (2 px, solid).
inline void gridLines(const int gx, const int gy, const int cw, const int ch, const int mode) {
  if (mode == 0) return;
  const int w = cw * 7, h = ch * 6;
  for (int r = 0; r <= 6; ++r) {
    const int yy = gy + r * ch;
    if (mode == 2) {
      gfx_fill_rect(gx, yy - 1, w + 1, 2, 1);
    } else {
      for (int xx = gx; xx < gx + w; xx += 4) gfx_line(xx, yy, std::min(xx + 1, gx + w), yy, 1);
    }
  }
  for (int c = 0; c <= 7; ++c) {
    const int xx = gx + c * cw;
    if (mode == 2) {
      gfx_fill_rect(xx - 1, gy, 2, h + 1, 1);
    } else {
      for (int yy = gy; yy < gy + h; yy += 4) gfx_line(xx, yy, xx, std::min(yy + 1, gy + h), 1);
    }
  }
}

// The one-row bar of the Move screen: Cancel, and Move here once a day other than the old one is picked.
inline int moveBar() {
  const int gap = 8;
  const int y2 = S.H - S.BH - S.M;
  const int hw = (S.W - 2 * S.M - gap) / 2;
  const bool ok = S.selected != g_moveFrom;
  button(S.M, y2, hw, S.BH, "Cancel", Act::DayHere, 1);
  button(S.M + hw + gap, y2, hw, S.BH, ok ? "Move here" : "Pick a day", Act::DayHere, 0, ok);
  return y2 - gap;
}

inline void drawMonth(const bool multi = false, const bool move = false) {
  const int barTop = move ? moveBar() : (multi ? multiBar(true) : homeBar());
  int y = S.TOP + 6;
  const int nh = 50;
  // [<] [Yr] [ Month Year ] [Wk] [>]: the month and year sit in a box (a button: it opens the picker), with room
  // for the longest name; the arrows are narrow.
  const int ax = 34, sw = 52, g = 2;
  button(S.M, y, ax, nh, "<", Act::PrevMonth);
  button(S.W - S.M - ax, y, ax, nh, ">", Act::NextMonth);
  const std::string title = std::string(kMonth[S.month - 1]) + " " + std::to_string(S.year);
  if (!multi) {
    button(S.M + ax + g, y, sw, nh, "Yr", Act::OpenYear);
    button(S.W - S.M - ax - g - sw, y, sw, nh, "Wk", Act::OpenWeek);
    const int tx = S.M + ax + g + sw + g;
    button(tx, y, S.W - tx - (S.M + ax + g + sw + g), nh, title.c_str(), Act::OpenYear);
  } else {
    const int tx = S.M + ax + g;
    button(tx, y, S.W - tx - tx, nh, title.c_str(), Act::OpenPicker);
  }
  y += nh + 4;
  if (S.headLine) {  // a line between the month row and the calendar
    gfx_fill_rect(S.M, y - 2, S.W - 2 * S.M, 2, 1);
    y += 4;
  }

  const int wkW = S.weekNums ? 30 : 0;
  const int cw = (S.W - 2 * S.M - wkW) / 7;
  const int gx = S.M + wkW + (S.W - 2 * S.M - wkW - cw * 7) / 2;
  for (int i = 0; i < 7; ++i) text(kT, gx + i * cw, y, cw, 20, kDow[(S.firstDay + i) % 7], 1);
  y += 22;
  const int ch = multi ? 40 : std::clamp((barTop - 270 - y) / 6, 40, 56);  // the picker keeps more room for the ticks

  const cal::Day first = cal::daysFromCivil(S.year, S.month, 1);
  const int offset = (cal::weekday(first) + 7 - S.firstDay) % 7;
  const cal::Day start = first - offset;
  const uint64_t busy = cal::busyDays(S.events, start);
  uint64_t any = 0, open = 0;
  cal::taskBusy(S.tasks, start, any, open);
  gridLines(gx, y, cw, ch, S.calGrid);
  for (int i = 0; i < 42; ++i) {
    const cal::Day day = start + i;
    const int col = i % 7, row = i / 7;
    const int x = gx + col * cw, cy = y + row * ch;
    const cal::Date d = cal::civilFromDays(day);
    const bool inMonth = d.m == S.month;
    const bool isToday = S.clockKnown && day == S.today;
    const bool sel = day == S.selected;
    if (isToday) rfill(x + 2, cy + 2, cw - 4, ch - 4, true, 6);
    if (sel) rbox(x + 1, cy + 1, cw - 2, ch - 2, isToday ? 3 : 3, 6);
    if (sel && isToday) gfx_rounded_rect(x + 5, cy + 5, cw - 10, ch - 10, 4, 1, 0);
    const bool ink = !isToday;
    text(inMonth ? kU : kT, x, cy + 2, cw, ch - 16, std::to_string(d.d), 1, ink);
    const int my = cy + ch - 11;
    if ((busy >> i) & 1) gfx_fill_rect(x + cw / 2 - 12, my, 12, 6, ink ? 1 : 0);
    if ((any >> i) & 1) {
      gfx_circle(x + cw / 2 + 8, my + 3, 4, ink ? 1 : 0);
      if (!((open >> i) & 1)) gfx_fill_circle(x + cw / 2 + 8, my + 3, 2, ink ? 1 : 0);
    }
    addHit(x, cy, cw, ch, Act::PickDay, day);
  }
  if (S.weekNums) {
    for (int r = 0; r < 6; ++r) {
      const cal::Day thu = start + r * 7 + ((4 - S.firstDay + 7) % 7);
      text(kT, S.M, y + r * ch, wkW - 2, ch, std::to_string(cal::isoWeek(thu)), 1);
    }
  }
  y += ch * 6 + 6;

  // The picked day, below the grid.
  int bottom = drawNotice(barTop - 4);
  gfx_line(S.M, y, S.W - S.M, y, 2);
  const int hh = 38;
  g_rows.clear();
  if (move) {  // no rows: just say what moves where
    S.pages = 1;
    const size_t n = dayTicked();
    text(kU, S.M + 4, y + 2, S.W - 2 * S.M - 8, hh, S.selected == g_moveFrom ? std::string("Tap the new day") : niceDay(S.selected), 0);
    text(kT, S.M + 4, y + hh + 8, S.W - 2 * S.M - 8, 26, "Moving " + std::to_string(n) + (n == 1 ? " item" : " items") + " from " + niceDay(g_moveFrom), 0);
    if (dayHasRepeat()) text(kT, S.M + 4, y + hh + 36, S.W - 2 * S.M - 8, 26, "A repeating event moves with all its repeats.", 0);
    return;
  }
  addDayRows(S.selected, false, g_rows, 46);
  if (multi) dropDoneRows();
  if (multi) {  // tick boxes, paged when the day has more than fit
    text(kU, S.M + 4, y + 2, S.W - 2 * S.M - 8, hh, niceDay(S.selected) + " - tick to send", 0);
    y += hh + 4;
    if (g_rows.empty()) {
      text(kT, S.M + 4, y, S.W - 2 * S.M - 8, 36, "Nothing on this day.", 0);
      S.pages = 1;
      return;
    }
    drawRows(y, bottom, false, 1);
    return;
  }
  const std::string head = (S.clockKnown && S.selected == S.today ? "Today - " : "") + niceDay(S.selected) + " - " +
                           std::to_string(g_rows.size()) + (g_rows.size() == 1 ? " item" : " items");
  text(kU, S.M + 4, y + 2, S.W - 2 * S.M - 8, hh, head, 0);
  addHit(S.M, y, S.W - 2 * S.M, hh, Act::OpenDay, S.selected);
  y += hh + 2;
  gfx_line(S.M, y, S.W - S.M, y, 2);  // a line between the date row and what is planned
  y += 4;
  addHit(S.M, y - 4, S.W - 2 * S.M, bottom - y + 4, Act::OpenDay, S.selected);  // anywhere in this area opens the day (rows added later win)
  if (g_rows.empty()) {
    text(kT, S.M + 4, y, S.W - 2 * S.M - 8, 36, "Nothing planned. Tap + Event.", 0);
    return;
  }
  int shown = 0;
  const int room = bottom - y;
  int used = 0;
  while (static_cast<size_t>(shown) < g_rows.size() && used + 46 <= room) {
    used += 46;
    ++shown;
  }
  if (static_cast<size_t>(shown) < g_rows.size() && shown > 0) --shown;  // keep room for "+N more"
  for (int i = 0; i < shown; ++i) {
    const Row& r = g_rows[static_cast<size_t>(i)];
    if (r.kind == 1) {
      drawEventRow(r, S.M, y, S.W - 2 * S.M, 46, true);  // a tap opens the whole day
    } else {
      drawTaskRow(r, S.M, y, S.W - 2 * S.M, 46, false, true);
    }
    y += 46;
  }
  if (static_cast<size_t>(shown) < g_rows.size()) {
    const int more = static_cast<int>(g_rows.size()) - shown;
    text(kT, S.M + 4, y, S.W - 2 * S.M - 8, 40, "+" + std::to_string(more) + " more   (tap to open the day)", 0);
    addHit(S.M, y, S.W - 2 * S.M, 40, Act::OpenDay, S.selected);
  }
}

// What is coming: overdue tasks, then the next 60 days.
inline void drawList(const bool multi = false) {
  const int barTop = multi ? multiBar(true) : homeBar();
  const int nh = 46;
  text(kU, S.M + 4, S.TOP + 6, S.W - 2 * S.M - 130, nh, multi ? "Tick to send" : "Upcoming", 0);
  text(kT, S.W - S.M - 126, S.TOP + 6, 126, nh, niceDay(S.today), 2);
  g_rows.clear();
  std::vector<size_t> over;
  cal::overdueTasks(S.tasks, S.today, over);
  if (!over.empty()) {
    Row h;
    h.kind = 0;
    h.h = kHeadH;
    h.label = "Overdue";
    g_rows.push_back(h);
    for (const size_t i : over) {
      Row r;
      r.kind = 2;
      r.idx = static_cast<int>(i);
      r.day = S.today;
      r.h = kRowH;
      g_rows.push_back(r);
    }
  }
  for (int d = 0; d < 60 && g_rows.size() < 160; ++d) addDayRows(S.today + d, true, g_rows);
  if (multi) dropDoneRows();
  const int bottom = drawNotice(barTop - 4);
  if (g_rows.empty()) {
    text(kT, S.M + 4, S.TOP + 70, S.W - 2 * S.M - 8, 40, "Nothing coming up.", 0);
    S.pages = 1;
    return;
  }
  drawRows(S.TOP + 6 + nh + 4, bottom, false, multi ? 1 : 0);
}

inline void drawDay() {
  int y;
  if (g_dayMode) {
    y = header(niceDay(S.selected), std::to_string(dayTicked()) + " ticked");
    addHit(76, 0, S.W - 76, S.TOP + S.HH, Act::Nop, 0);
  } else {
    y = header(niceDay(S.selected), "      ");  // room for the select icon
    selectIcon(S.W - S.M - 56, S.TOP + 5);
    addHit(S.W - 110, 0, 110, S.TOP + S.HH, Act::DayEnter, 0, true);
  }
  const int nh = 46;
  button(S.M, y, 64, nh, "<", Act::DayStep, -1);
  button(S.W - S.M - 64, y, 64, nh, ">", Act::DayStep, 1);
  text(kU, S.M + 70, y, S.W - 2 * S.M - 140, nh, kDowLong[cal::weekday(S.selected)], 1);
  y += nh + 6;
  int barTop;
  if (g_dayMode) {
    const int gap = 8;
    const int y2 = S.H - S.BH - S.M;
    const int y1 = y2 - S.BH - gap;
    if (g_dayAsk != 0) {
      const int bw = (S.W - 2 * S.M - gap) / 2;
      const size_t n = dayTicked();
      text(kU, S.M, y2 - 56, S.W - 2 * S.M, 44, "Delete " + std::to_string(n) + (n == 1 ? " item?" : " items?"), 1);
      barTop = y2 - 60;
      if (dayHasRepeat()) {
        text(kT, S.M, y2 - 82, S.W - 2 * S.M, 24, "A repeating event goes with all its repeats.", 1);
        barTop = y2 - 86;
      }
      button(S.M, y2, bw, S.BH, "Delete", Act::DayYes, 0, true);
      button(S.M + bw + gap, y2, bw, S.BH, "Cancel", Act::DayNo);
    } else {
      const int bw = (S.W - 2 * S.M - 2 * gap) / 3;
      button(S.M, y1, bw, S.BH, "Tick all", Act::DayAll);
      button(S.M + bw + gap, y1, bw, S.BH, "Done", Act::DayDone);
      button(S.M + 2 * (bw + gap), y1, bw, S.BH, "Undone", Act::DayOpen);
      button(S.M, y2, bw, S.BH, "Delete", Act::DayDel);
      button(S.M + bw + gap, y2, bw, S.BH, "Move", Act::DayMove);
      button(S.M + 2 * (bw + gap), y2, bw, S.BH, "Cancel", Act::DayExit);
      barTop = y1;
    }
  } else {
    const char* labels[2] = {"+ Event", "+ Task"};
    const Act acts[2] = {Act::AddEvent, Act::AddDayTask};
    barTop = bottomBar(2, labels, acts);
  }
  const int bottom = drawNotice(barTop - 6);
  g_rows.clear();
  addDayRows(S.selected, false, g_rows);
  if (g_rows.empty()) {
    text(kT, S.M + 4, y, S.W - 2 * S.M - 8, 40, "Nothing planned this day.", 0);
    S.pages = 1;
    return;
  }
  drawRows(y, bottom, false, g_dayMode ? 3 : 0);
}

// ---- an event ------------------------------------------------------------------------------------

inline std::string whenText(const cal::Event& e, const cal::Day day) {
  const cal::Day dur = e.end - e.start;
  const cal::Day s = day, f = day + dur;
  std::string t = niceDay(s);
  if (e.allDay) {
    if (dur > 0) t += "  -  " + niceDay(f);
    return t + "   all day";
  }
  if (dur == 0) {
    t += "   " + clockText(e.startMin);
    if (e.endMin > e.startMin) t += " - " + clockText(e.endMin);
    return t;
  }
  t += " " + clockText(e.startMin) + "  -  " + niceDay(f);
  if (e.endMin > 0) t += " " + clockText(e.endMin);
  return t;
}

// "Label  value" lines for the preview screens; returns the new y.
inline int infoLine(int y, const char* label, const std::string& value, const int maxLines = 2, const int font = kU) {
  if (value.empty()) return y;
  const int lw = 84;
  text(kT, S.M, y + 4, lw, 24, label, 0);
  const std::vector<std::string> lines = wrap(font, value, S.W - 2 * S.M - lw, static_cast<size_t>(maxLines));
  const int lh = font == kU ? 34 : 22;
  int ly = y;
  for (const std::string& l : lines) {
    text(font, S.M + lw, ly, S.W - 2 * S.M - lw, lh, l, 0);
    ly += lh;
  }
  return std::max(ly, y + 32) + 8;
}

inline void drawDetail() {
  if (S.detailIndex < 0 || static_cast<size_t>(S.detailIndex) >= S.events.size()) {
    header("Event");
    return;
  }
  const cal::Event& e = S.events[static_cast<size_t>(S.detailIndex)];
  int y = header("Event");
  const std::vector<std::string> title = wrap(kU, show(e.title), S.W - 2 * S.M, 3);
  for (const std::string& l : title) {
    text(kU, S.M, y, S.W - 2 * S.M, 36, l, 0);
    y += 36;
  }
  if (!e.from.empty()) {
    text(kT, S.M, y, S.W - 2 * S.M, 26, "Shared by " + tagOf(e.from), 0);
    y += 28;
  }
  y += 8;
  hline(y);
  y += 10;
  y = infoLine(y, "WHEN", whenText(e, S.detailDay), 3);
  std::string rep;
  if (e.repeat != cal::Repeat::None) {
    rep = repeatLabel(e.repeat, e.every, e.dates.size());
    if (e.hasUntil) rep += ", until " + niceDay(e.until);
  }
  y = infoLine(y, "REPEAT", rep, 2);
  y = infoLine(y, "PLACE", show(e.location), 2);
  y = infoLine(y, "NOTE", show(e.note), 7, kT);

  const bool repeating = e.repeat != cal::Repeat::None;
  const int gap = 8;
  const int y2 = S.H - S.BH - S.M;
  const int y1 = y2 - S.BH - gap;
  if (S.confirmDelete) {
    if (repeating) {
      const int bw = (S.W - 2 * S.M - gap) / 2;
      text(kU, S.M, y1 - 50, S.W - 2 * S.M, 40, "Delete which?", 1);
      button(S.M, y1, bw, S.BH, "All of it", Act::DeleteAll);
      button(S.M + bw + gap, y1, bw, S.BH, "This + future", Act::DeleteFuture);
      button(S.M, y2, S.W - 2 * S.M, S.BH, "Cancel", Act::CancelDelete);
    } else {
      const int bw = (S.W - 2 * S.M - gap) / 2;
      text(kU, S.M, y2 - 50, S.W - 2 * S.M, 40, "Delete this event?", 1);
      button(S.M, y2, bw, S.BH, "Delete", Act::DeleteAll, 0, true);
      button(S.M + bw + gap, y2, bw, S.BH, "Cancel", Act::CancelDelete);
    }
    return;
  }
  const int bw = (S.W - 2 * S.M - 2 * gap) / 3;
  button(S.M, y1, bw, S.BH, "Edit", Act::Edit);
  button(S.M + bw + gap, y1, bw, S.BH, "Copy", Act::Copy, S.detailIndex);
  button(S.M + 2 * (bw + gap), y1, bw, S.BH, "Send", Act::Send);
  button(S.M, y2, S.W - 2 * S.M, S.BH, "Delete", Act::Delete);
  if (!S.message.empty()) text(kT, S.M, y1 - 34, S.W - 2 * S.M, 28, S.message, 1);
}

// ---- tasks ----------------------------------------------------------------------------------------

inline void drawTaskDetail() {
  if (S.taskShown < 0 || static_cast<size_t>(S.taskShown) >= S.tasks.size()) {
    header("Task");
    return;
  }
  const cal::Task& t = S.tasks[static_cast<size_t>(S.taskShown)];
  int y = header("Task");
  const std::vector<std::string> title = wrap(kU, (t.star ? "* " : "") + show(t.title), S.W - 2 * S.M, 3);
  for (const std::string& l : title) {
    text(kU, S.M, y, S.W - 2 * S.M, 36, l, 0);
    y += 36;
  }
  if (!t.from.empty()) {
    text(kT, S.M, y, S.W - 2 * S.M, 26, "Shared by " + tagOf(t.from), 0);
    y += 28;
  }
  y += 8;
  hline(y);
  y += 10;
  std::string due = t.hasDue ? niceDay(t.due) : std::string("no due date");
  if (cal::isOverdue(t, S.today)) due += "   (overdue)";
  y = infoLine(y, "DUE", due, 2);
  y = infoLine(y, "LIST", show(listName(t.list)), 1);
  y = infoLine(y, "STATUS",
               t.done ? "done " + niceDay(t.doneOn, false) + (t.doneMin >= 0 ? " " + clockText(t.doneMin) : std::string())
                      : std::string("open"),
               1);
  y = infoLine(y, "REPEAT", t.repeat == cal::Repeat::None ? std::string() : repeatLabel(t.repeat, t.every, t.dates.size()), 2);
  y = infoLine(y, "NOTE", show(t.note), 7, kT);

  const int gap = 8;
  const int y2 = S.H - S.BH - S.M;
  const int y1 = y2 - S.BH - gap;
  if (S.confirmDelete) {
    const int bw = (S.W - 2 * S.M - gap) / 2;
    text(kU, S.M, y2 - 50, S.W - 2 * S.M, 40, t.repeat == cal::Repeat::None ? "Delete this task?" : "Delete it and its repeats?", 1);
    button(S.M, y2, bw, S.BH, "Delete", Act::DeleteAll, 0, true);
    button(S.M + bw + gap, y2, bw, S.BH, "Cancel", Act::CancelDelete);
    return;
  }
  const bool rep = t.repeat != cal::Repeat::None;
  const int n = rep ? 4 : 3;
  const int bw = (S.W - 2 * S.M - (n - 1) * gap) / n;
  int x = S.M;
  button(x, y1, bw, S.BH, t.done ? "Reopen" : "Done", Act::ToggleTask, S.taskShown);
  x += bw + gap;
  button(x, y1, bw, S.BH, "Edit", Act::Edit);
  x += bw + gap;
  button(x, y1, bw, S.BH, "Copy", Act::Copy, S.taskShown);
  x += bw + gap;
  if (rep) button(x, y1, bw, S.BH, "Stop repeat", Act::StopRepeat);
  const int sw = (S.W - 2 * S.M - gap) / 2;
  button(S.M, y2, sw, S.BH, "Delete", Act::Delete);
  button(S.M + sw + gap, y2, sw, S.BH, "Send", Act::Send);
  if (!S.message.empty()) text(kT, S.M, y1 - 34, S.W - 2 * S.M, 28, S.message, 1);
}

inline void drawTodo() {
  clampList();
  if (S.lists.empty()) {
    header("Tasks");
    return;
  }
  const cal::TaskList& list = S.lists[S.curList];
  if (g_selMode) {
    header(show(list.name), std::to_string(g_sel.size()) + " ticked");
    addHit(76, 0, S.W - 76, S.TOP + S.HH, Act::Nop, 0);
  } else {
    header(show(list.name));
    addHit(76, 0, S.W - 76 - 100, S.TOP + S.HH, Act::OpenLists, 0, true);
    selectIcon(S.W - S.M - 56, S.TOP + 5);
    addHit(S.W - 110, 0, 110, S.TOP + S.HH, Act::SelEnter, 0, true);
  }
  int barTop;
  const int gap = 8;
  if (g_selMode && g_selAsk == 3) {  // which list do the ticked tasks move to?
    int y = S.TOP + S.HH + 8;
    text(kU, S.M, y, S.W - 2 * S.M, 40, "Move " + std::to_string(g_sel.size()) + (g_sel.size() == 1 ? " task to:" : " tasks to:"), 1);
    y += 46;
    const int by = S.H - S.BH - S.M;
    button(S.M, by, S.W - 2 * S.M, S.BH, "Cancel", Act::SelNo);
    const int bottom = by - 6;
    const int rh = 56;
    std::vector<size_t> to;
    for (size_t i = 0; i < S.lists.size(); ++i) {
      if (i != S.curList) to.push_back(i);
    }
    const int fitN = std::max(1, (bottom - y) / rh);
    const bool paged = to.size() > static_cast<size_t>(fitN);
    const int perPage = paged ? std::max(1, (bottom - y - 52) / rh) : fitN;
    S.pages = std::max(1, static_cast<int>((to.size() + static_cast<size_t>(perPage) - 1) / static_cast<size_t>(perPage)));
    S.page = std::clamp(S.page, 0, S.pages - 1);
    for (size_t k = static_cast<size_t>(S.page * perPage); k < to.size() && static_cast<int>(k) < (S.page + 1) * perPage; ++k) {
      const cal::TaskList& l = S.lists[to[k]];
      rbox(S.M, y, S.W - 2 * S.M, rh - 8, 2);
      text(kU, S.M + 14, y, S.W - 2 * S.M - 28, rh - 8, show(l.name), 0);
      addHit(S.M, y, S.W - 2 * S.M, rh - 8, Act::SelMoveTo, static_cast<int32_t>(to[k]));
      y += rh;
    }
    if (S.pages > 1) pager(bottom);
    return;
  }
  if (g_selMode) {
    const int y2 = S.H - S.BH - S.M;
    const int y1 = y2 - S.BH - gap;
    if (g_selAsk != 0) {
      const int bw = (S.W - 2 * S.M - gap) / 2;
      size_t doneN = 0;
      for (const cal::Task& t : S.tasks) {
        if (t.list == list.id && t.done) ++doneN;
      }
      const size_t n = g_selAsk == 1 ? g_sel.size() : doneN;
      text(kU, S.M, y2 - 56, S.W - 2 * S.M, 44, "Delete " + std::to_string(n) + (n == 1 ? " task?" : " tasks?"), 1);
      button(S.M, y2, bw, S.BH, "Delete", Act::SelYes, 0, true);
      button(S.M + bw + gap, y2, bw, S.BH, "Cancel", Act::SelNo);
      barTop = y2 - 60;
    } else {
      const int bw = (S.W - 2 * S.M - 2 * gap) / 3;
      button(S.M, y1, bw, S.BH, "Tick all", Act::SelAll);
      button(S.M + bw + gap, y1, bw, S.BH, "Done", Act::SelDone);
      button(S.M + 2 * (bw + gap), y1, bw, S.BH, "Undone", Act::SelOpen);
      const int qw = (S.W - 2 * S.M - 3 * gap) / 4;
      button(S.M, y2, qw, S.BH, "Delete", Act::SelDel, 0, false, true);  // four narrow buttons: all in the small font
      button(S.M + qw + gap, y2, qw, S.BH, "Del done", Act::SelDelDone, 0, false, true);
      button(S.M + 2 * (qw + gap), y2, qw, S.BH, "Move", Act::SelMove, 0, false, true);
      button(S.M + 3 * (qw + gap), y2, qw, S.BH, "Cancel", Act::SelExit, 0, false, true);
      barTop = y1;
    }
  } else {
    const char* labels[2] = {"Lists", "+ Task"};
    const Act acts[2] = {Act::OpenLists, Act::AddTask};
    barTop = bottomBar(2, labels, acts);
  }
  const int bottom = drawNotice(barTop - 6);
  g_rows.clear();
  std::vector<size_t> ix;
  cal::tasksOfList(S.tasks, list.id, ix);
  for (const size_t i : ix) {
    Row r;
    r.kind = 2;
    r.idx = static_cast<int>(i);
    r.day = S.today;
    r.h = kRowH;
    g_rows.push_back(r);
  }
  if (g_rows.empty()) {
    text(kT, S.M + 4, S.TOP + S.HH + 12, S.W - 2 * S.M - 8, 40, "No tasks here. Tap + Task.", 0);
    S.pages = 1;
    return;
  }
  drawRows(S.TOP + S.HH + 6, bottom, false, g_selMode ? 2 : 0);
}

inline void drawLists() {
  int y = header("Lists");
  const char* labels[1] = {"+ New list"};
  const Act acts[1] = {Act::NewList};
  const int barTop = bottomBar(1, labels, acts);
  const int bottom = drawNotice(barTop - 6);
  const int rh = 64;
  const int perPage = std::max(1, (bottom - y - (S.lists.size() > static_cast<size_t>((bottom - y) / rh) ? 52 : 0)) / rh);
  S.pages = std::max(1, static_cast<int>((S.lists.size() + static_cast<size_t>(perPage) - 1) / static_cast<size_t>(perPage)));
  S.page = std::clamp(S.page, 0, S.pages - 1);
  for (size_t i = static_cast<size_t>(S.page * perPage); i < S.lists.size() && static_cast<int>(i) < (S.page + 1) * perPage; ++i) {
    const cal::TaskList& l = S.lists[i];
    rbox(S.M, y, S.W - 2 * S.M, rh - 6, 2);
    if (i == S.curList) rfill(S.M, y, 10, rh - 6, true, 3);
    text(kU, S.M + 22, y, S.W - 2 * S.M - 190, rh - 6, show(l.name), 0);
    text(kT, S.W - S.M - 168, y, 80, rh - 6, std::to_string(openCount(l.id)) + " open", 2);
    addHit(S.M, y, S.W - 2 * S.M - 92, rh - 6, Act::SelectList, static_cast<int32_t>(i));
    button(S.W - S.M - 84, y + 6, 78, rh - 18, "Edit", Act::EditList, static_cast<int32_t>(i));
    y += rh;
  }
  if (S.pages > 1) pager(bottom);
}

// An event that still has a day on or after today (a repeat with no end always does).
inline bool eventUpcoming(const cal::Event& e) {
  if (e.repeat == cal::Repeat::Dates) return std::max(e.end, e.dates.empty() ? e.end : e.dates.back()) >= S.today;
  if (e.repeat != cal::Repeat::None) return !e.hasUntil || e.until >= S.today;
  return e.end >= S.today;
}

inline void drawSearch() {
  header("Find");
  const int y = S.TOP + S.HH + 8;
  rbox(S.M, y, S.W - 2 * S.M - 100, 48);
  text(kU, S.M + 10, y, S.W - 2 * S.M - 120, 48, S.search.empty() ? std::string("type a word") : S.search, 0);
  addHit(S.M, y, S.W - 2 * S.M - 100, 48, Act::FindAgain, 0, true);
  button(S.W - S.M - 92, y, 92, 48, "Find", Act::FindAgain);

  // Filters: each button cycles. Tasks: Upcoming = open, Past = done. The list only narrows tasks.
  if (S.searchList >= static_cast<int>(S.lists.size())) S.searchList = -1;
  static const char* const kKind[] = {"All", "Events", "Tasks"};
  static const char* const kWhen[] = {"Any time", "Upcoming", "Past"};
  const int fw = (S.W - 2 * S.M - 12) / 3;
  const int fy = y + 56;
  button(S.M, fy, fw, 44, kKind[S.searchKind], Act::SearchKind, 0, S.searchKind != 0);
  button(S.M + fw + 6, fy, fw, 44, kWhen[S.searchWhen], Act::SearchWhen, 0, S.searchWhen != 0);
  const std::string lname = S.searchList < 0 ? std::string("All lists") : fit(kT, S.lists[static_cast<size_t>(S.searchList)].name, fw - 14);
  button(S.M + 2 * (fw + 6), fy, fw, 44, lname.c_str(), Act::SearchList, 0, S.searchList >= 0);

  g_rows.clear();
  const bool filtered = S.searchKind != 0 || S.searchWhen != 0 || S.searchList >= 0;
  if (!S.search.empty() || filtered) {
    const std::string key = cal::searchKey(S.search);
    const bool word = !S.search.empty();
    if (S.searchKind != 2) {
      for (size_t i = 0; i < S.events.size(); ++i) {
        const cal::Event& e = S.events[i];
        if (word && !cal::matchesQuery(e, key)) continue;
        if (S.searchWhen == 1 && !eventUpcoming(e)) continue;
        if (S.searchWhen == 2 && eventUpcoming(e)) continue;
        Row r;
        r.kind = 1;
        r.idx = static_cast<int>(i);
        r.day = e.start;
        r.oStart = e.start;
        r.oEnd = e.end;
        r.h = kRowH;
        if (S.searchWhen == 1 && e.repeat != cal::Repeat::None) {  // upcoming: show its next showing
          std::vector<cal::Event> one(1, e);
          std::vector<cal::Occurrence> occ;
          cal::occurrencesIn(one, S.today, S.today + 366, occ);
          const cal::Occurrence* nx = nullptr;
          for (const cal::Occurrence& o : occ) {
            if (!nx || o.start < nx->start) nx = &o;
          }
          if (nx) {
            r.day = r.oStart = nx->start;
            r.oEnd = nx->end;
          }
        }
        g_rows.push_back(r);
      }
      const bool past = S.searchWhen == 2;  // soonest first, but the past newest first
      std::stable_sort(g_rows.begin(), g_rows.end(), [&](const Row& a, const Row& b) {
        return past ? a.day > b.day : a.day < b.day;
      });
      std::vector<Row> headed;  // a heading for each day
      cal::Day lastDay = -1;
      for (const Row& r : g_rows) {
        if (r.day != lastDay) {
          Row h;
          h.kind = 0;
          h.day = r.day;
          h.h = kHeadH;
          h.label = niceDay(r.day);
          headed.push_back(h);
          lastDay = r.day;
        }
        headed.push_back(r);
      }
      g_rows.swap(headed);
    }
    if (S.searchKind != 1) {
      const size_t before = g_rows.size();
      for (size_t i = 0; i < S.tasks.size(); ++i) {
        const cal::Task& t = S.tasks[i];
        if (word && !cal::matchesQuery(t, key)) continue;
        if (S.searchWhen == 1 && t.done) continue;
        if (S.searchWhen == 2 && !t.done) continue;
        if (S.searchList >= 0 && t.list != S.lists[static_cast<size_t>(S.searchList)].id) continue;
        Row r;
        r.kind = 2;
        r.idx = static_cast<int>(i);
        r.day = S.today;
        r.h = kRowH;
        g_rows.push_back(r);
      }
      if (before > 0 && g_rows.size() > before) {  // events came first: mark where the tasks start
        Row h;
        h.kind = 0;
        h.h = kHeadH;
        h.label = "Tasks";
        g_rows.insert(g_rows.begin() + static_cast<std::ptrdiff_t>(before), h);
      }
    }
  }
  if (g_rows.empty()) {
    const bool any = !S.search.empty() || filtered;
    text(kT, S.M + 4, fy + 58, S.W - 2 * S.M - 8, 40,
         any ? "Nothing found." : "Tap the box to type, or set a filter.", 0);
    S.pages = 1;
    return;
  }
  drawRows(fy + 52, S.H - S.M, true);
}

// ---- Send multiple -------------------------------------------------------------------------------

inline void drawMultiMenu() {
  int y = header("Send multiple");
  const auto big = [&](const char* label, const char* sub, const Act act) {
    std::vector<std::string> lines;  // '|' breaks the line
    for (const char* p = label; ;) {
      const char* q = std::strchr(p, '|');
      lines.push_back(q ? std::string(p, static_cast<size_t>(q - p)) : std::string(p));
      if (!q) break;
      p = q + 1;
    }
    const int rh = 24 + static_cast<int>(lines.size()) * 40 + 40;
    rbox(S.M, y, S.W - 2 * S.M, rh, 2);
    int ly = y + 8;
    for (const std::string& l : lines) {
      text(kU, S.M + 14, ly, S.W - 2 * S.M - 28, 38, l, 0);
      ly += 40;
    }
    text(kT, S.M + 14, ly + 4, S.W - 2 * S.M - 28, 30, sub, 0);
    addHit(S.M, y, S.W - 2 * S.M, rh, act, 0);
    y += rh + 12;
  };
  big("Events and Tasks|From Calendar", "Pick from the month or the list", Act::MultiCal);
  big("Tasks", "Pick tasks or whole lists", Act::MultiTasksGo);
  y += 6;
  text(kT, S.M, y, S.W - 2 * S.M, 26, "Tick what to send, then tap Send.", 0);
  text(kT, S.M, y + 30, S.W - 2 * S.M, 26, "Done tasks are not sent.", 0);
  text(kT, S.M, y + 60, S.W - 2 * S.M, 26, "On the other device: Settings, Receive.", 0);
}

inline void drawMultiPick() {
  if (M.list) {
    drawList(true);
  } else {
    drawMonth(true);
  }
}

inline void drawMoveDay() { drawMonth(true, true); }

inline size_t openOf(const uint32_t list) {
  size_t n = 0;
  for (const cal::Task& t : S.tasks) {
    if (t.list == list && !t.done) ++n;
  }
  return n;
}

// Send tasks: first only the lists (a tick box for the whole list, and View to pick single tasks).
inline void drawMultiTasks() {
  const bool inList = M.openList >= 0 && static_cast<size_t>(M.openList) < S.lists.size();
  if (!inList) M.openList = -1;
  const size_t ticked = multiTaskIndexes().size();
  int top = inList ? header(show(S.lists[static_cast<size_t>(M.openList)].name), std::to_string(ticked) + " ticked")
                   : header("Send tasks", std::to_string(ticked) + " ticked");
  const int gap = 8;
  const int by = S.H - S.BH - S.M;
  const int bw = (S.W - 2 * S.M - 2 * gap) / 3;
  const size_t n = multiCount();
  button(S.M, by, bw, S.BH, "Cancel", Act::MultiCancel);
  button(S.M + bw + gap, by, bw, S.BH, "Clear", Act::MultiClear);
  button(S.M + 2 * (bw + gap), by, bw, S.BH, n ? ("Send (" + std::to_string(n) + ")").c_str() : "Send", Act::MultiSend, 0, n > 0);
  const int bottom = drawNotice(by - 6);
  if (!inList) {
    if (S.lists.empty()) {
      text(kT, S.M + 4, top + 6, S.W - 2 * S.M - 8, 40, "No tasks yet.", 0);
      S.pages = 1;
      return;
    }
    const int rh = 108;
    const int fit = std::max(1, (bottom - top) / rh);
    const bool paged = S.lists.size() > static_cast<size_t>(fit);
    const int perPage = paged ? std::max(1, (bottom - top - 52) / rh) : fit;
    S.pages = std::max(1, static_cast<int>((S.lists.size() + static_cast<size_t>(perPage) - 1) / static_cast<size_t>(perPage)));
    S.page = std::clamp(S.page, 0, S.pages - 1);
    int y = top;
    for (size_t i = static_cast<size_t>(S.page * perPage); i < S.lists.size() && static_cast<int>(i) < (S.page + 1) * perPage; ++i) {
      const cal::TaskList& l = S.lists[i];
      rbox(S.M, y, S.W - 2 * S.M, rh - 8, 2);
      text(kU, S.M + 12, y + 4, S.W - 2 * S.M - 150, 38, show(l.name), 0);
      text(kT, S.W - S.M - 130, y + 4, 120, 38, std::to_string(openOf(l.id)) + " open", 2);
      checkBox(S.M + 12, y + 50, 40, multiListOn(l.id));
      text(kT, S.M + 62, y + 50, 170, 40, "Send whole list", 0);
      addHit(S.M, y + 44, 250, rh - 54, Act::MultiList, static_cast<int32_t>(i));
      button(S.W - S.M - 142, y + 50, 132, 40, "View", Act::MultiOpen, static_cast<int32_t>(i));
      y += rh;
    }
    if (S.pages > 1) pager(bottom);
    return;
  }
  g_rows.clear();
  std::vector<size_t> ix;
  cal::tasksOfList(S.tasks, S.lists[static_cast<size_t>(M.openList)].id, ix);
  for (const size_t i : ix) {
    if (S.tasks[i].done) continue;
    Row r;
    r.kind = 2;
    r.idx = static_cast<int>(i);
    r.day = S.today;
    r.h = kRowH;
    g_rows.push_back(r);
  }
  if (g_rows.empty()) {
    text(kT, S.M + 4, top + 6, S.W - 2 * S.M - 8, 40, "No open tasks here.", 0);
    S.pages = 1;
    return;
  }
  drawRows(top, bottom, false, 1);
}

inline void drawSettings() {
  int y = header("Settings");
  if (S.confirmRestore) {
    const int w = S.W - 2 * S.M;
    text(kU, S.M, y + 20, w, 44, "Restore the backup?", 1);
    text(kT, S.M, y + 72, w, 30, "Backup of " + S.bakWhen, 1);
    text(kT, S.M, y + 104, w, 30, "Backup: " + std::to_string(S.bakEv) + " events, " + std::to_string(S.bakTk) + " tasks, " + std::to_string(S.bakLs) + " lists", 1);
    text(kT, S.M, y + 136, w, 30, "Now: " + std::to_string(S.events.size()) + " events, " + std::to_string(S.tasks.size()) + " tasks, " + std::to_string(S.lists.size()) + " lists", 1);
    text(kU, S.M, y + 196, w, 40, "Merge", 1);
    text(kT, S.M, y + 238, w, 30, "keeps what you have, adds what is missing:", 1);
    text(kT, S.M, y + 266, w, 30,
         "+" + std::to_string(S.mergeEv) + (S.mergeEv == 1 ? " event, +" : " events, +") + std::to_string(S.mergeTk) +
             (S.mergeTk == 1 ? " task, +" : " tasks, +") + std::to_string(S.mergeLs) + (S.mergeLs == 1 ? " list" : " lists"), 1);
    text(kU, S.M, y + 326, w, 40, "Replace all", 1);
    text(kT, S.M, y + 368, w, 30, "deletes everything now, then restores.", 1);
    const int gap = 8;
    const int bw = (w - gap) / 2;
    button(S.M, y + 420, bw, S.BH, "Merge", Act::RestoreMerge, 0, true);
    button(S.M + bw + gap, y + 420, bw, S.BH, "Replace all", Act::RestoreYes);
    button(S.M, y + 420 + S.BH + gap, w, S.BH, "Cancel", Act::RestoreNo);
    return;
  }
  const int rh = 58;
  const int perPage = (S.H - S.M - 48 - y) / rh;  // rows that fit above the pager
  int n = 0;
  int shownEnd = y;
  const auto row = [&](const char* label, const std::string& value, const Act act, const bool check, const bool checked) {
    const int at = n++;
    if (at < S.page * perPage || at >= (S.page + 1) * perPage) return;
    rbox(S.M, y, S.W - 2 * S.M, rh - 8, 2);
    text(kU, S.M + 12, y, S.W - 2 * S.M - 90, rh - 8, label, 0);
    if (check) {
      checkBox(S.W - S.M - 50, y + (rh - 8 - 34) / 2, 34, checked);
    } else {
      text(kT, S.W - S.M - 160, y, 150, rh - 8, value, 2);
    }
    addHit(S.M, y, S.W - 2 * S.M, rh - 8, act, 0);
    y += rh;
    shownEnd = y;
  };
  row("Week starts on", S.firstDay == 1 ? "Monday" : (S.firstDay == 0 ? "Sunday" : "Saturday"), Act::SetFirstDay, false, false);
  row("Week numbers", "", Act::ToggleWeeks, true, S.weekNums);
  row("Calendar grid", S.calGrid == 0 ? "None" : (S.calGrid == 1 ? "Light" : "Dark"), Act::CalGrid, false, false);
  row("Line under month", "", Act::HeadLine, true, S.headLine);
  row("12-hour clock", "", Act::ToggleClock, true, S.clock12);
  row("Your name tag", S.nick.empty() ? std::string("not set") : "@" + S.nick, Act::EditNick, false, false);
  row("Send multiple", "", Act::OpenMulti, false, false);
  row("Receive from nearby", "", Act::Receive, false, false);
  row("Sleep agenda", "", Act::ToggleAgenda, true, S.agenda);
  if (S.agenda) row("  Agenda size", S.agendaSize == 0 ? "Small" : (S.agendaSize == 1 ? "Normal" : (S.agendaSize == 3 ? "Max" : "Large")), Act::AgendaSize, false, false);
  if (S.agenda) row("  ...with tomorrow", "", Act::ToggleTomorrow, true, S.tomorrow);
  if (S.agenda) row("  Extended card", "", Act::AgendaExt, true, S.agendaExt);
  if (S.agenda && S.agendaExt) row("    Text size", S.agendaFont == 0 ? "Small" : (S.agendaFont == 1 ? "Medium" : "Large"), Act::AgendaFont, false, false);
  if (S.agenda && S.agendaExt) row("    Position", S.agendaTop ? "Top" : "Bottom", Act::AgendaPos, false, false);
  row("Backup now", S.bakWhen.empty() ? std::string("none yet") : S.bakWhen.substr(0, 10), Act::Backup, false, false);
  row("Restore backup", "", Act::Restore, false, false);
  row("Calendar feeds (.ics)", "", Act::OpenFeeds, false, false);
  S.pages = std::max(1, (n + perPage - 1) / perPage);
  if (S.page >= S.pages) {  // an option folded away on a later page
    S.page = S.pages - 1;
    S.dirty = true;
  }
  y = shownEnd + 6;
  const bool last = S.page + 1 >= S.pages;
  if (last) text(kT, S.M, y, S.W - 2 * S.M, 24, "Edit in a browser: install the Daybook web plugin.", 0);
  if (!S.message.empty()) text(kT, S.M, last ? y + 28 : y, S.W - 2 * S.M, 24, S.message, 0);  // above the pager on a full page
  if (last) text(kT, S.M, y + 56, S.W - 2 * S.M, 24, std::string("Daybook ") + kVersion, 0);
  if (S.pages > 1) pager(S.H - S.M);
}

}  // namespace app
