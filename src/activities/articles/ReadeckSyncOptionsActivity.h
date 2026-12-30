#pragma once

#include <I18n.h>

#include <string>
#include <vector>

#include "activities/UiListActivity.h"
#include "articles/ArticleSync.h"

// What Sync does in Home > Articles: which tags download by themselves and
// whether articles archived in Readeck leave the reader. Shown once after
// signing in or on the first Sync, and by holding Select on Sync. Choices are
// saved on the way out, whichever way that is; the result is not cancelled
// when the first row, `next`, was chosen.
class ReadeckSyncOptionsActivity final : public UiListActivity {
 public:
  ReadeckSyncOptionsActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, std::vector<std::string> tags,
                             StrId next);

  void onEnter() override;

 private:
  enum Row : int { Next, RemoveArchived, FirstTag };
  struct Tag {
    std::string name, label;
    bool on = false;
  };

  std::vector<Tag> tags;
  bool removeArchived = false;
  const StrId next;

  static void provideRow(void* user, uint16_t index, freeink::ui::ListItem& item);
  int listCount() const override { return static_cast<int>(tags.size()) + FirstTag; }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  void onBackButton() override { leave(true); }
  void drawFooter() override;
  void leave(bool cancelled);
};
