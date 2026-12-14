#include <cassert>
#include <initializer_list>

#include "Arduino.h"
#include "AlarmButton.h"
#include "Controls.h"
#include "PinConfig.h"

MockSerial Serial;
static uint32_t clockMs;
static int pins[64];
uint32_t millis() { return clockMs; }
int digitalRead(int pin) { return pins[pin]; }
void pinMode(int, int) {}
int digitalPinToInterrupt(int pin) { return pin; }
void attachInterrupt(int, void (*)(), int) {}
void noInterrupts() {}
void interrupts() {}

struct Events { bool press, longPress, shortRelease; };
Events poll() {
  Events e;
  e.press = menuButtonPressed();
  e.longPress = menuButtonLongPressed();
  e.shortRelease = menuButtonShortReleased();
  return e;
}

int main() {
  for (int &pin : pins) pin = HIGH;
  initControls();
  AlarmButton button;
  for (int pin : {BTN_MENU, ALARM_TOGGLE_BTN}) {
    pins[pin] = LOW; poll();
    clockMs += 31;
    Events e = poll();
    assert(e.press && !e.longPress && !e.shortRelease);
    assert(!button.update(true, e.press, e.shortRelease, e.longPress, true));
    clockMs += 300;
    pins[pin] = HIGH; poll();
    clockMs += 31;
    e = poll();
    assert(!e.press && !e.longPress && e.shortRelease);
    assert(!button.update(true, e.press, e.shortRelease, e.longPress, true));

    pins[pin] = LOW; poll();
    clockMs += 31;
    e = poll();
    assert(!button.update(true, e.press, e.shortRelease, e.longPress, true));
    clockMs += 800;
    e = poll();
    assert(!e.press && e.longPress && !e.shortRelease);
    assert(button.update(true, e.press, e.shortRelease, e.longPress, true));
    pins[pin] = HIGH; poll();
    clockMs += 31;
    e = poll();
    assert(!e.press && !e.longPress && !e.shortRelease);

    pins[pin] = LOW; poll();
    clockMs += 31;
    e = poll();
    assert(!button.update(true, e.press, e.shortRelease, e.longPress, false));
    clockMs += 200;
    pins[pin] = HIGH; poll();
    clockMs += 31;
    e = poll();
    assert(e.shortRelease);
    assert(button.update(true, e.press, e.shortRelease, e.longPress, false));
  }
}
