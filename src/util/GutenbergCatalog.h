#pragma once
#include <OpdsParser.h>

#include <string>
#include <utility>

#include "network/HttpRedirectPolicy.h"

// Project Gutenberg's OPDS feeds need two corrections. Both are checked
// against its saved answers (test/opds_recorded/fixtures/gutenberg).
namespace GutenbergCatalog {
// Every feed links this search description, which the site answers with 404.
inline constexpr char DEAD_SEARCH_DESCRIPTION[] = "https://www.gutenberg.org/catalog/osd-books.xml";
// The search that description would name: the address the site's own feeds use.
inline constexpr char SEARCH_TEMPLATE[] = "https://www.gutenberg.org/ebooks/search.opds/?query={searchTerms}";

inline bool isGutenberg(const std::string& url) {
  HttpRedirectPolicy::Url parsed;
  return HttpRedirectPolicy::parseUrl(url, parsed) &&
         HttpRedirectPolicy::equalsIgnoreCase(parsed.host, "www.gutenberg.org");
}

// "Latest" starts with rows for Gutenberg's Facebook, Bluesky and Mastodon
// pages, marked as catalog sections. Drops the rows of a Gutenberg feed that
// lead to another site, in place, and returns how many rows are left.
inline size_t dropOtherSites(OpdsEntry* entries, const size_t count, const std::string& feedUrl) {
  if (!isGutenberg(feedUrl)) return count;
  size_t kept = 0;
  for (size_t i = 0; i < count; ++i) {
    const bool absolute = entries[i].href.find("://") != std::string::npos;
    if (entries[i].type == OpdsEntryType::NAVIGATION && absolute && !isGutenberg(entries[i].href)) continue;
    if (kept != i) entries[kept] = std::move(entries[i]);
    ++kept;
  }
  return kept;
}
}  // namespace GutenbergCatalog
