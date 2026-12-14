#pragma once

class AlarmButton {
 public:
  bool update(bool onClock, bool pressed, bool shortReleased, bool longPressed, bool enabled) {
    if (!onClock) {
      armed = false;
      return false;
    }
    if (pressed) armed = true;
    bool toggle = armed && ((shortReleased && !enabled) || (longPressed && enabled));
    if (shortReleased || longPressed) armed = false;
    return toggle;
  }

 private:
  bool armed = false;
};
