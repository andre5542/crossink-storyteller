#include "OtherFirmwareActivity.h"

#include <Arduino.h>
#include <GfxRenderer.h>
#include <HalStorage.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <cstdio>

#include "MappedInputManager.h"
#include "activities/home/FileBrowserActivity.h"
#include "activities/util/ConfirmationActivity.h"
#include "components/TouchActionButtons.h"
#include "components/TouchHeaderBackButton.h"
#include "components/UITheme.h"
#include "fontIds.h"

namespace {
// Touch layout: "Start" and "Choose file", or "Choose file" alone.
TouchActionButtons::Layout actionLayout(const GfxRenderer& renderer, const uint8_t count) {
  constexpr int sideMargin = 24;
  constexpr int bottomMargin = 12;
  const int totalHeight = TouchActionButtons::kDefaultHeight * count + TouchActionButtons::kDefaultGap * (count - 1);
  const auto safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  return TouchActionButtons::vertical(Rect{safe.x + sideMargin, safe.y + safe.height - bottomMargin - totalHeight,
                                           std::max(1, safe.width - sideMargin * 2), totalHeight},
                                      count);
}
}  // namespace

void OtherFirmwareActivity::onEnter() {
  Activity::onEnter();
  state = State::STATUS;
  refreshStatus();
  requestUpdate();
}

void OtherFirmwareActivity::refreshStatus() {
  label[0] = '\0';
  if (!other_firmware::spareSlotAvailable()) {
    slotState = SlotState::Unavailable;
    return;
  }
  if (!other_firmware::loadChoice(choicePath)) {
    slotState = SlotState::NoChoice;
    return;
  }
  other_firmware::AppInfo chosen;
  const bool fileOk = other_firmware::readFileInfo(choicePath.c_str(), chosen);
  other_firmware::formatLabel(chosen, choicePath.c_str(), label, sizeof(label));
  if (!fileOk && !Storage.exists(choicePath.c_str())) {
    slotState = SlotState::FileMissing;
    return;
  }
  other_firmware::AppInfo spare;
  // A descriptor match is a hint for the status line only; starting always
  // compares the whole image before trusting the slot.
  slotState = other_firmware::readSpareInfo(spare) && spare.sameBuild(chosen) ? SlotState::Ready : SlotState::NeedsCopy;
  LOG_INF("OTHERFW", "choice=%s label=%s slot=%s", choicePath.c_str(), label,
          slotState == SlotState::Ready ? "ready" : "needs copy");
}

void OtherFirmwareActivity::launchPicker() {
  auto picker =
      makeUniqueNoThrow<FileBrowserActivity>(renderer, mappedInput, "/", FileBrowserActivity::Mode::PickFirmware);
  if (!picker) {
    fail(firmware_flash::Result::OOM);
    return;
  }
  {
    RenderLock lock(*this);
    state = State::PICKING;
  }
  startActivityForResult(std::move(picker), [this](const ActivityResult& result) { onPickerResult(result); });
}

void OtherFirmwareActivity::onPickerResult(const ActivityResult& result) {
  const auto* path = result.isCancelled ? nullptr : std::get_if<FilePathResult>(&result.data);
  if (!path) {
    RenderLock lock(*this);
    state = State::STATUS;
    requestUpdate();
    return;
  }
  if (!other_firmware::saveChoice(path->path.c_str())) {
    fail(firmware_flash::Result::WRITE_FAIL);
    return;
  }
  refreshStatus();
  promptStart();
}

void OtherFirmwareActivity::promptStart() {
  {
    RenderLock lock(*this);
    state = State::CONFIRMING;
  }
  char heading[96];
  snprintf(heading, sizeof(heading), tr(STR_OTHER_FIRMWARE_START_PROMPT_FORMAT), label);
  auto confirmation =
      makeUniqueNoThrow<ConfirmationActivity>(renderer, mappedInput, heading, tr(STR_OTHER_FIRMWARE_START_BODY));
  if (!confirmation) {
    fail(firmware_flash::Result::OOM);
    return;
  }
  confirmation->setOptionLabels(StrId::STR_CANCEL, StrId::STR_OTHER_FIRMWARE_START);
  startActivityForResult(std::move(confirmation),
                         [this](const ActivityResult& result) { onConfirmationResult(result); });
}

void OtherFirmwareActivity::onConfirmationResult(const ActivityResult& result) {
  if (result.isCancelled) {
    RenderLock lock(*this);
    state = State::STATUS;
    requestUpdate();
    return;
  }
  startChosen();
}

