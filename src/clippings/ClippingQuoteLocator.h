#pragma once

#include <Utf8.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <utility>

// Finds where a highlight made on another device stands in a chapter. Such a
// highlight arrives as its text and, at best, how far into the chapter it is.
//
// The caller reads the chapter once, in order, and hands over every word with
// its source range. Only the text looked for and a few open matches are kept,
// never the pages, so a passage may cross any number of them.
//
// Spaces are ignored on both sides: devices disagree on what they put between
// paragraphs, and the reader's layout drops spaces at line ends.
class ClippingQuoteLocator {
 public:
  struct Place {
    uint32_t start = 0;
    uint32_t end = 0;
    uint16_t firstPage = 0;
    uint16_t lastPage = 0;
  };
  enum class Result : uint8_t { Found, Missing, Repeated };
  // No idea where in the chapter the highlight is.
  static constexpr float UNKNOWN_POSITION = -1.0f;

  ClippingQuoteLocator() = default;
  explicit ClippingQuoteLocator(std::string quote) : text(utf8ComposeNfc(quote)) {
    size_t kept = 0;
    for (size_t i = 0; i < text.size();) {
      const Character c = characterAt(text, i);
      if (!c.ignored) {
        std::memmove(text.data() + kept, text.data() + i, c.bytes);
        kept += c.bytes;
      }
      i += c.bytes;
    }
    text.resize(kept);
  }

  // `insertedHyphen`: the layout broke the word here, and `word` ends with a
  // hyphen that is not in the book. `newLine`: first word of a line.
  void addWord(std::string_view word, const bool insertedHyphen, const bool newLine, const uint32_t start,
               const uint32_t end, const uint16_t page) {
    if (text.empty() || start >= end) return;
    if (insertedHyphen && !word.empty() && word.back() == '-') word.remove_suffix(1);
    // One word can be drawn as several pieces; those have no gap between them.
    if (start != chapterEnd || (newLine && !previousBroken)) previousJoins = false;
    previousBroken = insertedHyphen;
    chapterEnd = std::max(chapterEnd, end);
    for (size_t i = 0; i < word.size();) {
      const Character c = characterAt(word, i);
      if (!c.ignored)
        addCharacter(word.substr(i, c.bytes), c.joins, start, end, page);
      else if (c.space)
        previousJoins = false;
      i += c.bytes;
    }
  }

  // `position`: where the other device says the highlight starts, 0 to 1. Only
  // used to choose between repeats of the same text, and only when it is clear.
  Result finish(const float position, Place& place) {
    closeEnded(false);
    if (tooMany) return Result::Repeated;
    if (placeCount == 0) return Result::Missing;
    if (placeCount == 1) {
      place = places[0];
      return Result::Found;
    }
    if (position < 0.0f || chapterEnd == 0) return Result::Repeated;
    float nearest = 2.0f, second = 2.0f;
    size_t best = 0;
    for (size_t i = 0; i < placeCount; ++i) {
      const float offset = static_cast<float>(places[i].start) / static_cast<float>(chapterEnd) - position;
      const float distance = offset < 0.0f ? -offset : offset;
      if (distance < nearest) {
        second = nearest;
        nearest = distance;
        best = i;
      } else if (distance < second) {
        second = distance;
      }
    }
    if (nearest > NEAR || second - nearest < CLEARLY_NEARER) return Result::Repeated;
    place = places[best];
    return Result::Found;
  }

  size_t textBytes() const { return text.size(); }

 private:
  // The devices count a chapter's characters slightly differently.
  static constexpr float NEAR = 0.01f;
  static constexpr float CLEARLY_NEARER = 0.02f;
  // A short text must be whole words ("he" is not in "the"). A long one may
  // start or stop inside a word, as a selection by finger can.
  static constexpr size_t WHOLE_WORDS_BELOW = 16;

  struct Character {
    uint8_t bytes = 1;
    bool ignored = false;
    bool space = false;
    bool joins = false;  // part of a word: no word starts or ends beside it
  };
  struct Open {
    uint32_t start = 0;
    uint32_t end = 0;
    uint16_t matched = 0;
    uint16_t firstPage = 0;
    uint16_t lastPage = 0;
  };

