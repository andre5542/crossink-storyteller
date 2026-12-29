#include "ArticlesActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

#include "FilenameFontSystem.h"
#include "MappedInputManager.h"
#include "RecentBooksStore.h"
#include "activities/ActivityManager.h"
#include "activities/home/RecentBookProgress.h"
#include "activities/util/ConfirmationActivity.h"
#include "articles/ArchiveQuestion.h"
#include "components/CatalogScreens.h"
#include "components/UITheme.h"

namespace fui = freeink::ui;

namespace {
constexpr unsigned long ARCHIVE_HOLD_MS = 1000;
}

void ArticlesActivity::onEnter() {
  RenderLock lock(*this);
  filenameFontSystem.refreshIfLoaded(renderer);
  UiListActivity::onEnter();
  reload();
  // Land on an article rather than on the row above them.
  int selected = rows.empty() ? 0 : 1;
  for (size_t i = 0; i < rows.size(); ++i)
    if (rows[i].path == selectPath) selected = static_cast<int>(i) + 1;
  moveSelectionTo(selected);
}

void ArticlesActivity::reload() {
  closeRouting();
  setup = articles::setup();
  rows.clear();
  {
    const auto found = articles::list();
    rows.reserve(found.size());
    for (const auto& entry : found) {
      std::string path = articles::pathOf(entry);
      std::string title = articles::titleOf(path);
      rows.push_back({std::move(path), std::move(title)});
    }
  }
  headLabel = setup == articles::Setup::Ready         ? tr(STR_ARTICLES_DOWNLOAD)
              : setup == articles::Setup::NotSignedIn ? tr(STR_READECK_SIGN_IN)
                                                      : tr(STR_ARTICLES_NEED_PLUGIN);
  headNote.clear();
  const size_t waiting = articles::pendingArchives();
  if (waiting > 0) {
    char text[128];
    snprintf(text, sizeof(text), tr(STR_ARTICLES_WAITING_FORMAT), static_cast<unsigned>(waiting));
    headNote = text;
  } else if (setup == articles::Setup::NoPlugin) {
    headNote = tr(STR_ARTICLES_NEED_PLUGIN_HINT);
  } else if (setup == articles::Setup::NotSignedIn) {
    headNote = tr(STR_ARTICLES_SIGN_IN_NOTE);
  } else if (rows.empty()) {
    headNote = tr(STR_ARTICLES_NONE);
  }
}

void ArticlesActivity::loop() {
  RenderLock lock(*this);
  UiListActivity::loop();
}

void ArticlesActivity::provideRow(void* user, const uint16_t index, fui::ListItem& item) {
  auto& self = *static_cast<ArticlesActivity*>(user);
  item.actionValue = static_cast<int16_t>(index);
  if (index == 0) {
    item.label = self.headLabel.c_str();
    item.bold = true;
    if (!self.headNote.empty()) item.subtitle = self.headNote.c_str();
    item.value = ">";
    return;
  }
  if (index > self.rows.size()) return;
  Row& row = self.rows[index - 1];
  if (row.progress == PROGRESS_UNKNOWN) {
    // Looked up only for rows that are drawn, once.
    RecentBook book;
    book.path = row.path;
    const float percent = RecentBookProgress::loadCachedEpubPercent(book);
    row.progress =
        RecentBookProgress::hasPercent(percent) ? static_cast<int8_t>(std::lround(percent)) : PROGRESS_UNREAD;
  }
  item.label = row.title.c_str();
  if (row.progress != PROGRESS_UNREAD) {
    snprintf(self.progressText, sizeof(self.progressText), "%d%%", row.progress);
    item.value = row.progress >= 100 ? tr(STR_ARTICLES_FINISHED) : self.progressText;
  }
}

void ArticlesActivity::buildScreen(UiScreen& screen) {
  catalogScreenHeader(screen, renderer, mappedInput, target, tr(STR_ARTICLES));
  if (!rows.empty()) {
    fui::TextStyle hint = screen.theme().smallText;
    hint.align = fui::TextAlign::Center;
    const int16_t gap = screen.theme().spaceMd;  // clear of the button hints
    const auto line = static_cast<int16_t>(screen.target().lineHeight(hint.font) + gap);
    screen.target().text(screen.takeBottom(line, screen.theme().spaceSm).inset(fui::Insets{0, 0, gap, 0}),
                         tr(STR_ARTICLES_HOLD_HINT), hint);
  }
  fui::ListProps props;
  props.rowProvider = &ArticlesActivity::provideRow;
  props.rowProviderCtx = this;
  props.count = static_cast<uint16_t>(listCount());
  props.action = ACTION_ROW;
  props.inputMask = static_cast<uint16_t>(fui::InputTouch | fui::InputLongPress);
  props.valueInset = 8;
  props.labelText = screen.theme().bodyText;
  props.labelText.maxLines = 2;
  props.subtitleText = screen.theme().smallText;
  props.subtitleText.maxLines = 2;
  syncListViewport(screen, props);
  FilenameUiFontScope fonts(target, renderer);
  screen.list(props);
}

void ArticlesActivity::activateIndex(const int index) {
  app.clearTapFlash();
  if (index > 0) {
    if (index <= static_cast<int>(rows.size())) activityManager.goToSelectedBook(rows[index - 1].path);
    return;
  }
  if (setup == articles::Setup::NoPlugin)
    activityManager.goToPlugins();
  else
    activityManager.goToArticleDownloads();
}

void ArticlesActivity::askToArchive(const int index, const bool ignoreConfirmRelease) {
  if (index < 1 || index > static_cast<int>(rows.size())) return;
  app.clearTapFlash();
  activeNav().selected = index;
  const std::string path = rows[index - 1].path;
  bool canArchive = false;
  auto question = articles::makeArchiveQuestion(renderer, mappedInput, path, ignoreConfirmRelease, canArchive);
  if (!question) return;
  startActivityForResult(std::move(question), [this, path, index, canArchive](const ActivityResult& result) {
    holdHandled = false;
    if (!result.isCancelled && canArchive && articles::archiveAndTell(renderer, path)) {
      RenderLock lock(*this);
      reload();
      moveSelectionTo(std::min(index, static_cast<int>(rows.size())));
    }
    requestUpdate();
  });
}

bool ArticlesActivity::handleButtons() {
  if (holdHandled) {
    if (!mappedInput.isPressed(MappedInputManager::Button::Confirm)) holdHandled = false;
    return true;
  }
  const int selected = activeNav().selected;
  if (selected > 0 && mappedInput.isPressed(MappedInputManager::Button::Confirm) &&
      mappedInput.getHeldTime() >= ARCHIVE_HOLD_MS) {
    holdHandled = true;
    askToArchive(selected, true);
    return true;
  }
  return UiListActivity::handleButtons();
}

void ArticlesActivity::onBackButton() { onGoHome(HomeMenuItem::ARTICLES); }

void ArticlesActivity::drawFooter() {
  const bool several = listCount() > 1;
  const auto labels =
      mappedInput.mapLabels(tr(STR_BACK), tr(STR_OPEN), several ? tr(STR_DIR_UP) : "", several ? tr(STR_DIR_DOWN) : "");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
}
