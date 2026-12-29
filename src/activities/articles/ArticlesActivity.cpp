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
#include "articles/ArticleSync.h"
#include "components/CatalogScreens.h"
#include "components/UITheme.h"

namespace fui = freeink::ui;

namespace {
constexpr unsigned long HOLD_MS = 1000;
}

void ArticlesActivity::onEnter() {
  RenderLock lock(*this);
  filenameFontSystem.refreshIfLoaded(renderer);
  UiListActivity::onEnter();
  reload();
  // Land on an article rather than on the row above them.
  int selected = rows.empty() ? 0 : headCount();
  for (size_t i = 0; i < rows.size(); ++i)
    if (rows[i].path == selectPath) selected = static_cast<int>(i) + headCount();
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
  heads.clear();
  std::string waitingNote;
  if (const size_t waiting = articles::pendingArchives(); waiting > 0) {
    char text[128];
    snprintf(text, sizeof(text), tr(STR_ARTICLES_WAITING_FORMAT), static_cast<unsigned>(waiting));
    waitingNote = text;
  }
  if (setup == articles::Setup::Ready) {
    std::string note = std::move(waitingNote);
    if (note.empty()) {
      const auto options = articles::loadSyncOptions();
      if (options.empty() || !options.chosen) {
        note = tr(STR_ARTICLES_SYNC_CHOOSE_NOTE);
      } else if (options.tags.empty()) {
        note = tr(STR_ARTICLES_SYNC_REMOVES_NOTE);
      } else {
        std::string tags;
        for (const auto& tag : options.tags) tags += (tags.empty() ? "" : ", ") + tag;
        char text[160];
        snprintf(text, sizeof(text), tr(STR_ARTICLES_SYNC_TAGS_FORMAT), tags.c_str());
        note = text;
      }
    }
    heads.push_back({tr(STR_ARTICLES_SYNC), std::move(note)});
    heads.push_back({tr(STR_ARTICLES_DOWNLOAD), rows.empty() ? tr(STR_ARTICLES_NONE) : ""});
    return;
  }
  const bool plugin = setup == articles::Setup::NotSignedIn;
  if (waitingNote.empty()) waitingNote = plugin ? tr(STR_ARTICLES_SIGN_IN_NOTE) : tr(STR_ARTICLES_NEED_PLUGIN_HINT);
  heads.push_back({plugin ? tr(STR_READECK_SIGN_IN) : tr(STR_ARTICLES_NEED_PLUGIN), std::move(waitingNote)});
}

ArticlesActivity::Row* ArticlesActivity::rowAt(const int index) {
  const int row = index - headCount();
  return row >= 0 && row < static_cast<int>(rows.size()) ? &rows[row] : nullptr;
}

void ArticlesActivity::loop() {
  RenderLock lock(*this);
  UiListActivity::loop();
}

void ArticlesActivity::provideRow(void* user, const uint16_t index, fui::ListItem& item) {
  auto& self = *static_cast<ArticlesActivity*>(user);
  item.actionValue = static_cast<int16_t>(index);
  if (index < self.heads.size()) {
    const Head& head = self.heads[index];
    item.label = head.label.c_str();
    item.bold = true;
    if (!head.note.empty()) item.subtitle = head.note.c_str();
    item.value = ">";
    return;
  }
  Row* const found = self.rowAt(index);
  if (!found) return;
  Row& row = *found;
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
  const bool syncHint = onSync(activeNav().selected) && !mappedInput.hasTouch();
  if (syncHint || !rows.empty()) {
    fui::TextStyle hint = screen.theme().smallText;
    hint.align = fui::TextAlign::Center;
    const int16_t gap = screen.theme().spaceMd;  // clear of the button hints
    const auto line = static_cast<int16_t>(screen.target().lineHeight(hint.font) + gap);
    screen.target().text(screen.takeBottom(line, screen.theme().spaceSm).inset(fui::Insets{0, 0, gap, 0}),
                         syncHint ? tr(STR_ARTICLES_SYNC_HOLD_HINT) : tr(STR_ARTICLES_HOLD_HINT), hint);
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
  if (const Row* row = rowAt(index)) {
    activityManager.goToSelectedBook(row->path);
    return;
  }
  if (setup == articles::Setup::NoPlugin)
    activityManager.goToPlugins();
  else
    activityManager.goToArticleDownloads(onSync(index) ? articles::Visit::Sync : articles::Visit::Browse);
}

void ArticlesActivity::openSyncOptions() {
  app.clearTapFlash();
  mappedInput.suppressNextConfirmRelease();  // still held
  activityManager.goToArticleDownloads(articles::Visit::SyncOptions);
}

void ArticlesActivity::onRowLongPress(const int index) {
  if (onSync(index))
    openSyncOptions();
  else
    askToArchive(index, false);
}

void ArticlesActivity::askToArchive(const int index, const bool ignoreConfirmRelease) {
  const Row* const row = rowAt(index);
  if (!row) return;
  app.clearTapFlash();
  activeNav().selected = index;
  const std::string path = row->path;
  bool canArchive = false;
  auto question = articles::makeArchiveQuestion(renderer, mappedInput, path, ignoreConfirmRelease, canArchive);
  if (!question) return;
  startActivityForResult(std::move(question), [this, path, index, canArchive](const ActivityResult& result) {
    holdHandled = false;
    if (!result.isCancelled && canArchive && articles::archiveAndTell(renderer, path)) {
      RenderLock lock(*this);
      reload();
      moveSelectionTo(std::min(index, listCount() - 1));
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
  if ((onSync(selected) || rowAt(selected)) && mappedInput.isPressed(MappedInputManager::Button::Confirm) &&
      mappedInput.getHeldTime() >= HOLD_MS) {
    holdHandled = true;
    if (onSync(selected))
      openSyncOptions();
    else
      askToArchive(selected, true);
    return true;
  }
  return UiListActivity::handleButtons();
}

void ArticlesActivity::onBackButton() { onGoHome(HomeMenuItem::ARTICLES); }

void ArticlesActivity::drawFooter() {
  const bool several = listCount() > 1;
  const auto labels =
      mappedInput.mapLabels(tr(STR_BACK), onSync(activeNav().selected) ? tr(STR_ARTICLES_SYNC) : tr(STR_OPEN),
                            several ? tr(STR_DIR_UP) : "", several ? tr(STR_DIR_DOWN) : "");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
}
