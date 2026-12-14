#include "Rtc.h"

#ifdef ENABLE_RTC

#include <Arduino.h>

#include "PinConfig.h"

constexpr uint8_t kRtcI2cAddr = 0x68;
constexpr uint8_t kRtcRegSeconds = 0x00;
constexpr uint8_t kRtcRegControl = 0x0E;

namespace {
bool g_present = false;
TwoWire *g_wire = nullptr;
}

void initRtc() {
  g_wire = &Wire;
  g_wire->begin(RTC_SDA_PIN, RTC_SCL_PIN);
  g_wire->setClock(100000);
  delay(10);

  g_wire->beginTransmission(kRtcI2cAddr);
  g_present = g_wire->endTransmission() == 0;

  if (g_present) {
    // Ensure the DS3231 is running (clear any OSF).
    g_wire->beginTransmission(kRtcI2cAddr);
    g_wire->write(kRtcRegControl);
    g_wire->endTransmission();
    g_wire->requestFrom((uint8_t)kRtcI2cAddr, (uint8_t)1);
    uint8_t ctrl = g_wire->read();
    // Clear the Enable Oscillator (EOSC) bit so the DS3231 keeps time.
    ctrl &= ~(1 << 7);
    g_wire->beginTransmission(kRtcI2cAddr);
    g_wire->write(kRtcRegControl);
    g_wire->write(ctrl);
    g_wire->endTransmission();
    Serial.println("[RTC] DS3231 detected");
  } else {
    Serial.println("[RTC] No DS3231 found");
  }
}

bool isRtcPresent() { return g_present; }

static uint8_t bcdToDec(uint8_t b) { return (b >> 4) * 10 + (b & 0x0F); }
static uint8_t decToBcd(uint8_t d) { return ((d / 10) << 4) | (d % 10); }

bool readRtcEpoch(int offsetSeconds, time_t &utc) {
  if (!g_present || !g_wire) return false;
  g_wire->beginTransmission(kRtcI2cAddr);
  g_wire->write(kRtcRegSeconds);
  if (g_wire->endTransmission() != 0) return false;
  g_wire->requestFrom((uint8_t)kRtcI2cAddr, (uint8_t)7);
  if (g_wire->available() < 7) return false;
  struct tm value = {};
  value.tm_sec = bcdToDec(g_wire->read() & 0x7F);
  value.tm_min = bcdToDec(g_wire->read() & 0x7F);
  uint8_t hours = g_wire->read();
  if (hours & 0x40) {
    uint8_t hour12 = bcdToDec(hours & 0x1F);
    if (hour12 < 1 || hour12 > 12) return false;
    value.tm_hour = hour12 % 12 + ((hours & 0x20) ? 12 : 0);
  } else {
    value.tm_hour = bcdToDec(hours & 0x3F);
  }
  g_wire->read(); // weekday, derived again from the date
  value.tm_mday = bcdToDec(g_wire->read() & 0x3F);
  uint8_t month = g_wire->read();
  value.tm_mon = bcdToDec(month & 0x1F) - 1;
  value.tm_year = 100 + bcdToDec(g_wire->read()) + ((month & 0x80) ? 100 : 0);
  if (value.tm_sec > 59 || value.tm_min > 59 || value.tm_hour > 23 ||
      value.tm_mon < 0 || value.tm_mon > 11 || value.tm_mday < 1 || value.tm_mday > 31) return false;
  struct tm original = value;
  time_t wall = mktime(&value);
  if (wall == (time_t)-1 || value.tm_year != original.tm_year || value.tm_mon != original.tm_mon ||
      value.tm_mday != original.tm_mday) return false;
  utc = wall - offsetSeconds;
  return true;
}

bool writeRtcEpoch(int offsetSeconds, time_t utc) {
  if (!g_present || !g_wire) return false;
  time_t wall = utc + offsetSeconds;
  struct tm now;
  if (!gmtime_r(&wall, &now) || now.tm_year < 100 || now.tm_year >= 300) return false;
  g_wire->beginTransmission(kRtcI2cAddr);
  g_wire->write(kRtcRegSeconds);
  g_wire->write(decToBcd(now.tm_sec));
  g_wire->write(decToBcd(now.tm_min));
  g_wire->write(decToBcd(now.tm_hour));
  g_wire->write(decToBcd(now.tm_wday + 1));
  g_wire->write(decToBcd(now.tm_mday));
  g_wire->write(decToBcd(now.tm_mon + 1) | (now.tm_year >= 200 ? 0x80 : 0));
  g_wire->write(decToBcd(now.tm_year % 100));
  if (g_wire->endTransmission() != 0) return false;
  return true;
}

#endif
