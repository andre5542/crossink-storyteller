#include "ReadeckSignInActivity.h"

#include <GfxRenderer.h>
#include <Logging.h>
#include <Memory.h>

#include <utility>

#include "MappedInputManager.h"
#include "activities/util/KeyboardEntryActivity.h"
#include "articles/Articles.h"
#include "articles/StopOnBack.h"
#include "components/CatalogScreens.h"
#include "components/TouchHeaderBackButton.h"
#include "components/UITheme.h"
#include "util/QrUtils.h"

namespace fui = freeink::ui;

namespace {
constexpr size_t MAX_ADDRESS = 200;
constexpr size_t MAX_FIELD = 128;
constexpr int16_t QR_SIZE = 220;
}  // namespace

void ReadeckSignInActivity::onEnter() {
  UiListActivity::onEnter();
  server = readeck::proposedServer();
  username = readeck::storytellerUsername();
  useStorytellerPassword = !readeck::storytellerPassword().empty();
  // Everything is filled in: one press confirms it.
  const StrId message = articles::setup() == articles::Setup::Ready ? StrId::STR_READECK_SIGN_IN_AGAIN : hint();
  showForm(message, server.empty()           ? Row::Address
                    : username.empty()       ? Row::Username
                    : useStorytellerPassword ? Row::SignIn
                                             : Row::Password);
}

void ReadeckSignInActivity::onExit() {
  readeck::wipe(typedPassword);
  UiListActivity::onExit();
}

const std::string& ReadeckSignInActivity::password() const {
  return useStorytellerPassword ? readeck::storytellerPassword() : typedPassword;
}

StrId ReadeckSignInActivity::hint() const {
  const bool complete = !server.empty() && !username.empty() && !password().empty();
  return complete ? StrId::STR_READECK_SIGN_IN_HINT : StrId::STR_READECK_SIGN_IN_FILL;
}

void ReadeckSignInActivity::showForm(const StrId message, const Row selected) {
  state = State::Form;
  notice = message;
  moveSelectionTo(selected);
}

// Input and view state share the render lock; the network work it asks for
// starts once the "Signing in" screen is on the panel.
void ReadeckSignInActivity::loop() {
  Work work;
  {
    RenderLock lock(*this);
    UiListActivity::loop();
    if (state == State::Code && pendingWork == Work::None && static_cast<long>(millis() - nextPollMs) >= 0)
      pendingWork = Work::CollectToken;
    work = std::exchange(pendingWork, Work::None);
  }
  if (work != Work::None) run(work);
}

void ReadeckSignInActivity::begin(const Work work) {
  server = readeck::cleanServer(server);
  if (server.empty()) {
    showForm(StrId::STR_READECK_ADDRESS_NEEDED, Row::Address);
    return;
  }
  if (work == Work::SignIn && username.empty()) {
    showForm(hint(), Row::Username);
    edit(Row::Username);
    return;
  }
  if (work == Work::SignIn && password().empty()) {
    showForm(hint(), Row::Password);
    edit(Row::Password);
    return;
  }
  state = State::Working;
  pendingWork = work;
  app.clearTapFlash();
  requestUpdate();
}

void ReadeckSignInActivity::run(const Work work) {
  using readeck::Result;
  if (work != Work::CollectToken) requestUpdateAndWait();
  articles::StopOnBack stop(mappedInput, renderer);
  const auto shouldStop = [&stop] { return stop.check(); };
  Result result;
  if (work == Work::SignIn) {
    result = readeck::signIn(server, username, password(), code, shouldStop);
  } else if (work == Work::RequestCode) {
    result = readeck::requestCode(server, code, shouldStop);
    if (result == Result::Waiting) result = Result::NeedsCode;
  } else {
    result = readeck::collectToken(server, code, shouldStop);
  }

  RenderLock lock(*this);
  if (stop.finish() && result != Result::SignedIn) {
    showForm(hint(), work == Work::SignIn ? Row::SignIn : Row::UseCode);
    requestUpdate();
    return;
  }
  if (work == Work::CollectToken && result == Result::Waiting && millis() - codeStartedMs >= code.lifetimeMs)
    result = Result::Expired;
  switch (result) {
    case Result::SignedIn:
      setResult(ActivityResult{});
      finish();
      return;
    case Result::Waiting:
      nextPollMs = millis() + code.intervalMs;
      return;
    case Result::NeedsCode:
      state = State::Code;
      codeStartedMs = millis();
      nextPollMs = codeStartedMs + code.intervalMs;
      requestUpdate();
      return;
    case Result::Refused:
      // Readeck's password may well differ from Storyteller's: ask for it.
      useStorytellerPassword = false;
      typedPassword.clear();
      showForm(StrId::STR_READECK_REFUSED, Row::Password);
      return;
    case Result::NoAnswer:
      showForm(StrId::STR_READECK_NO_ANSWER, Row::Address);
      return;
    case Result::NotReadeck:
      showForm(StrId::STR_READECK_NOT_FOUND, Row::Address);
      return;
    case Result::Declined:
      showForm(StrId::STR_LINK_DENIED, Row::SignIn);
      return;
    case Result::Expired:
      showForm(StrId::STR_LINK_EXPIRED, Row::UseCode);
      return;
    case Result::SaveFailed:
      showForm(StrId::STR_READECK_SAVE_FAILED, Row::SignIn);
      return;
    case Result::Unexpected:
      showForm(StrId::STR_READECK_UNEXPECTED, Row::UseCode);
      return;
  }
}

