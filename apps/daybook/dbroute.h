#pragma once

// Taps to changes: navigation, the keyboard, the pickers, and the per-frame input loop.

#include "dblink.h"
#include "dbviews_extra.h"

namespace app {

inline View home() { return S.homeList ? View::List : View::Month; }

inline void changed() {
  // The Undo bar stays on the screen it first showed on; the next screen change drops it.
  if (S.trash.kind == Trash::Kind::None) {
    S.trashSeen = false;
  } else if (!S.trashSeen) {
    S.trashSeen = true;
    S.trashView = S.view;
  } else if (S.view != S.trashView) {
    S.trash = Trash{};
    S.trashSeen = false;
  }
  S.dirty = true;
}

inline void go(const View v) {
  if (v != View::Todo) selExit();
  if (v != View::MoveDay && v != View::Pick) dayExit();
  S.stack.push_back(S.view);
  S.view = v;
  S.page = 0;
  S.confirmDelete = false;
  S.confirmRestore = false;
}

inline void back() {
  S.confirmDelete = false;
  S.confirmRestore = false;
  if (S.view == View::Todo && g_selMode) {  // Back leaves select mode first
    if (g_selAsk != 0) {
      g_selAsk = 0;
    } else {
      selExit();
    }
    return;
  }
  if (S.view == View::Day && g_dayMode) {
    if (g_dayAsk != 0) {
      g_dayAsk = 0;
    } else {
      dayExit();
    }
    return;
  }
  if (S.view == View::MoveDay) S.selected = g_moveFrom;  // then back to the day
  if (S.view == View::MultiTasks && M.openList >= 0) {  // from one list's tasks to the lists
    M.openList = -1;
    S.page = 0;
    return;
  }
  if (S.view == View::Nearby) stopNearby();
  if (S.view == View::Year || S.view == View::Week || S.view == View::Feeds) {
    S.view = (S.view == View::Feeds) ? View::Settings : View::Month;
    return;
  }
  if (S.stack.empty()) {
    if (S.view == home()) {
      S.leave = true;
    } else {
      S.view = home();
    }
    return;
  }
  S.view = S.stack.back();
  S.stack.pop_back();
  S.page = 0;
}

// ---- the keyboard ------------------------------------------------------------------------------------

inline void askKb(const Kb which, const char* title, const std::string& current, const size_t limit) {
  std::string cur = current;
  if (cur.size() > 250) cur.resize(cutAt(cur, 250));
  if (ui_keyboard_open(title, cur.c_str(), static_cast<int32_t>(limit), XSLATE_KB_TEXT) != 0) S.kb = which;
}

inline std::string trimmed(const std::string& s) {
  const size_t a = s.find_first_not_of(' ');
  const size_t b = s.find_last_not_of(' ');
  return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

inline void kbDone(const std::string& raw) {
  const std::string text = trimmed(raw);
  switch (S.kb) {
    case Kb::EventTitle:
      S.draft.title = cal::capitalizeFirst(text);
      break;
    case Kb::EventPlace:
      S.draft.location = text;
      break;
    case Kb::EventNote:
      S.draft.note = text;
      break;
    case Kb::TaskTitle:
      S.tdraft.title = cal::capitalizeFirst(text);
      break;
    case Kb::TaskNote:
      S.tdraft.note = text;
      break;
    case Kb::ListName:
      S.ldraft.name = cal::capitalizeFirst(text);
      break;
    case Kb::Nick: {
      std::string n = text;
      for (char& c : n) {
        if (c == '\t' || c == '@' || c == ',') c = ' ';
      }
      n = trimmed(n);
      if (n.size() > cal::kMaxFrom) n.resize(cutAt(n, cal::kMaxFrom));
      S.nick = n;
      saveSettings();
      break;
    }
    case Kb::Find:
      S.search = text;
      S.page = 0;
      break;
    case Kb::FeedUrl:
      handleFeedUrlKb(text);
      break;
    case Kb::None:
      break;
  }
}

inline void pollKeyboard() {
  if (S.kb == Kb::None) return;
  char buf[320] = {};
  const int32_t r = ui_keyboard_poll(buf, sizeof buf);
  if (r == 0) return;
  if (r > 0) kbDone(buf);
  S.kb = Kb::None;
  changed();
}

// ---- pickers --------------------------------------------------------------------------------------------

inline void openDatePick(const DateTarget target) {
  S.dpTarget = target;
  cal::Day cur = S.today;
  switch (target) {
    case DateTarget::Start:
    case DateTarget::Dates:
      cur = S.draft.start;
      break;
    case DateTarget::End:
      cur = S.draft.end;
      break;
    case DateTarget::Until:
      cur = S.draft.hasUntil ? S.draft.until : std::max(S.draft.end, S.draft.start);
      break;
    case DateTarget::Due:
      cur = S.tdraft.hasDue ? S.tdraft.due : S.selected;
      break;
    case DateTarget::TaskDates:
      cur = S.tdraft.due;
      break;
    case DateTarget::CopyTo:
      cur = S.today;
      break;
  }
  const cal::Date d = cal::civilFromDays(cur);
  S.dpYear = d.y;
  S.dpMonth = d.m;
  go(View::DatePick);
}

inline void toggleDay(std::vector<cal::Day>& v, const cal::Day day, const cal::Day start) {
  if (day == start) {
    S.message = "That is the first day";
    return;
  }
  const auto at = std::find(v.begin(), v.end(), day);
  if (at != v.end()) {
    v.erase(at);
  } else if (v.size() >= cal::kMaxDates) {
    S.message = "Most " + std::to_string(cal::kMaxDates + 1) + " days";
  } else {
    v.push_back(day);
    std::sort(v.begin(), v.end());
  }
}

inline void applyDate(const bool clear, const cal::Day picked) {
  const cal::Day day = cal::clampDay(picked);
  if (S.dpTarget == DateTarget::Dates) {
    if (clear) {
      S.draft.dates.clear();
    } else {
      toggleDay(S.draft.dates, day, S.draft.start);
    }
    return;
  }
  if (S.dpTarget == DateTarget::TaskDates) {
    if (clear) {
      S.tdraft.dates.clear();
    } else {
      toggleDay(S.tdraft.dates, day, S.tdraft.due);
    }
    return;
  }
  if (S.dpTarget == DateTarget::CopyTo) {
    back();
    copyTo(day);
    return;
  }
  switch (S.dpTarget) {
    case DateTarget::Start: {
      const cal::Day span = S.draft.end - S.draft.start;
      S.draft.start = day;
      S.draft.end = std::max(cal::clampDay(day + span), S.draft.start);  // moving the start carries the end
      break;
    }
    case DateTarget::End:
      S.draft.end = std::max(day, S.draft.start);
      break;
    case DateTarget::Until:
      S.draft.hasUntil = !clear;
      if (!clear) S.draft.until = std::max(day, S.draft.start);
      break;
    case DateTarget::Due:
      S.tdraft.hasDue = !clear;
      if (clear) {
        S.tdraft.repeat = cal::Repeat::None;  // a repeat needs a due day
        S.tdraft.dates.clear();
      } else {
        S.tdraft.due = day;
      }
      break;
    default:
      break;
  }
  back();
}

inline void openTimePick(const TimeFor which) {
  S.tpFor = which;
  if (which == TimeFor::Start) {
    S.tpMin = S.draft.startMin;
  } else {
    S.tpMin = (S.draft.endMin > 0 || S.draft.end != S.draft.start) ? S.draft.endMin : std::min(S.draft.startMin + 60, 1439);
  }
  go(View::TimePick);
}

inline void timeWheel(const int wheel, const int rows) {
  const int h = S.tpMin / 60, m = S.tpMin % 60;
  if (wheel == 0) {
    S.tpMin = hourStep(h, rows) * 60 + m;
  } else {
    S.tpMin = h * 60 + ((m + 5 * rows) % 60 + 60) % 60;
  }
}

inline void applyTime() {
  cal::Event& d = S.draft;
  if (S.tpFor == TimeFor::Start) {
    const int span = d.end == d.start ? std::max(0, d.endMin - d.startMin) : 0;
    d.startMin = static_cast<int16_t>(S.tpMin);
    if (d.end == d.start) d.endMin = static_cast<int16_t>(std::clamp(S.tpMin + (span > 0 ? span : 60), 0, 1439));
  } else {
    d.endMin = static_cast<int16_t>(S.tpMin);
    if (d.end == d.start && d.endMin < d.startMin) d.endMin = d.startMin;
  }
}

inline void choose(const int v) {
  switch (S.chFor) {
    case ChoiceFor::EventRepeat: {
      S.draft.repeat = static_cast<cal::Repeat>(std::clamp(v, 0, 5));
      if (S.draft.repeat == cal::Repeat::None || S.draft.repeat == cal::Repeat::Dates) S.draft.hasUntil = false;
      if (S.draft.repeat != cal::Repeat::Dates) S.draft.dates.clear();
      back();
      if (S.draft.repeat == cal::Repeat::Dates) openDatePick(DateTarget::Dates);
      return;
    }
    case ChoiceFor::TaskRepeat: {
      S.tdraft.repeat = static_cast<cal::Repeat>(std::clamp(v, 0, 5));
      if (S.tdraft.repeat != cal::Repeat::Dates) S.tdraft.dates.clear();
      back();
      if (S.tdraft.repeat == cal::Repeat::Dates) openDatePick(DateTarget::TaskDates);
      return;
    }
    case ChoiceFor::EventList:
      if (v >= 0 && static_cast<size_t>(v) < S.lists.size()) S.draftList = S.lists[static_cast<size_t>(v)].id;
      break;
    case ChoiceFor::TaskList:
      if (v >= 0 && static_cast<size_t>(v) < S.lists.size()) S.tdraft.list = S.lists[static_cast<size_t>(v)].id;
      break;
  }
  back();
}

inline void openChoice(const ChoiceFor c) {
  S.chFor = c;
  go(View::Choice);
}

// ---- one tap -----------------------------------------------------------------------------------------------

inline void formField(const int field) {
  switch (field) {
    case FTitle:
      askKb(Kb::EventTitle, "EVENT NAME", S.draft.title, cal::kMaxTitle);
      return;
    case FPlace:
      askKb(Kb::EventPlace, "PLACE", S.draft.location, cal::kMaxLocation);
      return;
    case FNote:
      askKb(Kb::EventNote, "NOTE", S.draft.note, cal::kMaxNote);
      return;
    case FAllDay:
      S.draft.allDay = !S.draft.allDay;
      break;
    case FStartDate:
      openDatePick(DateTarget::Start);
      return;
    case FEndDate:
      openDatePick(DateTarget::End);
      return;
    case FStartTime:
      openTimePick(TimeFor::Start);
      return;
    case FEndTime:
      openTimePick(TimeFor::End);
      return;
    case FRepeat:
      openChoice(ChoiceFor::EventRepeat);
      return;
    case FUntil:
      openDatePick(DateTarget::Until);
      return;
    case FDates:
      openDatePick(DateTarget::Dates);
      return;
    case FTodo:
      S.draftTodo = !S.draftTodo;
      break;
    case FList:
      openChoice(ChoiceFor::EventList);
      return;
    default:
      break;
  }
  S.draft.start = cal::clampDay(S.draft.start);
  S.draft.end = std::max(cal::clampDay(S.draft.end), S.draft.start);
}

inline void taskField(const int field) {
  switch (field) {
    case TTitle:
      askKb(Kb::TaskTitle, "TASK", S.tdraft.title, cal::kMaxTaskTitle);
      return;
    case TNote:
      askKb(Kb::TaskNote, "NOTE", S.tdraft.note, cal::kMaxTaskNote);
      return;
    case TList:
      openChoice(ChoiceFor::TaskList);
      return;
    case TDue:
      openDatePick(DateTarget::Due);
      return;
    case TRepeat:
      openChoice(ChoiceFor::TaskRepeat);
      return;
    case TDates:
      openDatePick(DateTarget::TaskDates);
      return;
    case TStar:
      S.tdraft.star = !S.tdraft.star;
      break;
    case TDone:
      S.tdraft.done = !S.tdraft.done;
      S.tdraft.doneOn = S.tdraft.done ? S.today : 0;
      S.tdraft.doneMin = S.tdraft.done ? S.nowMin : -1;
      break;
    default:
      break;
  }
}

// Part 1 of the tap handler. The switch is split in pieces: the firmware's wasm compiler recurses once per
// nested block, and a single switch of ~100 cases overflowed its stack (crash on the first tap).
// Returns 0: not mine, 1: handled, 2: handled and no repaint wanted.
inline int route0(const Act act, const int32_t value) {
  switch (act) {
    case Act::Back:
      back();
      break;
    case Act::PrevMonth:
    case Act::NextMonth: {
      const int step = act == Act::NextMonth ? 1 : -1;
      const int m = S.year * 12 + (S.month - 1) + step;
      S.year = std::clamp(m / 12, 1970, 2200);
      S.month = m % 12 + 1;
      break;
    }
    case Act::Today:
      refreshToday();
      S.selected = S.today;
      openMonthOf(S.today);
      if (S.view == View::Pick) back();
      break;
    case Act::ToggleHome:
      S.homeList = !S.homeList;
      S.view = home();
      S.page = 0;
      saveSettings();
      break;
    case Act::OpenTodo:  // the Tasks button: the Lists screen; a list opens from there
      go(View::Lists);
      break;
    case Act::OpenSettings:
      go(View::Settings);
      break;
    case Act::OpenSearch:  // opens with the filters only: the keyboard comes when the box is tapped
      S.search.clear();
      S.searchKind = 0;
      S.searchWhen = 0;
      S.searchList = -1;
      S.page = 0;
      go(View::Search);
      break;
    case Act::SearchKind:
      S.searchKind = (S.searchKind + 1) % 3;
      S.page = 0;
      break;
    case Act::SearchWhen:
      S.searchWhen = (S.searchWhen + 1) % 3;
      S.page = 0;
      break;
    case Act::SearchList:
      ++S.searchList;
      if (S.searchList >= static_cast<int>(S.lists.size())) S.searchList = -1;
      S.page = 0;
      break;
    case Act::FindAgain:
      askKb(Kb::Find, "FIND", S.search, 40);
      return 2;
    case Act::PickDay: {
      if (S.view == View::MultiPick || S.view == View::MoveDay) {  // no jump into the day here: just look at it
        S.selected = value;
        openMonthOf(value);
        S.page = 0;
        break;
      }
      const bool again = value == S.selected;
      S.selected = value;
      openMonthOf(value);
      if (again) go(View::Day);
      break;
    }
    case Act::OpenDay:
      S.selected = value;
      go(View::Day);
      break;
    case Act::DayStep:
      dayClear();
      S.selected = cal::clampDay(S.selected + value);
      openMonthOf(S.selected);
      S.page = 0;
      break;
    case Act::AddEvent:
      startDraft(-1);
      go(View::Form);
      break;
    case Act::AddTask:
      startTaskDraft(-1, false, false);
      go(View::TaskForm);
      break;
    case Act::AddDayTask:
      startTaskDraft(-1, true, true);  // due that day, on the first list
      go(View::TaskForm);
      break;
    case Act::OpenEvent:
      S.detailIndex = value >> 17;
      S.detailDay = value & 0x1FFFF;
      go(View::Detail);
      break;
    case Act::OpenTask:
      S.taskShown = value;
      go(View::TaskDetail);
      break;
    default:
      return 0;
  }
  return 1;
}

// Part 2 of the tap handler. The switch is split in pieces: the firmware's wasm compiler recurses once per
// nested block, and a single switch of ~100 cases overflowed its stack (crash on the first tap).
// Returns 0: not mine, 1: handled, 2: handled and no repaint wanted.
inline int route1(const Act act, const int32_t value) {
  switch (act) {
    case Act::Edit:
      if (S.view == View::Detail) {
        startDraft(S.detailIndex);
        go(View::Form);
      } else if (S.view == View::TaskDetail) {
        startTaskDraft(S.taskShown, false, false);
        go(View::TaskForm);
      }
      break;
    case Act::Delete:
      S.confirmDelete = true;
      break;
    case Act::CancelDelete:
      S.confirmDelete = false;
      break;
    case Act::DeleteAll:
    case Act::DeleteFuture:
      if (S.view == View::Detail) {
        deleteEvent(act == Act::DeleteFuture ? 1 : 0);
        back();
      } else if (S.view == View::TaskDetail) {
        deleteTask(S.taskShown);
        back();
      } else if (S.view == View::TaskForm) {
        deleteTask(S.taskEdit);
        back();
        if (S.view == View::TaskDetail) back();
      } else if (S.view == View::ListForm) {
        deleteList(S.listEdit);
        back();
      }
      break;
    case Act::Save:
      if (S.view == View::Form) {
        if (saveDraft()) back();
      } else if (S.view == View::TaskForm) {
        if (saveTaskDraft()) {
          if (S.taskEdit < 0 && S.curList < S.lists.size()) S.curList = cal::listIndex(S.lists, S.tdraft.list);
          back();
        }
      } else if (S.view == View::ListForm) {
        if (S.ldraft.name.empty()) {
          S.message = "Give it a name first";
          break;
        }
        if (S.listEdit >= 0 && static_cast<size_t>(S.listEdit) < S.lists.size()) {
          S.lists[static_cast<size_t>(S.listEdit)].name = S.ldraft.name;
        } else {
          if (S.lists.size() >= cal::kMaxLists) {
            S.message = "Lists are full";
            break;
          }
          S.ldraft.id = cal::nextListId(S.lists);
          S.lists.push_back(S.ldraft);
        }
        if (!saveLists()) S.message = "Card write failed";
        back();
      }
      break;
    case Act::Field:
      formField(value);
      if (S.kb != Kb::None) return 2;
      break;
    case Act::TField:
      taskField(value);
      if (S.kb != Kb::None) return 2;
      break;
    case Act::Every:
      if (S.view == View::TaskForm) {
        S.tdraft.every = static_cast<uint16_t>(std::clamp(static_cast<int>(S.tdraft.every) + value, 1, 99));
      } else {
        S.draft.every = static_cast<uint16_t>(std::clamp(static_cast<int>(S.draft.every) + value, 1, 99));
      }
      break;
    case Act::Choose:
      choose(value);
      break;
    case Act::PagePrev:
      if (S.page > 0) --S.page;
      break;
    case Act::PageNext:
      if (S.page + 1 < S.pages) ++S.page;
      break;
    case Act::DateStep: {
      const int m = std::clamp(S.dpYear * 12 + (S.dpMonth - 1) + value, 1970 * 12, 2200 * 12 + 11);
      S.dpYear = m / 12;
      S.dpMonth = m % 12 + 1;
      break;
    }
    case Act::DateDay:
      applyDate(false, value);
      break;
    case Act::DateClear:
      applyDate(true, 0);
      break;
    case Act::DateDone:
      back();
      break;
    case Act::TimeRow:
      timeWheel(value / 16, (value % 16) - 8);
      break;
    default:
      return 0;
  }
  return 1;
}

// Part 3 of the tap handler. The switch is split in pieces: the firmware's wasm compiler recurses once per
// nested block, and a single switch of ~100 cases overflowed its stack (crash on the first tap).
// Returns 0: not mine, 1: handled, 2: handled and no repaint wanted.
inline int route2(const Act act, const int32_t value) {
  switch (act) {
    case Act::TimeStep:
      timeWheel(value / 16, ((value % 16) - 8) * 3);
      break;
    case Act::TimeFine:
      S.tpMin = (S.tpMin / 60) * 60 + ((S.tpMin % 60 + value) % 60 + 60) % 60;
      break;
    case Act::TimeAmPm:
      S.tpMin = (S.tpMin % 720) + value * 720;
      break;
    case Act::TimeOk:
      applyTime();
      back();
      break;
    case Act::Undo:
      restoreTrash();
      break;
    case Act::Copy:
      S.copyIsTask = S.view == View::TaskDetail;
      S.copySource = value;
      openDatePick(DateTarget::CopyTo);
      break;
    case Act::Send: {
      std::string payload;
      if (S.view == View::TaskDetail && S.taskShown >= 0 && static_cast<size_t>(S.taskShown) < S.tasks.size()) {
        cal::Task t = S.tasks[static_cast<size_t>(S.taskShown)];
        if (!S.nick.empty()) t.from = S.nick;
        payload = cal::serializeTasks({t});
      } else if (S.detailIndex >= 0 && static_cast<size_t>(S.detailIndex) < S.events.size()) {
        cal::Event e = S.events[static_cast<size_t>(S.detailIndex)];
        if (!S.nick.empty()) e.from = S.nick;
        payload = cal::serialize({e});
      }
      if (payload.empty()) break;
      startNearby(true, payload);
      go(View::Nearby);
      break;
    }
    case Act::Receive:
      startNearby(false, std::string());
      go(View::Nearby);
      break;
    case Act::Backup:
      S.message = backupNow();
      if (S.message.empty()) S.message = "Backup saved";
      break;
    case Act::Restore:
      loadBakInfo();
      if (S.bakWhen.empty()) {
        S.message = "No backup on the card yet";
      } else {
        int had = 0;
        bool full = false;
        mergeBackup(false, S.mergeEv, S.mergeTk, S.mergeLs, had, full);  // only counts what a merge would add
        S.confirmRestore = true;
      }
      break;
    case Act::RestoreMerge:
      S.confirmRestore = false;
      S.message = mergeNow();
      break;
    case Act::RestoreYes:
      S.confirmRestore = false;
      S.message = restoreNow();
      if (S.message.empty()) S.message = "Restored";
      break;
    case Act::RestoreNo:
      S.confirmRestore = false;
      break;
    case Act::ToggleTask:
      toggleTask(value);
      break;
    case Act::StopRepeat:
      if (S.taskShown >= 0 && static_cast<size_t>(S.taskShown) < S.tasks.size()) {
        cal::Task& t = S.tasks[static_cast<size_t>(S.taskShown)];
        t.repeat = cal::Repeat::None;
        t.every = 1;
        t.dates.clear();
        if (!saveTasks()) S.message = "Card write failed";
      }
      break;
    case Act::OpenLists:
      if (!S.stack.empty() && S.stack.back() == View::Lists) {
        back();
      } else {
        go(View::Lists);
      }
      break;
    case Act::SelectList:
      if (value >= 0 && static_cast<size_t>(value) < S.lists.size()) S.curList = static_cast<size_t>(value);
      if (!S.stack.empty() && S.stack.back() == View::Todo) {
        back();
      } else {
        S.stack.push_back(View::Lists);  // Back from the list returns to the Lists screen
        S.view = View::Todo;
        S.page = 0;
      }
      break;
    default:
      return 0;
  }
  return 1;
}

// Part 4 of the tap handler. The switch is split in pieces: the firmware's wasm compiler recurses once per
// nested block, and a single switch of ~100 cases overflowed its stack (crash on the first tap).
// Returns 0: not mine, 1: handled, 2: handled and no repaint wanted.
inline int route3(const Act act, const int32_t value) {
  switch (act) {
    case Act::NewList:
      if (S.lists.size() >= cal::kMaxLists) {
        S.message = "Lists are full";
        break;
      }
      S.ldraft = cal::TaskList{};
      S.listEdit = -1;
      go(View::ListForm);
      break;
    case Act::EditList:
      if (value < 0 || static_cast<size_t>(value) >= S.lists.size()) break;
      S.ldraft = S.lists[static_cast<size_t>(value)];
      S.listEdit = value;
      go(View::ListForm);
      break;
    case Act::ListUp:
    case Act::ListDown: {
      const size_t at = S.listEdit < 0 ? S.lists.size() : static_cast<size_t>(S.listEdit);
      const size_t to = act == Act::ListUp ? at - 1 : at + 1;  // at - 1 wraps when at == 0 and is then out of range
      if (at >= S.lists.size() || to >= S.lists.size()) break;
      std::swap(S.lists[at], S.lists[to]);
      if (S.curList == at) {
        S.curList = to;
      } else if (S.curList == to) {
        S.curList = at;
      }
      S.listEdit = static_cast<int32_t>(to);
      if (!saveLists()) S.message = "Card write failed";
      break;
    }
    case Act::ListName:
      askKb(Kb::ListName, "LIST NAME", S.ldraft.name, cal::kMaxListName);
      return 2;
    case Act::OpenPicker:
      S.pickYear = S.year;
      go(View::Pick);
      break;
    case Act::PickYearStep:
      S.pickYear = std::clamp(S.pickYear + value, 1970, 2200);
      break;
    case Act::PickMonth: {
      S.year = S.pickYear;
      S.month = value;
      const cal::Date t = cal::civilFromDays(S.today);
      S.selected = (S.clockKnown && t.y == S.year && t.m == S.month) ? S.today : cal::daysFromCivil(S.year, S.month, 1);
      back();
      break;
    }
    case Act::SetFirstDay:
      S.firstDay = S.firstDay == 1 ? 0 : (S.firstDay == 0 ? 6 : 1);
      saveSettings();
      break;
    case Act::ToggleWeeks:
      S.weekNums = !S.weekNums;
      saveSettings();
      break;
    case Act::ToggleClock:
      S.clock12 = !S.clock12;
      saveSettings();
      break;
    case Act::ToggleAgenda:
      S.agenda = !S.agenda;
      saveSettings();
      pushSleepAgenda();
      break;
    case Act::AgendaSize:
      S.agendaSize = (S.agendaSize + 1) % 4;
      saveSettings();
      pushSleepAgenda();
      break;
    case Act::AgendaExt:
      S.agendaExt = !S.agendaExt;
      saveSettings();
      pushSleepAgenda();
      break;
    case Act::AgendaFont:
      S.agendaFont = (S.agendaFont + 1) % 3;
      saveSettings();
      pushSleepAgenda();
      break;
    case Act::AgendaPos:
      S.agendaTop = !S.agendaTop;
      saveSettings();
      pushSleepAgenda();
      break;
    case Act::ToggleTomorrow:
      S.tomorrow = !S.tomorrow;
      saveSettings();
      pushSleepAgenda();
      break;
    case Act::EditNick:
      askKb(Kb::Nick, "YOUR NAME TAG", S.nick, cal::kMaxFrom);
      return 2;
    default:
      return 0;
  }
  return 1;
}

// Part 5 of the tap handler. The switch is split in pieces: the firmware's wasm compiler recurses once per
// nested block, and a single switch of ~100 cases overflowed its stack (crash on the first tap).
// Returns 0: not mine, 1: handled, 2: handled and no repaint wanted.
inline int route4(const Act act, const int32_t value) {
  switch (act) {
    case Act::CancelNearby:
      back();
      break;
    case Act::OpenMulti:
      multiClear();
      go(View::MultiMenu);
      break;
    case Act::MultiCal:
      M.list = false;
      go(View::MultiPick);
      break;
    case Act::MultiTasksGo:
      go(View::MultiTasks);
      break;
    case Act::MultiView:
      M.list = !M.list;
      M.askIdx = -1;
      S.page = 0;
      break;
    case Act::MultiEv: {
      const int idx = value >> 17;
      const cal::Day start = value & 0x1FFFF;
      if (M.askIdx >= 0 || idx < 0 || static_cast<size_t>(idx) >= S.events.size()) break;
      const int st = multiEvState(idx, start);
      if (st == 2) {
        dropInt(M.evAll, idx);
      } else if (st == 1) {
        for (size_t i = M.evOne.size(); i-- > 0;) {
          if (M.evOne[i].idx == idx && M.evOne[i].start == start) M.evOne.erase(M.evOne.begin() + static_cast<long>(i));
        }
      } else if (S.events[static_cast<size_t>(idx)].repeat == cal::Repeat::None) {
        M.evAll.push_back(idx);
      } else {
        M.askIdx = idx;
        M.askStart = start;
      }
      break;
    }
    case Act::MultiAsk: {
      const int idx = M.askIdx;
      M.askIdx = -1;
      if (idx < 0 || static_cast<size_t>(idx) >= S.events.size() || value == 2) break;
      if (value == 0) {
        for (size_t i = M.evOne.size(); i-- > 0;) {
          if (M.evOne[i].idx == idx) M.evOne.erase(M.evOne.begin() + static_cast<long>(i));
        }
        M.evAll.push_back(idx);
      } else {
        const cal::Event& e = S.events[static_cast<size_t>(idx)];
        M.evOne.push_back(Multi::One{idx, M.askStart, M.askStart + (e.end - e.start)});
      }
      break;
    }
    case Act::MultiTask: {
      if (value < 0 || static_cast<size_t>(value) >= S.tasks.size()) break;
      const uint32_t list = S.tasks[static_cast<size_t>(value)].list;
      if (multiListOn(list)) {  // leaving one out of a ticked list: the list becomes its other tasks
        M.lists.erase(std::remove(M.lists.begin(), M.lists.end(), list), M.lists.end());
        for (size_t i = 0; i < S.tasks.size(); ++i) {
          if (S.tasks[i].list == list && static_cast<int>(i) != value && !hasInt(M.tasks, static_cast<int>(i))) M.tasks.push_back(static_cast<int>(i));
        }
      } else if (hasInt(M.tasks, value)) {
        dropInt(M.tasks, value);
      } else {
        M.tasks.push_back(value);
      }
      break;
    }
    case Act::MultiList: {
      if (value < 0 || static_cast<size_t>(value) >= S.lists.size()) break;
      const uint32_t id = S.lists[static_cast<size_t>(value)].id;
      if (multiListOn(id)) {
        M.lists.erase(std::remove(M.lists.begin(), M.lists.end(), id), M.lists.end());
      } else {
        M.lists.push_back(id);
      }
      for (size_t i = 0; i < S.tasks.size(); ++i) {
        if (S.tasks[i].list == id) dropInt(M.tasks, static_cast<int>(i));
      }
      break;
    }
    case Act::MultiClear:
      M.evAll.clear();
      M.evOne.clear();
      M.tasks.clear();
      M.lists.clear();
      M.askIdx = -1;
      break;
    case Act::MultiCancel:
      multiClear();
      back();
      if (S.view == View::MultiMenu) back();
      break;
    case Act::MultiSend: {
      const std::string payload = multiPayload();
      if (payload.empty()) break;
      startNearby(true, payload);
      go(View::Nearby);
      break;
    }
    case Act::CalGrid:
      S.calGrid = (S.calGrid + 1) % 3;
      saveSettings();
      break;
    case Act::HeadLine:
      S.headLine = !S.headLine;
      saveSettings();
      break;
    case Act::MultiOpen:
      M.openList = value;
      S.page = 0;
      break;
    case Act::SelEnter:
      g_selMode = true;
      g_sel.clear();
      g_selAsk = 0;
      break;
    case Act::SelExit:
      selExit();
      break;
    case Act::SelTask: {
      if (value < 0 || static_cast<size_t>(value) >= S.tasks.size()) break;
      const uint32_t id = S.tasks[static_cast<size_t>(value)].id;
      const auto at = std::find(g_sel.begin(), g_sel.end(), id);
      if (at != g_sel.end()) {
        g_sel.erase(at);
      } else {
        g_sel.push_back(id);
      }
      break;
    }
    case Act::SelAll: {
      if (S.curList >= S.lists.size()) break;
      const uint32_t list = S.lists[S.curList].id;
      size_t total = 0, on = 0;
      for (size_t i = 0; i < S.tasks.size(); ++i) {
        if (S.tasks[i].list != list) continue;
        ++total;
        if (selOn(static_cast<int>(i))) ++on;
      }
      g_sel.clear();
      if (on < total) {
        for (const cal::Task& t : S.tasks) {
          if (t.list == list) g_sel.push_back(t.id);
        }
      }
      break;
    }
    case Act::SelDone:
    case Act::SelOpen: {
      if (g_sel.empty()) {
        S.message = "Tick tasks first";
        break;
      }
      const std::vector<uint32_t> ids = g_sel;
      int n = 0;
      for (const uint32_t id : ids) {  // by id: finishing a repeating task adds the next one
        size_t at = S.tasks.size();
        for (size_t i = 0; i < S.tasks.size(); ++i) {
          if (S.tasks[i].id == id) {
            at = i;
            break;
          }
        }
        if (at >= S.tasks.size()) continue;
        if (act == Act::SelDone && !S.tasks[at].done) {
          cal::completeTask(S.tasks, at, S.today, S.nowMin);
          ++n;
        } else if (act == Act::SelOpen && S.tasks[at].done) {
          cal::Task& t = S.tasks[at];
          t.done = false;
          t.doneOn = 0;
          t.doneMin = -1;
          ++n;
        }
      }
      S.message = n == 0 ? std::string(act == Act::SelDone ? "Already done" : "Already open")
                         : (act == Act::SelDone ? "Marked " + std::to_string(n) + " done" : "Marked " + std::to_string(n) + " not done");
      if (!saveTasks()) S.message = "Card write failed";
      break;
    }
    case Act::SelDel:
      if (g_sel.empty()) {
        S.message = "Tick tasks first";
      } else {
        g_selAsk = 1;
      }
      break;
    case Act::SelDelDone: {
      size_t doneN = 0;
      if (S.curList < S.lists.size()) {
        for (const cal::Task& t : S.tasks) {
          if (t.list == S.lists[S.curList].id && t.done) ++doneN;
        }
      }
      if (doneN == 0) {
        S.message = "No done tasks here";
      } else {
        g_selAsk = 2;
      }
      break;
    }
    case Act::SelNo:
      g_selAsk = 0;
      break;
    case Act::SelYes: {
      const int ask = g_selAsk;
      g_selAsk = 0;
      const uint32_t list = S.curList < S.lists.size() ? S.lists[S.curList].id : 0;
      const std::vector<uint32_t> ids = g_sel;
      const size_t before = S.tasks.size();
      S.tasks.erase(std::remove_if(S.tasks.begin(), S.tasks.end(),
                                   [&](const cal::Task& t) {
                                     if (ask == 1) return std::find(ids.begin(), ids.end(), t.id) != ids.end();
                                     return ask == 2 && t.list == list && t.done;
                                   }),
                    S.tasks.end());
      const size_t n = before - S.tasks.size();
      S.trash = Trash{};
      g_sel.clear();
      S.message = "Deleted " + std::to_string(n) + (n == 1 ? " task" : " tasks");
      if (!saveTasks()) S.message = "Card write failed";
      break;
    }
    case Act::Nop:
      break;
    default:
      return 0;
  }
  return 1;
}

// Day select mode, the Move screen, and moving ticked tasks to another list.
inline int routeDay(const Act act, const int32_t value) {
  const auto toggle = [](std::vector<uint32_t>& v, const uint32_t id) {
    const auto at = std::find(v.begin(), v.end(), id);
    if (at != v.end()) {
      v.erase(at);
    } else {
      v.push_back(id);
    }
  };
  switch (act) {
    case Act::DayEnter:
      g_dayMode = true;
      dayClear();
      break;
    case Act::DayExit:
      dayExit();
      break;
    case Act::DayEv:
      if (value >= 0 && static_cast<size_t>(value) < S.events.size()) toggle(g_dEv, S.events[static_cast<size_t>(value)].id);
      break;
    case Act::DayTask:
      if (value >= 0 && static_cast<size_t>(value) < S.tasks.size()) toggle(g_dTask, S.tasks[static_cast<size_t>(value)].id);
      break;
    case Act::DayAll: {
      std::vector<cal::Occurrence> occ;
      cal::occurrencesOn(S.events, S.selected, occ);
      std::vector<size_t> due;
      cal::tasksDueOn(S.tasks, S.selected, due);
      size_t on = 0;
      for (const cal::Occurrence& o : occ) on += dayEvOn(static_cast<int>(o.event)) ? 1 : 0;
      for (const size_t i : due) on += dayTaskOn(static_cast<int>(i)) ? 1 : 0;
      const bool all = on >= occ.size() + due.size();
      dayClear();
      if (!all) {
        for (const cal::Occurrence& o : occ) {
          if (!dayEvOn(static_cast<int>(o.event))) g_dEv.push_back(S.events[o.event].id);
        }
        for (const size_t i : due) g_dTask.push_back(S.tasks[i].id);
      }
      break;
    }
    case Act::DayDone:
    case Act::DayOpen: {
      if (g_dTask.empty()) {
        S.message = "Tick tasks first";
        break;
      }
      const std::vector<uint32_t> ids = g_dTask;
      int n = 0;
      for (const uint32_t id : ids) {  // by id: finishing a repeating task adds the next one
        size_t at = S.tasks.size();
        for (size_t i = 0; i < S.tasks.size(); ++i) {
          if (S.tasks[i].id == id) {
            at = i;
            break;
          }
        }
        if (at >= S.tasks.size()) continue;
        if (act == Act::DayDone && !S.tasks[at].done) {
          cal::completeTask(S.tasks, at, S.today, S.nowMin);
          ++n;
        } else if (act == Act::DayOpen && S.tasks[at].done) {
          cal::Task& t = S.tasks[at];
          t.done = false;
          t.doneOn = 0;
          t.doneMin = -1;
          ++n;
        }
      }
      S.message = n == 0 ? std::string(act == Act::DayDone ? "Already done" : "Already open")
                         : (act == Act::DayDone ? "Marked " + std::to_string(n) + " done" : "Marked " + std::to_string(n) + " not done");
      if (!saveTasks()) S.message = "Card write failed";
      pushSleepAgenda();
      break;
    }
    case Act::DayDel:
      if (dayTicked() == 0) {
        S.message = "Tick something first";
      } else {
        g_dayAsk = 1;
      }
      break;
    case Act::DayNo:
      g_dayAsk = 0;
      break;
    case Act::DayYes: {
      const size_t n = dayTicked();
      const std::vector<uint32_t> evs = g_dEv, tks = g_dTask;
      S.events.erase(std::remove_if(S.events.begin(), S.events.end(),
                                    [&](const cal::Event& e) { return std::find(evs.begin(), evs.end(), e.id) != evs.end(); }),
                     S.events.end());
      S.tasks.erase(std::remove_if(S.tasks.begin(), S.tasks.end(),
                                   [&](const cal::Task& t) { return std::find(tks.begin(), tks.end(), t.id) != tks.end(); }),
                    S.tasks.end());
      S.trash = Trash{};
      dayClear();
      S.message = "Deleted " + std::to_string(n) + (n == 1 ? " item" : " items");
      const bool savedEv = saveEvents();
      const bool savedTk = saveTasks();
      if (!savedEv || !savedTk) S.message = "Card write failed";
      pushSleepAgenda();
      break;
    }
    case Act::DayMove:
      if (dayTicked() == 0) {
        S.message = "Tick something first";
        break;
      }
      g_moveFrom = S.selected;
      go(View::MoveDay);
      openMonthOf(S.selected);
      break;
    case Act::DayHere: {
      if (value == 1) {  // Cancel
        back();
        break;
      }
      const cal::Day delta = S.selected - g_moveFrom;
      if (delta == 0) {
        S.message = "Pick another day";
        break;
      }
      const cal::Day target = S.selected;
      size_t n = 0;
      for (cal::Event& e : S.events) {
        if (std::find(g_dEv.begin(), g_dEv.end(), e.id) == g_dEv.end()) continue;
        e.start = cal::clampDay(e.start + delta);
        e.end = cal::clampDay(e.end + delta);
        if (e.hasUntil) e.until = cal::clampDay(e.until + delta);
        for (cal::Day& d : e.dates) d = cal::clampDay(d + delta);
        ++n;
      }
      for (cal::Task& t : S.tasks) {
        if (std::find(g_dTask.begin(), g_dTask.end(), t.id) == g_dTask.end()) continue;
        t.due = cal::clampDay(t.due + delta);
        t.hasDue = true;
        for (cal::Day& d : t.dates) d = cal::clampDay(d + delta);
        ++n;
      }
      dayClear();
      g_dayMode = false;
      back();  // to the day it came from
      S.message = "Moved " + std::to_string(n) + (n == 1 ? " item to " : " items to ") + niceDay(target);
      const bool savedEv = saveEvents();
      const bool savedTk = saveTasks();
      if (!savedEv || !savedTk) S.message = "Card write failed";
      pushSleepAgenda();
      break;
    }
    case Act::SelMove:
      if (g_sel.empty()) {
        S.message = "Tick tasks first";
      } else if (S.lists.size() < 2) {
        S.message = "No other list";
      } else {
        g_selAsk = 3;
        S.page = 0;
      }
      break;
    case Act::SelMoveTo: {
      if (value < 0 || static_cast<size_t>(value) >= S.lists.size()) break;
      const uint32_t list = S.lists[static_cast<size_t>(value)].id;
      size_t n = 0;
      for (cal::Task& t : S.tasks) {
        if (std::find(g_sel.begin(), g_sel.end(), t.id) == g_sel.end()) continue;
        t.list = list;
        ++n;
      }
      g_selAsk = 0;
      g_sel.clear();
      S.page = 0;
      S.message = "Moved " + std::to_string(n) + (n == 1 ? " task to " : " tasks to ") + show(S.lists[static_cast<size_t>(value)].name);
      if (!saveTasks()) S.message = "Card write failed";
      break;
    }
    default:
      return 0;
  }
  return 1;
}

inline void route(const Act act, const int32_t value) {
  if (act == Act::Nop) return;
  S.message.clear();
  if (act == Act::Save || act == Act::ToggleTask) S.trash = Trash{};  // something new is saved: Undo is gone

  // The nearby screen's "Open it" is an Edit tap there.
  if (S.view == View::Nearby && act == Act::Edit) {
    const int kind = g_nb.openKind;
    stopNearby();
    back();
    go(kind == 1 ? View::Detail : View::TaskDetail);
    changed();
    return;
  }

  if (const int r0 = route0(act, value)) {
    if (r0 == 1) changed();
    return;
  }
  if (const int r1 = route1(act, value)) {
    if (r1 == 1) changed();
    return;
  }
  if (const int r2 = route2(act, value)) {
    if (r2 == 1) changed();
    return;
  }
  if (const int r3 = route3(act, value)) {
    if (r3 == 1) changed();
    return;
  }
  if (const int r4 = route4(act, value)) {
    if (r4 == 1) changed();
    return;
  }
  if (const int rd = routeDay(act, value)) {
    if (rd == 1) changed();
    return;
  }
  if (const int rx = routeExtra(act, value)) {
    if (rx == 1) changed();
    return;
  }
}

// ---- the loop ----------------------------------------------------------------------------------------------------

inline const Hit* hitAt(const int x, const int y) {
  for (size_t i = S.hits.size(); i-- > 0;) {
    const Hit& h = S.hits[i];
    if (x >= h.x && x < h.x + h.w && y >= h.y && y < h.y + h.h) return &h;
  }
  return nullptr;
}

inline bool pagesHere() {
  switch (S.view) {
    case View::List:
    case View::Day:
    case View::Todo:
    case View::Lists:
    case View::Search:
    case View::Choice:
    case View::Settings:
    case View::MultiTasks:
      return true;
    case View::MultiPick:
      return M.list;
    default:
      return false;
  }
}

inline void loopOnce() {
  if (nbTick()) S.dirty = true;
  pollKeyboard();
  if (S.kb != Kb::None) return;  // the keyboard has the screen

  if (input_was_pressed(XSLATE_BTN_BACK)) {
    back();
    changed();
    return;
  }
  // The side buttons turn pages and months.
  const bool next = input_was_pressed(XSLATE_BTN_DOWN) || input_was_pressed(XSLATE_BTN_RIGHT);
  const bool prev = input_was_pressed(XSLATE_BTN_UP) || input_was_pressed(XSLATE_BTN_LEFT);
  if (next || prev) {
    if (S.view == View::Month || S.view == View::MoveDay || (S.view == View::MultiPick && !M.list)) return route(next ? Act::NextMonth : Act::PrevMonth, 0);
    if (S.view == View::DatePick) return route(Act::DateStep, next ? 1 : -1);
    if (pagesHere()) return route(next ? Act::PageNext : Act::PagePrev, 0);
  }

  const int32_t swipe = input_was_swipe();
  if (swipe != 0) {
    if (S.view == View::TimePick) {  // a swipe on a wheel turns it three rows
      const int wheel = S.lastDownX < S.W / 2 ? 0 : 1;
      if (swipe == 1 || swipe == 2) return route(Act::TimeStep, wheel * 16 + ((swipe == 1 ? 1 : -1) + 8));
    } else if (pagesHere()) {
      if (swipe == 1) return route(Act::PageNext, 0);
      if (swipe == 2) return route(Act::PagePrev, 0);
    } else if ((S.view == View::Month || S.view == View::MoveDay || (S.view == View::MultiPick && !M.list)) && S.lastDownX > 40) {
      if (swipe == 3) return route(Act::NextMonth, 0);
      if (swipe == 4) return route(Act::PrevMonth, 0);
    } else if (S.view == View::DatePick && S.lastDownX > 40) {
      if (swipe == 3) return route(Act::DateStep, 1);
      if (swipe == 4) return route(Act::DateStep, -1);
    }
  }

  int32_t x = 0, y = 0;
  if (input_was_touch_down(&x, &y)) {
    S.lastDownX = x;
    S.lastDownY = y;
    const Hit* h = hitAt(x, y);
    if (h && h->press) {
      const Act act = h->act;
      const int32_t v = h->value;
      input_swallow_touch();  // the lift must not tap what the press just did
      route(act, v);
      return;
    }
  }
  if (input_was_tapped(&x, &y)) {
    const Hit* h = hitAt(x, y);
    if (h) {
      const Act act = h->act;
      const int32_t v = h->value;
      route(act, v);
    }
  }
}

}  // namespace app
