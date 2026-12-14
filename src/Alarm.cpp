#include "Alarm.h"

#include <Arduino.h>

#include "AlarmSettings.h"
#include "SettingsMenu.h"
#include "TimeSync.h"
#include "TimeZone.h"

namespace {
time_t lastTriggeredMinute = -1;
bool snoozePending = false;
uint32_t snoozeStartedMs = 0;
uint32_t snoozeDurationMs = 0;
// Index of the alarm the current ringing session (or pending snooze)
// belongs to, used to select that alarm's sound.
int triggeredAlarmIndex = 0;
} // namespace

bool checkAlarmTrigger(const struct tm &now) {
  time_t utcMinute = getCurrentUtc() / 60;
  if (snoozePending) {
    if (static_cast<uint32_t>(millis() - snoozeStartedMs) < snoozeDurationMs) return false;
    snoozePending = false;
    lastTriggeredMinute = utcMinute;
    return true;
  }

  // The once-per-minute guard is global (not per alarm): if two alarms
  // coincide on the same minute, only one ringing session starts —
  // main.cpp's checkAlarmTrigger() also fires from two separate places
  // within the same minute, which a per-alarm guard would defeat.
  if (utcMinute == lastTriggeredMinute) return false;

  int count = getAlarmCount();
  // A forward transition can skip midnight, so consider yesterday as
  // well as today when looking for an occurrence at this UTC minute.
  for (int day = -1; day <= 0; ++day) {
    for (int i = 0; i < count; i++) {
      AlarmTime alarm = getAlarmAt(i);
      if (!alarm.enabled) continue;
      struct tm local = now;
      local.tm_mday += day;
      local.tm_hour = alarm.hour;
      local.tm_min = alarm.minute;
      local.tm_sec = 0;
      mktime(&local); // the process timezone is fixed to UTC
      if (alarm.daysMask && !(alarm.daysMask & (1 << local.tm_wday))) continue;
      time_t occurrence;
      if (!utcFromLocalTime(local, occurrence) || occurrence / 60 != utcMinute) continue;
      lastTriggeredMinute = utcMinute;
      triggeredAlarmIndex = i;
      if (alarm.daysMask == 0) setAlarmEnabledAt(i, false);
      return true;
    }
  }
  return false;
}

int getTriggeredAlarmIndex() { return triggeredAlarmIndex; }

void snoozeAlarm(const struct tm &) {
  snoozeStartedMs = millis();
  snoozeDurationMs = static_cast<uint32_t>(getSnoozeMinutes()) * 60000UL;
  snoozePending = true;
}

void cancelSnooze() {
  snoozePending = false;
}
