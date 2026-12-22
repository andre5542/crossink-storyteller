#include "OtherFirmwareActivity.h"

#include <Arduino.h>
#include <GfxRenderer.h>
#include <HalStorage.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>
#include <WiFi.h>

#include <algorithm>
#include <cstdio>

#include "MappedInputManager.h"
#include "SdCardFontSystem.h"
#include "SilentRestart.h"
#include "activities/home/FileBrowserActivity.h"
#include "activities/network/WifiSelectionActivity.h"
#include "components/TouchActionButtons.h"
#include "components/TouchHeaderBackButton.h"
#include "components/UITheme.h"
#include "components/UIThemeTokens.h"
#include "components/UiAppHelpers.h"
#include "fontIds.h"
#include "util/StringUtils.h"

namespace fui = freeink::ui;
using other_firmware::DownloadResult;
using other_firmware::EntryState;

namespace {
constexpr fui::ActionId ACTION_ROW = 1;

// Touch layout of DETAIL and FAILED: one or two buttons at the bottom.
TouchActionButtons::Layout actionLayout(const GfxRenderer& renderer, const uint8_t count) {
  constexpr int sideMargin = 24;
  constexpr int bottomMargin = 12;
  const int totalHeight = TouchActionButtons::kDefaultHeight * count + TouchActionButtons::kDefaultGap * (count - 1);
  const auto safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  return TouchActionButtons::vertical(Rect{safe.x + sideMargin, safe.y + safe.height - bottomMargin - totalHeight,
                                           std::max(1, safe.width - sideMargin * 2), totalHeight},
                                      count);
}

bool wifiConnected() { return WiFi.status() == WL_CONNECTED && WiFi.localIP() != IPAddress(0, 0, 0, 0); }
}  // namespace

OtherFirmwareActivity::OtherFirmwareActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                             const int downloadRow)
    : Activity("OtherFirmware", renderer, mappedInput),
      uiTarget(makeUiTarget(renderer)),
      app(uiTarget, uiTarget.deviceContext()),
      selectedIndex(std::max(0, downloadRow)),
      networkBoot(downloadRow >= 0) {}

void OtherFirmwareActivity::onEnter() {
  Activity::onEnter();
  state = State::LIST;
  uiReady = false;
  applySharedUiTheme(app, uiTarget);
  app.on(ACTION_ROW, &OtherFirmwareActivity::onRowEvent, this);
  app.setScreen(&OtherFirmwareActivity::listScreen, this);
  refresh();
  if (networkBoot && available) {
    connectAndDownload();
    return;
  }
  requestUpdate();
}

void OtherFirmwareActivity::onExit() {
  Activity::onExit();
  // The restart that made room for the download left out what the reader needs;
  // another one brings it back, as after an update check.
  if (!networkBoot) return;
  if (WiFi.getMode() != WIFI_MODE_NULL) {
    WiFi.disconnect(false);
    delay(30);
  }
  silentRestart();
}

// Reads the card and the spare slot; call it from the main loop only.
void OtherFirmwareActivity::refresh() {
  available = other_firmware::spareSlotAvailable();
  if (!available) return;
  other_firmware::AppInfo spare;
  other_firmware::readSpareInfo(spare);

  char size[16];
  for (int i = 0; i < other_firmware::kCatalogSize && i < kMaxCatalogRows; ++i) {
    auto& row = rows[i];
    other_firmware::readEntryStatus(entryAt(i), spare, row.status);
    StringUtils::formatByteSize(row.status.bytes, size, sizeof(size));
    if (row.status.version[0]) {
      snprintf(row.detail, sizeof(row.detail), "%s, %s, %s", size, row.status.version, I18N.get(entryAt(i).summary));
    } else {
      snprintf(row.detail, sizeof(row.detail), "%s, %s", size, I18N.get(entryAt(i).summary));
    }
  }

  // The remembered choice is what Start ran last. When it is one of the files
  // above, the user's own row stays empty.
  auto& own = rows[other_firmware::kCatalogSize];
  own.status = other_firmware::EntryStatus{};
  customLabel[0] = '\0';
  if (!other_firmware::loadChoice(customPath)) customPath.clear();
  for (int i = 0; i < other_firmware::kCatalogSize; ++i)
    if (customPath == entryAt(i).path) customPath.clear();
  if (customPath.empty()) {
    snprintf(own.detail, sizeof(own.detail), "%s", tr(STR_OTHER_FIRMWARE_FILE_NONE));
  } else {
    other_firmware::AppInfo info;
    const bool readable = other_firmware::readFileInfo(customPath.c_str(), info);
    other_firmware::formatLabel(info, customPath.c_str(), customLabel, sizeof(customLabel));
    if (Storage.exists(customPath.c_str()))
      own.status.state = readable && spare.sameBuild(info) ? EntryState::Installed : EntryState::OnCard;
    snprintf(own.detail, sizeof(own.detail), "%s", customLabel);
    LOG_INF("OTHERFW", "own file=%s label=%s", customPath.c_str(), customLabel);
  }
}

