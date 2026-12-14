#pragma once

#include <time.h>

void initTimeZone();
int getTimeZoneIndex();
bool setTimeZone(int index);
bool setFixedTimeZone(int offsetHours);
int getTimeZoneRegionCount();
int getFixedTimeZoneRegion();
const char *getTimeZoneRegionName(int region);
int getTimeZoneRegion();
int getTimeZoneCityCount(int region);
int getTimeZoneCity(int zone);
int getTimeZoneIndexForCity(int region, int city);
const char *getTimeZoneCityName(int index);
bool localTimeFromUtc(time_t utc, struct tm &out);
bool utcFromLocalTime(const struct tm &local, time_t &out);
