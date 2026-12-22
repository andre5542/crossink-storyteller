#include "SelfTestActivity.h"

#include <AppVersion.h>
#include <Arduino.h>
#include <HalClock.h>
#include <HalGPIO.h>
#include <HalPowerManager.h>
#include <HalStorage.h>
#include <I18n.h>
#include <KOReaderCredentialStore.h>
#include <KOReaderSyncClient.h>
#include <Logging.h>
#include <Memory.h>
#include <SecureHttpClient.h>
#include <ServerCertificate.h>
#include <WiFi.h>

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>

#include "CrossPointSettings.h"
#include "MappedInputManager.h"
#include "SdCardFontSystem.h"
#include "activities/network/WifiSelectionActivity.h"
#include "components/TouchHeaderBackButton.h"
#include "components/UITheme.h"
#include "components/UiAppHelpers.h"
#include "network/WifiUtils.h"

namespace fui = freeink::ui;

namespace {
constexpr char TAG[] = "SELFTEST";

// A weaker signal still connects but stalls big book downloads.
constexpr int32_t WEAK_RSSI_DBM = -75;

// The SD check writes this much in CHUNK_SIZE pieces, reads it back and
// compares. 128 KB takes well under a second on a healthy card and is long
// enough for the speed to mean something.
constexpr size_t SD_TEST_BYTES = 128 * 1024;
constexpr size_t SD_CHUNK_SIZE = 4096;
constexpr char SD_TEST_PATH[] = "/.crosspoint/selftest.tmp";

// No answer within this time counts as unreachable.
constexpr uint32_t HTTP_TIMEOUT_MS = 6000;

// Below this the charge can run out during a long download.
constexpr uint16_t LOW_BATTERY_PERCENT = 20;

uint8_t patternByte(const size_t offset) { return static_cast<uint8_t>((offset * 31u + (offset >> 12)) & 0xFF); }

// Print has no printf in the simulator, so format into a small stack buffer.
bool writeLine(FsFile& file, const char* format, ...) {
  char line[192];
  va_list args;
  va_start(args, format);
  const int length = vsnprintf(line, sizeof(line), format, args);
  va_end(args);
  if (length < 0) return false;
  const size_t size = std::min(static_cast<size_t>(length), sizeof(line) - 1);
  return file.write(line, size) == size;
}

unsigned kbPerSecond(const size_t bytes, unsigned long ms) {
  if (ms == 0) ms = 1;
  return static_cast<unsigned>((static_cast<unsigned long long>(bytes) * 1000ULL) / (1024ULL * ms));
}
}  // namespace

SelfTestActivity::SelfTestActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
    : Activity("SelfTest", renderer, mappedInput),
      uiTarget(makeUiTarget(renderer)),
      app(uiTarget, uiTarget.deviceContext()) {}

void SelfTestActivity::onEnter() {
  Activity::onEnter();
  // The HTTP checks need the heap a loaded SD font would hold.
  sdFontSystem.releaseLoadedFont(renderer);
  applySharedUiTheme(app, uiTarget);
  app.setScreen(&SelfTestActivity::screenBuilder, this);
  startRun();
}

void SelfTestActivity::onExit() {
  Activity::onExit();
  // Leave Wi-Fi as we found it: off again if this screen turned it on.
  if (tearDownWifiOnExit && WiFi.getMode() != WIFI_MODE_NULL) {
    WiFi.disconnect(false);
    delay(30);
    WiFi.mode(WIFI_OFF);
  }
}

void SelfTestActivity::startRun() {
  {
    RenderLock lock(*this);
    for (auto& row : rows) row = Row{};
    nextCheck = 0;
    reportSaved = false;
    reportLine[0] = '\0';
    wifiDeclined = false;
    topIndex = 0;
    phase = Phase::Starting;
  }
  LOG_INF(TAG, "Self-test started");
  if (hasActiveStationWifiConnection()) {
    phase = Phase::Running;
    requestUpdate();
    return;
  }
  launchWifiSelection();
}

