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
  std::vector<uint8_t>* data = nullptr;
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
  size_t write(const uint8_t* src, size_t size) {
    data->insert(data->end(), src, src + size);
    return size;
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
  bool openFileForWrite(const char*, const char* path, HalFile& file) {
    file.data = &files[path];
    file.data->clear();
    file.offset = 0;
    return true;
  }
  bool readFileToString(const char*, const char* path, size_t limit, std::string& out) {
    const auto it = files.find(path);
    if (it == files.end() || it->second.size() > limit) return false;
    out.assign(it->second.begin(), it->second.end());
    return true;
  }
  // A folder exists while something is in it.
  bool exists(const char* path) const {
    const std::string folder = std::string(path) + "/";
    const auto it = files.lower_bound(folder);
    return files.count(path) || (it != files.end() && it->first.compare(0, folder.size(), folder) == 0);
  }
  bool remove(const char* path) { return files.erase(path) != 0; }
  bool rename(const char* from, const char* to) {
    if (!files.count(from) || files.count(to)) return false;
    files[to] = std::move(files[from]);
    files.erase(from);
    return true;
  }
  bool ensureDirectoryExists(const char*) { return true; }
  bool removeDir(const char* path) {
    const std::string folder = std::string(path) + "/";
    for (auto it = files.begin(); it != files.end();)
      it = it->first.compare(0, folder.size(), folder) == 0 ? files.erase(it) : std::next(it);
    return true;
  }
};
inline FakeStorage Storage;
