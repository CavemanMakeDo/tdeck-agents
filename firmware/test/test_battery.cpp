// Host test: c++ -std=c++17 -I firmware/include firmware/test/test_battery.cpp -o /tmp/t && /tmp/t
#undef NDEBUG
#include <assert.h>
#include <stdio.h>

#include "battery.h"

static void testTableEndsAndClamps() {
  assert(batteryPercent(3300) == 0);
  assert(batteryPercent(4200) == 100);
  assert(batteryPercent(3299) == 0);
  assert(batteryPercent(4201) == 100);
  assert(batteryPercent(3700) == 20);
  assert(batteryPercent(3850) == 60);
}

static void testCurveRises() {
  int previous = -1;
  for (int mv = 3300; mv <= 4200; ++mv) {
    int percent = batteryPercent(mv);
    assert(percent >= previous);
    previous = percent;
  }
}

static void testNoUnsignedWrap() {
  assert(batteryPercent(3200) == 0);
  assert(batteryPercent(3000) == 0);
  BatteryMonitor monitor;
  monitor.update(3200);
  assert(monitor.percent() == 0);
}

static void testFirstReadingsDoNotWarn() {
  BatteryMonitor monitor;
  for (int i = 0; i < 3; ++i) assert(!monitor.update(3300));
  assert(monitor.update(3300));
}

static void testOneTimeWarningAndRearm() {
  BatteryMonitor monitor;
  assert(!monitor.update(4200));

  bool warned = false;
  for (int i = 0; i < 4; ++i) warned = monitor.update(3300) || warned;
  assert(warned);
  assert(monitor.percent() <= 15);

  for (int i = 0; i < 4; ++i) assert(!monitor.update(3300));

  // Rising only to 20% does not re-arm the warning.
  for (int i = 0; i < 4; ++i) assert(!monitor.update(3700));
  assert(monitor.percent() == 20);
  for (int i = 0; i < 4; ++i) assert(!monitor.update(3300));

  // 3725 mV is 25% on the curve, which re-arms it.
  for (int i = 0; i < 4; ++i) assert(!monitor.update(3725));
  assert(monitor.percent() == 25);
  warned = false;
  for (int i = 0; i < 4; ++i) warned = monitor.update(3300) || warned;
  assert(warned);
}

int main() {
  testTableEndsAndClamps();
  testCurveRises();
  testNoUnsignedWrap();
  testFirstReadingsDoNotWarn();
  testOneTimeWarningAndRearm();
  puts("battery: ok");
  return 0;
}
