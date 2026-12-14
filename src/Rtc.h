#pragma once

#include <stdint.h>
#include <time.h>

// Optional DS3231 RTC module (Fase 6). The driver is included in the
// default firmware and detects the module at startup; absent hardware
// leaves the firmware using its normal Wi-Fi time source.
//
// Wiring (default, change these if your wiring differs):
//   SDA -> GPIO 21
//   SCL -> GPIO 38
//   VCC -> 3.3V
//   GND -> GND
#ifdef ENABLE_RTC

#include <Wire.h>

void initRtc();
bool readRtcEpoch(int offsetSeconds, time_t &utc);
bool writeRtcEpoch(int offsetSeconds, time_t utc);
bool isRtcPresent();

#else

inline void initRtc() {}
inline bool readRtcEpoch(int, time_t &) { return false; }
inline bool writeRtcEpoch(int, time_t) { return false; }
inline bool isRtcPresent() { return false; }

#endif
