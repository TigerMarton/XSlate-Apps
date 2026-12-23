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
  RestoreNo,
  ToggleTask,
  StopRepeat,
  OpenLists,
  SelectList,
  NewList,
  EditList,
  ListName,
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
  CancelNearby,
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
enum class Kb : uint8_t { None, EventTitle, EventPlace, EventNote, TaskTitle, TaskNote, ListName, Nick, Find };

struct Hit {
  int16_t x, y, w, h;
  Act act;
  int32_t value;
  bool press;  // acts on touch-down; the others act on the lift (a swipe starts on them)
};

}  // namespace app
