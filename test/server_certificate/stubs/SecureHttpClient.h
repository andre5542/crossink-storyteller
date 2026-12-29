#pragma once
#include <string>
namespace freeink {
struct SecureHttpClient {
  const char* ca = nullptr;
  bool insecure = false;
  void setInsecure() { insecure = true; }
  void setCACert(const char* pem) {
    ca = pem;
    insecure = false;
  }
};
}  // namespace freeink
