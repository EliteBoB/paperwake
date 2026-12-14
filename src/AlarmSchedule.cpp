#include "AlarmSchedule.h"

#include "TimeZone.h"

bool findNextAlarm(const struct tm &now, time_t utcNow, const AlarmTime *alarms, int count,
                   AlarmTime &outAlarm, int &minutesUntil) {
  time_t nowMinute = utcNow / 60;
  time_t earliest = 0;
  bool found = false;
  for (int dayOffset = 0; dayOffset < 8; dayOffset++) {
    for (int i = 0; i < count; i++) {
      const AlarmTime &a = alarms[i];
      if (!a.enabled) continue;
      struct tm local = now;
      local.tm_mday += dayOffset;
      local.tm_hour = a.hour;
      local.tm_min = a.minute;
      local.tm_sec = 0;
      mktime(&local);
      if (a.daysMask && !(a.daysMask & (1 << local.tm_wday))) continue;
      time_t occurrence;
      if (!utcFromLocalTime(local, occurrence) || occurrence / 60 <= nowMinute) continue;
      if (!found || occurrence < earliest) {
        earliest = occurrence;
        outAlarm = a;
        found = true;
      }
    }
    if (found) break;
  }
  if (found) minutesUntil = static_cast<int>((earliest / 60) - nowMinute);
  return found;
}
