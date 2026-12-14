#include <cassert>
#include <cstdlib>
#include <ctime>

#include "Arduino.h"
#include "Rtc.h"

TwoWire Wire;
MockSerial Serial;
void delay(unsigned long) {}

int main() {
  _putenv_s("TZ", "UTC0");
  _tzset();
  initRtc();
  assert(isRtcPresent());
  time_t epoch = 1772963940;
  assert(writeRtcEpoch(3600, epoch));
  assert(Wire.registers[2] == 0x10 && Wire.registers[4] == 0x08);
  time_t read;
  assert(readRtcEpoch(3600, read) && read == epoch);

  Wire.registers[2] = 0x52; // 12 AM
  assert(readRtcEpoch(3600, read));
  assert(read == epoch - 10 * 3600);
  Wire.registers[2] = 0x72; // 12 PM
  assert(readRtcEpoch(3600, read));
  assert(read == epoch + 2 * 3600);
  Wire.registers[2] = 0x40; // invalid 12-hour value
  assert(!readRtcEpoch(3600, read));
  Wire.registers[2] = 0x10;
  Wire.registers[4] = 0x31;
  Wire.registers[5] = 0x02; // February 31
  assert(!readRtcEpoch(3600, read));
  Wire.fail = true;
  assert(!writeRtcEpoch(3600, epoch));
  assert(!readRtcEpoch(3600, read));
}