void OtherFirmwareActivity::show(const State next) {
  {
    RenderLock lock(*this);
    state = next;
    lastRenderedPercent = 101;
  }
  requestUpdate();
}

void OtherFirmwareActivity::openRow() {
  notice[0] = '\0';
  // Nothing to say about a file that was never chosen: straight to the browser.
  if (!selectedEntry() && customPath.empty()) {
    launchPicker();
    return;
  }
  show(State::DETAIL);
}

const char* OtherFirmwareActivity::primaryLabel() const {
  if (onCard(selectedIndex)) return tr(STR_OTHER_FIRMWARE_START);
  return selectedEntry() ? tr(STR_DOWNLOAD) : tr(STR_OTHER_FIRMWARE_CHOOSE);
}

const char* OtherFirmwareActivity::secondaryLabel() const {
  if (!onCard(selectedIndex)) return "";
  return selectedEntry() ? tr(STR_OTHER_FIRMWARE_UPDATE) : tr(STR_OTHER_FIRMWARE_CHOOSE);
}

void OtherFirmwareActivity::primaryAction() {
  if (onCard(selectedIndex)) {
    startChosen();
  } else if (selectedEntry()) {
    beginDownload();
  } else {
    launchPicker();
  }
}

void OtherFirmwareActivity::secondaryAction() {
  if (!onCard(selectedIndex)) return;
  if (selectedEntry()) {
    beginDownload();
  } else {
    launchPicker();
  }
}

void OtherFirmwareActivity::launchPicker() {
  auto picker =
      makeUniqueNoThrow<FileBrowserActivity>(renderer, mappedInput, "/", FileBrowserActivity::Mode::PickFirmware);
  if (!picker) {
    failFlash(firmware_flash::Result::OOM);
    return;
  }
  {
    RenderLock lock(*this);
    state = State::PICKING;
  }
  startActivityForResult(std::move(picker), [this](const ActivityResult& result) { onPickerResult(result); });
}

void OtherFirmwareActivity::onPickerResult(const ActivityResult& result) {
  const auto* picked = result.isCancelled ? nullptr : std::get_if<FilePathResult>(&result.data);
  if (!picked) {
    show(State::LIST);
    return;
  }
  if (!other_firmware::saveChoice(picked->path.c_str())) {
    failFlash(firmware_flash::Result::WRITE_FAIL);
    return;
  }
  refresh();
  // A downloaded file picked by hand is the row it belongs to.
  selectedIndex = other_firmware::kCatalogSize;
  for (int i = 0; i < other_firmware::kCatalogSize; ++i)
    if (picked->path == entryAt(i).path) selectedIndex = i;
  show(State::DETAIL);
}

// With Settings still open under this screen, about 50 KB is free once Wi-Fi is
// on, and checking GitHub's certificate takes over 40 KB of it. The other network
// screens restart into a minimal boot first, and so does this one.
void OtherFirmwareActivity::beginDownload() {
  if (networkBoot) {
    connectAndDownload();
  } else if (!silentRestartToNetwork(NetworkBootTarget::OTHER_FIRMWARE, static_cast<uint32_t>(selectedIndex))) {
    LOG_ERR("OTHERFW", "Could not restart for the download");
  }
}

