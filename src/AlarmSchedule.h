#pragma once

#include "Alarm.h"

bool findNextAlarm(const struct tm &now, time_t utcNow, const AlarmTime *alarms, int count,
                   AlarmTime &outAlarm, int &minutesUntil);
