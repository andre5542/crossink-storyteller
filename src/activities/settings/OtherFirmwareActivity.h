#pragma once

#include <atomic>
#include <string>

#include "activities/Activity.h"
#include "network/FirmwareFlasher.h"
#include "network/OtherFirmware.h"

/**
 * Settings -> System -> Other Firmware.
 *
 * Runs a second firmware (for example eenk) from the spare OTA slot while
 * CrossInk stays installed. See network/OtherFirmware.h and
 * docs/other-firmware.md.
 *
 *  STATUS     what is chosen and whether the spare slot still holds it.
 *  PICKING    file browser (.bin only); the pick is remembered on the SD card.
 *  CONFIRMING "Start <name>?"
 *  PREPARING  validate the file, compare with the spare slot, copy if needed.
 *  STARTING   boot record now points at the spare slot; restart.
 *  FAILED     what went wrong, then back to STATUS.
 */
class OtherFirmwareActivity : public Activity {
 public:
  enum class State { STATUS, PICKING, CONFIRMING, PREPARING, STARTING, FAILED };

  OtherFirmwareActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : Activity("OtherFirmware", renderer, mappedInput) {}

  void onEnter() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool preventAutoSleep() override { return state == State::PREPARING || state == State::STARTING; }
  bool skipLoopDelay() override { return state == State::PREPARING; }

 private:
  enum class SlotState { NoChoice, Ready, NeedsCopy, FileMissing, Unavailable };

  State state = State::STATUS;
  SlotState slotState = SlotState::NoChoice;
  std::string choicePath;
  char label[72] = {};
  bool copying = false;
  std::atomic<unsigned int> progressPercent{0};
  unsigned int lastRenderedPercent = 101;
  firmware_flash::Result errorResult = firmware_flash::Result::OK;

  void refreshStatus();
  void launchPicker();
  void onPickerResult(const ActivityResult& result);
  void promptStart();
  void onConfirmationResult(const ActivityResult& result);
  void startChosen();
  void fail(firmware_flash::Result result);
  bool canStart() const { return slotState == SlotState::Ready || slotState == SlotState::NeedsCopy; }
  const char* errorText() const;
};
