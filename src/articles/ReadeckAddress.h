#pragma once

#include <string>
#include <string_view>

#include "network/HttpRedirectPolicy.h"

namespace readeck {

inline constexpr char DEFAULT_PORT[] = ":8000";

// Readeck's likely address when it runs on the same machine as Storyteller:
// that host with Readeck's port, whatever port, path or scheme Storyteller has.
// Empty when `storytellerUrl` is not an address.
inline std::string addressBeside(const std::string_view storytellerUrl) {
  HttpRedirectPolicy::Url storyteller;
  if (!HttpRedirectPolicy::parseUrl(storytellerUrl, storyteller)) return {};
  // A "name:password@" in front of the host is Storyteller's, not Readeck's.
  const std::string host = storyteller.host.substr(storyteller.host.rfind('@') + 1);
  return host.empty() ? std::string{} : "http://" + host + DEFAULT_PORT;
}

}  // namespace readeck
