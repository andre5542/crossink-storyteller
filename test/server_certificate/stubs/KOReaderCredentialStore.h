#pragma once
#include <string>
inline struct TestCredentialStore {
  std::string baseUrl = "https://storyteller.local:8443";
  std::string getBaseUrl() const { return baseUrl; }
} KOREADER_STORE;
