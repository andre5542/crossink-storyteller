#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "activities/UiListActivity.h"
#include "articles/Articles.h"

// Home > Articles: the articles downloaded from Readeck, newest first, apart
// from the books. Select opens one, holding Select archives it, and the first
// row fetches more (or signs in to Readeck).
class ArticlesActivity final : public UiListActivity {
 public:
  // `selectPath`: the article to land on, for example the one just closed.
  ArticlesActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, std::string selectPath = {})
      : UiListActivity("Articles", renderer, mappedInput), selectPath(std::move(selectPath)) {}

  void onEnter() override;
  void loop() override;

 private:
  static constexpr int8_t PROGRESS_UNREAD = -1;
  static constexpr int8_t PROGRESS_UNKNOWN = -2;  // not looked up yet
  struct Row {
    std::string path;
    std::string title;
    int8_t progress = PROGRESS_UNKNOWN;
  };

  std::string selectPath;
  std::vector<Row> rows;
  articles::Setup setup = articles::Setup::NoPlugin;
  std::string headLabel, headNote;  // the first row
  char progressText[8]{};
  bool holdHandled = false;

  void reload();
  void askToArchive(int index, bool ignoreConfirmRelease);

  int listCount() const override { return static_cast<int>(rows.size()) + 1; }
  static void provideRow(void* user, uint16_t index, freeink::ui::ListItem& item);
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  void onRowLongPress(int index) override { askToArchive(index, false); }
  bool handleButtons() override;
  void onBackButton() override;
  void drawFooter() override;
};
