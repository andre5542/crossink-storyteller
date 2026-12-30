#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "clippings/ClippingQuoteLocator.h"

namespace {
using Result = ClippingQuoteLocator::Result;
using Place = ClippingQuoteLocator::Place;

// A chapter as the reader lays it out: words with their place in the source.
class Chapter {
 public:
  // Words apart by a space, `perPage` to a page.
  Chapter& text(const std::string& words, const uint16_t perPage = 1000) {
    size_t from = 0;
    while (from < words.size()) {
      size_t to = words.find(' ', from);
      if (to == std::string::npos) to = words.size();
      piece(words.substr(from, to - from));
      ++offset;
      if (++onPage == perPage) nextPage();
      from = to + 1;
    }
    return *this;
  }
  // A piece of a word: nothing stands between it and the next one.
  Chapter& piece(const std::string& word, const bool hyphen = false, const bool newLine = false) {
    uint32_t characters = 0;
    for (const char c : word) characters += (c & 0xC0) != 0x80;
    entries.push_back({hyphen ? word + "-" : word, hyphen, newLine, offset, offset + characters, page});
    offset += characters;
    return *this;
  }
  Chapter& gap() {
    ++offset;
    return *this;
  }
  Chapter& nextPage() {
    ++page;
    onPage = 0;
    return *this;
  }
  Result find(const std::string& quote, Place& place, const float position = -1.0f) const {
    ClippingQuoteLocator locator(
        quote, position < 0 ? ClippingQuoteLocator::UNKNOWN_POSITION : static_cast<uint32_t>(position * offset),
        offset);
    for (const auto& e : entries) locator.addWord(e.word, e.hyphen, e.newLine, e.start, e.end, e.page);
    return locator.finish(place);
  }
  std::string marked(const Place& place) const {
    std::string out;
    for (const auto& e : entries)
      if (e.start < place.end && e.end > place.start) out += (out.empty() ? "" : "|") + e.word;
    return out;
  }

