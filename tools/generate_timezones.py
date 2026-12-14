#!/usr/bin/env python3
"""Generate timezone tables from the public-domain IANA data in PyPI tzdata.

Install tzdata, then run this script. The generated data covers 2020-2100.
"""
import datetime as dt
import importlib.resources
import pathlib
import zoneinfo

import tzdata

UTC = dt.timezone.utc
START = dt.datetime(2020, 1, 1, tzinfo=UTC)
END = dt.datetime(2101, 1, 1, tzinfo=UTC)
EPOCH = dt.datetime(1970, 1, 1, tzinfo=UTC)
ROOT = importlib.resources.files("tzdata").joinpath("zoneinfo")


def seconds(value):
    return int((value - EPOCH).total_seconds())


def offset(zone, instant):
    return int(instant.astimezone(zone).utcoffset().total_seconds())


def transitions(zone):
    previous = START
    old = offset(zone, previous)
    result = [(seconds(previous), old)]
    while previous < END:
        current = min(previous + dt.timedelta(days=1), END)
        new = offset(zone, current)
        if old != new:
            low, high = seconds(previous), seconds(current)
            while high - low > 1:
                mid = (low + high) // 2
                if offset(zone, EPOCH + dt.timedelta(seconds=mid)) == old:
                    low = mid
                else:
                    high = mid
            result.append((high, new))
        previous, old = current, new
    return tuple(result)


def main():
    rows = ROOT.joinpath("zone.tab").read_text(encoding="utf-8").splitlines()
    names = sorted(line.split("\t")[2] for line in rows if line and not line.startswith("#"))
    groups = {}
    zones = []
    for name in names:
        with ROOT.joinpath(*name.split("/")).open("rb") as f:
            zone = zoneinfo.ZoneInfo.from_file(f, key=name)
        rules = transitions(zone)
        groups.setdefault(rules, len(groups))
        zones.append((name, groups[rules]))
    starts, data = [], []
    for rules in groups:
        starts.append((len(data), len(rules)))
        data.extend(rules)
    out = pathlib.Path(__file__).resolve().parents[1] / "include" / "TimeZoneData.h"
    with out.open("w", encoding="ascii", newline="\n") as f:
        f.write("#pragma once\n#include <stdint.h>\n")
        f.write(f"// Generated from IANA tzdb {tzdata.IANA_VERSION}; valid in UTC for 2020-2100.\n")
        f.write("struct ZoneTransition { uint32_t at; int32_t offset; };\n")
        f.write("struct ZoneRules { uint32_t start; uint16_t count; };\n")
        f.write("struct ZoneEntry { const char *name; uint16_t rules; };\n")
        f.write("static const ZoneTransition kZoneTransitions[] = {\n")
        for at, off in data:
            f.write(f"  {{{at}u, {off}}},\n")
        f.write("};\nstatic const ZoneRules kZoneRules[] = {\n")
        for start, count in starts:
            f.write(f"  {{{start}u, {count}}},\n")
        f.write("};\nstatic const ZoneEntry kZones[] = {\n")
        for name, group in zones:
            f.write(f'  {{"{name}", {group}}},\n')
        f.write("};\n")
        f.write(f"constexpr int kZoneCount = {len(zones)};\n")
        f.write(f"constexpr uint32_t kZoneDataStart = {seconds(START)}u;\n")
        f.write(f"constexpr uint32_t kZoneDataEnd = {seconds(END)}u;\n")
    print(f"{tzdata.IANA_VERSION}: {len(zones)} zones, {len(groups)} rule groups, "
          f"{len(data)} transitions, {out.stat().st_size} source bytes")


if __name__ == "__main__":
    main()
