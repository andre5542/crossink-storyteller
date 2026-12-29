#pragma once
#include <EpdFont.h>
#include <EpdFontFamily.h>

#include <cstdint>
#include <map>

class GfxRenderer {
 public:
  unsigned bindings = 0;
  void clearFilenameFallbacks() { bindings = 0; }
  bool setFilenameFallback(int, int, const EpdFont* regular, const EpdFont*) {
    if (!regular) return false;
    ++bindings;
    return true;
  }
  // FilenameFontSystem::enableOnDemand() installs a preparation hook; the
  // tests never draw text, so the hook is only stored.
  using FilenameFallbackPreparation = void (*)(GfxRenderer&, int, const char*, uint32_t, EpdFontFamily::Style);
  void setFilenameFallbackPreparation(FilenameFallbackPreparation prepare) { preparation = prepare; }
  const std::map<int, EpdFontFamily>& getFontMap() const { return fontMap; }

  FilenameFallbackPreparation preparation = nullptr;
  std::map<int, EpdFontFamily> fontMap;
};
