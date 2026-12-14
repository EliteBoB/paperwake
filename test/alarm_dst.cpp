#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <time.h>

#include "Alarm.h"
#include "AlarmSchedule.h"
#include "TimeZoneRules.h"

static time_t clockUtc;
static uint32_t clockMs;
static int zone;
static AlarmTime alarm;

uint32_t millis() { return clockMs; }
time_t getCurrentUtc() { return clockUtc; }
int getSnoozeMinutes() { return 9; }
int getAlarmCount() { return 1; }
AlarmTime getAlarmAt(int) { return alarm; }
void setAlarmEnabledAt(int, bool enabled) { alarm.enabled = enabled; }

bool utcFromLocalTime(const struct tm &local, time_t &out) {
  struct tm copy = local;
  int64_t wall = _mkgmtime64(&copy), resolved;
  if (!resolveZoneWallTime(zone, wall, resolved)) return false;
  out = static_cast<time_t>(resolved);
  return true;
}

static struct tm localAt(time_t utc) {
  int32_t offset;
  assert(zoneOffset(zone, utc, offset));
  time_t wall = utc + offset;
  struct tm result;
  assert(gmtime_s(&result, &wall) == 0);
  return result;
}

int main() {
  _putenv_s("TZ", "UTC0");
  _tzset();
  zone = findZone("America/Los_Angeles");
  alarm = {2, 30, true, 0x7f};

  // 02:30 does not exist: trigger at 03:00, and only once.
  clockUtc = 1772964000;
  struct tm now = localAt(clockUtc);
  assert(now.tm_hour == 3 && now.tm_min == 0);
  assert(checkAlarmTrigger(now));
  assert(!checkAlarmTrigger(now));

  AlarmTime entries[] = {{3, 30, true, 0x7f}, {2, 30, true, 0x7f}};
  AlarmTime next = {};
  int minutes = 0;
  clockUtc = 1772963940; // 01:59, one minute before the spring jump
  now = localAt(clockUtc);
  assert(findNextAlarm(now, clockUtc, entries, 2, next, minutes));
  assert(next.hour == 2 && minutes == 1);
  entries[0] = {5, 0, true, 0x7f};
  entries[1] = {4, 0, true, 0x7f};
  assert(findNextAlarm(now, clockUtc, entries, 2, next, minutes));
  assert(next.hour == 4 && minutes == 61);

  // The repeated 01:30 triggers on its first occurrence, not the second.
  alarm.hour = 1;
  clockUtc = 1793521800;
  now = localAt(clockUtc);
  assert(checkAlarmTrigger(now));
  clockUtc += 3600;
  now = localAt(clockUtc);
  assert(!checkAlarmTrigger(now));
  entries[0] = {1, 30, true, 0x7f};
  assert(findNextAlarm(now, clockUtc, entries, 1, next, minutes));
  assert(minutes == 1440);

  // Snooze follows elapsed milliseconds even if wall time moves backwards.
  clockUtc = 1793523540; // 01:59 before the fall transition
  now = localAt(clockUtc);
  clockMs = UINT32_MAX - 100000;
  snoozeAlarm(now);
  clockUtc += 539;
  now = localAt(clockUtc);
  assert(now.tm_hour == 1 && now.tm_min == 7);
  clockMs += 539999;
  assert(!checkAlarmTrigger(now));
  clockUtc += 1;
  now = localAt(clockUtc);
  clockMs += 1;
  assert(checkAlarmTrigger(now));
  assert(!checkAlarmTrigger(now));
}
