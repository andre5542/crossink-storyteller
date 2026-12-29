#pragma once
#include <cstdint>
#include <string>
inline struct TestTls {
  bool answers = false;
  std::string host;
  uint16_t port = 0;
  bool insecure = false;
} testTls;
namespace freeink {
struct SecureClient {
  void setInsecure() { testTls.insecure = true; }
  void setTimeout(uint32_t) {}
  int connect(const char* host, uint16_t port) {
    testTls.host = host;
    testTls.port = port;
    return testTls.answers ? 1 : 0;
  }
  void stop() {}
};
}  // namespace freeink