void OtherFirmwareActivity::startChosen() {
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
  LOG_INF("OTHERFW", "Preparing %s", choicePath.c_str());
  const auto prepared = other_firmware::prepareSpare(choicePath.c_str(), progressCb, this, &flashed, &withShim);
  if (prepared != firmware_flash::Result::OK) {
    LOG_ERR("OTHERFW", "prepare failed: %s", firmware_flash::resultName(prepared));
    fail(prepared);
    return;
  }
  LOG_INF("OTHERFW", "Spare slot ready (%s)", flashed ? "copied" : "already there");
  if (!other_firmware::selectSpareForNextBoot(withShim)) {
    fail(firmware_flash::Result::OTADATA_FAIL);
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

void OtherFirmwareActivity::fail(firmware_flash::Result result) {
  RenderLock lock(*this);
  errorResult = result;
  state = State::FAILED;
  requestUpdate();
}

const char* OtherFirmwareActivity::errorText() const {
  switch (errorResult) {
    case firmware_flash::Result::OPEN_FAIL:
      return tr(STR_FIRMWARE_FILE_OPEN_FAILED);
    case firmware_flash::Result::TOO_LARGE:
      return tr(STR_FIRMWARE_TOO_LARGE);
    case firmware_flash::Result::TOO_SMALL:
      return tr(STR_FIRMWARE_TOO_SMALL);
    case firmware_flash::Result::BAD_CHIP:
    case firmware_flash::Result::WRONG_BOARD:
      return tr(STR_FIRMWARE_WRONG_DEVICE);
    case firmware_flash::Result::BAD_CHECKSUM:
    case firmware_flash::Result::BAD_SHA:
      return tr(STR_UPDATE_HASH_MISMATCH);
    case firmware_flash::Result::OOM:
      return tr(STR_MEMORY_ERROR);
    case firmware_flash::Result::ERASE_FAIL:
    case firmware_flash::Result::WRITE_FAIL:
    case firmware_flash::Result::OTADATA_FAIL:
      return tr(STR_FIRMWARE_WRITE_FAILED);
    default:
      return tr(STR_INVALID_FIRMWARE);
  }
}

void OtherFirmwareActivity::loop() {
  if (state == State::FAILED) {
    int x = 0;
    int y = 0;
    if (TouchHeaderBackButton::wasTapped(mappedInput, renderer) ||
        mappedInput.wasPressed(MappedInputManager::Button::Back) ||
        mappedInput.wasPressed(MappedInputManager::Button::Confirm) || mappedInput.wasScreenTapped(x, y)) {
      {
        RenderLock lock(*this);
        state = State::STATUS;
      }
      refreshStatus();
      requestUpdate();
    }
    return;
  }
  if (state != State::STATUS) return;

  if (TouchHeaderBackButton::wasTapped(mappedInput, renderer) ||
      mappedInput.wasPressed(MappedInputManager::Button::Back)) {
    finish();
    return;
  }
  if (slotState == SlotState::Unavailable) return;

  bool start = mappedInput.wasReleased(MappedInputManager::Button::Confirm);
  bool choose = mappedInput.wasReleased(MappedInputManager::Button::Left) ||
                mappedInput.wasReleased(MappedInputManager::Button::Up);
  int x = 0;
  int y = 0;
  if (mappedInput.hasTouch() && mappedInput.wasScreenTapped(x, y)) {
    const int action = TouchActionButtons::indexAt(actionLayout(renderer, canStart() ? 2 : 1), x, y);
    if (canStart()) {
      start = start || action == 0;
      choose = choose || action == 1;
    } else {
      choose = choose || action == 0;
    }
  }
  if (start && canStart()) {
    promptStart();
  } else if (choose || (start && !canStart())) {
    launchPicker();
  }
}

void OtherFirmwareActivity::render(RenderLock&&) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const auto pageWidth = renderer.getScreenWidth();
  const auto pageHeight = renderer.getScreenHeight();
  renderer.clearScreen();

  const char* headerText = tr(STR_OTHER_FIRMWARE);
  const Rect header = TouchHeaderBackButton::headerRect(renderer, mappedInput);
  if ((state == State::STATUS || state == State::FAILED) && mappedInput.hasTouchHardware()) {
    TouchHeaderBackButton::draw(renderer, header, headerText, false);
  } else {
    GUI.drawHeader(renderer, header, headerText);
  }

  const auto lineHeight = renderer.getLineHeight(UI_10_FONT_ID);
  const Rect textArea{metrics.contentSidePadding, 0, pageWidth - metrics.contentSidePadding * 2, pageHeight};
  const int middle = (pageHeight - lineHeight) / 2;

  if (state == State::PREPARING) {
    const unsigned int pct = progressPercent.load();
    if (pct == lastRenderedPercent) return;
    lastRenderedPercent = pct;
    renderer.drawCenteredText(UI_10_FONT_ID, middle,
                              copying ? tr(STR_OTHER_FIRMWARE_COPYING) : tr(STR_VALIDATING_FIRMWARE), true,
                              EpdFontFamily::BOLD);
    int y = middle + lineHeight + metrics.verticalSpacing;
    if (copying) {
      GUI.drawProgressBar(
          renderer,
          Rect{metrics.contentSidePadding, y, pageWidth - metrics.contentSidePadding * 2, metrics.progressBarHeight},
          static_cast<int>(pct), 100);
      y += metrics.progressBarHeight + metrics.verticalSpacing * 2 + lineHeight;
      UITheme::drawCenteredWrappedText(renderer, textArea, UI_10_FONT_ID, y, tr(STR_FIRMWARE_UPDATE_DO_NOT_POWER_OFF),
                                       2);
    }
  } else if (state == State::STARTING) {
    char line[96];
    snprintf(line, sizeof(line), tr(STR_OTHER_FIRMWARE_STARTING_FORMAT), label);
    renderer.drawCenteredText(UI_10_FONT_ID, middle, line, true, EpdFontFamily::BOLD);
    UITheme::drawCenteredWrappedText(renderer, textArea, UI_10_FONT_ID, middle + lineHeight + metrics.verticalSpacing,
                                     tr(STR_OTHER_FIRMWARE_HINT), 3);
  } else if (state == State::FAILED) {
    renderer.drawCenteredText(UI_10_FONT_ID, middle, tr(STR_OTHER_FIRMWARE_FAILED), true, EpdFontFamily::BOLD);
    int y = middle + lineHeight + metrics.verticalSpacing;
    y += UITheme::drawCenteredWrappedText(renderer, textArea, UI_10_FONT_ID, y, errorText(), 3);
    // Stable identifier, untranslated, so a photo matches the serial log.
    UITheme::drawCenteredWrappedText(renderer, textArea, UI_10_FONT_ID, y + metrics.verticalSpacing,
                                     firmware_flash::resultName(errorResult), 2);
    const auto labels = mappedInput.mapLabels(mappedInput.withBackArrow(tr(STR_BACK)), "", "", "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  } else if (state == State::STATUS) {
    int y = header.y + header.height + metrics.verticalSpacing * 3;
    if (slotState == SlotState::Unavailable) {
      UITheme::drawCenteredWrappedText(renderer, textArea, UI_10_FONT_ID, middle, tr(STR_OTHER_FIRMWARE_UNAVAILABLE),
                                       3);
    } else if (slotState == SlotState::NoChoice) {
      y += UITheme::drawCenteredWrappedText(renderer, textArea, UI_10_FONT_ID, y, tr(STR_OTHER_FIRMWARE_NONE), 3);
    } else {
      renderer.drawCenteredText(UI_10_FONT_ID, y, label, true, EpdFontFamily::BOLD);
      y += lineHeight + metrics.verticalSpacing;
      const char* status = slotState == SlotState::Ready       ? tr(STR_OTHER_FIRMWARE_READY)
                           : slotState == SlotState::NeedsCopy ? tr(STR_OTHER_FIRMWARE_RECOPY)
                                                               : tr(STR_OTHER_FIRMWARE_FILE_MISSING);
      y += UITheme::drawCenteredWrappedText(renderer, textArea, UI_10_FONT_ID, y, status, 3);
    }
    if (slotState != SlotState::Unavailable) {
      y += metrics.verticalSpacing * 2;
      UITheme::drawCenteredWrappedText(renderer, textArea, UI_10_FONT_ID, y, tr(STR_OTHER_FIRMWARE_HINT), 4);
    }

    const char* startLabel = canStart() ? tr(STR_OTHER_FIRMWARE_START) : "";
    const char* chooseLabel = slotState == SlotState::Unavailable ? "" : tr(STR_OTHER_FIRMWARE_CHOOSE);
    if (mappedInput.hasTouch() && slotState != SlotState::Unavailable) {
      const char* touchLabels[] = {canStart() ? startLabel : chooseLabel, chooseLabel};
      TouchActionButtons::draw(renderer, actionLayout(renderer, canStart() ? 2 : 1), touchLabels, 0, -1, UI_10_FONT_ID);
    }
    // Without a choice, Confirm opens the file browser and there is no second action.
    const auto labels = mappedInput.mapLabels(mappedInput.withBackArrow(tr(STR_BACK)),
                                              canStart() ? startLabel : chooseLabel, canStart() ? chooseLabel : "", "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  }
  // PICKING / CONFIRMING: a sub-activity is on top.

  renderer.displayBuffer();
}
