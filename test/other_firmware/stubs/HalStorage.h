#pragma once
// SD card as a map of path -> bytes.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <vector>
class HalFile {
 public:
  const std::vector<uint8_t>* data = nullptr;
  size_t offset = 0;
  explicit operator bool() const { return data != nullptr; }
  bool seek(size_t n) {
    offset = n;
    return data && n <= data->size();
  }
  int read(void* dst, size_t size) {
    if (!data || offset >= data->size()) return 0;
    size = std::min(size, data->size() - offset);
    std::memcpy(dst, data->data() + offset, size);
    offset += size;
    return static_cast<int>(size);
  }
  size_t fileSize() const { return data->size(); }
  void close() { data = nullptr; }
};
struct FakeStorage {
  std::map<std::string, std::vector<uint8_t>> files;
  bool openFileForRead(const char*, const char* path, HalFile& file) {
    const auto it = files.find(path);
    file.data = it == files.end() ? nullptr : &it->second;
    file.offset = 0;
    return file.data != nullptr;
  }
};
inline FakeStorage Storage;