  std::string text;
  std::array<Open, 8> open;
  std::array<Place, 8> places;
  uint8_t openCount = 0;
  uint8_t placeCount = 0;
  bool tooMany = false;
  bool previousJoins = false;
  bool previousBroken = false;
  uint32_t chapterEnd = 0;

  static Character characterAt(const std::string_view source, const size_t index) {
    const auto byte = [&](const size_t offset) {
      return index + offset < source.size() ? static_cast<uint8_t>(source[index + offset]) : 0U;
    };
    const uint8_t lead = byte(0);
    Character c;
    if (lead < 0x80) {
      c.space = c.ignored = lead <= ' ';
      c.joins = (lead >= '0' && lead <= '9') || ((lead | 0x20) >= 'a' && (lead | 0x20) <= 'z');
      return c;
    }
    c.bytes = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
    c.bytes = static_cast<uint8_t>(std::min<size_t>(c.bytes, source.size() - index));
    uint32_t cp = lead;
    if (c.bytes == 2) cp = (lead & 0x1FU) << 6 | (byte(1) & 0x3FU);
    if (c.bytes == 3) cp = (lead & 0x0FU) << 12 | (byte(1) & 0x3FU) << 6 | (byte(2) & 0x3FU);
    if (c.bytes == 4) cp = 0x10000U;
    c.space = cp == 0xA0 || cp == 0x3000 || (cp >= 0x2000 && cp <= 0x200A) || cp == 0x2028 || cp == 0x2029 ||
              cp == 0x202F || cp == 0x205F;
    c.ignored = c.space || cp == 0xAD || cp == 0xFEFF || cp == 0x2060 || (cp >= 0x200B && cp <= 0x200F);
    // Punctuation, and scripts written without spaces between words, do not join.
    c.joins = cp >= 0xC0 && !(cp >= 0x0E00 && cp <= 0x0EFF) && !(cp >= 0x2000 && cp <= 0x2BFF) && cp < 0x2E80;
    return c;
  }

  // A match that has all its text still needs to stop at the end of a word.
  void closeEnded(const bool joins) {
    size_t kept = 0;
    for (size_t i = 0; i < openCount; ++i) {
      const Open match = open[i];
      if (match.matched < text.size()) {
        open[kept++] = match;
        continue;
      }
      if (joins && previousJoins && text.size() < WHOLE_WORDS_BELOW) continue;
      if (placeCount > 0 && places[placeCount - 1].start == match.start && places[placeCount - 1].end == match.end)
        continue;
      if (placeCount == places.size()) {
        tooMany = true;
        continue;
      }
      places[placeCount++] = {match.start, match.end, match.firstPage, match.lastPage};
    }
    openCount = static_cast<uint8_t>(kept);
  }

  void addCharacter(const std::string_view character, const bool joins, const uint32_t start, const uint32_t end,
                    const uint16_t page) {
    closeEnded(joins);
    if (character.size() <= text.size() && text.compare(0, character.size(), character) == 0 &&
        (!joins || !previousJoins || text.size() >= WHOLE_WORDS_BELOW)) {
      if (openCount == open.size())
        tooMany = true;
      else
        open[openCount++] = {start, end, 0, page, page};
    }
    size_t kept = 0;
    for (size_t i = 0; i < openCount; ++i) {
      Open match = open[i];
      if (text.compare(match.matched, character.size(), character) != 0) continue;
      match.matched = static_cast<uint16_t>(match.matched + character.size());
      match.end = std::max(match.end, end);
      match.lastPage = page;
      open[kept++] = match;
    }
    openCount = static_cast<uint8_t>(kept);
    previousJoins = joins;
  }
};

// One read-through of a chapter for a few highlights at a time.
struct ClippingQuoteSearch {
  static constexpr size_t MAX_QUOTES = 8;
  struct Item {
    uint16_t clippingIndex = 0;
    float position = ClippingQuoteLocator::UNKNOWN_POSITION;
    ClippingQuoteLocator locator;
  };
  std::array<Item, MAX_QUOTES> items;
  uint8_t count = 0;
  int spineIndex = -1;
  uint32_t layoutSignature = 0;
  uint16_t pageCount = 0;
  uint16_t nextPage = 0;
  size_t clippingCount = 0;
};
