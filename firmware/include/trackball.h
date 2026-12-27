// Turns raw trackball ticks into deliberate steps, so a thumb resting on the ball (or pressing it to
// talk) doesn't switch agents or scroll. SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdint.h>
#include <stdlib.h>

// ---- tuning: raise a number to make the ball less sensitive ----
static const int TB_AGENT_TICKS = 4;            // sideways ticks to switch agent
static const int TB_ADJUST_TICKS = 2;           // sideways ticks to change a setting
static const int TB_SCROLL_TICKS = 2;           // up/down ticks per line (or settings row)
static const uint32_t TB_AGENT_GAP_MS = 250;    // at most one agent switch in this time
static const uint32_t TB_FORGET_MS = 500;       // a pause this long drops a half-finished roll
static const uint32_t TB_RELEASE_MS = 250;      // ignore the ball this long after a press

struct Trackball {
  int stepX = 0, stepY = 0;  // result of the last update(): right and down are positive

  // Ball pressed or just released: drop the roll so far and ignore the wobble that follows.
  void hold(uint32_t now) {
    x = y = stepX = stepY = 0;
    heldAt = now;
    wasHeld = true;
  }

  void update(int dx, int dy, bool pressed, bool switching, uint32_t now) {
    stepX = stepY = 0;
    if (pressed) return hold(now);
    if (wasHeld) {
      if (now - heldAt < TB_RELEASE_MS) return;
      wasHeld = false;
    }
    if (!dx && !dy) return;
    if (now - movedAt > TB_FORGET_MS) x = y = 0;
    movedAt = now;
    x += dx;
    y += dy;
    if (abs(x) > abs(y)) {  // the direction rolled furthest wins
      if (abs(x) < (switching ? TB_AGENT_TICKS : TB_ADJUST_TICKS)) return;
      if (!switching || now - switchedAt >= TB_AGENT_GAP_MS) {
        stepX = x > 0 ? 1 : -1;
        switchedAt = now;
      }
      x = y = 0;
    } else if (abs(y) >= TB_SCROLL_TICKS) {
      stepY = y / TB_SCROLL_TICKS;
      y %= TB_SCROLL_TICKS;
      x = 0;
    }
  }

 private:
  int x = 0, y = 0;
  uint32_t movedAt = 0, heldAt = 0, switchedAt = 0;
  bool wasHeld = false;
};
