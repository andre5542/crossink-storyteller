// Boot shim for "Other Firmware" (docs/other-firmware.md).
//
// When CrossInk installs another firmware into the spare app slot, it appends
// this code as one extra RAM segment and makes it the image's entry point. The
// bootloader loads every segment as usual and jumps here first. The shim reads
// the reset reason and the return button, and either jumps on to the other
// firmware's own entry point untouched, or marks the boot record entry of the
// other firmware ABORTED and restarts, so the bootloader picks CrossInk again.
//
// ESP32-C3 only. Runs before any of the other firmware's code, on the
// bootloader's stack, with interrupts off, from IRAM. It must not read data
// from its own segment (it may be loaded at an instruction-bus address), so it
// has no .rodata/.data: every constant is an instruction immediate, and the
// two values CrossInk fills in at install time sit in marked lui/addi pairs.
//
// Build: python3 tools/return-shim/build.py (writes src/network/ReturnShimBlob.h).

#include <stdint.h>

#include "return_policy.h"

#define REG(addr) (*(volatile uint32_t*)(addr))

// ESP32-C3 ROM functions (esp_rom/esp32c3/ld/esp32c3.rom.ld).
#define ROM_RESET_REASON ((uint32_t (*)(int))0x40000018)
#define ROM_DELAY_US ((void (*)(uint32_t))0x40000050)
#define ROM_UART_TX ((int (*)(uint8_t))0x40000068)
#define ROM_SOFTWARE_RESET ((void (*)(void))0x40000090)
#define ROM_FLASH_WRITE ((int (*)(uint32_t, const uint32_t*, int32_t))0x4000012c)
#define ROM_FLASH_READ ((int (*)(uint32_t, uint32_t*, int32_t))0x40000130)
#define ROM_FLASH_UNLOCK ((int (*)(void))0x40000140)
#define ROM_CACHE_SUSPEND ((uint32_t (*)(void))0x40000524)
#define ROM_CACHE_RESUME ((void (*)(uint32_t))0x40000528)
#define ROM_CRC32_LE ((uint32_t (*)(uint32_t, const uint8_t*, uint32_t))0x40000628)

// Registers (soc/esp32c3).
#define RTC_CNTL_STORE6_REG 0x600080C0u
#define RTC_CNTL_PAD_HOLD_REG 0x600080D0u
#define IO_MUX_GPIO1_REG 0x60009008u
#define GPIO_IN_REG 0x6000403Cu

#define RETURN_BUTTON_GPIO 1  // Xteink X3/X4 front button ladder; "Right" pulls it to ground

