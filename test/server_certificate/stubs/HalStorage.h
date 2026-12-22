#pragma once
#include <cstring>
#include <string>
inline struct TestCard {
  bool present = false, opens = true, shortRead = false;
  std::string text;
} testCard;
struct FsFile {
  size_t size() const { return testCard.text.size(); }
  int read(void* out, size_t length) {
    if (testCard.shortRead) return 1;
    memcpy(out, testCard.text.data(), length);
    return static_cast<int>(length);
  }
  bool close() { return true; }
};
inline struct TestStorage {
  bool exists(const char*) const { return testCard.present; }
  bool openFileForRead(const char*, const char*, FsFile&) const { return testCard.opens; }
} Storage;
