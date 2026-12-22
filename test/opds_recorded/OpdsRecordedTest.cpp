// Every saved catalog response, run through the parsers the browser uses.
// Catalog-specific expectations live in their own files next to this one.

#include <gtest/gtest.h>

#include "OpdsRecordedFixtures.h"

using opds_recorded::Fixture;

TEST(OpdsRecordedTest, EverySavedFeedParsesInNetworkSizedPieces) {
  const auto all = opds_recorded::loadAll();
  size_t feeds = 0;
  for (const auto& fixture : all) {
    if (!opds_recorded::isFeed(fixture)) continue;
    ++feeds;
    SCOPED_TRACE(fixture.catalog + "/" + fixture.name);
    const auto whole = opds_recorded::parseFeed(fixture.body, fixture.body.size() ? fixture.body.size() : 1);
    EXPECT_EQ(whole.error, OpdsParserError::NONE);
    EXPECT_GT(whole.count, 0u);
    // The same answer whatever size the pieces arrive in.
    for (const size_t chunk : {size_t{1460}, size_t{7}}) {
      const auto pieces = opds_recorded::parseFeed(fixture.body, chunk);
      EXPECT_EQ(pieces.error, whole.error) << "chunk " << chunk;
      ASSERT_EQ(pieces.count, whole.count) << "chunk " << chunk;
      for (size_t i = 0; i < whole.count; ++i) {
        EXPECT_EQ(pieces.entries[i].title, whole.entries[i].title);
        EXPECT_EQ(pieces.entries[i].href, whole.entries[i].href);
      }
    }
  }
  if (feeds == 0) GTEST_SKIP() << "no saved catalog responses yet";
}

TEST(OpdsRecordedTest, EverySavedSearchDescriptionGivesATemplate) {
  const auto all = opds_recorded::loadAll();
  size_t found = 0;
  for (const auto& fixture : all) {
    if (fixture.name != "search-description" || fixture.status != 200) continue;
    ++found;
    SCOPED_TRACE(fixture.catalog);
    const auto searchTemplate = opds_recorded::searchTemplateFromDescription(fixture.body);
    EXPECT_NE(searchTemplate.find("{searchTerms}"), std::string::npos) << searchTemplate;
  }
  if (found == 0) GTEST_SKIP() << "no saved search descriptions yet";
}