void SelfTestActivity::launchWifiSelection() {
  LOG_INF(TAG, "Wi-Fi is off; asking for a network first");
  tearDownWifiOnExit = true;
  startActivityForResult(std::make_unique<WifiSelectionActivity>(renderer, mappedInput),
                         [this](const ActivityResult& result) {
                           // Without Wi-Fi the network checks are skipped, the rest still run.
                           wifiDeclined = result.isCancelled;
                           if (wifiDeclined) LOG_INF(TAG, "Wi-Fi declined; network checks will be skipped");
                           phase = Phase::Running;
                           requestUpdate();
                         });
}

void SelfTestActivity::loop() {
  if (phase == Phase::Running) {
    const auto check = static_cast<Check>(nextCheck);
    {
      RenderLock lock(*this);
      rows[nextCheck].result = Result::Running;
    }
    // Show "Testing..." on this row before the (blocking) check runs.
    requestUpdateAndWait();
    Row row;
    runCheck(check, row);
    LOG_INF(TAG, "%s %s: %s", resultTag(row.result), checkLabel(check), row.detail);
    {
      RenderLock lock(*this);
      rows[nextCheck] = row;
      ++nextCheck;
    }
    if (nextCheck >= CHECK_COUNT) {
      const bool saved = writeReport();
      {
        RenderLock lock(*this);
        reportSaved = saved;
        phase = Phase::Done;
      }
      requestUpdate();
    }
    return;
  }
  if (phase != Phase::Done) return;

  RenderLock lock(*this);  // Protect viewport state shared with the render task.
  if (TouchHeaderBackButton::wasTapped(mappedInput, renderer) ||
      mappedInput.wasPressed(MappedInputManager::Button::Back)) {
    finishAfterBackPress();
    return;
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    lock.unlock();
    startRun();
    return;
  }
  const auto scroll = [this](int delta) {
    const int next = scrollListBy(topIndex, delta, visibleRows, ROW_COUNT);
    if (next != topIndex) {
      topIndex = next;
      requestUpdate();
    }
  };
  const auto swipe = mappedInput.wasSwipe();
  if (swipe == MappedInputManager::SwipeDir::Up || swipe == MappedInputManager::SwipeDir::Down) {
    scroll(swipe == MappedInputManager::SwipeDir::Up ? visibleRows : -visibleRows);
    return;
  }
  buttonNavigator.onNextRelease([&] { scroll(visibleRows); });
  buttonNavigator.onPreviousRelease([&] { scroll(-visibleRows); });
}

void SelfTestActivity::runCheck(const Check check, Row& out) {
  switch (check) {
    case Check::Wifi:
      checkWifi(out);
      break;
    case Check::SdCard:
      checkSdCard(out);
      break;
    case Check::Server:
      checkServer(out);
      break;
    case Check::LocalServer:
      checkLocalServer(out);
      break;
    case Check::Memory:
      checkMemory(out);
      break;
    case Check::Battery:
      checkBattery(out);
      break;
    case Check::Count:
      break;
  }
}

void SelfTestActivity::checkWifi(Row& out) const {
  if (!hasActiveStationWifiConnection()) {
    out.result = Result::Fail;
    snprintf(out.detail, sizeof(out.detail), "%s", tr(STR_SELF_TEST_NOT_CONNECTED));
    return;
  }
  const int32_t rssi = WiFi.RSSI();
  out.result = rssi >= WEAK_RSSI_DBM ? Result::Pass : Result::Warn;
  snprintf(out.detail, sizeof(out.detail), tr(STR_SELF_TEST_WIFI_FORMAT), WiFi.SSID().c_str(), static_cast<int>(rssi),
           WiFi.localIP().toString().c_str());
}

