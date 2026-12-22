#pragma once
#include <cstdint>
inline struct TestClock {
  int64_t now = 0;
  bool syncs = true;
  int attempts = 0;
} testClock;
namespace trustedtime {
inline int64_t wallNow() { return testClock.now; }
inline bool syncNow(uint32_t) {
  ++testClock.attempts;
  if (testClock.syncs) testClock.now = 1800000000;
  return testClock.syncs;
}
}  // namespace trustedtime