void OtherFirmwareActivity::connectAndDownload() {
  notice[0] = '\0';
  if (wifiConnected()) {
    downloadPending = true;
    return;
  }
  auto wifi = makeUniqueNoThrow<WifiSelectionActivity>(renderer, mappedInput);
  if (!wifi) {
    failFlash(firmware_flash::Result::OOM);
    return;
  }
  {
    RenderLock lock(*this);
    state = State::WIFI;
  }
  WiFi.mode(WIFI_STA);
  startActivityForResult(std::move(wifi), [this](const ActivityResult& result) {
    if (result.isCancelled) {
      show(State::DETAIL);
    } else {
      downloadPending = true;
    }
  });
}

bool OtherFirmwareActivity::pollCancel() {
  if (cancelled) return true;
  mappedInput.update();
  if (mappedInput.isPressed(MappedInputManager::Button::Back) ||
      mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    mappedInput.suppressNextBackRelease();
    cancelled = true;
  } else if (TouchHeaderBackButton::wasTapped(mappedInput, renderer)) {
    cancelled = true;
  }
  return cancelled;
}

void OtherFirmwareActivity::runDownload() {
  const auto& entry = *selectedEntry();
  cancelled = false;
  // A loaded card font holds memory the encrypted connection needs.
  sdFontSystem.releaseLoadedFont(renderer);
  show(State::CHECKING);
  requestUpdateAndWait();

  const auto cancel = [this] { return pollCancel(); };
  HttpDownloader::FailureInfo failure;
  auto result = other_firmware::checkRelease(entry, release, cancel);
  if (result == DownloadResult::Ok && other_firmware::holdsRelease(entry, release)) {
    snprintf(notice, sizeof(notice), tr(STR_OTHER_FIRMWARE_NEWEST_FORMAT), release.tag);
    show(State::DETAIL);
    return;
  }
  if (result == DownloadResult::Ok) {
    progressPercent.store(0);
    progressBytes.store(0);
    show(State::DOWNLOADING);
    requestUpdateAndWait();
    result = other_firmware::download(
        entry, release,
        [this](const size_t done, const size_t total) {
          const auto percent = total ? static_cast<unsigned int>((done * 100ULL) / total) : 0;
          // Every second percent: the panel takes about half a second to draw one.
          if (percent / 2 == progressPercent.load() / 2 && percent != 100) return;
          progressPercent.store(percent);
          progressBytes.store(done);
          requestUpdate(true);
        },
        cancel, failure);
  }
  if (result != DownloadResult::Ok && result != DownloadResult::Cancelled) {
    failDownload(result, failure);
    return;
  }
  refresh();
  show(State::DETAIL);
}

void OtherFirmwareActivity::startChosen() {
  const std::string path = selectedEntry() ? selectedEntry()->path : customPath;
  // The network is done with; the copy wants its memory and a quiet supply.
  if (WiFi.getMode() != WIFI_MODE_NULL) {
    WiFi.disconnect(false);
    WiFi.mode(WIFI_OFF);
  }
  {
    RenderLock lock(*this);
    state = State::PREPARING;
    copying = false;
    progressPercent.store(0);
    lastRenderedPercent = 101;
  }
  requestUpdateAndWait();

  auto progressCb = +[](size_t written, size_t total, void* ctx) {
    auto* self = static_cast<OtherFirmwareActivity*>(ctx);
    if (written < total) self->copying = true;
    const auto pct = total ? static_cast<unsigned int>((written * 100ULL) / total) : 0;
    if (self->progressPercent.exchange(pct) == pct) return;
    self->requestUpdate(true);
  };

  bool flashed = false;
  bool withShim = false;
  LOG_INF("OTHERFW", "Preparing %s", path.c_str());
  const auto prepared = other_firmware::prepareSpare(path.c_str(), progressCb, this, &flashed, &withShim);
  if (prepared != firmware_flash::Result::OK) {
    LOG_ERR("OTHERFW", "prepare failed: %s", firmware_flash::resultName(prepared));
    failFlash(prepared);
    return;
  }
  LOG_INF("OTHERFW", "Spare slot ready (%s)", flashed ? "copied" : "already there");
  // Remembered so that an update of CrossInk can say what it replaces.
  if (!other_firmware::saveChoice(path.c_str()) || !other_firmware::keepSharedFiles()) {
    failFlash(firmware_flash::Result::WRITE_FAIL);
    return;
  }
  if (!other_firmware::selectSpareForNextBoot(withShim)) {
    other_firmware::discardKeptFiles();
    failFlash(firmware_flash::Result::OTADATA_FAIL);
    return;
  }
  {
    RenderLock lock(*this);
    state = State::STARTING;
  }
  requestUpdateAndWait();
  delay(1500);
  LOG_INF("OTHERFW", "Restarting into the other firmware");
  ESP.restart();
}

