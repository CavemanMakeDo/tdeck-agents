// Battery voltage to percent, and when to warn. The curve is a generic single-cell LiPo one, not
// measured on a T-Deck. SPDX-License-Identifier: GPL-3.0-only
#pragma once

inline int batteryPercent(int mv) {
  static const int curve[][2] = {
      {3300, 0}, {3500, 5}, {3600, 10}, {3700, 20}, {3750, 30}, {3800, 45},
      {3850, 60}, {3900, 70}, {4000, 85}, {4100, 95}, {4200, 100}};
  const int last = (int)(sizeof(curve) / sizeof(curve[0])) - 1;
  if (mv <= curve[0][0]) return 0;
  if (mv >= curve[last][0]) return 100;
  for (int i = 1; i <= last; ++i) {
    if (mv <= curve[i][0]) {
      int span = curve[i][0] - curve[i - 1][0];
      return curve[i - 1][1] +
             (curve[i][1] - curve[i - 1][1]) * (mv - curve[i - 1][0]) / span;
    }
  }
  return 100;
}

// Four once-per-second readings smooth ADC noise. update() returns true once
// when the smoothed estimate reaches 15% or below; reaching 25% re-arms it.
struct BatteryMonitor {
  bool update(int mv) {
    if (count < 4) {
      readings[next] = mv;
      sum += mv;
      ++count;
    } else {
      sum -= readings[next];
      readings[next] = mv;
      sum += mv;
    }
    next = (next + 1) % 4;

    int p = percent();
    if (p >= 25) armed = true;
    if (armed && count == 4 && p <= 15) {  // never on a first, unsmoothed reading
      armed = false;
      return true;
    }
    return false;
  }

  int percent() const { return batteryPercent(millivolts()); }
  int millivolts() const { return count ? sum / count : 0; }

 private:
  int readings[4] = {};
  int next = 0, count = 0, sum = 0;
  bool armed = true;
};
