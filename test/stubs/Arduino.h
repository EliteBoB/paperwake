#pragma once
#include <stdint.h>
#include <time.h>
#include "WString.h"
#ifdef _MSC_VER
inline struct tm *gmtime_r(const time_t *value, struct tm *out) {
  return gmtime_s(out, value) == 0 ? out : nullptr;
}
#endif
uint32_t millis();
void delay(unsigned long);
struct MockSerial {
  void println(const char *) {}
  template <typename... Args> void printf(const char *, Args...) {}
};
extern MockSerial Serial;
#define IRAM_ATTR
constexpr int LOW = 0;
constexpr int HIGH = 1;
constexpr int INPUT_PULLUP = 2;
constexpr int CHANGE = 3;
int digitalRead(int pin);
void pinMode(int pin, int mode);
int digitalPinToInterrupt(int pin);
void attachInterrupt(int pin, void (*callback)(), int mode);
void noInterrupts();
void interrupts();