void OtherFirmwareActivity::fail(const char* text, const char* code, const bool download, const bool retry) {
  RenderLock lock(*this);
  errorText = text;
  errorCode = code;
  downloadFailed = download;
  retryDownload = retry;
  state = State::FAILED;
  requestUpdate();
}

void OtherFirmwareActivity::failFlash(const firmware_flash::Result result) {
  using firmware_flash::Result;
  const char* text = nullptr;
  switch (result) {
    case Result::OPEN_FAIL:
      text = tr(STR_FIRMWARE_FILE_OPEN_FAILED);
      break;
    case Result::TOO_LARGE:
      text = tr(STR_FIRMWARE_TOO_LARGE);
      break;
    case Result::TOO_SMALL:
      text = tr(STR_FIRMWARE_TOO_SMALL);
      break;
    case Result::BAD_CHIP:
    case Result::WRONG_BOARD:
      text = tr(STR_FIRMWARE_WRONG_DEVICE);
      break;
    case Result::BAD_CHECKSUM:
    case Result::BAD_SHA:
      text = tr(STR_UPDATE_HASH_MISMATCH);
      break;
    case Result::OOM:
      text = tr(STR_MEMORY_ERROR);
      break;
    case Result::ERASE_FAIL:
    case Result::WRITE_FAIL:
    case Result::OTADATA_FAIL:
      text = tr(STR_FIRMWARE_WRITE_FAILED);
      break;
    default:
      text = tr(STR_INVALID_FIRMWARE);
      break;
  }
  // The code is a stable identifier, untranslated, so a photo matches the serial log.
  fail(text, firmware_flash::resultName(result), false, false);
}

void OtherFirmwareActivity::failDownload(const DownloadResult result, const HttpDownloader::FailureInfo& failure) {
  const char* text = tr(STR_DOWNLOAD_FAILED);
  bool retry = true;
  switch (result) {
    case DownloadResult::NoRelease:
      text = tr(STR_OTHER_FIRMWARE_NO_RELEASE);
      break;
    case DownloadResult::TooLarge:
      text = tr(STR_OTHER_FIRMWARE_TOO_LARGE);
      retry = false;
      break;
    case DownloadResult::CardFull:
      text = tr(STR_SD_CARD_FULL);
      break;
    case DownloadResult::CardError:
      text = tr(STR_OTHER_FIRMWARE_CARD_ERROR);
      break;
    case DownloadResult::Mismatch:
      text = tr(STR_OTHER_FIRMWARE_MISMATCH);
      break;
    case DownloadResult::Unusable:
      text = tr(STR_OTHER_FIRMWARE_UNUSABLE);
      retry = false;
      break;
    case DownloadResult::Memory:
      text = tr(STR_MEMORY_ERROR);
      break;
    default:
      text = failure.received > 0 ? tr(STR_DOWNLOAD_FAILED_CONNECTION_LOST) : tr(STR_OTHER_FIRMWARE_UNREACHABLE);
      break;
  }
  LOG_ERR("OTHERFW", "Download failed: result=%d cause=%d status=%d at %zu/%zu", static_cast<int>(result),
          static_cast<int>(failure.cause), failure.status, failure.received, failure.total);
  fail(text, "", true, retry);
}

void OtherFirmwareActivity::onRowEvent(const fui::ActionEvent& event, void* user) {
  auto* self = static_cast<OtherFirmwareActivity*>(user);
  if (event.value < 0 || event.value >= rowCount()) return;
  self->selectedIndex = event.value;
  self->app.clearTapFlash();
  self->openRow();
}

