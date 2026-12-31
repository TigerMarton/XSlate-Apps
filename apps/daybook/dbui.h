#pragma once

// State and drawing helpers. Everything is measured with gfx_text_w, so no label
// can run past its box on either panel size (480x800 or 552x768).

#include "dbapp.h"

namespace app {

constexpr int kT = XSLATE_FONT_TILE;   // small cut
constexpr int kU = XSLATE_FONT_UI;     // regular cut
constexpr int kL = XSLATE_FONT_LARGE;  // big cut (time wheel)

struct Trash {
  enum class Kind : uint8_t { None, Event, Task, List } kind = Kind::None;
  int at = 0;
  cal::Event event;
  cal::Task task;
  cal::TaskList list;
  std::vector<cal::Task> tasks;  // a deleted list's tasks
  std::string label;
  bool replace = false;  // Undo puts `event` back over the one at `at` (a series that was only shortened)
};

struct Nearby;  // dblink.h

// Shown in Settings. Keep equal to "version" in manifest.json (run_all.sh checks).
constexpr const char* kVersion = "2.6.7";

struct St {
  int W = 480, H = 800;
  int M = 12;       // side margin
  int HH = 56;      // header band height
  int TOP = 5;      // blank gap above everything, so nothing hugs the edge of the panel
  int BH = 50;      // button height
  int RH = 56;      // form row height
  int inkT = 13, inkU = 25;

  std::vector<Hit> hits;
  View view = View::Month;
  std::vector<View> stack;
  bool homeList = false;
  bool leave = false;

  std::vector<cal::Event> events;
  std::vector<cal::Task> tasks;
  std::vector<cal::TaskList> lists;
  cal::Day today = 0;
  bool clockKnown = false;
  int nowMin = 0;
  int year = 2026, month = 1;
  cal::Day selected = 0;

  // settings
  int firstDay = 1;
  bool weekNums = true, clock12 = false, agenda = false, tomorrow = true;
  bool agendaExt = false, agendaTop = false;  // extended sleep card (needs the firmware's @sleep style), at the top
  int agendaFont = 0;                         // extended card text size: 0 small, 1 medium, 2 large
  int agendaSize = 2;  // sleep agenda: 0 Small (counts), 1 Normal (3 lines), 2 Large (5 lines), 3 Max (10 lines)
  std::string nick;
  int calGrid = 0;        // month grid: 0 none, 1 light (dotted, thin), 2 dark (thick)
  bool headLine = false;  // a line under the month/year row

  int page = 0, pages = 1;

  // preview and edit
  int detailIndex = -1;
  cal::Day detailDay = 0;
  bool confirmDelete = false;
  bool confirmRestore = false;
  std::string bakWhen;  // when the card backup was made ("2026-12-18 14:05"); empty = no backup
  int bakEv = 0, bakTk = 0, bakLs = 0;  // what the card backup holds
  int mergeEv = 0, mergeTk = 0, mergeLs = 0;  // what a merge of it would add
  int taskShown = -1;
  cal::Event draft;
  int editIndex = -1;
  bool draftTodo = false;
  uint32_t draftList = cal::kMainList;
  cal::Task tdraft;
  int taskEdit = -1;
  cal::TaskList ldraft;
  int listEdit = -1;
  size_t curList = 0;

  // pickers
  DateTarget dpTarget = DateTarget::Start;
  int dpYear = 2026, dpMonth = 1;
  TimeFor tpFor = TimeFor::Start;
  int tpMin = 0;
  ChoiceFor chFor = ChoiceFor::EventRepeat;
  int pickYear = 2026;
  int copySource = -1;
  bool copyIsTask = false;
  int lastDownX = 0, lastDownY = 0;

  std::string search;
  int searchKind = 0;   // 0 all, 1 events, 2 tasks
  int searchWhen = 0;   // 0 any time, 1 upcoming, 2 past
  int searchList = -1;  // index into lists, -1 = all lists
  std::string message;
  Trash trash;
  View trashView = View::Month;
  bool trashSeen = false;
  Kb kb = Kb::None;

