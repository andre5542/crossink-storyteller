#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "HomeCoverCache.h"
#include "RecentBooksStore.h"
#include "UiAppHost.h"
#include "components/bars/tab-bar.h"
#include "components/media/book-card.h"
#include "components/media/cover-grid.h"

class CoverGridHomeUi final : public UiAppHost<16, 1> {
 public:
  using UiScreen = UiAppHost<16, 1>::Screen;
  static constexpr int THUMB_HEIGHT = 400;
  static constexpr int GRID_COLUMNS = 3;
  static constexpr int GRID_ROWS = 2;
  static constexpr int MAX_BOOKS = 1 + GRID_COLUMNS * GRID_ROWS;
  static_assert(MAX_BOOKS <= HomeCoverCache::MAX_COVERS);
  // The icon row, left to right. Articles and Plugins are there only when used.
  enum class Tab : uint8_t { Files, Library, Articles, Plugins, Transfer, Settings, Count };
  static constexpr bool hasTab(const Tab tab, const bool articles, const bool plugins) {
    return tab == Tab::Articles ? articles : tab == Tab::Plugins ? plugins : tab != Tab::Count;
  }
  static constexpr int tabCount(const bool articles, const bool plugins) { return 4 + articles + plugins; }
  // Position of `tab` in the row, or -1 when it is not there.
  static constexpr int tabIndex(const Tab tab, const bool articles, const bool plugins) {
    if (!hasTab(tab, articles, plugins)) return -1;
    int index = 0;
    for (uint8_t i = 0; i < static_cast<uint8_t>(tab); ++i) index += hasTab(static_cast<Tab>(i), articles, plugins);
    return index;
  }
  static constexpr Tab tabAt(const int index, const bool articles, const bool plugins) {
    uint8_t tab = 0;
    while (tab < static_cast<uint8_t>(Tab::Count) && tabIndex(static_cast<Tab>(tab), articles, plugins) != index) ++tab;
    return static_cast<Tab>(tab);
  }
  explicit CoverGridHomeUi(GfxRenderer& renderer);
  void begin(const std::vector<RecentBook>& books, bool hasArticles, bool hasPlugins, bool hasContinueReading,
             float featuredProgress);
  void refreshCoverPaths();
  void setSelection(int selection) { selected = selection; }
  int selectedAction(const MappedInputManager& input);
  void cancelTouch();
  // Exact generation size for a slot, recorded during draw. Rescaling a
  // dithered 1-bit image aliases badly.
  int thumbWidthFor(size_t index) const;
  int thumbHeightFor(size_t index) const;
  bool takeThumbHeightsChanged();

 private:
  static void screenFn(UiScreen& screen, void* user);
  static void onAction(const freeink::ui::ActionEvent& event, void* user);
  void draw(UiScreen& screen);
  void drawHeaderBand();
  void drawEmpty(UiScreen& screen);
  void drawCurrent(UiScreen& screen, freeink::ui::Rect rect, int coverRowHeight);
  void drawGrid(UiScreen& screen);
  freeink::ui::Rect layoutGrid(freeink::ui::Rect rect);
  void drawTabs(UiScreen& screen, freeink::ui::Rect rect);
  bool paintFramedCover(freeink::ui::DrawTarget& target, freeink::ui::Rect rect, size_t index);
  void refreshCoverPath(size_t index);
  void noteThumbSize(size_t index, int slotWidth, int slotHeight);

  HomeCoverCache coverCache;
  GfxRenderer& renderer;
  const std::vector<RecentBook>* books = nullptr;
  std::array<std::string, MAX_BOOKS> coverPaths;
  std::array<int, MAX_BOOKS> thumbWidths{};
  std::array<int, MAX_BOOKS> thumbHeights{};
  bool thumbHeightsChanged = false;
  int selected = 0;
  int pending = -1;
  int progress = -1;
  bool hasArticles = false;
  bool hasPlugins = false;
  char progressText[12]{};
  // Component styles and interaction tables stay off the render task's stack.
  freeink::ui::BookCardProps card;
  freeink::ui::CoverGridProps grid;
  freeink::ui::Rect gridBounds{};
  freeink::ui::TabBarProps tabs;
  std::array<freeink::ui::TabItem, static_cast<size_t>(Tab::Count)> tabItems;
};