// Placeholders the installer replaces (OtherFirmwareShim.cpp): lui rd,PH_HI /
// addi rd,rd,PH_LO. Written without compressed instructions so they stay 8 bytes.
#define PATCHED_WORD(hi, lo)                                                                                        \
  ({                                                                                                                \
    uint32_t v_;                                                                                                    \
    __asm__ volatile(".option push\n.option norvc\nlui %0, " #hi "\naddi %0, %0, " #lo "\n.option pop" : "=r"(v_)); \
    v_;                                                                                                             \
  })
#define ORIGINAL_ENTRY() PATCHED_WORD(0x5eed1, 0x111)
#define OTADATA_OFFSET() PATCHED_WORD(0x5eed2, 0x222)

static void tx(char c) { ROM_UART_TX((uint8_t)c); }

static void tx_hex8(uint32_t v) {
  for (int shift = 4; shift >= 0; shift -= 4) {
    const uint32_t n = (v >> shift) & 0xF;
    tx((char)(n < 10 ? '0' + n : 'a' + n - 10));
  }
}

// "Right" held: GPIO1 reads low for the whole sampling window. A pad that is
// held (latched) cannot be read reliably, so it counts as not pressed.
__attribute__((unused)) static int return_button_held(void) {
  if (REG(RTC_CNTL_PAD_HOLD_REG) & (1u << RETURN_BUTTON_GPIO)) return 0;
  const uint32_t saved = REG(IO_MUX_GPIO1_REG);
  REG(IO_MUX_GPIO1_REG) = (saved & ~(7u << 12)) | (1u << 12) | (1u << 9);  // GPIO function, input enabled
  ROM_DELAY_US(2000);
  int held = 1;
  for (int i = 0; i < 10 && held; ++i) {
    if (REG(GPIO_IN_REG) & (1u << RETURN_BUTTON_GPIO)) held = 0;
    ROM_DELAY_US(3000);
  }
  REG(IO_MUX_GPIO1_REG) = saved;
  return held;
}

// esp_ota_select_entry_t: seq, label[20], state, crc.
#define OTA_SEQ 0
#define OTA_STATE 6
#define OTA_CRC 7
#define OTA_STATE_UNDEFINED 0xFFFFFFFFu
#define OTA_STATE_INVALID 3u
#define OTA_STATE_ABORTED 4u

static int entry_valid(const uint32_t* e) {
  if (e[OTA_SEQ] == 0xFFFFFFFFu || e[OTA_STATE] == OTA_STATE_INVALID || e[OTA_STATE] == OTA_STATE_ABORTED) return 0;
  return ROM_CRC32_LE(0xFFFFFFFFu, (const uint8_t*)&e[OTA_SEQ], 4) == e[OTA_CRC];
}

// Mark the active boot record entry (the one that started us) ABORTED. The
// bootloader then picks the other valid entry, CrossInk's. Only clears bits,
// so no erase: a power cut mid-write leaves either entry state, both safe.
// Returns 1 when the entry now reads ABORTED.
static int abort_active_entry(uint32_t otadata) {
  uint32_t e0[8];
  uint32_t e1[8];
  if (ROM_FLASH_READ(otadata, e0, sizeof(e0)) != 0 || ROM_FLASH_READ(otadata + 0x1000, e1, sizeof(e1)) != 0) return 0;
  const int v0 = entry_valid(e0);
  const int v1 = entry_valid(e1);
  if (!v0 && !v1) return 0;
  const int idx = (v0 && v1) ? (e1[OTA_SEQ] > e0[OTA_SEQ]) : v1;
  const uint32_t* active = idx ? e1 : e0;
  const uint32_t* other = idx ? e0 : e1;
  // Without a valid entry to fall back to, aborting would leave the
  // bootloader on its default slot; stay instead.
  if (!(idx ? v0 : v1)) return 0;
  (void)other;
  if (active[OTA_STATE] != OTA_STATE_UNDEFINED) return 0;  // CrossInk writes UNDEFINED; anything else is not ours
  const uint32_t addr = otadata + (uint32_t)idx * 0x1000u + OTA_STATE * 4u;
  uint32_t aborted[1];
  aborted[0] = OTA_STATE_ABORTED;
  const uint32_t autoload = ROM_CACHE_SUSPEND();
  ROM_FLASH_UNLOCK();
  const int rc = ROM_FLASH_WRITE(addr, aborted, 4);
  ROM_CACHE_RESUME(autoload);
  uint32_t check[1];
  check[0] = 0;
  return rc == 0 && ROM_FLASH_READ(addr, check, 4) == 0 && check[0] == OTA_STATE_ABORTED;
}

__attribute__((section(".text.entry"), used, noreturn)) void shim_entry(void) {
  const uint32_t reason = ROM_RESET_REASON(0);
  const uint32_t store6 = REG(RTC_CNTL_STORE6_REG);
#ifdef SHIM_TEST_NO_BUTTON
  const int held = 0;  // emulator test build: QEMU reads every GPIO as low, i.e. "held"
#else
  const int held = return_button_held();
#endif
  const int decision = return_policy_decide(reason, store6, held);
  tx('\n');
  tx('C');
  tx('X');
  tx('S');
  tx('H');
  tx('I');
  tx('M');
  tx(' ');
  tx_hex8(reason);
  tx(' ');
  tx(held ? 'B' : '-');
  tx(' ');
  if (decision == RETURN_TO_CROSSINK) {
    tx('R');
    const int ok = abort_active_entry(OTADATA_OFFSET());
    tx(ok ? '+' : '!');
    tx('\n');
    if (ok) {
      ROM_SOFTWARE_RESET();
      for (;;) {
      }
    }
  } else {
    tx('S');
    tx('\n');
  }
  ((void (*)(void))ORIGINAL_ENTRY())();
  for (;;) {
  }
}
