#pragma once

// Files, today's date, and every change to the calendar. Each change saves at once.

#include "dbui.h"

namespace app {

constexpr const char* kEventsFile = "events.txt";
constexpr const char* kTasksFile = "tasks.txt";
constexpr const char* kListsFile = "lists.txt";
constexpr const char* kSettingsFile = "settings.txt";

inline bool g_loadFailed = false;  // a data file exists but could not be read: nothing is saved over it
inline bool g_lockedOld = false;   // ... because an older Daybook locked it (DBX1): the web page unlocks it once

inline bool readText(const char* name, const size_t maxBytes, std::string& out) {
  out.clear();
  const int32_t size = fs_file_size(name);
  if (size < 0) return true;  // no such file yet: empty
  if (size == 0) return true;
  if (static_cast<size_t>(size) > maxBytes) return false;
  out.resize(static_cast<size_t>(size));
  const int32_t n = fs_read(name, &out[0], size);
  if (n < 0) {
    out.clear();
    return false;
  }
  out.resize(static_cast<size_t>(n));
  if (out.compare(0, 4, "DBX1") == 0) {
    g_lockedOld = true;
    out.clear();
    return false;
  }
  return true;
}

inline bool writeText(const char* name, const std::string& text) {
  if (g_loadFailed) return false;
  return fs_write(name, text.data(), static_cast<int32_t>(text.size())) == 1;
}

inline void refreshToday() {
  int32_t d[6] = {};
  const bool ok = sys_local_date(d) != 0 && d[0] >= 2020 && d[1] >= 1 && d[1] <= 12 && d[2] >= 1 && d[2] <= 31;
  S.clockKnown = ok;
  if (ok) {
    S.today = cal::daysFromCivil(d[0], d[1], d[2]);
    S.nowMin = std::clamp(d[3] * 60 + d[4], 0, 1439);
  } else {
    S.today = cal::daysFromCivil(2026, 1, 1);
    S.nowMin = 0;
  }
}

inline bool saveEvents() { return writeText(kEventsFile, cal::serialize(S.events)); }
inline bool saveTasks() { return writeText(kTasksFile, cal::serializeTasks(S.tasks)); }
inline bool saveLists() { return writeText(kListsFile, cal::serializeLists(S.lists)); }

inline std::string settingsText() {
  cal::Settings s;
  s.firstDay = S.firstDay;
  s.weekNumbers = S.weekNums;
  s.listHome = S.homeList;
  s.agenda = S.agenda;
  s.agendaSize = S.agendaSize;
  s.tomorrow = S.tomorrow;
  s.nick = S.nick;
  s.clock12 = S.clock12;
  s.agendaExt = S.agendaExt;
  s.agendaFont = S.agendaFont;
  s.agendaTop = S.agendaTop;
  return cal::serializeSettings(s);
}

inline void saveSettings() { writeText(kSettingsFile, settingsText()); }

inline void clampList() {
  if (S.lists.empty()) {
    S.curList = 0;
  } else if (S.curList >= S.lists.size()) {
    S.curList = S.lists.size() - 1;
  }
}

inline void loadAll() {
  std::string text;
  g_loadFailed = false;
  g_lockedOld = false;
  S.events.clear();
  S.tasks.clear();
  S.lists.clear();
  if (readText(kEventsFile, cal::kMaxFileBytes, text)) {
    cal::parse(text, S.events);
  } else {
    g_loadFailed = true;
  }
  if (readText(kTasksFile, cal::kMaxTaskFileBytes, text)) {
    cal::parseTasks(text, S.tasks);
  } else {
    g_loadFailed = true;
  }
  if (readText(kListsFile, cal::kMaxTaskFileBytes, text)) {
    cal::parseLists(text, S.lists);
  } else {
    g_loadFailed = true;
  }
  cal::repairLists(S.lists, S.tasks);
  if (readText(kSettingsFile, cal::kMaxSettingsBytes, text)) {
    const cal::Settings s = cal::parseSettings(text);
    S.firstDay = s.firstDay;
    S.weekNums = s.weekNumbers;
    S.homeList = s.listHome;
    S.agenda = s.agenda;
    S.agendaSize = std::clamp(s.agendaSize, 0, 3);
    S.tomorrow = s.tomorrow;
    S.nick = s.nick;
    S.clock12 = s.clock12;
    S.agendaExt = s.agendaExt;
    S.agendaFont = s.agendaFont;
    S.agendaTop = s.agendaTop;
  }
  S.curList = 0;  // the Tasks button always starts on the first list
}


// ---- the sleep-screen agenda --------------------------------------------------------------

// The text the firmware draws as a card on the sleep screen (docs/sleep-agenda.md; other apps can use it too): the first line bold ("Fri 18 Dec - as of 12:58": the
// time it was written). At most 12 lines and 500 bytes (the host's limit); a stock firmware shows the first 6 only.
// Size: Small = the heading and the counts, Normal = 3 lines under the heading, Large = 5, Max = 10.
inline std::string agendaText() {
  const cal::Agenda a = cal::buildAgenda(S.events, S.tasks, S.today, S.nowMin, S.clock12);
  std::vector<std::string> lines;
  const cal::Date d = cal::civilFromDays(S.today);
  lines.push_back(std::string(kDow[cal::weekday(S.today)]) + " " + std::to_string(d.d) + " " + kMon[d.m - 1] + " - as of " + clockText(S.nowMin));
  const bool tom = S.tomorrow && !a.tomorrow.empty();
  cal::AgendaMetrics m;
  m.item = m.strong = m.summary = m.more = m.tomHead = m.tomItem = 1;
  m.rule = 0;
  cal::AgendaOptions o;
  o.tomorrow = S.tomorrow;
  if (S.agendaSize == 0) {
    o.size = cal::AgendaSize::Small;
    for (const cal::AgendaLine& l : cal::layoutAgenda(a, m, std::string(), o)) lines.push_back(l.text);
  } else {
    o.size = cal::AgendaSize::Normal;
    o.tomorrow = false;  // tomorrow is one line of its own below
    const bool max = S.agendaSize == 3;
    const int tomRows = !tom ? 0 : (max ? static_cast<int>(std::min<size_t>(a.tomorrow.size(), 3)) + (a.tomorrow.size() > 3 ? 1 : 0) : 1);
    m.avail = (S.agendaSize == 1 ? 3 : (max ? 10 : 5)) - tomRows;
    for (const cal::AgendaLine& l : cal::layoutAgenda(a, m, std::string(), o)) {
      lines.push_back((l.style == cal::AgendaStyle::Task ? "[ ] " : "") + l.text);
    }
    if (tom && max) {
      for (size_t i = 0; i < a.tomorrow.size() && i < 3; ++i) lines.push_back((i == 0 ? "Tomorrow: " : "   ") + a.tomorrow[i].text);
      if (a.tomorrow.size() > 3) lines.push_back("   +" + std::to_string(a.tomorrow.size() - 3) + " more");
    } else if (tom) {
      lines.push_back("Tomorrow: " + a.tomorrow.front().text + (a.tomorrow.size() > 1 ? "  +" + std::to_string(a.tomorrow.size() - 1) : std::string()));
    }
    if (lines.size() == 1) lines.push_back("Nothing today");
  }
  std::string out;
  for (size_t i = 0; i < lines.size() && i < 12; ++i) {
    if (out.size() + lines[i].size() + 1 > 500) break;
    out += lines[i] + "\n";
  }
  return out;
}

// The extended card, for firmware with the sleep-card style line (docs/sleep-agenda.md in the XSlate firmware): the
// "@sleep" line sets the text size and the edge, markers draw a rule and small tomorrow lines, and the card may be up to
// 24 lines. Agenda size (lines): Small = the counts, Normal = 5, Large = 10, Max = 18, tomorrow's block included.
// A stock firmware would show the "@sleep" line as text, so this is a setting that is off by default.
inline std::string agendaTextExt() {
  const cal::Agenda a = cal::buildAgenda(S.events, S.tasks, S.today, S.nowMin, S.clock12);
  static const char* const kFont[] = {"small", "medium", "large"};
  std::string out = std::string("@sleep size=") + kFont[std::clamp(S.agendaFont, 0, 2)] + (S.agendaTop ? " pos=top" : " pos=bottom") + "\n";
  const cal::Date d = cal::civilFromDays(S.today);
  out += std::string(kDow[cal::weekday(S.today)]) + " " + std::to_string(d.d) + " " + kMon[d.m - 1] + " - as of " + clockText(S.nowMin) + "\n";
  cal::AgendaMetrics m;
  m.item = m.strong = m.summary = m.more = m.tomHead = m.tomItem = m.rule = 1;
  m.avail = S.agendaSize == 1 ? 5 : (S.agendaSize == 3 ? 18 : 10);
  cal::AgendaOptions o;
  o.size = S.agendaSize == 0 ? cal::AgendaSize::Small : cal::AgendaSize::Normal;
  o.tomorrow = S.tomorrow;
  size_t rows = 0;
  for (const cal::AgendaLine& l : cal::layoutAgenda(a, m, "Tomorrow", o)) {
    std::string ln;
    switch (l.style) {
      case cal::AgendaStyle::Rule: ln = "---"; break;
      case cal::AgendaStyle::Strong: ln = "# " + l.text; break;
      case cal::AgendaStyle::Task: ln = "[ ] " + l.text; break;
      case cal::AgendaStyle::TomHead: ln = "~ " + l.text; break;
      case cal::AgendaStyle::TomTask: ln = "~ [ ] " + l.text; break;
      case cal::AgendaStyle::TomEvent: ln = "~ " + l.text; break;
      case cal::AgendaStyle::More: ln = "~ " + l.text; break;
      default: ln = l.text; break;
    }
    if (rows >= 22 || out.size() + ln.size() + 1 > 1400) break;
    out += ln + "\n";
    ++rows;
  }
  if (rows == 0) out += "Nothing today\n";
  return out;
}

// Writes the card to the sleep screen's file, but only when it has changed. Called after every change and every
// half minute, so what the sleep screen says is never older than that.
inline std::string g_agendaSent;
inline bool g_agendaSentOk = false;
inline void pushSleepAgenda() {
  const std::string text = (!S.agenda || !S.clockKnown) ? std::string() : (S.agendaExt ? agendaTextExt() : agendaText());
  if (g_agendaSentOk && text == g_agendaSent) return;
  g_agendaSentOk = sys_set_sleep_agenda(text.c_str()) != 0;
  g_agendaSent = text;
}

// ---- undo -------------------------------------------------------------------------------

inline void discard(const Trash::Kind kind, const int at, const std::string& label) {
  S.trash = Trash{};
  S.trash.kind = kind;
  S.trash.at = at;
  S.trash.label = label;
}

inline void restoreTrash() {
  switch (S.trash.kind) {
    case Trash::Kind::None:
      return;
    case Trash::Kind::Event:
      if (S.trash.replace && S.trash.at >= 0 && static_cast<size_t>(S.trash.at) < S.events.size()) {
        S.events[static_cast<size_t>(S.trash.at)] = S.trash.event;
      } else if (S.events.size() < cal::kMaxEvents) {
        S.events.insert(S.events.begin() + std::min<size_t>(static_cast<size_t>(S.trash.at), S.events.size()),
                        S.trash.event);
      } else {
        S.message = "Calendar is full";
        return;
      }
      if (!saveEvents()) S.message = "Card write failed";
      break;
    case Trash::Kind::Task:
      if (S.tasks.size() >= cal::kMaxTasks) {
        S.message = "Task list is full";
        return;
      }
      S.tasks.insert(S.tasks.begin() + std::min<size_t>(static_cast<size_t>(S.trash.at), S.tasks.size()), S.trash.task);
      if (!saveTasks()) S.message = "Card write failed";
      break;
    case Trash::Kind::List:
      if (S.lists.size() >= cal::kMaxLists) {
        S.message = "Lists are full";
        return;
      }
      S.lists.insert(S.lists.begin() + std::min<size_t>(static_cast<size_t>(S.trash.at), S.lists.size()), S.trash.list);
      for (const cal::Task& t : S.trash.tasks) {
        if (S.tasks.size() < cal::kMaxTasks) S.tasks.push_back(t);
      }
      if (!saveLists() || !saveTasks()) S.message = "Card write failed";
      break;
  }
  S.trash = Trash{};
}

// ---- events -----------------------------------------------------------------------------

inline void openMonthOf(const cal::Day day) {
  const cal::Date d = cal::civilFromDays(day);
  S.year = d.y;
  S.month = d.m;
}

inline void startDraft(const int index) {
  S.editIndex = index;
  if (index >= 0 && static_cast<size_t>(index) < S.events.size()) {
    S.draft = S.events[static_cast<size_t>(index)];
  } else {
    S.draft = cal::Event{};
    S.draft.start = S.draft.end = S.selected;
    S.draft.allDay = true;
    S.draft.startMin = 9 * 60;
    S.draft.endMin = 10 * 60;
  }
  S.draftTodo = false;
  S.draftList = S.lists.empty() ? cal::kMainList : S.lists[0].id;
}

inline bool saveDraftAsTask() {
  if (S.tasks.size() >= cal::kMaxTasks) {
    S.message = "Task list is full";
    return false;
  }
  cal::Task t;
  t.id = cal::nextTaskId(S.tasks);
  t.list = S.lists[cal::listIndex(S.lists, S.draftList)].id;
  t.title = S.draft.title;
  t.note = S.draft.note;
  t.created = S.today;
  t.hasDue = true;
  t.due = S.draft.start;
  S.tasks.push_back(t);
  if (!saveTasks()) S.message = "Card write failed";
  S.selected = S.draft.start;
  openMonthOf(S.selected);
  S.draftTodo = false;
  return true;
}

// Saves the draft; false (with a message) when it cannot be saved yet.
inline bool saveDraft() {
  cal::Event& d = S.draft;
  if (d.title.empty()) {
    S.message = "Give it a name first";
    return false;
  }
  if (S.draftTodo && S.editIndex < 0) return saveDraftAsTask();
  if (d.end < d.start) d.end = d.start;
  if (!d.allDay && d.end == d.start && d.endMin < d.startMin) d.endMin = d.startMin;
  if (d.repeat == cal::Repeat::None) d.hasUntil = false;
  if (d.repeat == cal::Repeat::Dates) {  // the start is always one of the days; the rest sorted, once each
    d.hasUntil = false;
    d.dates.erase(std::remove(d.dates.begin(), d.dates.end(), d.start), d.dates.end());
    std::sort(d.dates.begin(), d.dates.end());
    if (d.dates.empty()) d.repeat = cal::Repeat::None;
  } else {
    d.dates.clear();
  }
  if (S.editIndex >= 0 && static_cast<size_t>(S.editIndex) < S.events.size()) {
    S.events[static_cast<size_t>(S.editIndex)] = d;
  } else {
    if (S.events.size() >= cal::kMaxEvents) {
      S.message = "Calendar is full";
      return false;
    }
    d.id = cal::nextId(S.events);
    S.events.push_back(d);
    S.selected = d.start;
    openMonthOf(S.selected);
    S.detailIndex = static_cast<int>(S.events.size()) - 1;
  }
  if (!saveEvents()) S.message = "Card write failed";
  return true;
}

// Deletes the shown event. mode 0: all of it. mode 1: this day and every later one (the series ends the day before).
inline void deleteEvent(const int mode) {
  if (S.detailIndex < 0 || static_cast<size_t>(S.detailIndex) >= S.events.size()) return;
  const size_t at = static_cast<size_t>(S.detailIndex);
  cal::Event& e = S.events[at];
  const cal::Day day = S.detailDay;
  const bool whole = mode == 0 || e.repeat == cal::Repeat::None || day <= e.start;
  discard(Trash::Kind::Event, S.detailIndex, e.title);
  S.trash.event = e;
  if (whole) {
    S.events.erase(S.events.begin() + S.detailIndex);
  } else {
    S.trash.replace = true;  // Undo puts the whole series back where it was
    if (e.repeat == cal::Repeat::Dates) {
      e.dates.erase(std::remove_if(e.dates.begin(), e.dates.end(), [day](const cal::Day d) { return d >= day; }),
                    e.dates.end());
      if (e.dates.empty()) e.repeat = cal::Repeat::None;
    } else {
      e.hasUntil = true;
      e.until = day - 1;
    }
  }
  if (!saveEvents()) S.message = "Card write failed";
  S.detailIndex = -1;
}

inline void copyTo(const cal::Day day) {
  const cal::Day to = cal::clampDay(day);
  if (S.copyIsTask) {
    if (S.copySource < 0 || static_cast<size_t>(S.copySource) >= S.tasks.size()) return;
    if (S.tasks.size() >= cal::kMaxTasks) {
      S.message = "Task list is full";
      return;
    }
    cal::Task t = S.tasks[static_cast<size_t>(S.copySource)];
    t.id = cal::nextTaskId(S.tasks);
    t.hasDue = true;
    const cal::Day shift = to - t.due;
    t.due = to;
    for (cal::Day& d : t.dates) d = cal::clampDay(d + shift);
    t.created = S.today;
    t.done = false;
    t.doneOn = 0;
    t.doneMin = -1;
    t.from.clear();
    S.tasks.push_back(t);
    S.taskShown = static_cast<int>(S.tasks.size()) - 1;
    S.message = saveTasks() ? "Copied to " + niceDay(to) : std::string("Card write failed");
    return;
  }
  if (S.copySource < 0 || static_cast<size_t>(S.copySource) >= S.events.size()) return;
  if (S.events.size() >= cal::kMaxEvents) {
    S.message = "Calendar is full";
    return;
  }
  cal::Event e = S.events[static_cast<size_t>(S.copySource)];
  const cal::Day shift = to - e.start;
  e.id = cal::nextId(S.events);
  e.start = to;
  e.end = cal::clampDay(e.end + shift);
  if (e.hasUntil) e.until = cal::clampDay(e.until + shift);
  for (cal::Day& d : e.dates) d = cal::clampDay(d + shift);
  e.from.clear();
  S.events.push_back(e);
  S.detailIndex = static_cast<int>(S.events.size()) - 1;
  S.detailDay = to;
  S.message = saveEvents() ? "Copied to " + niceDay(to) : std::string("Card write failed");
}

// ---- tasks and lists ------------------------------------------------------------------------

inline std::string listName(const uint32_t id) {
  if (S.lists.empty()) return std::string();
  return S.lists[cal::listIndex(S.lists, id)].name;
}

inline size_t openCount(const uint32_t list) {
  size_t n = 0;
  for (const cal::Task& t : S.tasks) {
    if (t.list == list && !t.done) ++n;
  }
  return n;
}

inline void startTaskDraft(const int index, const bool dueToday, const bool firstList) {
  S.taskEdit = index;
  if (index >= 0 && static_cast<size_t>(index) < S.tasks.size()) {
    S.tdraft = S.tasks[static_cast<size_t>(index)];
    return;
  }
  clampList();
  S.tdraft = cal::Task{};
  S.tdraft.list = S.lists.empty() ? cal::kMainList : S.lists[firstList ? 0 : S.curList].id;
  S.tdraft.created = S.today;
  if (dueToday) {
    S.tdraft.hasDue = true;
    S.tdraft.due = S.selected;
  }
}

inline bool saveTaskDraft() {
  cal::Task& t = S.tdraft;
  if (t.title.empty()) {
    S.message = "Give it a name first";
    return false;
  }
  t.doneOn = t.done ? (t.doneOn != 0 ? t.doneOn : S.today) : 0;
  if (!t.hasDue || t.repeat == cal::Repeat::None) {  // a repeat needs a due day
    t.repeat = cal::Repeat::None;
    t.every = 1;
  }
  if (t.repeat == cal::Repeat::Dates) {
    t.dates.erase(std::remove(t.dates.begin(), t.dates.end(), t.due), t.dates.end());
    std::sort(t.dates.begin(), t.dates.end());
    if (t.dates.empty()) t.repeat = cal::Repeat::None;
  } else {
    t.dates.clear();
  }
  if (S.taskEdit >= 0 && static_cast<size_t>(S.taskEdit) < S.tasks.size()) {
    const bool wasOpen = !S.tasks[static_cast<size_t>(S.taskEdit)].done;
    S.tasks[static_cast<size_t>(S.taskEdit)] = t;
    if (wasOpen && t.done && cal::spawnNext(S.tasks, static_cast<size_t>(S.taskEdit), S.today)) {
      S.message = "Next one due " + niceDay(S.tasks.back().due);
    }
  } else {
    if (S.tasks.size() >= cal::kMaxTasks) {
      S.message = "Task list is full";
      return false;
    }
    t.id = cal::nextTaskId(S.tasks);
    S.tasks.push_back(t);
    S.taskShown = static_cast<int>(S.tasks.size()) - 1;
  }
  if (!saveTasks()) S.message = "Card write failed";
  return true;
}

inline void toggleTask(const int index) {
  if (index < 0 || static_cast<size_t>(index) >= S.tasks.size()) return;
  const size_t at = static_cast<size_t>(index);
  if (!S.tasks[at].done) {
    if (cal::completeTask(S.tasks, at, S.today, S.nowMin)) S.message = "Next one due " + niceDay(S.tasks.back().due);
  } else {
    cal::Task& t = S.tasks[at];
    t.done = false;
    t.doneOn = 0;
    t.doneMin = -1;
  }
  if (!saveTasks()) S.message = "Card write failed";
}

inline void deleteTask(const int index) {
  if (index < 0 || static_cast<size_t>(index) >= S.tasks.size()) return;
  discard(Trash::Kind::Task, index, S.tasks[static_cast<size_t>(index)].title);
  S.trash.task = S.tasks[static_cast<size_t>(index)];
  S.tasks.erase(S.tasks.begin() + index);
  if (!saveTasks()) S.message = "Card write failed";
}

inline void deleteList(const int index) {
  if (index < 0 || static_cast<size_t>(index) >= S.lists.size()) return;
  const uint32_t id = S.lists[static_cast<size_t>(index)].id;
  if (id == cal::kMainList) return;  // the default list stays
  discard(Trash::Kind::List, index, S.lists[static_cast<size_t>(index)].name);
  S.trash.list = S.lists[static_cast<size_t>(index)];
  for (const cal::Task& t : S.tasks) {
    if (t.list == id) S.trash.tasks.push_back(t);
  }
  S.tasks.erase(std::remove_if(S.tasks.begin(), S.tasks.end(), [id](const cal::Task& t) { return t.list == id; }),
                S.tasks.end());
  S.lists.erase(S.lists.begin() + index);
  clampList();
  const bool a = saveTasks();
  const bool b = saveLists();
  if (!a || !b) S.message = "Card write failed";
}

// ---- items from another device ---------------------------------------------------------------

// Adds the one event or task in `text` (as the sender saved it). `peer` names the sender when
// the item carries no name tag. Returns a message for the screen.
inline std::string takeItem(const std::string& text, const std::string& peer) {
  std::string tag = peer;
  if (tag.size() > cal::kMaxFrom) tag = tag.substr(0, cutAt(tag, cal::kMaxFrom));
  if (text.compare(0, 5, "V1\nE\t") == 0 || text.compare(0, 2, "E\t") == 0) {
    std::vector<cal::Event> in;
    cal::parse(text, in);
    if (in.empty()) return "Could not read it";
    cal::Event e = in[0];
    for (const cal::Event& o : S.events) {
      if (o.title == e.title && o.start == e.start && o.end == e.end && o.allDay == e.allDay &&
          (e.allDay || o.startMin == e.startMin)) {
        return "Already in your calendar";
      }
    }
    if (S.events.size() >= cal::kMaxEvents) return "Calendar is full";
    e.id = cal::nextId(S.events);
    if (e.from.empty()) e.from = tag;
    S.events.push_back(e);
    if (!saveEvents()) return "Card write failed";
    S.selected = e.start;
    openMonthOf(e.start);
    S.detailIndex = static_cast<int>(S.events.size()) - 1;
    S.detailDay = e.start;
    return "Got event: " + show(e.title);
  }
  if (text.compare(0, 5, "V1\nT\t") == 0 || text.compare(0, 2, "T\t") == 0) {
    std::vector<cal::Task> in;
    cal::parseTasks(text, in);
    if (in.empty()) return "Could not read it";
    cal::Task t = in[0];
    for (const cal::Task& o : S.tasks) {
      if (o.title == t.title && o.hasDue == t.hasDue && (!t.hasDue || o.due == t.due)) return "Already in your tasks";
    }
    if (S.tasks.size() >= cal::kMaxTasks) return "Task list is full";
    t.id = cal::nextTaskId(S.tasks);
    t.list = S.lists.empty() ? cal::kMainList : S.lists[0].id;
    t.done = false;
    t.doneOn = 0;
    t.doneMin = -1;
    if (t.from.empty()) t.from = tag;
    S.tasks.push_back(t);
    if (!saveTasks()) return "Card write failed";
    S.taskShown = static_cast<int>(S.tasks.size()) - 1;
    return "Got task: " + show(t.title);
  }
  return "Could not read it";
}

// ---- backup on the card ----------------------------------------------------------------------------
// "Backup now" copies the calendar into bak_*.txt in the app's own folder; "Restore" puts it back.
// The web page can also download a backup file and restore from one.

constexpr const char* kBakFiles[4] = {"bak_events.txt", "bak_tasks.txt", "bak_lists.txt", "bak_settings.txt"};
constexpr const char* kBakInfo = "bak_info.txt";

// One backup file as text. false = missing, unreadable, too big or not a Daybook file.
inline bool readBak(const int i, std::string& out) {
  static const size_t lim[4] = {cal::kMaxFileBytes, cal::kMaxTaskFileBytes, cal::kMaxTaskFileBytes, cal::kMaxSettingsBytes};
  out.clear();
  const int32_t size = fs_file_size(kBakFiles[i]);
  if (size <= 0 || static_cast<size_t>(size) > lim[i]) return false;
  out.resize(static_cast<size_t>(size));
  const int32_t n = fs_read(kBakFiles[i], &out[0], size);
  if (n <= 0) return false;
  out.resize(static_cast<size_t>(n));
  if (i < 3 && out.compare(0, 2, "V1") != 0) return false;
  return true;
}

// Reads the card backup's date and counts into S. Leaves bakWhen empty when there is no complete backup.
inline void loadBakInfo() {
  S.bakWhen.clear();
  S.bakEv = S.bakTk = S.bakLs = 0;
  std::string t[4];
  for (int i = 0; i < 4; i++) {
    if (!readBak(i, t[i])) return;
  }
  const int32_t size = fs_file_size(kBakInfo);
  std::string info;
  if (size > 3 && size <= 64) {
    info.resize(static_cast<size_t>(size));
    const int32_t n = fs_read(kBakInfo, &info[0], size);
    info.resize(n > 0 ? static_cast<size_t>(n) : 0);
  }
  std::string when = info.compare(0, 3, "V1\n") == 0 ? info.substr(3) : std::string();
  while (!when.empty() && (when.back() == '\n' || when.back() == '\r')) when.pop_back();
  S.bakWhen = when.empty() ? std::string("earlier") : when;
  std::vector<cal::Event> ev;
  std::vector<cal::Task> tk;
  std::vector<cal::TaskList> ls;
  S.bakEv = static_cast<int>(cal::parse(t[0], ev));
  S.bakTk = static_cast<int>(cal::parseTasks(t[1], tk));
  S.bakLs = static_cast<int>(cal::parseLists(t[2], ls));
}

// Returns "" on success, else the message to show.
inline std::string backupNow() {
  if (g_loadFailed) return "Card read failed: no backup made";
  const std::string txt[4] = {cal::serialize(S.events), cal::serializeTasks(S.tasks), cal::serializeLists(S.lists), settingsText()};
  for (int i = 0; i < 4; i++) {
    if (fs_write(kBakFiles[i], txt[i].data(), static_cast<int32_t>(txt[i].size())) != 1) {
      fs_delete(kBakInfo);  // a half-written backup is not offered for restore
      return "Card write failed";
    }
  }
  std::string when = "V1\n";
  int32_t d[6] = {};
  if (sys_local_date(d) != 0 && d[0] >= 2020) {
    char b[24];
    snprintf(b, sizeof b, "%04d-%02d-%02d %02d:%02d", d[0], d[1], d[2], d[3], d[4]);
    when += b;
  } else {
    when += "date unknown";
  }
  when += "\n";
  if (fs_write(kBakInfo, when.data(), static_cast<int32_t>(when.size())) != 1) return "Card write failed";
  loadBakInfo();
  return "";
}

// Replaces the calendar with the card backup. Everything is checked before the first file is written.
inline std::string restoreNow() {
  std::string t[4];
  for (int i = 0; i < 4; i++) {
    if (!readBak(i, t[i])) return "No usable backup";
  }
  const char* live[4] = {kEventsFile, kTasksFile, kListsFile, kSettingsFile};
  bool ok = true;
  for (int i = 0; i < 4; i++) ok = fs_write(live[i], t[i].data(), static_cast<int32_t>(t[i].size())) == 1 && ok;
  loadAll();  // reads back what is on the card; also clears a "locked / unreadable" state
  S.trash = Trash{};
  refreshToday();
  pushSleepAgenda();
  return ok ? "" : "Card write failed";
}

}  // namespace app
