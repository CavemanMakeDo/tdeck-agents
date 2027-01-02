// Lock screen rules that don't need the hardware: what counts as a PIN, and how long to wait after
// wrong ones. SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stddef.h>
#include <stdint.h>

static const size_t LOCK_MIN = 4, LOCK_MAX = 32;       // characters in a PIN or password
static const int LOCK_FREE_TRIES = 5;                  // wrong ones before the deck makes you wait
static const uint32_t LOCK_FIRST_WAIT_MS = 30000;      // doubles with every wrong one after that
static const uint32_t LOCK_MAX_WAIT_MS = 15 * 60000;   // up to this

static inline bool lockLengthOk(size_t n) { return n >= LOCK_MIN && n <= LOCK_MAX; }

// How long to refuse tries after this many wrong ones in a row.
static inline uint32_t lockWaitMs(int fails) {
  if (fails < LOCK_FREE_TRIES) return 0;
  uint32_t wait = LOCK_FIRST_WAIT_MS;
  for (int i = LOCK_FREE_TRIES; i < fails && wait < LOCK_MAX_WAIT_MS; i++) wait *= 2;
  return wait < LOCK_MAX_WAIT_MS ? wait : LOCK_MAX_WAIT_MS;
}

// Compares every byte, so the time taken says nothing about where two hashes differ.
static inline bool lockSame(const uint8_t *a, const uint8_t *b, size_t n) {
  uint8_t diff = 0;
  for (size_t i = 0; i < n; i++) diff |= a[i] ^ b[i];
  return diff == 0;
}