void SelfTestActivity::checkSdCard(Row& out) const {
  // 4 KB is too much for the loop task's stack; it is freed when the check ends.
  auto buffer = makeUniqueNoThrow<uint8_t[]>(SD_CHUNK_SIZE);
  if (!buffer) {
    LOG_ERR(TAG, "OOM: SD test buffer");
    out.result = Result::Fail;
    snprintf(out.detail, sizeof(out.detail), "%s", tr(STR_SELF_TEST_OUT_OF_MEMORY));
    return;
  }
  const auto fail = [&](const StrId message) {
    Storage.remove(SD_TEST_PATH);
    out.result = Result::Fail;
    snprintf(out.detail, sizeof(out.detail), "%s", I18N.get(message));
  };

  FsFile file;
  if (!Storage.ensureDirectoryExists("/.crosspoint") || !Storage.openFileForWrite(TAG, SD_TEST_PATH, file)) {
    LOG_ERR(TAG, "Could not create %s", SD_TEST_PATH);
    fail(StrId::STR_SELF_TEST_SD_WRITE_FAILED);
    return;
  }
  const unsigned long writeStart = millis();
  bool writeOk = true;
  for (size_t offset = 0; offset < SD_TEST_BYTES && writeOk; offset += SD_CHUNK_SIZE) {
    for (size_t i = 0; i < SD_CHUNK_SIZE; ++i) buffer[i] = patternByte(offset + i);
    writeOk = file.write(buffer.get(), SD_CHUNK_SIZE) == SD_CHUNK_SIZE;
  }
  // Count the flush: a card that buffers writes is not faster than it can store.
  writeOk = file.sync() && writeOk;
  writeOk = file.close() && writeOk;
  const unsigned long writeMs = millis() - writeStart;
  if (!writeOk) {
    LOG_ERR(TAG, "Write to %s failed", SD_TEST_PATH);
    fail(StrId::STR_SELF_TEST_SD_WRITE_FAILED);
    return;
  }

  if (!Storage.openFileForRead(TAG, SD_TEST_PATH, file)) {
    LOG_ERR(TAG, "Could not reopen %s", SD_TEST_PATH);
    fail(StrId::STR_SELF_TEST_SD_READ_FAILED);
    return;
  }
  const unsigned long readStart = millis();
  bool readOk = true;
  for (size_t offset = 0; offset < SD_TEST_BYTES && readOk; offset += SD_CHUNK_SIZE) {
    readOk = file.read(buffer.get(), SD_CHUNK_SIZE) == static_cast<int>(SD_CHUNK_SIZE);
    for (size_t i = 0; readOk && i < SD_CHUNK_SIZE; ++i) readOk = buffer[i] == patternByte(offset + i);
  }
  file.close();
  const unsigned long readMs = millis() - readStart;
  if (!readOk) {
    LOG_ERR(TAG, "Read-back of %s did not match", SD_TEST_PATH);
    fail(StrId::STR_SELF_TEST_SD_READ_FAILED);
    return;
  }
  Storage.remove(SD_TEST_PATH);
  out.result = Result::Pass;
  snprintf(out.detail, sizeof(out.detail), tr(STR_SELF_TEST_SD_FORMAT), kbPerSecond(SD_TEST_BYTES, writeMs),
           kbPerSecond(SD_TEST_BYTES, readMs));
}

void SelfTestActivity::probeHttp(const char* url, Row& out) const {
  if (!hasActiveStationWifiConnection()) {
    out.result = Result::Skip;
    snprintf(out.detail, sizeof(out.detail), "%s", tr(STR_SELF_TEST_NEEDS_WIFI));
    return;
  }
  freeink::SecureHttpClient http;
  const auto certificate = ServerCertificate::apply(http, url);
  http.setTimeout(HTTP_TIMEOUT_MS);
  if (!http.begin(url)) {
    LOG_ERR(TAG, "Bad URL: %s", url);
    out.result = Result::Fail;
    snprintf(out.detail, sizeof(out.detail), tr(STR_SELF_TEST_NO_ANSWER_FORMAT), -1);
    return;
  }
  // Any answer, even a sign-in redirect or 404, proves the server is up. GET,
  // not HEAD (some servers answer HEAD with 501); the callback stops at the
  // first body bytes, so nothing is kept. Redirects are not followed (the
  // default), so a login page elsewhere does not become a second request.
  const unsigned long start = millis();
  const int status = http.GET([](const uint8_t*, size_t) { return false; });
  const unsigned long ms = millis() - start;
  http.end();
  if (status <= 0) {
    out.result = Result::Fail;
    if (certificate == ServerCertificate::Mode::Unreadable) {
      snprintf(out.detail, sizeof(out.detail), tr(STR_SELF_TEST_CERT_FILE_FORMAT), ServerCertificate::PATH);
    } else if (certificate == ServerCertificate::Mode::Checked && ServerCertificate::wasRefused(url, HTTP_TIMEOUT_MS)) {
      LOG_ERR(TAG, "The server's certificate does not match %s", ServerCertificate::PATH);
      snprintf(out.detail, sizeof(out.detail), "%s", tr(STR_SELF_TEST_CERT_REFUSED));
    } else {
      snprintf(out.detail, sizeof(out.detail), tr(STR_SELF_TEST_NO_ANSWER_FORMAT), status);
    }
    return;
  }
  out.result = status >= 500 ? Result::Warn : Result::Pass;
  const int length = snprintf(out.detail, sizeof(out.detail), tr(STR_SELF_TEST_HTTP_FORMAT), status, ms);
  if (certificate == ServerCertificate::Mode::NotApplicable || length < 0 ||
      static_cast<size_t>(length) >= sizeof(out.detail)) {
    return;
  }
  snprintf(out.detail + length, sizeof(out.detail) - length, ", %s",
           certificate == ServerCertificate::Mode::Checked ? tr(STR_SELF_TEST_CERT_CHECKED)
                                                           : tr(STR_SELF_TEST_CERT_UNCHECKED));
}

