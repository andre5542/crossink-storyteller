#pragma once

#include <I18n.h>

#include <string>

#include "activities/UiListActivity.h"
#include "articles/ReadeckAccount.h"

// Signs in to Readeck. Offers the Storyteller address (on Readeck's port), name
// and password CrossInk already has, all editable, and sends nothing until
// "Sign in" is chosen. When the password is not enough, shows a code to approve
// on another device. Needs Wi-Fi to be connected; finishes with a result that
// is not cancelled once the plugin's sign-in files are saved.
class ReadeckSignInActivity final : public UiListActivity {
 public:
  ReadeckSignInActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : UiListActivity("ReadeckSignIn", renderer, mappedInput) {}

  void onEnter() override;
  void onExit() override;
  void loop() override;
  bool preventAutoSleep() override { return state != State::Form; }

 private:
  enum class State : uint8_t { Form, Working, Code };
  enum class Work : uint8_t { None, SignIn, RequestCode, CollectToken };
  enum Row : int { Address, Username, Password, SignIn, UseCode, ROW_COUNT };

  State state = State::Form;
  Work pendingWork = Work::None;
  std::string server, username;
  std::string typedPassword;  // only while this screen is open, never saved
  bool useStorytellerPassword = false;
  StrId notice = StrId::STR_READECK_SIGN_IN_HINT;
  readeck::DeviceCode code;
  unsigned long codeStartedMs = 0;
  unsigned long nextPollMs = 0;
  // Where buildScreen() left room for the QR code; drawFooter() paints it.
  freeink::ui::Rect qrRect{};

  const std::string& password() const;
  const char* rowValue(int row) const;
  static void provideRow(void* user, uint16_t index, freeink::ui::ListItem& item);

  int listCount() const override { return state == State::Form ? ROW_COUNT : 0; }
  void buildScreen(UiScreen& screen) override;
  void buildCodeScreen(UiScreen& screen);
  void activateIndex(int index) override;
  bool handleCustomInput() override;
  void onBackButton() override;
  void drawFooter() override;

  void edit(Row row);
  void begin(Work work);
  void run(Work work);
  // What to say above the form: what is missing, or that everything is there.
  StrId hint() const;
  void showForm(StrId message, Row selected);
};
