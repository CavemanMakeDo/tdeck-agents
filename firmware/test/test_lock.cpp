// Host test: c++ -std=c++17 -I firmware/include firmware/test/test_lock.cpp -o /tmp/test_lock && /tmp/test_lock
#undef NDEBUG
#include "lock.h"

#include <assert.h>
#include <stdio.h>

int main() {
  assert(!lockLengthOk(0) && !lockLengthOk(3) && lockLengthOk(4) && lockLengthOk(32) && !lockLengthOk(33));
  for (int f = -1; f < 5; f++) assert(lockWaitMs(f) == 0);
  assert(lockWaitMs(5) == 30000 && lockWaitMs(6) == 60000 && lockWaitMs(7) == 120000);
  for (int f = 5; f < 2000; f++) assert(lockWaitMs(f) >= 30000 && lockWaitMs(f) <= 900000 && lockWaitMs(f + 1) >= lockWaitMs(f));
  assert(lockWaitMs(2000) == 900000);
  uint8_t a[32] = {1}, b[32] = {1};
  assert(lockSame(a, b, 32));
  b[31] = 9;
  assert(!lockSame(a, b, 32));
  puts("lock: ok");
}
