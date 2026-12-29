#pragma once

#include <SecureHttpClient.h>

#include <string>

// The trust policy has its own test (test/server_certificate).
namespace ServerCertificate {
enum class Mode : unsigned char { NotApplicable, Unchecked, Checked, Unreadable };
template <typename Client>
Mode apply(Client& http, const std::string&) {
  http.setInsecure();
  return Mode::NotApplicable;
}
}  // namespace ServerCertificate