void OtherFirmwareActivity::loop() {
  if (downloadPending) {
    downloadPending = false;
    runDownload();
    return;
  }
  if (state != State::LIST && state != State::DETAIL && state != State::FAILED) return;

  if (TouchHeaderBackButton::wasTapped(mappedInput, renderer) ||
      mappedInput.wasPressed(MappedInputManager::Button::Back)) {
    if (state == State::LIST) {
      finish();
    } else if (state == State::FAILED && onCard(selectedIndex)) {
      refresh();
      show(State::DETAIL);
    } else {
      refresh();
      show(State::LIST);
    }
    return;
  }
  if (!available) return;

  if (state == State::LIST) {
    if (uiReady) {
      const auto snapshot = touchSnapshotFrom(mappedInput);
      if (snapshot.touchPressed || snapshot.touchReleased) {
        const auto event = app.route(snapshot);
        if (app.invalidated()) requestUpdate();
        if (event) return;
      }
    }
    if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
      openRow();
      return;
    }
    const auto move = [this](const int index) {
      selectedIndex = index;
      requestUpdate();
    };
    buttonNavigator.onNextRelease([this, &move] { move(ButtonNavigator::nextIndex(selectedIndex, rowCount())); });
    buttonNavigator.onPreviousRelease(
        [this, &move] { move(ButtonNavigator::previousIndex(selectedIndex, rowCount())); });
    return;
  }

  bool primary = mappedInput.wasReleased(MappedInputManager::Button::Confirm);
  bool secondary = state == State::DETAIL && mappedInput.wasReleased(MappedInputManager::Button::Left);
  int x = 0;
  int y = 0;
  if (mappedInput.hasTouch() && mappedInput.wasScreenTapped(x, y)) {
    const bool two = state == State::DETAIL && secondaryLabel()[0];
    const int action = TouchActionButtons::indexAt(actionLayout(renderer, two ? 2 : 1), x, y);
    primary = primary || action == 0;
    secondary = secondary || action == 1;
  }
  if (state == State::FAILED) {
    if (!primary) return;
    if (retryDownload) {
      beginDownload();
    } else {
      refresh();
      show(State::DETAIL);
    }
  } else if (primary) {
    primaryAction();
  } else if (secondary) {
    secondaryAction();
  }
}

void OtherFirmwareActivity::listScreen(UiApp::ScreenType& screen, void* user) {
  static_cast<OtherFirmwareActivity*>(user)->buildListScreen(screen);
}

void OtherFirmwareActivity::buildListScreen(UiApp::ScreenType& screen) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  setUiContentMargin(screen, renderer,
                     fui::Insets{static_cast<int16_t>(TouchHeaderBackButton::contentTop(renderer, mappedInput)), 0,
                                 static_cast<int16_t>(UITheme::getButtonHintsReserve(renderer)), 0});
  screen.spacer(static_cast<int16_t>(metrics.verticalSpacing));
  for (int i = 0; i < rowCount(); ++i) {
    const auto rowState = rows[i].status.state;
    items[i].label = isCatalogRow(i) ? entryAt(i).name : tr(STR_OTHER_FIRMWARE_FILE);
    items[i].subtitle = rows[i].detail;
    items[i].value = rowState == EntryState::Installed ? tr(STR_INSTALLED)
                     : rowState == EntryState::OnCard
                         ? tr(STR_OTHER_FIRMWARE_ON_CARD)
                         : (isCatalogRow(i) ? tr(STR_OTHER_FIRMWARE_NOT_DOWNLOADED) : nullptr);
    items[i].actionValue = static_cast<int16_t>(i);
  }
  fui::ListProps props;
  props.items = items;
  props.count = static_cast<uint16_t>(rowCount());
  props.selectedIndex = static_cast<int16_t>(selectedIndex);
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;
  props.valueInset = 8;
  props.labelText = screen.theme().bodyText;
  configureUiList(props, screen.theme(), screen.body(), UiListRowType::WithSubtitle);
  screen.list(props);
}