void SelfTestActivity::checkServer(Row& out) const {
  if (!KOREADER_STORE.isStoryteller()) {
    out.result = Result::Skip;
    snprintf(out.detail, sizeof(out.detail), "%s", tr(STR_SELF_TEST_NO_SERVER));
    return;
  }
  const std::string base = KOREADER_STORE.getBaseUrl();
  LOG_INF(TAG, "Probing Storyteller server %s", base.c_str());
  probeHttp(base.c_str(), out);
}

void SelfTestActivity::checkLocalServer(Row& out) const {
  LOG_INF(TAG, "Probing %s", LOCAL_SERVER_URL);
  probeHttp(LOCAL_SERVER_URL, out);
}

void SelfTestActivity::checkMemory(Row& out) const {
  const uint32_t freeHeap = ESP.getFreeHeap();
  const uint32_t largest = ESP.getMaxAllocHeap();
  // Same floors the Storyteller requests check before they start: below them
  // a sync or download would refuse to run.
  const bool enough = freeHeap >= KOReaderSyncClient::MIN_FREE_HEAP_FOR_TLS &&
                      largest >= KOReaderSyncClient::MIN_MAX_ALLOC_HEAP_FOR_TLS;
  out.result = enough ? Result::Pass : Result::Warn;
  snprintf(out.detail, sizeof(out.detail), tr(STR_SELF_TEST_MEMORY_FORMAT), static_cast<unsigned>(freeHeap / 1024),
           static_cast<unsigned>(largest / 1024));
}

void SelfTestActivity::checkBattery(Row& out) const {
  uint16_t percent = 0;
#ifdef SIMULATOR
  // The simulator's power manager has no failed-read path.
  percent = powerManager.getBatteryPercentage();
  const bool known = true;
#else
  const bool known = powerManager.readBatteryPercentage(percent);
#endif
  if (!known) {
    out.result = Result::Fail;
    snprintf(out.detail, sizeof(out.detail), "%s", tr(STR_SELF_TEST_NO_READING));
    return;
  }
  const bool usb = gpio.isUsbConnected();
  out.result = (percent >= LOW_BATTERY_PERCENT || usb) ? Result::Pass : Result::Warn;
  snprintf(out.detail, sizeof(out.detail),
           usb ? tr(STR_SELF_TEST_BATTERY_USB_FORMAT) : tr(STR_SELF_TEST_BATTERY_FORMAT),
           static_cast<unsigned>(percent));
}

