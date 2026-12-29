#include "ReadeckSyncOptionsActivity.h"

#include <GfxRenderer.h>
#include <Logging.h>

#include <algorithm>
#include <cstdio>
#include <iterator>
#include <utility>

#include "MappedInputManager.h"
#include "activities/RenderLock.h"
#include "activities/home/BookActions.h"
#include "components/CatalogScreens.h"
#include "components/UITheme.h"

namespace fui = freeink::ui;

ReadeckSyncOptionsActivity::ReadeckSyncOptionsActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                                       std::vector<std::string> readeckTags, const StrId next)
    : UiListActivity("ReadeckSyncOptions", renderer, mappedInput), next(next) {
  const auto options = articles::loadSyncOptions();
  removeArchived = options.removeArchived;
  // The chosen ones first, where a long list does not hide them, and also when
  // no article has them any more, so they can be turned off.
  std::vector<std::string> names = options.tags;
  std::copy_if(std::make_move_iterator(readeckTags.begin()), std::make_move_iterator(readeckTags.end()),
               std::back_inserter(names), [&options](const std::string& name) {
                 return std::find(options.tags.begin(), options.tags.end(), name) == options.tags.end();
               });
  tags.reserve(names.size());
  for (size_t i = 0; i < names.size(); ++i) {
    char label[96];
    snprintf(label, sizeof(label), tr(STR_ARTICLES_SYNC_TAG_FORMAT), names[i].c_str());
    tags.push_back({std::move(names[i]), label, i < options.tags.size()});
  }
}

void ReadeckSyncOptionsActivity::onEnter() {
  UiListActivity::onEnter();
  moveSelectionTo(tags.empty() ? RemoveArchived : FirstTag);  // the choice to make
}

void ReadeckSyncOptionsActivity::activateIndex(const int index) {
  app.clearTapFlash();
  if (index == Next) {
    leave(false);
    return;
  }
  if (index == RemoveArchived)
    removeArchived = !removeArchived;
  else if (index < listCount())
    tags[index - FirstTag].on = !tags[index - FirstTag].on;
  requestUpdate();
}

void ReadeckSyncOptionsActivity::leave(const bool cancelled) {
  articles::SyncOptions options;
  options.removeArchived = removeArchived;
  for (const auto& tag : tags)
    if (tag.on) options.tags.push_back(tag.name);
  if (!articles::saveSyncOptions(options)) {
    LOG_ERR("ART", "Cannot save the sync options");
    BookActions::drawToast(renderer, tr(STR_ERROR_GENERAL_FAILURE));
    delay(1500);
  }
  ActivityResult result;
  result.isCancelled = cancelled;
  setResult(std::move(result));
  finish();
}

void ReadeckSyncOptionsActivity::provideRow(void* user, const uint16_t index, fui::ListItem& item) {
  const auto& self = *static_cast<ReadeckSyncOptionsActivity*>(user);
  item.actionValue = static_cast<int16_t>(index);
  if (index == Next) {
    item.label = I18N.get(self.next);
    item.bold = true;
    item.value = ">";
    return;
  }
  bool on = self.removeArchived;
  if (index == RemoveArchived) {
    item.label = tr(STR_ARTICLES_SYNC_REMOVE);
    item.subtitle = tr(STR_ARTICLES_SYNC_REMOVE_NOTE);
  } else {
    if (index >= self.tags.size() + FirstTag) return;
    const Tag& tag = self.tags[index - FirstTag];
    item.label = tag.label.c_str();
    on = tag.on;
  }
  item.value = on ? tr(STR_ON) : tr(STR_OFF);
}

void ReadeckSyncOptionsActivity::buildScreen(UiScreen& screen) {
  catalogScreenHeader(screen, renderer, mappedInput, target, tr(STR_ARTICLES_SYNC_OPTIONS));
  const auto pad = static_cast<int16_t>(UITheme::getInstance().getMetrics().contentSidePadding);
  fui::TextStyle text = screen.theme().bodyText;
  text.maxLines = 4;
  const char* message = tags.empty() ? tr(STR_ARTICLES_SYNC_NO_TAGS) : tr(STR_ARTICLES_SYNC_HINT);
  const int16_t height =
      fui::measureWrappedText(screen.target(), message, text, static_cast<int16_t>(screen.body().width - 2 * pad))
          .height;
  screen.target().text(screen.takeTop(height, screen.theme().spaceMd).inset(fui::Insets{0, pad, 0, pad}), message,
                       text);

  fui::ListProps props;
  props.rowProvider = &ReadeckSyncOptionsActivity::provideRow;
  props.rowProviderCtx = this;
  props.count = static_cast<uint16_t>(listCount());
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;
  props.valueInset = 8;
  props.labelText = screen.theme().bodyText;
  props.labelText.maxLines = 2;
  props.subtitleText = screen.theme().smallText;
  props.subtitleText.maxLines = 2;
  syncListViewport(screen, props);
  screen.list(props);
}

void ReadeckSyncOptionsActivity::drawFooter() {
  const auto labels = mappedInput.mapLabels(
      tr(STR_BACK), activeNav().selected == Next ? tr(STR_SELECT) : tr(STR_TOGGLE), tr(STR_DIR_UP), tr(STR_DIR_DOWN));
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
}
