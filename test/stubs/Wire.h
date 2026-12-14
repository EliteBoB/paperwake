#pragma once
#include <stdint.h>

class TwoWire {
 public:
  uint8_t registers[32] = {};
  uint8_t cursor = 0;
  bool first = true;
  bool fail = false;
  int remaining = 0;
  void begin(int, int) {}
  void setClock(int) {}
  void beginTransmission(uint8_t) { first = true; }
  void write(uint8_t value) {
    if (first) { cursor = value; first = false; }
    else registers[cursor++] = value;
  }
  int endTransmission() { return fail ? 1 : 0; }
  int requestFrom(uint8_t, uint8_t count) { remaining = count; return count; }
  int available() { return remaining; }
  uint8_t read() { --remaining; return registers[cursor++]; }
};
extern TwoWire Wire;