  bool dirty = true;
  int refresh = XSLATE_REFRESH_FAST;
  int sinceClean = 0;         // fast updates since the last half or full one
  bool viewChanged = false;   // the screen changed since the last paint
  int renders = 0;
};

inline St S;

// ---- text -------------------------------------------------------------------------

inline int tw(const int font, const std::string& s) { return gfx_text_w(font, s.c_str()); }

// What the fonts can draw: Latin-1 stays, anything else becomes '?'.
inline std::string show(const std::string& s) { return cal::foldForDisplay(s); }

// Cuts `s` at a letter boundary (never in the middle of a UTF-8 letter).
inline size_t cutAt(const std::string& s, size_t n) {
  if (n >= s.size()) return s.size();
  while (n > 0 && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) --n;
  return n;
}

// `s` with "..." at the end when it does not fit in w pixels.
inline std::string fit(const int font, const std::string& s, const int w) {
  if (s.empty() || tw(font, s) <= w) return s;
  size_t lo = 0, hi = s.size();  // longest prefix that fits with the dots
  while (lo < hi) {
    const size_t mid = (lo + hi + 1) / 2;
    const size_t at = cutAt(s, mid);
    if (tw(font, s.substr(0, at) + "...") <= w) {
      lo = mid;
    } else {
      hi = mid - 1;
    }
  }
  return s.substr(0, cutAt(s, lo)) + "...";
}

// align: 0 left, 1 centre, 2 right. Vertically centred in [y, y+h).
inline void text(const int font, const int x, const int y, const int w, const int h, const std::string& s,
                 const int align = 0, const bool black = true) {
  if (s.empty() || w <= 4) return;
  const std::string t = fit(font, s, w);
  const int wd = tw(font, t);
  const int tx = align == 1 ? x + (w - wd) / 2 : (align == 2 ? x + w - wd : x);
  gfx_draw_caps_centered(font, tx, y, h, t.c_str(), black ? 1 : 0);
}

// Word-wrapped lines of `s`, each at most w pixels wide (a long word is cut). When there is more text than
// `maxLines` lines, the last line ends in "...".
inline std::vector<std::string> wrap(const int font, const std::string& s, const int w, const size_t maxLines) {
  std::vector<std::string> lines;
  size_t pos = 0;
  while (pos < s.size() && lines.size() < maxLines) {
    if (s[pos] == '\n') {
      lines.emplace_back();
      ++pos;
      continue;
    }
    while (pos < s.size() && s[pos] == ' ') ++pos;
    if (pos >= s.size()) break;
    const size_t nl = s.find('\n', pos);
    const size_t limit = nl == std::string::npos ? s.size() : nl;
    size_t end = limit;
    if (tw(font, s.substr(pos, limit - pos)) > w) {  // longest prefix that fits, at a letter boundary
      size_t lo = pos + 1, hi = limit;
      while (lo < hi) {
        const size_t mid = (lo + hi + 1) / 2;
        const size_t at = cutAt(s, mid);
        if (at > pos && tw(font, s.substr(pos, at - pos)) <= w) {
          lo = mid;
        } else {
          hi = mid - 1;
        }
      }
      end = cutAt(s, lo);
      if (end <= pos) {  // not even one letter fits: take one anyway
        end = pos + 1;
        while (end < s.size() && (static_cast<unsigned char>(s[end]) & 0xC0) == 0x80) ++end;
      }
      const size_t sp = s.rfind(' ', end - 1);
      if (end < limit && sp != std::string::npos && sp > pos) end = sp;  // break at the last space
    }
    std::string line = s.substr(pos, end - pos);
    while (!line.empty() && line.back() == ' ') line.pop_back();
    lines.push_back(line);
    pos = end;
  }
  while (pos < s.size() && s[pos] == ' ') ++pos;
  if (pos < s.size() && !lines.empty()) lines.back() = fit(font, lines.back() + "...", w);
  return lines;
}

// ---- shapes -----------------------------------------------------------------------

inline void rbox(const int x, const int y, const int w, const int h, const int thick = 2, const int r = 6) {
  gfx_rounded_rect(x, y, w, h, r, thick, 1);
}
inline void rfill(const int x, const int y, const int w, const int h, const bool black = true, const int r = 6) {
  gfx_fill_rounded_rect(x, y, w, h, r, black ? 1 : 0);
}
inline void hline(const int y) { gfx_line(S.M, y, S.W - S.M, y, 1); }

inline void addHit(const int x, const int y, const int w, const int h, const Act act, const int32_t value = 0,
                   const bool press = false) {
  S.hits.push_back(Hit{static_cast<int16_t>(x), static_cast<int16_t>(y), static_cast<int16_t>(w),
                       static_cast<int16_t>(h), act, value, press});
}

// A bordered button; `filled` inverts it. Acts on the press.
inline void button(const int x, const int y, const int w, const int h, const char* label, const Act act,
                   const int32_t value = 0, const bool filled = false, const bool small = false) {
  if (filled) {
    rfill(x, y, w, h);
  } else {
    rbox(x, y, w, h);
  }
  const std::string l = label;
  const int font = !small && tw(kU, l) <= w - 14 ? kU : kT;
  text(font, x + 4, y, w - 8, h, l, 1, filled ? false : true);
  addHit(x, y, w, h, act, value, true);
}

inline void tick(const int x, const int y, const int s, const bool black = true) {
  const int x1 = x + s * 22 / 100, y1 = y + s * 52 / 100;
  const int x2 = x + s * 42 / 100, y2 = y + s * 74 / 100;
  const int x3 = x + s * 80 / 100, y3 = y + s * 24 / 100;
  for (int d = -1; d <= 1; ++d) {
    gfx_line(x1, y1 + d, x2, y2 + d, black ? 1 : 0);
    gfx_line(x2, y2 + d, x3, y3 + d, black ? 1 : 0);
  }
}

// A square box with a tick when checked.
inline void checkBox(const int x, const int y, const int s, const bool checked, const bool black = true) {
  gfx_rounded_rect(x, y, s, s, 4, 2, black ? 1 : 0);
  if (checked) tick(x, y, s, black);
}

// A solid triangle, pointing up or down, centred on (cx, cy), `s` wide.
inline void triangle(const int cx, const int cy, const int s, const bool up) {
  const int half = s / 2;
  for (int i = 0; i <= s / 2; ++i) {
    const int w = up ? i : s / 2 - i;
    gfx_line(cx - w, cy - half / 2 + i, cx + w, cy - half / 2 + i, 1);
  }
  (void)half;
}

// ---- header and bars ----------------------------------------------------------------

// A black band with a back button and a title; returns the y where the body starts.
inline int header(const std::string& title, const std::string& right = std::string()) {
  gfx_fill_rect(0, S.TOP, S.W, S.HH, 1);
  text(kU, 0, S.TOP, 72, S.HH, "<", 1, false);
  addHit(0, 0, 76, S.TOP + S.HH, Act::Back, 0, true);
  const int rw = right.empty() ? 0 : tw(kT, right) + 12;
  text(kU, 76, S.TOP, S.W - 76 - rw - S.M, S.HH, title, 1, false);
  if (!right.empty()) text(kT, S.W - S.M - rw + 6, S.TOP, rw, S.HH, right, 2, false);
  return S.TOP + S.HH + 8;
}

// A row of `count` equal buttons along the bottom; returns its top edge.
inline int bottomBar(const int count, const char* const* labels, const Act* acts, const int32_t* values = nullptr,
                     const int rows = 1) {
  const int gap = 8;
  const int bw = (S.W - 2 * S.M - gap * (count - 1)) / count;
  const int y = S.H - S.BH - S.M;
  for (int i = 0; i < count; ++i) button(S.M + i * (bw + gap), y, bw, S.BH, labels[i], acts[i], values ? values[i] : 0);
  (void)rows;
  return y;
}

// The paging row (Prev, n/m, Next) when there is more than one page; returns its top edge or `bottom`.
inline int pager(const int bottom) {
  if (S.pages <= 1) return bottom;
  const int h = 44;
  const int y = bottom - h - 4;
  const int pw = 110;
  button(S.M, y, pw, h, "Prev", Act::PagePrev);
  button(S.W - S.M - pw, y, pw, h, "Next", Act::PageNext);
  text(kT, S.M + pw, y, S.W - 2 * S.M - 2 * pw, h, std::to_string(S.page + 1) + " / " + std::to_string(S.pages), 1);
  return y - 4;
}

// ---- formatting -----------------------------------------------------------------------

inline const char* const kMonth[12] = {"January", "February", "March",     "April",   "May",      "June",
                                       "July",    "August",   "September", "October", "November", "December"};
inline const char* const kMon[12] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
inline const char* const kDow[7] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
inline const char* const kDowLong[7] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};

