// Saved catalog responses (fixtures/README.md), run through the parsers and
// the error handling the OPDS browser uses.

#include <gtest/gtest.h>

#include "OpdsRecordedFixtures.h"
#include "util/OpdsFeedError.h"

using opds_recorded::Fixture;

namespace {
const std::vector<Fixture>& all() {
  static const auto fixtures = opds_recorded::loadAll();
  return fixtures;
}

const Fixture& fixture(const char* catalog, const char* name) {
  static const Fixture missing;
  const auto* found = opds_recorded::find(all(), catalog, name);
  EXPECT_NE(found, nullptr) << catalog << "/" << name;
  return found ? *found : missing;
}

OpdsFeedError feedError(const Fixture& response) {
  HttpRequestDiagnostics request;
  request.attempted = true;
  request.status = response.status;
  return classifyFeedFailure(request, true);
}
}  // namespace

TEST(OpdsRecordedTest, EverySavedFeedParsesInNetworkSizedPieces) {
  size_t feeds = 0;
  for (const auto& response : all()) {
    if (!opds_recorded::isFeed(response)) continue;
    ++feeds;
    SCOPED_TRACE(response.catalog + "/" + response.name);
    const auto whole = opds_recorded::parseFeed(response.body, response.body.size());
    EXPECT_EQ(whole.error, OpdsParserError::NONE);
    EXPECT_GT(whole.count, 0u);
    // The same answer whatever size the pieces arrive in.
    for (const size_t chunk : {size_t{1460}, size_t{7}}) {
      const auto pieces = opds_recorded::parseFeed(response.body, chunk);
      EXPECT_EQ(pieces.error, whole.error) << "chunk " << chunk;
      ASSERT_EQ(pieces.count, whole.count) << "chunk " << chunk;
      for (size_t i = 0; i < whole.count; ++i) {
        EXPECT_EQ(pieces.entries[i].title, whole.entries[i].title);
        EXPECT_EQ(pieces.entries[i].href, whole.entries[i].href);
      }
    }
  }
  EXPECT_EQ(feeds, 5u);
}

TEST(OpdsRecordedTest, GutenbergOpensItsLists) {
  const auto root = opds_recorded::parseFeed(fixture("gutenberg", "root").body);
  ASSERT_EQ(root.count, 3u);
  EXPECT_EQ(root.entries[0].title, "Popular");
  EXPECT_EQ(root.entries[0].type, OpdsEntryType::NAVIGATION);
  EXPECT_EQ(root.entries[0].href, "/ebooks/search.opds/?sort_order=downloads");
}

TEST(OpdsRecordedTest, GutenbergTurnsPages) {
  const auto page = opds_recorded::parseFeed(fixture("gutenberg", "popular-page-2").body);
  EXPECT_EQ(page.count, 25u);
  EXPECT_EQ(page.nextPageUrl, "/ebooks/search.opds/?sort_order=downloads&start_index=51");
  EXPECT_EQ(page.prevPageUrl, "/ebooks/search.opds/?sort_order=downloads");
}

TEST(OpdsRecordedTest, GutenbergBookPageOffersEpubs) {
  const auto page = opds_recorded::parseFeed(fixture("gutenberg", "book-entry").body);
  ASSERT_EQ(page.count, 2u);
  for (size_t i = 0; i < page.count; ++i) {
    EXPECT_EQ(page.entries[i].type, OpdsEntryType::BOOK);
    EXPECT_EQ(page.entries[i].title, "Pride and Prejudice");
    EXPECT_EQ(page.entries[i].author, "Austen, Jane");
  }
  // Without and with pictures.
  EXPECT_EQ(page.entries[0].href, "https://www.gutenberg.org/ebooks/1342.epub.noimages");
  EXPECT_EQ(page.entries[1].href, "https://www.gutenberg.org/ebooks/1342.epub3.images");
}

TEST(OpdsRecordedTest, GutenbergSendsAnEpub) {
  const auto& download = fixture("gutenberg", "download-start");
  EXPECT_EQ(download.contentType, "application/epub+zip");
  EXPECT_EQ(download.body.substr(0, 2), "PK");
}

TEST(OpdsRecordedTest, StandardEbooksAsksForALogin) {
  EXPECT_EQ(feedError(fixture("standard-ebooks", "root")), OpdsFeedError::Unauthorized);
}

TEST(OpdsRecordedTest, StandardEbooksSearchDescriptionGivesItsAtomSearch) {
  const auto found =
      opds_recorded::searchTemplateFromDescription(fixture("standard-ebooks", "search-description").body);
  EXPECT_EQ(found.rfind("https://standardebooks.org/feeds/atom/all?query={searchTerms}", 0), 0u) << found;
}

TEST(OpdsRecordedTest, GallicaRefusesTheReader) {
  EXPECT_EQ(feedError(fixture("gallica", "root")), OpdsFeedError::Forbidden);
}
