#pragma once

#include <FreeInkApp.h>
#include <FreeInkUIGfxRenderer.h>

#include <cstdint>

#include "activities/Activity.h"
#include "util/ButtonNavigator.h"

// System > Advanced > Self-test: checks Wi-Fi, the SD card (write and read
// speed), the Storyteller server set in Sync Server, storyteller.local on
// port 8001, free memory and the battery, one after the other, shows pass or
// fail for each, and writes the results to REPORT_PATH on the card.
//
// The checks run on the main loop, one per loop() pass, with a render between
// them so each row shows "Testing..." while its check runs. Nothing is kept
// between visits except the report file.
class SelfTestActivity final : public Activity {
 public:
  enum class Check : uint8_t { Wifi, SdCard, Server, LocalServer, Memory, Battery, Count };
  enum class Result : uint8_t { Pending, Running, Pass, Warn, Fail, Skip };

  static constexpr const char* REPORT_PATH = "/crossink-selftest.txt";
  // Probed whatever Sync Server says: Storyteller's own default address.
  static constexpr const char* LOCAL_SERVER_URL = "http://storyteller.local:8001";

  SelfTestActivity(GfxRenderer& renderer, MappedInputManager& mappedInput);
  void onEnter() override;
  void onExit() override;
  void loop() override;
  bool skipLoopDelay() override { return phase == Phase::Running; }
  // A run makes network requests; it is not idle time.
  bool preventAutoSleep() override { return phase != Phase::Done; }
  void render(RenderLock&&) override;

 private:
  enum class Phase : uint8_t { Starting, Running, Done };
  static constexpr int CHECK_COUNT = static_cast<int>(Check::Count);
  // One row per check plus the report row.
  static constexpr int ROW_COUNT = CHECK_COUNT + 1;
  static constexpr int DETAIL_SIZE = 96;

  struct Row {
    Result result = Result::Pending;
    char detail[DETAIL_SIZE] = {};
  };

  using UiApp = freeink::ui::FreeInkApp<1, 1>;
  ButtonNavigator buttonNavigator;
  freeink::ui::GfxRendererTarget uiTarget;
  UiApp app;
  Row rows[CHECK_COUNT];
  Phase phase = Phase::Starting;
  uint8_t nextCheck = 0;
  bool wifiDeclined = false;
  bool tearDownWifiOnExit = false;
  bool reportSaved = false;
  char reportLine[DETAIL_SIZE] = {};
  // Reused by the render-only row provider; no strings per row or frame.
  char subtitleBuffer[DETAIL_SIZE + 32] = {};
  int topIndex = 0;
  int visibleRows = 1;

  void startRun();
  void launchWifiSelection();
  void runCheck(Check check, Row& out);
  void checkWifi(Row& out) const;
  void checkSdCard(Row& out) const;
  void checkServer(Row& out) const;
  void checkLocalServer(Row& out) const;
  void checkMemory(Row& out) const;
  void checkBattery(Row& out) const;
  void probeHttp(const char* url, Row& out) const;
  bool writeReport();
  static const char* resultTag(Result result);
  static const char* resultLabel(Result result);
  static const char* checkLabel(Check check);

  static void screenBuilder(UiApp::ScreenType& screen, void* user);
  static void provideRow(void* user, uint16_t index, freeink::ui::ListItem& item);
};
