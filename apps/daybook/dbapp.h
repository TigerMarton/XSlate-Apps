#pragma once

// Daybook for XSlate (xslate_v1 wasm app). One translation unit: main.cpp includes
// this file, dbui.h (drawing), dbscreens.h (screens), dblogic.h (input and edits)
// and dblink.h (nearby send/receive). The rules, dates and file formats live in
// daybook_core.*, which has a host test suite; everything here is screens and I/O.

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "../../sdk/xslate_api.h"
#include "daybook_core.h"

namespace cal = daybook;

namespace app {

constexpr int kGameId = 0x8D01;  // LinkPlay id for Daybook item transfer (>= 0x8000: community)

enum class View : uint8_t {
  Month,
  List,
  Day,
  Detail,
  Form,
  Settings,
  Todo,
  Lists,
  TaskForm,
  ListForm,
  Search,
  Pick,
  TaskDetail,
  DatePick,
  TimePick,
  Choice,
  Nearby,
  MultiMenu,   // Settings > Send multiple: what to send
  MultiPick,   // events and tasks from the calendar, with tick boxes
  MultiTasks,  // tasks and whole task lists, with tick boxes
  Year,        // 3x4 12-month overview
  Week,        // 7-day schedule view
  Feeds,       // Google/iCloud private .ics feed sync
  MoveDay,     // pick the day the ticked items of a day move to
};

enum class Act : uint8_t {
  Nop,
  Back,
  PrevMonth,
  NextMonth,
  Today,
  ToggleHome,
  OpenTodo,
  OpenSettings,
  OpenSearch,
  PickDay,
  OpenDay,
  DayStep,
  AddEvent,
  AddTask,
  AddDayTask,
  OpenEvent,
  OpenTask,
  Edit,
  Delete,
  DeleteAll,
  DeleteFuture,
  CancelDelete,
  Save,
  Field,   // event form row (value = field)
  TField,  // task form row (value = field)
  Every,   // value = delta
  Choose,  // value = option index
  PagePrev,
  PageNext,
  DateStep,
  DateDay,
  DateClear,
  DateDone,
  TimeRow,   // value = wheel * 16 + (row + 8)
  TimeStep,  // value = wheel * 16 + (delta + 8)
  TimeFine,  // value = delta minutes
  TimeAmPm,  // value = 0 AM, 1 PM
  TimeOk,
  Undo,
  Copy,
  Send,
  Receive,
  Backup,
  Restore,
  RestoreYes,
  RestoreMerge,
  RestoreNo,
  ToggleTask,
  StopRepeat,
  OpenLists,
  SelectList,
  NewList,
  EditList,
  ListName,
  ListUp,
  ListDown,
  PickMonth,
  PickYearStep,
  OpenPicker,
  SetFirstDay,
  ToggleWeeks,
  ToggleClock,
  ToggleAgenda,
  ToggleTomorrow,
  AgendaSize,
  AgendaExt,
  AgendaFont,
  AgendaPos,
  EditNick,
  FindAgain,
  SearchKind,  // Find: All / Events / Tasks
  SearchWhen,  // Find: Any time / Upcoming / Past
  SearchList,  // Find: which task list
  CancelNearby,
  OpenMulti,
  MultiCal,    // from the menu: events and tasks from the calendar
  MultiTasksGo,// from the menu: tasks and lists
  MultiView,   // Month / List toggle in the picker
  MultiEv,     // tick an event row (value = row in g_rows)
  MultiTask,   // tick a task row (value = task index)
  MultiList,   // tick a whole list (value = list index)
  MultiAsk,    // repeating event: 0 all repeats, 1 only this one, 2 cancel
  MultiSend,
  MultiClear,
  MultiCancel,
  MultiOpen,   // Send tasks: look into one list (value = list index)
  SelEnter,    // Tasks: select-multiple mode
  SelTask,
  SelAll,
  SelDone,
  SelOpen,
  SelDel,
  SelDelDone,
  SelYes,
  SelNo,
  SelExit,
  SelMove,     // Tasks select mode: move the ticked tasks to another list
  SelMoveTo,   // ... to this list (value = list index)
  DayEnter,    // Day: select-multiple mode
  DayExit,
  DayEv,       // tick an event (value = event index)
  DayTask,     // tick a task (value = task index)
  DayAll,
  DayDone,
  DayOpen,
  DayDel,
  DayYes,
  DayNo,
  DayMove,     // choose the day to move the ticked items to
  DayHere,     // move them to the day shown
  CalGrid,
  HeadLine,
  OpenYear,
  YearPrev,
  YearNext,
  YearPickMonth,
  OpenWeek,
  WeekPrev,
  WeekNext,
  WeekOpenDay,
  OpenFeeds,
  FeedAdd,
  FeedDel,
  FeedSync,
};

enum Field : uint8_t {
  FTitle,
  FPlace,
  FNote,
  FAllDay,
  FStartDate,
  FStartTime,
  FEndDate,
  FEndTime,
  FRepeat,
  FUntil,
  FDates,
  FTodo,
  FList,
};
enum TaskField : uint8_t { TTitle, TNote, TList, TDue, TRepeat, TDates, TStar, TDone };
enum class DateTarget : uint8_t { Start, End, Until, Due, Dates, TaskDates, CopyTo };
enum class ChoiceFor : uint8_t { EventRepeat, TaskRepeat, EventList, TaskList };
enum class TimeFor : uint8_t { Start, End };
enum class Kb : uint8_t { None, EventTitle, EventPlace, EventNote, TaskTitle, TaskNote, ListName, Nick, Find, FeedUrl };

struct Hit {
  int16_t x, y, w, h;
  Act act;
  int32_t value;
  bool press;  // acts on touch-down; the others act on the lift (a swipe starts on them)
};

}  // namespace app
