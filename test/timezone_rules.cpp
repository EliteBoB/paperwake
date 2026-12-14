#include <assert.h>
#include <stdint.h>
#include <stdio.h>

#include "TimeZoneRules.h"

static void check(const char *name, int64_t wall, int64_t expected) {
  int zone = findZone(name);
  assert(zone >= 0);
  int64_t utc = 0;
  assert(resolveZoneWallTime(zone, wall, utc));
  assert(utc == expected);
}

int main() {
  // Spring gaps resolve to the first valid instant, not by adding an hour.
  check("America/Los_Angeles", 1772937000, 1772964000);
  check("Australia/Lord_Howe", 1791080100, 1791041400);
  // Autumn overlaps use the earlier of the two instants.
  check("America/Los_Angeles", 1793496600, 1793521800);
  check("Australia/Lord_Howe", 1775353500, 1775313900);
  check("Asia/Kathmandu", 1767225600, 1767204900);

  int zone = findZone("America/Havana");
  int32_t offset;
  assert(zoneOffset(zone, 1825569000, offset) && offset == -18000);
  assert(!zoneOffset(zone, 0, offset));
  assert(findZone("Not/A_Zone") == -1);
  puts("Timezone rules tests passed");
}