void OtherFirmwareActivity::renderList(const int top) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect textArea{metrics.contentSidePadding, 0, renderer.getScreenWidth() - metrics.contentSidePadding * 2,
                      renderer.getScreenHeight()};
  if (!available) {
    UITheme::drawCenteredWrappedText(renderer, textArea, UI_10_FONT_ID, top + metrics.verticalSpacing * 3,
                                     tr(STR_OTHER_FIRMWARE_UNAVAILABLE), 3);
    return;
  }
  uiReady = false;
  renderUiApp(app, uiTarget);
  uiReady = true;
  // Under the list: how to come back, whatever is started.
  const int lineHeight = renderer.getLineHeight(UI_10_FONT_ID);
  const int y = renderer.getScreenHeight() - UITheme::getButtonHintsReserve(renderer) - lineHeight * 3 -
                metrics.verticalSpacing * 2;
  UITheme::drawCenteredWrappedText(renderer, textArea, UI_10_FONT_ID, y, tr(STR_OTHER_FIRMWARE_HINT), 3);
}

void OtherFirmwareActivity::renderDetail(const int top) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int lineHeight = renderer.getLineHeight(UI_10_FONT_ID);
  const Rect textArea{metrics.contentSidePadding, 0, renderer.getScreenWidth() - metrics.contentSidePadding * 2,
                      renderer.getScreenHeight()};
  const auto* entry = selectedEntry();
  const auto& status = rows[selectedIndex].status;
  int y = top + metrics.verticalSpacing * 3;
  const auto paragraph = [&](const char* text, const int maxLines) {
    y += UITheme::drawCenteredWrappedText(renderer, textArea, UI_10_FONT_ID, y, text, maxLines);
    y += metrics.verticalSpacing * 2;
  };

  renderer.drawCenteredText(UI_12_FONT_ID, y, nameOf(selectedIndex), true, EpdFontFamily::BOLD);
  y += renderer.getLineHeight(UI_12_FONT_ID) + metrics.verticalSpacing;
  if (entry) paragraph(I18N.get(entry->summary), 2);

  if (entry) {
    char line[160];
    char size[16];
    StringUtils::formatByteSize(status.bytes, size, sizeof(size));
    const char* version = status.version[0] ? status.version : entry->name;
    if (status.state == EntryState::Installed) {
      snprintf(line, sizeof(line), tr(STR_OTHER_FIRMWARE_INSTALLED_FORMAT), version, size);
    } else if (status.state == EntryState::OnCard) {
      snprintf(line, sizeof(line), tr(STR_OTHER_FIRMWARE_ON_CARD_FORMAT), version, size);
    } else {
      snprintf(line, sizeof(line), tr(STR_OTHER_FIRMWARE_GET_FORMAT), size);
    }
    paragraph(line, 3);
  } else {
    paragraph(status.state == EntryState::Installed ? tr(STR_OTHER_FIRMWARE_READY)
              : status.state == EntryState::OnCard  ? tr(STR_OTHER_FIRMWARE_RECOPY)
                                                    : tr(STR_OTHER_FIRMWARE_FILE_MISSING),
              3);
  }
  if (notice[0]) {
    renderer.drawCenteredText(UI_10_FONT_ID, y, notice, true, EpdFontFamily::BOLD);
    y += lineHeight + metrics.verticalSpacing * 2;
  }
  if (entry) paragraph(I18N.get(entry->note), 5);
  paragraph(tr(STR_OTHER_FIRMWARE_NO_UPDATE), 3);
  paragraph(tr(STR_OTHER_FIRMWARE_HINT), 4);

  const char* primary = primaryLabel();
  const char* secondary = secondaryLabel();
  if (mappedInput.hasTouch()) {
    const char* touchLabels[] = {primary, secondary};
    TouchActionButtons::draw(renderer, actionLayout(renderer, secondary[0] ? 2 : 1), touchLabels, 0, -1, UI_10_FONT_ID);
  }
  const auto labels = mappedInput.mapLabels(mappedInput.withBackArrow(tr(STR_BACK)), primary, secondary, "");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
}

void OtherFirmwareActivity::renderBusy(const char* title, const char* below, const bool bar) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int lineHeight = renderer.getLineHeight(UI_10_FONT_ID);
  const int width = renderer.getScreenWidth() - metrics.contentSidePadding * 2;
  int y = (renderer.getScreenHeight() - lineHeight) / 2;
  renderer.drawCenteredText(UI_10_FONT_ID, y, title, true, EpdFontFamily::BOLD);
  y += lineHeight + metrics.verticalSpacing;
  if (bar) {
    GUI.drawProgressBar(renderer, Rect{metrics.contentSidePadding, y, width, metrics.progressBarHeight},
                        static_cast<int>(progressPercent.load()), 100);
    y += metrics.progressBarHeight + metrics.verticalSpacing * 2 + lineHeight;
  }
  if (below)
    UITheme::drawCenteredWrappedText(renderer, Rect{metrics.contentSidePadding, 0, width, renderer.getScreenHeight()},
                                     UI_10_FONT_ID, y, below, 4);
}

