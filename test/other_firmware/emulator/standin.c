// Stand-in ESP32-C3 app for the Other Firmware emulator test: prints who it
// is through the ROM UART. "A" plays CrossInk and stays. "B" plays the other
// firmware and restarts itself after a moment, like eenk does to open a story,
// so the test sees the shim run again on a software reset.
#include <stdint.h>

#ifndef TAG
#error define TAG
#endif

#define ROM_UART_TX ((int (*)(uint8_t))0x40000068)
#define ROM_DELAY_US ((void (*)(uint32_t))0x40000050)
#define ROM_SOFTWARE_RESET ((void (*)(void))0x40000090)

struct app_desc {
  uint32_t magic, secure_version, reserv1[2];
  char version[32], project_name[32], time[16], date[16], idf_ver[32];
  uint8_t app_elf_sha256[32];
  uint16_t min_efuse_blk_rev_full, max_efuse_blk_rev_full;
  uint8_t mmu_page_size, reserv3[3];
  uint32_t reserv2[18];
};

__attribute__((section(".app_desc"), used)) const struct app_desc desc = {
    .magic = 0xABCD5432u,
    .version = "standin",
    .project_name = "standin-" TAG,
    .idf_ver = "none",
    .app_elf_sha256 = {1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13, 14, 15, 16,
                       17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, TAG[0]},
    .max_efuse_blk_rev_full = 199,
    .mmu_page_size = 16,
};

static void say(const char* s) {
  while (*s) ROM_UART_TX((uint8_t)*s++);
}

__attribute__((noreturn, used)) void standin_entry(void) {
  say("\nSTANDIN-" TAG " up\n");
#ifdef RESTARTS
  ROM_DELAY_US(300000);
  say("STANDIN-" TAG " restarting\n");
  ROM_SOFTWARE_RESET();
#endif
  for (;;) {
  }
}