 private:
  struct Entry {
    std::string word;
    bool hyphen;
    bool newLine;
    uint32_t start;
    uint32_t end;
    uint16_t page;
  };
  std::vector<Entry> entries;
  uint32_t offset = 0;
  uint16_t page = 0;
  uint16_t onPage = 0;
};

const std::string FILLER = "the quiet river ran past the old mill and the children watched the boats drift by ";

std::string repeat(const int times) {
  std::string out;
  for (int i = 0; i < times; ++i) out += FILLER;
  return out;
}

TEST(ClippingQuoteLocator, FindsAPassageFarIntoTheChapter) {
  const Chapter chapter = Chapter().text(repeat(40) + "Nobody had seen the lantern since March. " + repeat(5), 40);
  Place place;
  ASSERT_EQ(chapter.find("Nobody had seen the lantern", place), Result::Found);
  EXPECT_EQ(chapter.marked(place), "Nobody|had|seen|the|lantern");
  EXPECT_EQ(place.firstPage, 16);
  EXPECT_EQ(place.lastPage, 16);
}

TEST(ClippingQuoteLocator, FollowsAPassageOverPageBreaks) {
  const Chapter chapter = Chapter().text("one two three four five six seven eight nine ten", 3);
  Place place;
  ASSERT_EQ(chapter.find("three four five six seven", place), Result::Found);
  EXPECT_EQ(chapter.marked(place), "three|four|five|six|seven");
  EXPECT_EQ(place.firstPage, 0);
  EXPECT_EQ(place.lastPage, 2);
}

TEST(ClippingQuoteLocator, IgnoresHowTheOtherDeviceWritesSpaces) {
  Chapter chapter;
  chapter.text("It ended there.").piece("Then", false, true).gap().text("came spring at last");
  Place place;
  for (const char* quote : {"ended there.\nThen came", "ended there.Then came",
                            "ended\xC2\xA0there. \xE2\x80\x83Then  came", "  ended there. Then came\n"}) {
    ASSERT_EQ(chapter.find(quote, place), Result::Found) << quote;
    EXPECT_EQ(chapter.marked(place), "ended|there.|Then|came") << quote;
  }
}

TEST(ClippingQuoteLocator, JoinsWordsTheLayoutBroke) {
  Chapter chapter;
  chapter.text("a most").piece("extra", true).nextPage().piece("ordinary", false, true).gap();
  chapter.piece("fo").piece("cus").gap().text("day");
  Place place;
  ASSERT_EQ(chapter.find("extraordinary focus", place), Result::Found);
  EXPECT_EQ(chapter.marked(place), "extra-|ordinary|fo|cus");
  EXPECT_EQ(place.firstPage, 0);
  EXPECT_EQ(place.lastPage, 1);
  // Not words of their own.
  EXPECT_EQ(chapter.find("ordinary", place), Result::Missing);
  EXPECT_EQ(chapter.find("extra", place), Result::Missing);
  EXPECT_EQ(chapter.find("fo", place), Result::Missing);
}

TEST(ClippingQuoteLocator, LeavesPunctuationOutsideTheSelectionToTheWord) {
  const Chapter chapter = Chapter().text("she said \xE2\x80\x9CHello, world.\xE2\x80\x9D and left\xE2\x80\x94quickly");
  Place place;
  ASSERT_EQ(chapter.find("Hello, world", place), Result::Found);
  EXPECT_EQ(chapter.marked(place), "\xE2\x80\x9CHello,|world.\xE2\x80\x9D");
  EXPECT_EQ(chapter.find("quickly", place), Result::Found);
}

TEST(ClippingQuoteLocator, ShortTextMustBeWholeWords) {
  const Chapter chapter = Chapter().text("the other then he went");
  Place place;
  ASSERT_EQ(chapter.find("he", place), Result::Found);
  EXPECT_EQ(chapter.marked(place), "he");
  EXPECT_EQ(chapter.find("the", place), Result::Found);
  EXPECT_EQ(chapter.find("oth", place), Result::Missing);
}

TEST(ClippingQuoteLocator, LongTextMayStartInsideAWord) {
  const Chapter chapter = Chapter().text("they were wandering through the marketplace at noon");
  Place place;
  ASSERT_EQ(chapter.find("andering through the market", place), Result::Found);
  EXPECT_EQ(chapter.marked(place), "wandering|through|the|marketplace");
}

TEST(ClippingQuoteLocator, FindsAccentsWrittenAsTwoCharacters) {
  const Chapter chapter = Chapter().text("un \xC3\xA9t\xC3\xA9 sans fin");
  Place place;
  EXPECT_EQ(chapter.find("e\xCC\x81te\xCC\x81 sans", place), Result::Found);
}

TEST(ClippingQuoteLocator, DoesNotGuessBetweenRepeats) {
  const Chapter chapter = Chapter().text(repeat(3));
  Place place;
  EXPECT_EQ(chapter.find("the old mill", place), Result::Repeated);
  // Many repeats, and overlapping ones.
  EXPECT_EQ(Chapter().text(repeat(30)).find("the old mill", place), Result::Repeated);
  EXPECT_EQ(Chapter().text("ha ha ha").find("ha ha", place), Result::Repeated);
  EXPECT_EQ(Chapter().text("a a a a a a a a a a a a a a a a a a a a a").find("a a a a a a a a a a", place),
            Result::Repeated);
}

TEST(ClippingQuoteLocator, ThePositionSettlesRepeatsOnlyWhenItIsClear) {
  // The passage stands at a quarter and at three quarters of the chapter.
  const std::string passage = "Nobody answered the door. ";
  const Chapter chapter = Chapter().text(repeat(10) + passage + repeat(20) + passage + repeat(10), 50);
  Place first, second;
  ASSERT_EQ(chapter.find(passage, first, 0.25f), Result::Found);
  ASSERT_EQ(chapter.find(passage, second, 0.745f), Result::Found);
  EXPECT_LT(first.firstPage, second.firstPage);
  Place none;
  EXPECT_EQ(chapter.find(passage, none, 0.5f), Result::Repeated);
  EXPECT_EQ(chapter.find(passage, none, 0.3f), Result::Repeated);
  // One of many.
  Chapter many;
  for (int i = 0; i < 30; ++i) many.text(repeat(5) + passage, 50);
  ASSERT_EQ(many.find(passage, first, 0.5f), Result::Found);
  EXPECT_EQ(many.marked(first), "Nobody|answered|the|door.");
  EXPECT_EQ(many.find(passage, none), Result::Repeated);
  // Two copies too close to each other for the position to tell.
  const Chapter close = Chapter().text(repeat(40) + passage + passage + repeat(40));
  EXPECT_EQ(close.find(passage, none, 0.5f), Result::Repeated);
}

TEST(ClippingQuoteLocator, SaysWhenTheTextIsNotThere) {
  const Chapter chapter = Chapter().text(repeat(3));
  Place place;
  EXPECT_EQ(chapter.find("the quiet river ran backwards", place), Result::Missing);
  EXPECT_EQ(chapter.find("", place), Result::Missing);
  EXPECT_EQ(chapter.find(" \n ", place), Result::Missing);
  EXPECT_EQ(Chapter().find("anything", place), Result::Missing);
}
}  // namespace
