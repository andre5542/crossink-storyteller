#pragma once
// Loads the catalog responses saved by scripts/capture_opds_fixtures.py.
// Each fixture is <name>.body plus <name>.json in fixtures/<catalog>/; only
// the few fields the tests need are read from the JSON, so no JSON library
// is pulled into the test.

#include <OpdsFeedParser.h>
#include <OpenSearchDescParser.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

namespace opds_recorded {

struct Fixture {
  std::string catalog;
  std::string name;
  int status = 0;
  std::string contentType;
  std::string finalUrl;
  std::string body;
};

inline std::string readFile(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// The value of "key": "..." or "key": 123 in the capture script's JSON.
inline std::string jsonField(const std::string& json, const std::string& key) {
  const auto at = json.find("\"" + key + "\":");
  if (at == std::string::npos) return {};
  auto pos = json.find_first_not_of(' ', at + key.size() + 3);
  if (pos == std::string::npos) return {};
  if (json[pos] != '"') {
    const auto end = json.find_first_of(",\n}", pos);
    return json.substr(pos, end - pos);
  }
  std::string value;
  for (++pos; pos < json.size() && json[pos] != '"'; ++pos) {
    if (json[pos] == '\\' && pos + 1 < json.size()) ++pos;
    value += json[pos];
  }
  return value;
}

inline std::vector<Fixture> loadAll() {
  std::vector<Fixture> fixtures;
  const std::filesystem::path root(OPDS_FIXTURE_DIR);
  if (!std::filesystem::exists(root)) return fixtures;
  for (const auto& catalog : std::filesystem::directory_iterator(root)) {
    if (!catalog.is_directory()) continue;
    for (const auto& file : std::filesystem::directory_iterator(catalog.path())) {
      if (file.path().extension() != ".json") continue;
      const auto meta = readFile(file.path());
      Fixture fixture;
      fixture.catalog = catalog.path().filename().string();
      fixture.name = file.path().stem().string();
      fixture.status = std::atoi(jsonField(meta, "status").c_str());
      fixture.contentType = jsonField(meta, "content_type");
      fixture.finalUrl = jsonField(meta, "final_url");
      auto bodyPath = file.path();
      bodyPath.replace_extension(".body");
      fixture.body = readFile(bodyPath);
      fixtures.push_back(std::move(fixture));
    }
  }
  std::sort(fixtures.begin(), fixtures.end(), [](const Fixture& a, const Fixture& b) {
    return a.catalog != b.catalog ? a.catalog < b.catalog : a.name < b.name;
  });
  return fixtures;
}

inline const Fixture* find(const std::vector<Fixture>& all, const std::string& catalog, const std::string& name) {
  for (const auto& fixture : all) {
    if (fixture.catalog == catalog && fixture.name == name) return &fixture;
  }
  return nullptr;
}

inline bool isFeed(const Fixture& fixture) {
  if (fixture.name == "search-description" || fixture.name == "download-start") return false;
  const auto& type = fixture.contentType;
  return fixture.status == 200 &&
         (type.find("atom+xml") != std::string::npos || type.find("opds+json") != std::string::npos ||
          type.find("application/xml") != std::string::npos || type.find("text/xml") != std::string::npos);
}

// A feed run through the browser's parser, written in pieces of `chunk`
// bytes as a TLS read would hand them over.
struct ParsedFeed {
  std::unique_ptr<OpdsEntry[]> entries;
  size_t count = 0;
  OpdsParserError error = OpdsParserError::NONE;
  bool truncated = false;
  std::string searchTemplate;
  std::string searchDescriptionUrl;
  std::string nextPageUrl;
  std::string prevPageUrl;
  int32_t totalResults = -1;
  int32_t startIndex = -1;
};

inline ParsedFeed parseFeed(const std::string& body, size_t chunk = 1460) {
  ParsedFeed result;
  result.entries.reset(new OpdsEntry[MAX_OPDS_FEED_ENTRIES]);
  OpdsFeedParser parser(result.entries.get(), MAX_OPDS_FEED_ENTRIES);
  const auto* bytes = reinterpret_cast<const uint8_t*>(body.data());
  for (size_t at = 0; at < body.size(); at += chunk) {
    const auto length = std::min(chunk, body.size() - at);
    if (parser.write(bytes + at, length) != length) break;
  }
  parser.flush();
  result.error = parser.getErrorReason();
  result.count = parser.getEntryCount();
  result.truncated = parser.wasTruncated();
  result.searchTemplate = parser.getSearchTemplate();
  result.searchDescriptionUrl = parser.getSearchDescriptionUrl();
  result.nextPageUrl = parser.getNextPageUrl();
  result.prevPageUrl = parser.getPrevPageUrl();
  result.totalResults = parser.getTotalResults();
  result.startIndex = parser.getStartIndex();
  return result;
}

inline std::string searchTemplateFromDescription(const std::string& body) {
  OpenSearchDescParser parser;
  parser.write(reinterpret_cast<const uint8_t*>(body.data()), body.size());
  parser.flush();
  return parser.error() ? std::string() : parser.getTemplate();
}

}  // namespace opds_recorded