bool SelfTestActivity::writeReport() {
  FsFile file;
  if (!Storage.openFileForWrite(TAG, REPORT_PATH, file)) {
    LOG_ERR(TAG, "Could not open %s", REPORT_PATH);
    snprintf(reportLine, sizeof(reportLine), "%s", tr(STR_SELF_TEST_REPORT_FAILED));
    return false;
  }
  unsigned counts[static_cast<int>(Result::Skip) + 1] = {};
  for (const auto& row : rows) ++counts[static_cast<int>(row.result)];

  bool linesOk = writeLine(file, "CrossInk self-test\n");
  linesOk = writeLine(file, "Firmware: %s\n", AppVersion::version()) && linesOk;
  linesOk = writeLine(file, "Device: %s\n", gpio.deviceIsX3() ? "X3" : "X4") && linesOk;
  uint16_t year = 0;
  uint8_t month = 0, day = 0, hour = 0, minute = 0;
  if (halClock.isAvailable() && SETTINGS.clockDateHasBeenSynced &&
      halClock.getDateTime(year, month, day, hour, minute)) {
    linesOk = writeLine(file, "Time (UTC): %04u-%02u-%02u %02u:%02u\n", year, month, day, hour, minute) && linesOk;
  } else {
    linesOk = writeLine(file, "Time (UTC): unknown (clock not synced)\n") && linesOk;
  }
  linesOk = writeLine(file, "Uptime: %lu s\n\n", static_cast<unsigned long>(millis() / 1000)) && linesOk;
  for (int i = 0; i < CHECK_COUNT; ++i) {
    linesOk = writeLine(file, "[%s] %s: %s\n", resultTag(rows[i].result), checkLabel(static_cast<Check>(i)),
                        rows[i].detail) &&
              linesOk;
  }
  linesOk = writeLine(file, "\nStoryteller server: %s\n",
                      KOREADER_STORE.isStoryteller() ? KOREADER_STORE.getBaseUrl().c_str() : "(not set)") &&
            linesOk;
  linesOk = writeLine(file, "Local server: %s\n", LOCAL_SERVER_URL) && linesOk;
  linesOk = writeLine(file, "Summary: %u pass, %u warning, %u fail, %u skipped\n",
                      counts[static_cast<int>(Result::Pass)], counts[static_cast<int>(Result::Warn)],
                      counts[static_cast<int>(Result::Fail)], counts[static_cast<int>(Result::Skip)]) &&
            linesOk;
  const bool synced = file.sync();
  const bool closed = file.close() && synced && linesOk;
  if (!closed) {
    LOG_ERR(TAG, "Could not finish writing %s", REPORT_PATH);
    snprintf(reportLine, sizeof(reportLine), "%s", tr(STR_SELF_TEST_REPORT_FAILED));
    return false;
  }
  LOG_INF(TAG, "Report saved to %s (%u pass, %u warn, %u fail, %u skip)", REPORT_PATH,
          counts[static_cast<int>(Result::Pass)], counts[static_cast<int>(Result::Warn)],
          counts[static_cast<int>(Result::Fail)], counts[static_cast<int>(Result::Skip)]);
  snprintf(reportLine, sizeof(reportLine), tr(STR_SELF_TEST_REPORT_SAVED_FORMAT), REPORT_PATH);
  return true;
}

// Fixed English tags so the report stays easy to search whatever the language.
const char* SelfTestActivity::resultTag(const Result result) {
  switch (result) {
    case Result::Pass:
      return "PASS";
    case Result::Warn:
      return "WARN";
    case Result::Fail:
      return "FAIL";
    case Result::Skip:
      return "SKIP";
    case Result::Running:
      return "RUN";
    case Result::Pending:
      break;
  }
  return "----";
}

const char* SelfTestActivity::resultLabel(const Result result) {
  switch (result) {
    case Result::Pass:
      return tr(STR_SELF_TEST_PASS);
    case Result::Warn:
      return tr(STR_SELF_TEST_WARN);
    case Result::Fail:
      return tr(STR_SELF_TEST_FAIL);
    case Result::Skip:
      return tr(STR_SELF_TEST_SKIP);
    case Result::Running:
      return tr(STR_SELF_TEST_RUNNING);
    case Result::Pending:
      break;
  }
  return tr(STR_SELF_TEST_WAITING);
}

const char* SelfTestActivity::checkLabel(const Check check) {
  switch (check) {
    case Check::Wifi:
      return tr(STR_SELF_TEST_WIFI);
    case Check::SdCard:
      return tr(STR_SELF_TEST_SD_CARD);
    case Check::Server:
      return tr(STR_SELF_TEST_SERVER);
    case Check::LocalServer:
      return tr(STR_SELF_TEST_LOCAL_SERVER);
    case Check::Memory:
      return tr(STR_SELF_TEST_MEMORY);
    case Check::Battery:
      return tr(STR_SELF_TEST_BATTERY);
    case Check::Count:
      break;
  }
  return "";
}

