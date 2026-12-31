// Daybook 2.0 for XSlate: calendar (month, upcoming, day), events with repeats,
// to-do lists with repeats, send/receive over the nearby radio, sleep agenda.
// One translation unit; see dbapp.h for the layout of the headers.

#include "dbroute.h"
#include "dbviews_extra.h"

namespace {

using namespace app;

void present() {
  gfx_clear(0);
  S.hits.clear();
  switch (S.view) {
    case View::Month: drawMonth(); break;
    case View::List: drawList(); break;
    case View::Day: drawDay(); break;
    case View::Detail: drawDetail(); break;
    case View::Form: drawForm(); break;
    case View::Settings: drawSettings(); break;
    case View::Todo: drawTodo(); break;
    case View::Lists: drawLists(); break;
    case View::TaskForm: drawTaskForm(); break;
    case View::ListForm: drawListForm(); break;
    case View::Search: drawSearch(); break;
    case View::Pick: drawPick(); break;
    case View::TaskDetail: drawTaskDetail(); break;
    case View::DatePick: drawDatePick(); break;
    case View::TimePick: drawTimePick(); break;
    case View::Choice: drawChoice(); break;
    case View::Nearby: drawNearby(); break;
    case View::MultiMenu: drawMultiMenu(); break;
    case View::MultiPick: drawMultiPick(); break;
    case View::MultiTasks: drawMultiTasks(); break;
    case View::Year: drawYear(); break;
    case View::Week: drawWeek(); break;
    case View::Feeds: drawFeeds(); break;
    case View::MoveDay: drawMoveDay(); break;
  }
  // Everything is a fast update, so moving around stays quick. Ghosting is cleaned up with one half
  // refresh: at the next change of screen once 30 fast updates have piled up, or after 60 at the latest.
  if (S.refresh == XSLATE_REFRESH_FAST) {
    ++S.sinceClean;
    if (S.sinceClean >= 60 || (S.sinceClean >= 30 && S.viewChanged)) S.refresh = XSLATE_REFRESH_HALF;
  }
  gfx_commit(S.refresh);
  if (S.refresh != XSLATE_REFRESH_FAST) S.sinceClean = 0;
  S.refresh = XSLATE_REFRESH_FAST;
  S.viewChanged = false;
  S.dirty = false;
}

}  // namespace

extern "C" {

XSLATE_EXPORT(app_init) void app_init(void) {
  S.W = gfx_screen_w();
  S.H = gfx_screen_h();
  loadAll();
  loadBakInfo();
  refreshToday();
  S.selected = S.today;
  openMonthOf(S.selected);
  S.view = home();  // the chosen home screen (Month or List), so the bottom button matches what is shown
  S.page = 0;
  pushSleepAgenda();
  S.refresh = XSLATE_REFRESH_FAST;  // opening the app is not a full flash; the cleanup comes later, once, if needed
  S.dirty = true;
  sys_request_update();
}

XSLATE_EXPORT(app_loop) void app_loop(void) {
  const View before = S.view;
  loopOnce();
  if (S.leave) {
    stopNearby();
    refreshToday();
    pushSleepAgenda();
    sys_leave();
    return;
  }
  if (S.view != before) S.viewChanged = true;
  // The sleep screen's agenda follows the clock and every change, and a new day moves "today".
  static uint32_t lastTick = 0;
  const uint32_t nowMs = static_cast<uint32_t>(sys_millis());
  if (S.dirty || nowMs - lastTick >= 30000u) {
    lastTick = nowMs;
    const cal::Day was = S.today;
    refreshToday();
    if (S.today != was) S.dirty = true;
    pushSleepAgenda();
  }
  if (S.dirty) sys_request_update();
}

XSLATE_EXPORT(app_render) void app_render(void) {
  present();
}

XSLATE_EXPORT(app_on_exit) void app_on_exit(void) {
  stopNearby();
  refreshToday();
  pushSleepAgenda();
}

}  // extern "C"
