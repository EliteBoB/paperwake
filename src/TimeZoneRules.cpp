#include "TimeZoneRules.h"

#include <string.h>

#include "TimeZoneData.h"

namespace {
uint32_t ruleAt(const ZoneRules &rules, int64_t utc) {
  uint32_t lo = rules.start, hi = rules.start + rules.count;
  while (lo + 1 < hi) {
    uint32_t mid = lo + (hi - lo) / 2;
    if (kZoneTransitions[mid].at <= utc) lo = mid;
    else hi = mid;
  }
  return lo;
}
}

int zoneCount() { return kZoneCount; }

const char *zoneName(int index) {
  return index >= 0 && index < kZoneCount ? kZones[index].name : "";
}

int findZone(const char *name) {
  int lo = 0, hi = kZoneCount;
  while (lo < hi) {
    int mid = lo + (hi - lo) / 2;
    int cmp = strcmp(name, kZones[mid].name);
    if (cmp == 0) return mid;
    if (cmp < 0) hi = mid;
    else lo = mid + 1;
  }
  return -1;
}

bool zoneOffset(int index, int64_t utc, int32_t &offset) {
  if (index < 0 || index >= kZoneCount || utc < kZoneDataStart || utc >= kZoneDataEnd) return false;
  const ZoneRules &rules = kZoneRules[kZones[index].rules];
  offset = kZoneTransitions[ruleAt(rules, utc)].offset;
  return true;
}

bool resolveZoneWallTime(int index, int64_t wall, int64_t &utc) {
  if (index < 0 || index >= kZoneCount ||
      wall < static_cast<int64_t>(kZoneDataStart) + 172800 ||
      wall >= static_cast<int64_t>(kZoneDataEnd) - 172800) return false;
  const ZoneRules &rules = kZoneRules[kZones[index].rules];
  uint32_t first = ruleAt(rules, wall - 172800);
  uint32_t end = rules.start + rules.count;
  bool found = false;
  int64_t earliest = 0;
  for (uint32_t i = first; i < end && kZoneTransitions[i].at <= wall + 172800; ++i) {
    int32_t offset = kZoneTransitions[i].offset;
    int64_t candidate = wall - offset;
    int32_t actual;
    if (zoneOffset(index, candidate, actual) && actual == offset && (!found || candidate < earliest)) {
      earliest = candidate;
      found = true;
    }
    if (i > rules.start) {
      int64_t at = kZoneTransitions[i].at;
      int32_t before = kZoneTransitions[i - 1].offset;
      if (offset > before && wall >= at + before && wall < at + offset) {
        utc = at;
        return true;
      }
    }
  }
  if (found) utc = earliest;
  return found;
}