void OtherFirmwareActivity::render(RenderLock&&) {
  // Progress screens redraw only for a new percentage.
  if (state == State::PREPARING || state == State::DOWNLOADING) {
    const unsigned int percent = progressPercent.load();
    if (percent == lastRenderedPercent) return;
    lastRenderedPercent = percent;
  }
  renderer.clearScreen();
  const bool canGoBack = state == State::LIST || state == State::DETAIL || state == State::FAILED ||
                         state == State::CHECKING || state == State::DOWNLOADING;
  const Rect header = TouchHeaderBackButton::headerRect(renderer, mappedInput);
  if (canGoBack && mappedInput.hasTouchHardware()) {
    TouchHeaderBackButton::draw(renderer, header, tr(STR_OTHER_FIRMWARE), false);
  } else {
    GUI.drawHeader(renderer, header, tr(STR_OTHER_FIRMWARE));
  }

  const auto hints = [this](const auto& back, const char* confirm, const char* previous, const char* next) {
    const auto labels = mappedInput.mapLabels(back, confirm, previous, next);
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  };
  const auto backLabel = mappedInput.withBackArrow(tr(STR_BACK));
  char line[96];
  switch (state) {
    case State::LIST:
      renderList(header.y + header.height);
      if (available) {
        hints(backLabel, tr(STR_SELECT), tr(STR_DIR_UP), tr(STR_DIR_DOWN));
      } else {
        hints(backLabel, "", "", "");
      }
      break;
    case State::DETAIL:
      renderDetail(header.y + header.height);
      break;
    case State::CHECKING:
      renderBusy(tr(STR_OTHER_FIRMWARE_CHECKING), nullptr, false);
      hints(tr(STR_CANCEL), "", "", "");
      break;
    case State::DOWNLOADING: {
      char title[96];
      char done[16];
      char total[16];
      snprintf(title, sizeof(title), tr(STR_OTHER_FIRMWARE_DOWNLOADING_FORMAT), nameOf(selectedIndex));
      StringUtils::formatByteSize(progressBytes.load(), done, sizeof(done));
      StringUtils::formatByteSize(release.bytes, total, sizeof(total));
      snprintf(line, sizeof(line), "%s: %s / %s", release.tag, done, total);
      renderBusy(title, line, true);
      hints(tr(STR_CANCEL), "", "", "");
      break;
    }
    case State::PREPARING:
      renderBusy(copying ? tr(STR_OTHER_FIRMWARE_COPYING) : tr(STR_VALIDATING_FIRMWARE),
                 copying ? tr(STR_FIRMWARE_UPDATE_DO_NOT_POWER_OFF) : nullptr, copying);
      break;
    case State::STARTING:
      snprintf(line, sizeof(line), tr(STR_OTHER_FIRMWARE_STARTING_FORMAT), nameOf(selectedIndex));
      renderBusy(line, tr(STR_OTHER_FIRMWARE_HINT), false);
      break;
    case State::FAILED: {
      std::string text = errorText;
      if (errorCode[0]) text += std::string(" (") + errorCode + ")";
      renderBusy(downloadFailed ? tr(STR_DOWNLOAD_FAILED) : tr(STR_OTHER_FIRMWARE_FAILED), text.c_str(), false);
      const char* action = retryDownload ? tr(STR_RETRY) : "";
      if (retryDownload && mappedInput.hasTouch()) {
        const char* touchLabels[] = {action};
        TouchActionButtons::draw(renderer, actionLayout(renderer, 1), touchLabels, 0, -1, UI_10_FONT_ID);
      }
      hints(backLabel, action, "", "");
      break;
    }
    case State::PICKING:
    case State::WIFI:
      break;  // another screen is on top
  }
  renderer.displayBuffer();
}
