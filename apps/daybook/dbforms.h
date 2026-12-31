#pragma once

// The forms (event, task, list) and the pickers (choice list, month of days, time wheels,
// month and year).

#include "dbscreens.h"

namespace app {

constexpr int kLabelW = 104;

struct Box {
  int x, y, w, h;
};

inline Box rowBox(const int y, const char* label) {
  text(kT, S.M, y, kLabelW, S.RH - 6, label, 0);
  return Box{S.M + kLabelW, y, S.W - 2 * S.M - kLabelW, S.RH - 6};
}

// A label and a bordered value; a tap on it does `act`.
inline void valueRow(const int y, const char* label, const std::string& value, const Act act, const int32_t v) {
  const Box b = rowBox(y, label);
  rbox(b.x, b.y, b.w, b.h, 2);
  text(kU, b.x + 10, b.y, b.w - 20, b.h, value, 0);
  addHit(b.x, b.y, b.w, b.h, act, v);
}

// A label and a tick box.
inline void checkRow(const int y, const char* label, const bool checked, const Act act, const int32_t v, const char* what = "") {
  const Box b = rowBox(y, label);
  checkBox(b.x + 4, b.y + (b.h - 34) / 2, 34, checked);
  if (what[0]) text(kU, b.x + 52, b.y, b.w - 60, b.h, what, 0);
  addHit(b.x, b.y, b.w, b.h, act, v);
}

// A date box and (optionally) a time box side by side.
inline void whenRow(const int y, const char* label, const std::string& date, const Act act, const int32_t vDate, const bool hasTime,
                    const std::string& time, const int32_t vTime) {
  const Box b = rowBox(y, label);
  const int dw = hasTime ? b.w * 54 / 100 : b.w;
  rbox(b.x, b.y, dw, b.h, 2);
  text(kU, b.x + 10, b.y, dw - 20, b.h, date, 0);
  addHit(b.x, b.y, dw, b.h, act, vDate);
  if (hasTime) {
    const int tx = b.x + dw + 8;
    rbox(tx, b.y, b.w - dw - 8, b.h, 2);
    text(kU, tx + 6, b.y, b.w - dw - 20, b.h, time, 1);
    addHit(tx, b.y, b.w - dw - 8, b.h, act, vTime);
  }
}

// "- 5  - 1   2 weeks   + 1  + 5" for the repeat interval.
inline void everyRow(const int y, const int every, const cal::Repeat r) {
  const Box b = rowBox(y, "EVERY");
  const int bw = 46, g = 4;
  const char* unit = r == cal::Repeat::Daily ? "day" : (r == cal::Repeat::Weekly ? "week" : (r == cal::Repeat::Monthly ? "month" : "year"));
  button(b.x, b.y, bw, b.h, "-5", Act::Every, -5);
  button(b.x + bw + g, b.y, bw, b.h, "-1", Act::Every, -1);
  button(b.x + b.w - 2 * bw - g, b.y, bw, b.h, "+1", Act::Every, 1);
  button(b.x + b.w - bw, b.y, bw, b.h, "+5", Act::Every, 5);
  const int mx = b.x + 2 * bw + 2 * g + 4;
  text(kU, mx, b.y, b.w - 4 * bw - 4 * g - 8, b.h, std::to_string(every) + " " + unit + (every == 1 ? "" : "s"), 1);
}

inline void formBar(const bool withDelete) {
  if (withDelete) {
    const char* labels[3] = {"Cancel", "Delete", "Save"};
    const Act acts[3] = {Act::Back, Act::Delete, Act::Save};
    bottomBar(3, labels, acts);
  } else {
    const char* labels[2] = {"Cancel", "Save"};
    const Act acts[2] = {Act::Back, Act::Save};
    bottomBar(2, labels, acts);
  }
}

// ---- the event form --------------------------------------------------------------------------------

inline void drawForm() {
  const cal::Event& d = S.draft;
  int y = header(S.editIndex >= 0 ? "Edit event" : "New event");
  const int rh = S.RH;
  valueRow(y, "NAME", d.title.empty() ? std::string("tap to type") : show(d.title), Act::Field, FTitle);
  y += rh;
  valueRow(y, "PLACE", d.location.empty() ? std::string("-") : show(d.location), Act::Field, FPlace);
  y += rh;
  valueRow(y, "NOTE", d.note.empty() ? std::string("-") : show(d.note), Act::Field, FNote);
  y += rh;
  checkRow(y, "ALL DAY", d.allDay, Act::Field, FAllDay);
  y += rh;
  whenRow(y, "STARTS", niceDay(d.start), Act::Field, FStartDate, !d.allDay, clockText(d.startMin), FStartTime);
  y += rh;
  whenRow(y, "ENDS", niceDay(d.end), Act::Field, FEndDate, !d.allDay, clockText(d.endMin > 0 || d.end != d.start ? d.endMin : d.startMin), FEndTime);
  y += rh;
  valueRow(y, "REPEAT", repeatName(d.repeat), Act::Field, FRepeat);
  y += rh;
  if (d.repeat == cal::Repeat::Dates) {
    valueRow(y, "DAYS", std::to_string(d.dates.size() + 1) + " days picked", Act::Field, FDates);
    y += rh;
  } else if (d.repeat != cal::Repeat::None) {
    everyRow(y, d.every, d.repeat);
    y += rh;
    valueRow(y, "UNTIL", d.hasUntil ? niceDay(d.until) : std::string("never"), Act::Field, FUntil);
    y += rh;
  }
  if (S.editIndex < 0) {
    checkRow(y, "TASK", S.draftTodo, Act::Field, FTodo, "make it a task");
    y += rh;
    if (S.draftTodo) {
      valueRow(y, "LIST", show(listName(S.draftList)), Act::Field, FList);
      y += rh;
    }
  }
  formBar(false);
  if (!S.message.empty()) text(kT, S.M, S.H - S.BH - S.M - 34, S.W - 2 * S.M, 28, S.message, 1);
}

inline void drawTaskForm() {
  const cal::Task& t = S.tdraft;
  int y = header(S.taskEdit >= 0 ? "Edit task" : "New task");
  const int rh = S.RH;
  valueRow(y, "NAME", t.title.empty() ? std::string("tap to type") : show(t.title), Act::TField, TTitle);
  y += rh;
  valueRow(y, "NOTE", t.note.empty() ? std::string("-") : show(t.note), Act::TField, TNote);
  y += rh;
  valueRow(y, "LIST", show(listName(t.list)), Act::TField, TList);
  y += rh;
  valueRow(y, "DUE", t.hasDue ? niceDay(t.due) : std::string("no date"), Act::TField, TDue);
  y += rh;
  if (t.hasDue) {
    valueRow(y, "REPEAT", repeatName(t.repeat), Act::TField, TRepeat);
    y += rh;
    if (t.repeat == cal::Repeat::Dates) {
      valueRow(y, "DAYS", std::to_string(t.dates.size() + 1) + " days picked", Act::TField, TDates);
      y += rh;
    } else if (t.repeat != cal::Repeat::None) {
      everyRow(y, t.every, t.repeat);
      y += rh;
    }
  }
  checkRow(y, "STAR", t.star, Act::TField, TStar, "important");
  y += rh;
  if (S.taskEdit >= 0) {
    checkRow(y, "DONE", t.done, Act::TField, TDone, "finished");
    y += rh;
  }
  if (S.confirmDelete) {
    const int gap = 8;
    const int bw = (S.W - 2 * S.M - gap) / 2;
    const int by = S.H - S.BH - S.M;
    text(kU, S.M, by - 50, S.W - 2 * S.M, 40, "Delete this task?", 1);
    button(S.M, by, bw, S.BH, "Delete", Act::DeleteAll, 0, true);
    button(S.M + bw + gap, by, bw, S.BH, "Cancel", Act::CancelDelete);
    return;
  }
  formBar(S.taskEdit >= 0);
  if (!S.message.empty()) text(kT, S.M, S.H - S.BH - S.M - 34, S.W - 2 * S.M, 28, S.message, 1);
}

inline void drawListForm() {
  int y = header(S.listEdit >= 0 ? "Edit list" : "New list");
  valueRow(y, "NAME", S.ldraft.name.empty() ? std::string("tap to type") : show(S.ldraft.name), Act::ListName, 0);
  if (S.listEdit >= 0 && S.lists.size() > 1 && !S.confirmDelete) {  // change the order of the lists
    const size_t at = static_cast<size_t>(S.listEdit);
    const int gap = 8;
    const int bw = (S.W - 2 * S.M - gap) / 2;
    const int by = y + S.RH + 16;
    text(kT, S.M, by, S.W - 2 * S.M, 28, "Position " + std::to_string(at + 1) + " of " + std::to_string(S.lists.size()), 1);
    if (at > 0 && at + 1 < S.lists.size()) {
      button(S.M, by + 34, bw, S.BH, "Move up", Act::ListUp);
      button(S.M + bw + gap, by + 34, bw, S.BH, "Move down", Act::ListDown);
    } else if (at > 0) {
      button(S.M, by + 34, S.W - 2 * S.M, S.BH, "Move up", Act::ListUp);
    } else {
      button(S.M, by + 34, S.W - 2 * S.M, S.BH, "Move down", Act::ListDown);
    }
  }
  const bool canDelete = S.listEdit >= 0 && static_cast<size_t>(S.listEdit) < S.lists.size() &&
                         S.lists[static_cast<size_t>(S.listEdit)].id != cal::kMainList;
  if (S.confirmDelete) {
    const int gap = 8;
    const int bw = (S.W - 2 * S.M - gap) / 2;
    const int by = S.H - S.BH - S.M;
    text(kU, S.M, by - 90, S.W - 2 * S.M, 40, "Delete the list", 1);
    text(kT, S.M, by - 50, S.W - 2 * S.M, 30, "and all its tasks?", 1);
    button(S.M, by, bw, S.BH, "Delete", Act::DeleteAll, 0, true);
    button(S.M + bw + gap, by, bw, S.BH, "Cancel", Act::CancelDelete);
    return;
  }
  formBar(canDelete);
  if (!S.message.empty()) text(kT, S.M, S.H - S.BH - S.M - 34, S.W - 2 * S.M, 28, S.message, 1);
}

// ---- a list of choices instead of arrows -------------------------------------------------------------

inline std::vector<std::string> choiceOptions(int& selected, std::string& title) {
  std::vector<std::string> out;
  selected = 0;
  switch (S.chFor) {
    case ChoiceFor::EventRepeat:
    case ChoiceFor::TaskRepeat: {
      title = "Repeat";
      const cal::Repeat now = S.chFor == ChoiceFor::EventRepeat ? S.draft.repeat : S.tdraft.repeat;
      selected = static_cast<int>(now);
      for (int i = 0; i <= static_cast<int>(cal::Repeat::Dates); ++i) {
        out.push_back(i == static_cast<int>(cal::Repeat::Dates) ? std::string("Pick days...") : repeatName(static_cast<cal::Repeat>(i)));
      }
      break;
    }
    case ChoiceFor::EventList:
    case ChoiceFor::TaskList: {
      title = "List";
      const uint32_t now = S.chFor == ChoiceFor::EventList ? S.draftList : S.tdraft.list;
      for (size_t i = 0; i < S.lists.size(); ++i) {
        out.push_back(show(S.lists[i].name));
        if (S.lists[i].id == now) selected = static_cast<int>(i);
      }
      break;
    }
  }
  return out;
}

inline void drawChoice() {
  int sel = 0;
  std::string title;
  const std::vector<std::string> opts = choiceOptions(sel, title);
  int y = header(title);
  const int rh = 64;
  const int bottom = S.H - S.M;
  const bool paged = opts.size() * static_cast<size_t>(rh) > static_cast<size_t>(bottom - y);
  const int perPage = std::max(1, (bottom - y - (paged ? 52 : 0)) / rh);
  S.pages = std::max(1, static_cast<int>((opts.size() + static_cast<size_t>(perPage) - 1) / static_cast<size_t>(perPage)));
  S.page = std::clamp(S.page, 0, S.pages - 1);
  for (size_t i = static_cast<size_t>(S.page * perPage); i < opts.size() && static_cast<int>(i) < (S.page + 1) * perPage; ++i) {
    const bool on = static_cast<int>(i) == sel;
    if (on) {
      rfill(S.M, y, S.W - 2 * S.M, rh - 8);
    } else {
      rbox(S.M, y, S.W - 2 * S.M, rh - 8, 2);
    }
    text(kU, S.M + 16, y, S.W - 2 * S.M - 80, rh - 8, opts[i], 0, !on);
    if (on) tick(S.W - S.M - 54, y + (rh - 8 - 34) / 2, 34, false);
    addHit(S.M, y, S.W - 2 * S.M, rh - 8, Act::Choose, static_cast<int32_t>(i));
    y += rh;
  }
  if (S.pages > 1) pager(bottom);
}

// ---- a month of days ---------------------------------------------------------------------------------

inline bool dateIsPicked(const cal::Day day) {
  const std::vector<cal::Day>& v = S.dpTarget == DateTarget::TaskDates ? S.tdraft.dates : S.draft.dates;
  return std::find(v.begin(), v.end(), day) != v.end();
}

inline void drawDatePick() {
  static const char* const kTitle[] = {"Starts", "Ends", "Until", "Due", "Pick days", "Pick days", "Copy to"};
  const bool multi = S.dpTarget == DateTarget::Dates || S.dpTarget == DateTarget::TaskDates;
  int y = header(kTitle[static_cast<int>(S.dpTarget)]);
  const int nh = 48, bw = 56;
  button(S.M, y, bw, nh, "<<", Act::DateStep, -12);
  button(S.M + bw + 6, y, bw, nh, "<", Act::DateStep, -1);
  button(S.W - S.M - bw, y, bw, nh, ">>", Act::DateStep, 12);
  button(S.W - S.M - 2 * bw - 6, y, bw, nh, ">", Act::DateStep, 1);
  text(kU, S.M + 2 * bw + 12, y, S.W - 2 * S.M - 4 * bw - 24, nh, std::string(kMon[S.dpMonth - 1]) + " " + std::to_string(S.dpYear), 1);
  y += nh + 6;
  const int cw = (S.W - 2 * S.M) / 7;
  for (int i = 0; i < 7; ++i) text(kT, S.M + i * cw, y, cw, 22, kDow[(S.firstDay + i) % 7], 1);
  y += 24;

  bool clearable = false, has = true;
  cal::Day cur = S.today;
  switch (S.dpTarget) {
    case DateTarget::Start:
      cur = S.draft.start;
      break;
    case DateTarget::End:
      cur = S.draft.end;
      break;
    case DateTarget::Until:
      clearable = true;
      has = S.draft.hasUntil;
      cur = S.draft.until;
      break;
    case DateTarget::Due:
      clearable = true;
      has = S.tdraft.hasDue;
      cur = S.tdraft.due;
      break;
    case DateTarget::Dates:
      cur = S.draft.start;
      break;
    case DateTarget::TaskDates:
      cur = S.tdraft.due;
      break;
    case DateTarget::CopyTo:
      has = false;
      break;
  }
  int barY;
  if (multi) {
    const char* labels[2] = {"Done", "Clear"};
    const Act acts[2] = {Act::DateDone, Act::DateClear};
    barY = bottomBar(2, labels, acts);
  } else if (clearable) {
    const char* labels[3] = {"Cancel", "Today", S.dpTarget == DateTarget::Until ? "Never" : "No date"};
    const Act acts[3] = {Act::Back, Act::DateDay, Act::DateClear};
    const int32_t vals[3] = {0, S.today, 0};
    barY = bottomBar(3, labels, acts, vals);
  } else {
    const char* labels[2] = {"Cancel", "Today"};
    const Act acts[2] = {Act::Back, Act::DateDay};
    const int32_t vals[2] = {0, S.today};
    barY = bottomBar(2, labels, acts, vals);
  }
  if (multi) {
    const size_t n = (S.dpTarget == DateTarget::Dates ? S.draft.dates.size() : S.tdraft.dates.size()) + 1;
    text(kT, S.M, barY - 30, S.W - 2 * S.M, 26, S.message.empty() ? std::to_string(n) + " days. Tap days to add or remove." : S.message, 1);
  }
  const int ch = std::clamp((barY - 34 - y) / 6, 40, 72);
  const cal::Day first = cal::daysFromCivil(S.dpYear, S.dpMonth, 1);
  const int offset = (cal::weekday(first) + 7 - S.firstDay) % 7;
  const int n = cal::daysInMonth(S.dpYear, S.dpMonth);
  for (int d = 1; d <= n; ++d) {
    const int cell = offset + d - 1;
    const int x = S.M + (cell % 7) * cw;
    const int cy = y + (cell / 7) * ch;
    const cal::Day day = first + d - 1;
    const bool picked = multi && dateIsPicked(day);
    const bool sel = picked || (!multi && has && day == cur) || (multi && day == cur);
    if (sel) {
      rfill(x + 2, cy + 2, cw - 4, ch - 4, true, 8);
    } else if (S.clockKnown && day == S.today) {
      rbox(x + 2, cy + 2, cw - 4, ch - 4, 2, 8);
    }
    text(kU, x, cy, cw, ch, std::to_string(d), 1, !sel);
    addHit(x, cy, cw, ch, Act::DateDay, day);
  }
}

// ---- time wheels -------------------------------------------------------------------------------------------

inline int hourStep(const int h, const int delta) {
  if (S.clock12) return (h / 12) * 12 + ((h % 12 + delta) % 12 + 12) % 12;
  return ((h + delta) % 24 + 24) % 24;
}

inline std::string two(const int v) {
  char b[16];
  std::snprintf(b, sizeof b, "%02d", v);
  return b;
}

inline std::string hourText(const int h) { return S.clock12 ? std::to_string(h % 12 == 0 ? 12 : h % 12) : two(h); }

// One wheel: arrows, five rows with the picked one in the middle. wheel 0 = hours, 1 = minutes.
inline void drawWheel(const int wheel, const int cx, const int top) {
  const int cw = 150, rowH = 58, ah = 46;
  const int x = cx - cw / 2;
  rbox(x, top, cw, ah, 2);
  triangle(cx, top + ah / 2, 24, true);
  addHit(x, top, cw, ah, Act::TimeStep, wheel * 16 + (-1 + 8), true);
  const int h = S.tpMin / 60, m = S.tpMin % 60;
  for (int off = -2; off <= 2; ++off) {
    const int y = top + ah + 4 + (off + 2) * rowH;
    const std::string label = wheel == 0 ? hourText(hourStep(h, off)) : two(((m + 5 * off) % 60 + 60) % 60);
    if (off == 0) {
      rfill(x, y, cw, rowH - 4);
      text(kL, x, y, cw, rowH - 4, label, 1, false);
    } else {
      text(kU, x, y, cw, rowH - 4, label, 1);
    }
    addHit(x, y, cw, rowH - 4, Act::TimeRow, wheel * 16 + (off + 8), true);
  }
  const int by = top + ah + 4 + 5 * rowH;
  rbox(x, by, cw, ah, 2);
  triangle(cx, by + ah / 2, 24, false);
  addHit(x, by, cw, ah, Act::TimeStep, wheel * 16 + (1 + 8), true);
}

inline void drawTimePick() {
  int y = header(S.tpFor == TimeFor::Start ? "Start time" : "End time");
  text(kL, S.M, y, S.W - 2 * S.M, 66, clockText(S.tpMin), 1);
  y += 74;
  const int left = S.W / 2 - 104, right = S.W / 2 + 104;
  drawWheel(0, left, y);
  drawWheel(1, right, y);
  text(kL, S.W / 2 - 20, y + 46 + 4 + 2 * 58, 40, 54, ":", 1);
  const int under = y + 46 + 4 + 5 * 58 + 46 + 10;
  if (S.clock12) {
    const bool pm = S.tpMin >= 720;
    button(left - 70, under, 68, 46, "AM", Act::TimeAmPm, 0, !pm);
    button(left + 2, under, 68, 46, "PM", Act::TimeAmPm, 1, pm);
  }
  button(right - 70, under, 68, 46, "-1 min", Act::TimeFine, -1);
  button(right + 2, under, 68, 46, "+1 min", Act::TimeFine, 1);
  const char* labels[2] = {"Cancel", "OK"};
  const Act acts[2] = {Act::Back, Act::TimeOk};
  bottomBar(2, labels, acts);
}

// ---- go to a month ---------------------------------------------------------------------------------------------

inline void drawPick() {
  int y = header("Go to");
  const int nh = 52;
  button(S.M, y, 70, nh, "<", Act::PickYearStep, -1);
  button(S.W - S.M - 70, y, 70, nh, ">", Act::PickYearStep, 1);
  text(kU, S.M + 76, y, S.W - 2 * S.M - 152, nh, std::to_string(S.pickYear), 1);
  y += nh + 12;
  const int gap = 8;
  const int bw = (S.W - 2 * S.M - 2 * gap) / 3;
  const int bh = 76;
  for (int m = 0; m < 12; ++m) {
    const int x = S.M + (m % 3) * (bw + gap);
    const int by = y + (m / 3) * (bh + gap);
    const bool now = S.pickYear == S.year && m + 1 == S.month;
    if (now) {
      rfill(x, by, bw, bh);
    } else {
      rbox(x, by, bw, bh, 2);
    }
    text(kU, x + 4, by, bw - 8, bh, kMonth[m], 1, !now);
    addHit(x, by, bw, bh, Act::PickMonth, m + 1);
  }
  const char* labels[2] = {"Cancel", "This month"};
  const Act acts[2] = {Act::Back, Act::Today};
  bottomBar(2, labels, acts);
}

}  // namespace app
