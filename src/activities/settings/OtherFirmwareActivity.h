#pragma once

#include <FreeInkApp.h>
#include <FreeInkUIGfxRenderer.h>

#include <atomic>
#include <string>

#include "activities/Activity.h"
#include "network/FirmwareFlasher.h"
#include "network/OtherFirmware.h"
#include "network/OtherFirmwareCatalog.h"
#include "util/ButtonNavigator.h"

/**
 * Settings -> System -> Other Firmware.
 *
 * Runs a second firmware (for example eenk) from the spare OTA slot while
 * CrossInk stays installed. A list offers the firmwares CrossInk can download
 * by itself (network/OtherFirmwareCatalog.h) and any .bin file on the card.
 * See docs/other-firmware.md.
 *
 *  LIST        name, version, size and state of each one.
 *  DETAIL      one of them: what to know first, then Download or Start.
 *  PICKING     file browser (.bin only) for a file of the user's own.
 *  WIFI        the network picker, before a download.
 *  CHECKING    ask the project for its latest release.
 *  DOWNLOADING to the SD card, then checked.
 *  PREPARING   validate the file, compare with the spare slot, copy if needed.
 *  STARTING    boot record now points at the spare slot; restart.
 *  FAILED      what went wrong; Retry for a download, or back to DETAIL.
 */
class OtherFirmwareActivity : public Activity {
 public:
  enum class State { LIST, DETAIL, PICKING, WIFI, CHECKING, DOWNLOADING, PREPARING, STARTING, FAILED };

  // `downloadRow`: set after the restart that frees the memory a download
  // needs; the screen opens on that firmware and asks for Wi-Fi at once.
  OtherFirmwareActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, int downloadRow = -1);

  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool preventAutoSleep() override {
    return state == State::CHECKING || state == State::DOWNLOADING || state == State::PREPARING ||
           state == State::STARTING;
  }
  bool skipLoopDelay() override { return state == State::PREPARING; }

 private:
  using UiApp = freeink::ui::FreeInkApp<12, 2>;
  static constexpr uint8_t kMaxCatalogRows = 3;
  static constexpr uint8_t kMaxRows = kMaxCatalogRows + 1;  // and the user's own file

  struct Row {
    char detail[96] = {};
    other_firmware::EntryStatus status;
  };

  State state = State::LIST;
  ButtonNavigator buttonNavigator;

  freeink::ui::GfxRendererTarget uiTarget;
  UiApp app;
  std::atomic<bool> uiReady{false};
  freeink::ui::ListItem items[kMaxRows]{};
  Row rows[kMaxRows];
  int selectedIndex = 0;
  const bool networkBoot;

  bool available = false;
  std::string customPath;  // the user's own file, if one was chosen
  char customLabel[72] = {};
  char notice[96] = {};  // DETAIL: the answer to the last check, if any

  bool downloadPending = false;  // Wi-Fi is up; the main loop starts the transfer
  bool cancelled = false;
  bool copying = false;
  std::atomic<unsigned int> progressPercent{0};
  std::atomic<size_t> progressBytes{0};
  unsigned int lastRenderedPercent = 101;
  other_firmware::Release release;

  // FAILED: the message, and whether it was a download that Retry can repeat.
  const char* errorText = "";
  const char* errorCode = "";
  bool downloadFailed = false;
  bool retryDownload = false;

  static int rowCount() { return other_firmware::kCatalogSize + 1; }
  static_assert(kMaxRows <= 12, "one touch target per row");
  bool isCatalogRow(int index) const { return index < other_firmware::kCatalogSize; }
  const other_firmware::CatalogEntry& entryAt(int index) const { return other_firmware::kCatalog[index]; }

  const other_firmware::CatalogEntry* selectedEntry() const {
    return isCatalogRow(selectedIndex) ? &entryAt(selectedIndex) : nullptr;
  }
  bool onCard(int index) const { return rows[index].status.state != other_firmware::EntryState::NotDownloaded; }
  const char* nameOf(int index) const { return isCatalogRow(index) ? entryAt(index).name : customLabel; }

  void refresh();
  void openRow();
  void primaryAction();
  void secondaryAction();
  void launchPicker();
  void onPickerResult(const ActivityResult& result);

  void beginDownload();
  void connectAndDownload();
  void runDownload();
  bool pollCancel();

  void startChosen();
  void show(State next);
  void fail(const char* text, const char* code, bool download, bool retry);
  void failFlash(firmware_flash::Result result);
  void failDownload(other_firmware::DownloadResult result, const HttpDownloader::FailureInfo& failure);

  const char* primaryLabel() const;
  const char* secondaryLabel() const;
  static void listScreen(UiApp::ScreenType& screen, void* user);
  static void onRowEvent(const freeink::ui::ActionEvent& event, void* user);
  void buildListScreen(UiApp::ScreenType& screen);
  void renderList(int top);
  void renderDetail(int top);
  void renderBusy(const char* title, const char* below, bool bar);
};
