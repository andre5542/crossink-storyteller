// Return-to-CrossInk decision for the "Other Firmware" boot shim.
//
// Pure C, no I/O: compiled into the shim (tools/return-shim/shim.c) and into
// the native tests (test/other_firmware). Inputs are what the shim can read
// before the other firmware starts.
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// ESP32-C3 hardware reset reasons (soc/esp32c3 reset_reasons.h).
enum {
  RS_CHIP_POWER_ON = 0x01,  // also brownout and super watchdog at chip level
  RS_CORE_SW = 0x03,
  RS_CORE_DEEP_SLEEP = 0x05,
  RS_CORE_MWDT0 = 0x07,
  RS_CORE_MWDT1 = 0x08,
  RS_CORE_RTC_WDT = 0x09,
  RS_CPU0_MWDT0 = 0x0B,
  RS_CPU0_SW = 0x0C,
  RS_CPU0_RTC_WDT = 0x0D,
  RS_SYS_BROWN_OUT = 0x0F,
  RS_SYS_RTC_WDT = 0x10,
  RS_CPU0_MWDT1 = 0x11,
  RS_SYS_SUPER_WDT = 0x12,
  RS_SYS_CLK_GLITCH = 0x13,
};

// ESP-IDF's reset-reason hint in RTC_CNTL_STORE6_REG (esp_system reset_reason.c):
// hint | hint << 16 | 0x80000000. esp_reset_reason_t values.
enum { HINT_SW = 3, HINT_PANIC = 4, HINT_INT_WDT = 5, HINT_TASK_WDT = 6, HINT_WDT = 7 };

enum ReturnDecision { STAY_IN_OTHER = 0, RETURN_TO_CROSSINK = 1 };

static inline int return_policy_hint(uint32_t store6) {
  const uint32_t low = store6 & 0x7FFFu;
  const uint32_t high = (store6 >> 16) & 0x7FFFu;
  if ((store6 & 0x80000000u) == 0 || low != high) return 0;
  return (int)low;
}

// Stay in the other firmware for power-on, deep-sleep wake and its own
// restarts (eenk restarts itself to open a story or go back to its library).
// Go back to CrossInk when the return button is held, or after a crash or a
// watchdog, so a firmware that cannot start cannot keep the reader.
static inline int return_policy_decide(uint32_t hw_reason, uint32_t store6, int button_held) {
  if (button_held) return RETURN_TO_CROSSINK;
  switch (hw_reason) {
    case RS_CORE_MWDT0:
    case RS_CORE_MWDT1:
    case RS_CORE_RTC_WDT:
    case RS_CPU0_MWDT0:
    case RS_CPU0_RTC_WDT:
    case RS_SYS_RTC_WDT:
    case RS_CPU0_MWDT1:
    case RS_SYS_SUPER_WDT:
    case RS_SYS_CLK_GLITCH:
      return RETURN_TO_CROSSINK;
    case RS_CORE_SW:
    case RS_CPU0_SW: {
      const int hint = return_policy_hint(store6);
      if (hint == HINT_PANIC || hint == HINT_INT_WDT || hint == HINT_TASK_WDT || hint == HINT_WDT) {
        return RETURN_TO_CROSSINK;
      }
      return STAY_IN_OTHER;
    }
    default:
      return STAY_IN_OTHER;
  }
}

#ifdef __cplusplus
}
#endif
