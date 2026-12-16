#include "TimeZone.h"

#include <Arduino.h>
#include <Preferences.h>
#include <string.h>

#include "SettingsMenu.h"
#include "Rtc.h"
#include "TimeSync.h"
#include "TimeZoneRules.h"

namespace {
Preferences prefs;
int selectedZone = -1;
constexpr const char *kRegions[] = {
    "Africa", "America", "Antarctica", "Arctic", "Asia",
    "Atlantic", "Australia", "Europe", "Indian", "Pacific",
};

int regionForName(const char *name) {
  for (int i = 0; i < getFixedTimeZoneRegion(); ++i) {
    size_t n = strlen(kRegions[i]);
    if (!strncmp(name, kRegions[i], n) && name[n] == '/') return i;
  }
  return -1;
}
}

void initTimeZone() {
  if (!prefs.begin("paperwake", false)) Serial.println("[TimeZone] Failed to open preferences");
  String name = prefs.getString("tzName", "");
  if (!name.length()) {
    selectedZone = findZone("Australia/Brisbane");
    if (selectedZone < 0) Serial.println("[TimeZone] Default timezone Australia/Brisbane not found");
    return;
  }
  selectedZone = findZone(name.c_str());
  if (selectedZone < 0) Serial.printf("[TimeZone] Unknown saved timezone: %s\n", name.c_str());
}

int getTimeZoneIndex() { return selectedZone; }

bool setTimeZone(int index) {
  if (index < 0 || index >= zoneCount()) return false;
  const char *name = zoneName(index);
  if (prefs.putString("tzName", name) != strlen(name)) {
    Serial.println("[TimeZone] Failed to save timezone");
    return false;
  }
  selectedZone = index;
  return true;
}

bool setFixedTimeZone(int offsetHours) {
  if (isRtcPresent() && !isRtcTimebaseValid()) {
    Serial.println("[TimeZone] Cannot change offset without a saved RTC timebase");
    return false;
  }
  if (!setUtcOffsetHours(offsetHours)) return false;
  if (prefs.isKey("tzName") && !prefs.remove("tzName")) {
    Serial.println("[TimeZone] Failed to clear timezone");
    return false;
  }
  selectedZone = -1;
  return true;
}

int getFixedTimeZoneRegion() { return sizeof(kRegions) / sizeof(kRegions[0]); }
int getTimeZoneRegionCount() { return getFixedTimeZoneRegion() + 1; }
const char *getTimeZoneRegionName(int region) {
  if (region == getFixedTimeZoneRegion()) return "Fixed UTC";
  return region >= 0 && region < getFixedTimeZoneRegion() ? kRegions[region] : "";
}
int getTimeZoneRegion() { return selectedZone < 0 ? getFixedTimeZoneRegion() : regionForName(zoneName(selectedZone)); }
int getTimeZoneCityCount(int region) {
  if (region == getFixedTimeZoneRegion()) return 25;
  int count = 0;
  for (int i = 0; i < zoneCount(); ++i) if (regionForName(zoneName(i)) == region) ++count;
  return count;
}
int getTimeZoneIndexForCity(int region, int city) {
  for (int i = 0; i < zoneCount(); ++i) {
    if (regionForName(zoneName(i)) == region && city-- == 0) return i;
  }
  return -1;
}
int getTimeZoneCity(int zone) {
  if (zone < 0) return getUtcOffsetHours() + 12;
  if (zone >= zoneCount()) return -1;
  int region = regionForName(zoneName(zone)), count = 0;
  for (int i = 0; i < zone; ++i) if (regionForName(zoneName(i)) == region) ++count;
  return count;
}
const char *getTimeZoneCityName(int index) {
  const char *name = zoneName(index);
  const char *slash = strchr(name, '/');
  return slash ? slash + 1 : name;
}

bool localTimeFromUtc(time_t utc, struct tm &out) {
  int32_t offset = getUtcOffsetHours() * 3600;
  if (selectedZone >= 0 && !zoneOffset(selectedZone, utc, offset)) {
    Serial.println("[TimeZone] Time is outside the bundled timezone data");
    return false;
  }
  time_t wall = utc + offset;
  return gmtime_r(&wall, &out) != nullptr;
}

bool utcFromLocalTime(const struct tm &local, time_t &out) {
  struct tm copy = local;
  int64_t wall = mktime(&copy);
  if (selectedZone < 0) {
    out = wall - getUtcOffsetHours() * 3600;
    return true;
  }
  int64_t utc;
  if (!resolveZoneWallTime(selectedZone, wall, utc)) return false;
  out = utc;
  return true;
}