void SelfTestActivity::provideRow(void* user, uint16_t index, fui::ListItem& item) {
  auto& self = *static_cast<SelfTestActivity*>(user);
  if (index >= CHECK_COUNT) {
    item.label = tr(STR_SELF_TEST_REPORT);
    item.subtitle = self.phase == Phase::Done ? self.reportLine : tr(STR_SELF_TEST_WAITING);
    return;
  }
  const auto& row = self.rows[index];
  item.label = checkLabel(static_cast<Check>(index));
  if (row.detail[0] == '\0') {
    item.subtitle = resultLabel(row.result);
    return;
  }
  snprintf(self.subtitleBuffer, sizeof(self.subtitleBuffer), tr(STR_SELF_TEST_STATUS_FORMAT), resultLabel(row.result),
           row.detail);
  item.subtitle = self.subtitleBuffer;
}

void SelfTestActivity::screenBuilder(UiApp::ScreenType& screen, void* user) {
  auto& self = *static_cast<SelfTestActivity*>(user);
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect header = TouchHeaderBackButton::headerRect(self.renderer, self.mappedInput);
  const auto safe = screen.frame().safeRect();
  const Rect hints =
      UITheme::getInstance().getScreenSafeArea(self.renderer, !self.mappedInput.hasTouchHardware(), false);
  const int contentTop = std::max({static_cast<int>(safe.y), header.y + header.height, hints.y});
  screen.setContentMargin(fui::Insets{static_cast<int16_t>(contentTop - safe.y),
                                      static_cast<int16_t>(std::max<int>(0, safe.right() - (hints.x + hints.width))),
                                      static_cast<int16_t>(std::max<int>(0, safe.bottom() - (hints.y + hints.height))),
                                      static_cast<int16_t>(std::max<int>(0, hints.x - safe.x))});
  screen.spacer(static_cast<int16_t>(metrics.verticalSpacing));
  fui::ListProps props;
  props.count = ROW_COUNT;
  props.rowProvider = &SelfTestActivity::provideRow;
  props.rowProviderCtx = &self;
  props.inputMask = fui::InputNone;
  props.labelText = screen.theme().bodyText;
  props.labelText.bold = true;
  props.labelText.maxLines = 1;
  props.subtitleText = screen.theme().smallText;
  props.subtitleText.bold = false;
  props.subtitleText.maxLines = 2;
  props.rowPaddingY = screen.theme().spaceSm;
  props.rowHeight = std::max<int>(uiListRowHeight(screen.theme(), UiListRowType::WithSubtitle),
                                  self.uiTarget.lineHeight(props.labelText.font) +
                                      self.uiTarget.lineHeight(props.subtitleText.font) * 2 + props.rowPaddingY * 2);
  self.visibleRows =
      std::max<int>(1, configureUiList(props, screen.theme(), screen.body(), UiListRowType::WithSubtitle));
  self.topIndex = scrollListBy(self.topIndex, 0, self.visibleRows, ROW_COUNT);
  props.topIndex = self.topIndex;
  screen.list(props);
}

void SelfTestActivity::render(RenderLock&&) {
  renderer.clearScreen();
  const Rect header = TouchHeaderBackButton::headerRect(renderer, mappedInput);
  if (mappedInput.hasTouchHardware())
    TouchHeaderBackButton::draw(renderer, uiTarget, header, tr(STR_SELF_TEST), false);
  else
    GUI.drawHeader(renderer, header, tr(STR_SELF_TEST));
  renderUiApp(app, uiTarget);
  if (phase == Phase::Done) {
    const auto hintLabels = mappedInput.mapLabels(mappedInput.withBackArrow(tr(STR_BACK)), tr(STR_SELF_TEST_RUN_AGAIN),
                                                  tr(STR_DIR_UP), tr(STR_DIR_DOWN));
    GUI.drawButtonHints(renderer, hintLabels.btn1, hintLabels.btn2, hintLabels.btn3, hintLabels.btn4);
  }
  renderer.displayBuffer();
}
