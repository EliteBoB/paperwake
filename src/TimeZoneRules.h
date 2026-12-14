#pragma once

#include <stdint.h>

int zoneCount();
const char *zoneName(int index);
int findZone(const char *name);
bool zoneOffset(int index, int64_t utc, int32_t &offset);
// For repeated wall times choose the first occurrence; for gaps use the
// transition instant, the first valid time after the gap.
bool resolveZoneWallTime(int index, int64_t wall, int64_t &utc);
