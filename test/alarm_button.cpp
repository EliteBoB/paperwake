#include <cassert>

#include "AlarmButton.h"

int main() {
  AlarmButton button;
  assert(!button.update(true, true, false, false, true));
  assert(!button.update(true, false, true, false, true));
  assert(!button.update(true, true, false, false, true));
  assert(button.update(true, false, false, true, true));
  assert(!button.update(true, false, true, false, false));

  assert(!button.update(true, true, false, false, false));
  assert(button.update(true, false, true, false, false));
  assert(!button.update(true, true, false, false, false));
  assert(!button.update(true, false, false, true, false));
  assert(!button.update(true, false, true, false, false));

  // A press that dismisses an alarm or exits settings must not toggle on return.
  assert(!button.update(false, true, false, false, true));
  assert(!button.update(true, false, false, true, true));
  assert(!button.update(false, true, false, false, false));
  assert(!button.update(true, false, true, false, false));
  assert(!button.update(true, true, false, false, true));
  assert(!button.update(false, false, false, false, true));
  assert(!button.update(true, false, false, true, true));
}