void ReadeckSignInActivity::edit(const Row row) {
  const bool secret = row == Row::Password;
  auto keyboard = makeUniqueNoThrow<KeyboardEntryActivity>(renderer, mappedInput,
                                                           row == Row::Address ? tr(STR_READECK_ADDRESS)
                                                           : secret            ? tr(STR_PASSWORD)
                                                                               : tr(STR_USERNAME),
                                                           row == Row::Address ? (server.empty() ? "http://" : server)
                                                           : secret            ? std::string{}
                                                                               : username,
                                                           row == Row::Address ? MAX_ADDRESS : MAX_FIELD,
                                                           row == Row::Address ? InputType::Url
                                                           : secret            ? InputType::Password
                                                                               : InputType::Text);
  if (!keyboard) {
    LOG_ERR("RDK", "OOM: sign-in keyboard");
    return;
  }
  app.clearTapFlash();
  startActivityForResult(std::move(keyboard), [this, row](const ActivityResult& result) {
    RenderLock lock(*this);
    const auto* typed = std::get_if<KeyboardResult>(&result.data);
    if (!result.isCancelled && typed) {
      switch (row) {
        case Row::Address: {
          const std::string cleaned = readeck::cleanServer(typed->text);
          server = cleaned.empty() ? typed->text : cleaned;
          break;
        }
        case Row::Username:
          username = typed->text;
          break;
        default:
          if (typed->text.empty()) break;
          typedPassword = typed->text;
          useStorytellerPassword = false;
          break;
      }
      const Row next = server.empty()       ? Row::Address
                       : username.empty()   ? Row::Username
                       : password().empty() ? Row::Password
                                            : Row::SignIn;
      showForm(hint(), next);
    }
    requestUpdate();
  });
}

void ReadeckSignInActivity::activateIndex(const int index) {
  switch (index) {
    case Row::Address:
    case Row::Username:
    case Row::Password:
      edit(static_cast<Row>(index));
      break;
    case Row::SignIn:
      begin(Work::SignIn);
      break;
    case Row::UseCode:
      begin(Work::RequestCode);
      break;
    default:
      break;
  }
}

bool ReadeckSignInActivity::handleCustomInput() {
  if (state == State::Form) return false;
  if (state == State::Code && (mappedInput.wasReleased(MappedInputManager::Button::Back) ||
                               TouchHeaderBackButton::wasTapped(mappedInput, renderer))) {
    onBackButton();
  }
  return true;
}

void ReadeckSignInActivity::onBackButton() {
  if (state == State::Code) {
    showForm(hint(), Row::SignIn);
    return;
  }
  ActivityResult cancelled;
  cancelled.isCancelled = true;
  setResult(std::move(cancelled));
  finish();
}

const char* ReadeckSignInActivity::rowValue(const int row) const {
  switch (row) {
    case Row::Address:
      return server.empty() ? tr(STR_NOT_SET) : server.c_str();
    case Row::Username:
      return username.empty() ? tr(STR_NOT_SET) : username.c_str();
    case Row::Password:
      return useStorytellerPassword  ? tr(STR_READECK_STORYTELLER_PASSWORD)
             : typedPassword.empty() ? tr(STR_NOT_SET)
                                     : tr(STR_READECK_PASSWORD_ENTERED);
    case Row::UseCode:
      return tr(STR_READECK_USE_CODE_HINT);
    default:
      return nullptr;
  }
}