inline std::string clockText(const int minutes) { return cal::formatMinutes(minutes, S.clock12); }

// "Fri 18 Dec" (with the year when it is not this year).
inline std::string niceDay(const cal::Day day, const bool withDow = true) {
  const cal::Date d = cal::civilFromDays(day);
  std::string s = withDow ? std::string(kDow[cal::weekday(day)]) + " " : std::string();
  s += std::to_string(d.d) + " " + kMon[d.m - 1];
  if (!S.clockKnown || d.y != cal::civilFromDays(S.today).y) s += " " + std::to_string(d.y);
  return s;
}

inline std::string tagOf(const std::string& from) { return from.empty() ? std::string() : "@" + show(from); }

inline std::string repeatName(const cal::Repeat r) {
  switch (r) {
    case cal::Repeat::None:
      return "Does not repeat";
    case cal::Repeat::Daily:
      return "Daily";
    case cal::Repeat::Weekly:
      return "Weekly";
    case cal::Repeat::Monthly:
      return "Monthly";
    case cal::Repeat::Yearly:
      return "Yearly";
    case cal::Repeat::Dates:
      return "Pick dates";
  }
  return "";
}

// "Every 2 weeks" / "Weekly" / "On 5 chosen days".
inline std::string repeatLabel(const cal::Repeat r, const int every, const size_t picked) {
  if (r == cal::Repeat::None) return "Does not repeat";
  if (r == cal::Repeat::Dates) return "On " + std::to_string(picked + 1) + " chosen days";
  if (every <= 1) return repeatName(r);
  const char* unit = r == cal::Repeat::Daily ? "days" : (r == cal::Repeat::Weekly ? "weeks" : (r == cal::Repeat::Monthly ? "months" : "years"));
  return "Every " + std::to_string(every) + " " + unit;
}

}  // namespace app