void ReadeckSignInActivity::provideRow(void* user, const uint16_t index, fui::ListItem& item) {
  static constexpr StrId LABELS[ROW_COUNT] = {StrId::STR_READECK_ADDRESS, StrId::STR_USERNAME, StrId::STR_PASSWORD,
                                              StrId::STR_PLUGIN_SIGN_IN, StrId::STR_READECK_USE_CODE};
  if (index >= ROW_COUNT) return;
  item.label = I18N.get(LABELS[index]);
  item.bold = index == Row::SignIn;
  item.subtitle = static_cast<ReadeckSignInActivity*>(user)->rowValue(index);
  item.actionValue = static_cast<int16_t>(index);
}

void ReadeckSignInActivity::buildScreen(UiScreen& screen) {
  catalogScreenHeader(screen, renderer, mappedInput, target, tr(STR_READECK_SIGN_IN));
  qrRect = {};
  if (state == State::Working) {
    catalogCenteredBlock(screen, {{tr(STR_READECK_SIGNING_IN), true}, {server.c_str()}});
    return;
  }
  if (state == State::Code) {
    buildCodeScreen(screen);
    return;
  }

  const auto pad = static_cast<int16_t>(UITheme::getInstance().getMetrics().contentSidePadding);
  fui::TextStyle text = screen.theme().bodyText;
  text.maxLines = 4;
  const char* message = I18N.get(notice);
  const int16_t height =
      fui::measureWrappedText(screen.target(), message, text, static_cast<int16_t>(screen.body().width - 2 * pad))
          .height;
  screen.target().text(screen.takeTop(height, screen.theme().spaceMd).inset(fui::Insets{0, pad, 0, pad}), message,
                       text);

  fui::ListProps props;
  props.rowProvider = &ReadeckSignInActivity::provideRow;
  props.rowProviderCtx = this;
  props.count = ROW_COUNT;
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;
  props.subtitleText = screen.theme().smallText;
  props.subtitleText.maxLines = 2;
  syncListViewport(screen, props);
  screen.list(props);
}

void ReadeckSignInActivity::buildCodeScreen(UiScreen& screen) {
  const auto pad = static_cast<int16_t>(UITheme::getInstance().getMetrics().contentSidePadding);
  const int16_t gap = screen.theme().spaceMd;
  const auto line = [&](const char* message, const bool bold, const fui::TextStyle& base) {
    fui::TextStyle style = base;
    style.align = fui::TextAlign::Center;
    style.bold = bold;
    style.maxLines = 3;
    const int16_t height =
        fui::measureWrappedText(screen.target(), message, style, static_cast<int16_t>(screen.body().width - 2 * pad))
            .height;
    screen.target().text(screen.takeTop(height, gap).inset(fui::Insets{0, pad, 0, pad}), message, style);
  };
  line(tr(STR_READECK_CODE_OPEN), false, screen.theme().bodyText);
  line(code.address.c_str(), true, screen.theme().bodyText);
  line(tr(STR_LINK_ENTER_CODE), false, screen.theme().bodyText);
  line(code.userCode.c_str(), true, screen.theme().titleText);
  if (!code.addressWithCode.empty() && screen.body().height > QR_SIZE + 4 * gap) {
    line(tr(STR_LINK_SCAN_QR), false, screen.theme().bodyText);
    const fui::Rect band = screen.takeTop(QR_SIZE, gap);
    qrRect = fui::Rect{static_cast<int16_t>(band.x + (band.width - QR_SIZE) / 2), band.y, QR_SIZE, QR_SIZE};
  }
  line(tr(STR_LINK_WAITING), false, screen.theme().bodyText);
}

void ReadeckSignInActivity::drawFooter() {
  if (state == State::Code && qrRect.width > 0)
    QrUtils::drawQrCode(renderer, Rect{qrRect.x, qrRect.y, qrRect.width, qrRect.height}, code.addressWithCode);
  const bool form = state == State::Form;
  const auto labels =
      mappedInput.mapLabels(state == State::Working ? tr(STR_CANCEL) : tr(STR_BACK), form ? tr(STR_SELECT) : "",
                            form ? tr(STR_DIR_UP) : "", form ? tr(STR_DIR_DOWN) : "");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
}
