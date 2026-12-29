#include "OtherFirmwareCatalog.h"

#include <HalStorage.h>
#include <Logging.h>
#include <Memory.h>
#include <ReleaseJsonParser.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace other_firmware {

namespace {
#if defined(CONFIG_IDF_TARGET_ESP32C3) || defined(SIMULATOR)
constexpr CatalogEntry kEntries[] = {
    {"eenk", StrId::STR_OTHER_FIRMWARE_EENK, StrId::STR_OTHER_FIRMWARE_EENK_NOTE, "t0mg/eenk", "x3x4-firmware.bin",
     "/firmware/eenk.bin", "/firmware/eenk.txt", 3471584},
    {"CrossPet", StrId::STR_OTHER_FIRMWARE_CROSSPET, StrId::STR_OTHER_FIRMWARE_SHARED_NOTE, "trilwu/crosspet",
     "firmware.bin", "/firmware/crosspet.bin", "/firmware/crosspet.txt", 5292128},
    {"Typewriter", StrId::STR_OTHER_FIRMWARE_TYPEWRITER, StrId::STR_OTHER_FIRMWARE_TYPEWRITER_NOTE,
     "smalltomatowater-boop/crosspoint-reader-x3", "firmware.bin", "/firmware/typewriter.bin",
     "/firmware/typewriter.txt", 5891904},
};
#endif

constexpr char kFolder[] = "/firmware";
constexpr int kCheckAttempts = 3;
constexpr size_t kMinImageBytes = 64 * 1024;
// Room kept for the return shim (about 800 bytes plus padding): without it the
// other firmware would have no way back to CrossInk.
constexpr size_t kShimRoom = 4096;
constexpr size_t kMaxStampBytes = 128;

// The asset name the parser looks for. ReleaseJsonParser takes a plain function
// without a context, and only one release is read at a time.
const char* wantedAsset = "";

std::string releaseUrl(const CatalogEntry& entry) {
  const char* base = "https://api.github.com";
#ifdef SIMULATOR
  // Lets the simulator tests serve their own releases.
  if (const char* sim = std::getenv("CROSSINK_SIM_GITHUB_API")) base = sim;
#endif
  return std::string(base) + "/repos/" + entry.repo + "/releases/latest";
}

// Only a file from the project's own releases.
bool isReleaseAssetUrl(const CatalogEntry& entry, const char* url) {
#ifdef SIMULATOR
  if (std::getenv("CROSSINK_SIM_GITHUB_API")) return url[0] != '\0';
#endif
  const std::string prefix = std::string("https://github.com/") + entry.repo + "/releases/download/";
  return std::strncmp(url, prefix.c_str(), prefix.size()) == 0;
}

bool readStamp(const CatalogEntry& entry, char* tag, size_t tagSize, char* sha256, size_t shaSize) {
  if (!Storage.exists(entry.stampPath)) return false;
  std::string text;
  return Storage.readFileToString("OTHERFW", entry.stampPath, kMaxStampBytes, text) &&
         parseStamp(text.data(), text.size(), tag, tagSize, sha256, shaSize);
}

void writeStamp(const CatalogEntry& entry, const Release& release) {
  HalFile file;
  char text[kMaxStampBytes];
  const int len = snprintf(text, sizeof(text), "%s\n%s\n", release.tag, release.sha256);
  bool ok = Storage.openFileForWrite("OTHERFW", entry.stampPath, file) && file;
  if (ok) {
    ok = file.write(reinterpret_cast<const uint8_t*>(text), len) == static_cast<size_t>(len);
    file.close();
  }
  if (!ok) {
    // The firmware file itself is complete; only its version label is lost.
    LOG_ERR("OTHERFW", "Could not write %s", entry.stampPath);
    Storage.remove(entry.stampPath);
  }
}

struct Check {
  const Release* release;
  firmware_flash::Result result = firmware_flash::Result::OK;
};

bool verifyStaged(const std::string& path, void* context) {
  auto* check = static_cast<Check*>(context);
  check->result = verifyDownload(path.c_str(), check->release->sha256);
  if (check->result != firmware_flash::Result::OK)
    LOG_ERR("OTHERFW", "Download refused: %s", firmware_flash::resultName(check->result));
  return check->result == firmware_flash::Result::OK;
}

bool waitCancelled(const CancelCheck& cancelled, const uint32_t ms) {
  for (uint32_t waited = 0; waited < ms; waited += 50) {
    if (cancelled && cancelled()) return true;
    delay(50);
  }
  return false;
}
}  // namespace

#if defined(CONFIG_IDF_TARGET_ESP32C3) || defined(SIMULATOR)
const CatalogEntry* const kCatalog = kEntries;
const uint8_t kCatalogSize = sizeof(kEntries) / sizeof(kEntries[0]);
#else
const CatalogEntry* const kCatalog = nullptr;
const uint8_t kCatalogSize = 0;
#endif

void readEntryStatus(const CatalogEntry& entry, const AppInfo& spare, EntryStatus& out) {
  out = EntryStatus{};
  out.bytes = entry.typicalBytes;
  HalFile file;
  if (!Storage.exists(entry.path) || !Storage.openFileForRead("OTHERFW", entry.path, file) || !file) return;
  out.bytes = file.fileSize();
  file.close();
  AppInfo info;
  const bool readable = readFileInfo(entry.path, info);
  out.state = readable && spare.sameBuild(info) ? EntryState::Installed : EntryState::OnCard;
  char sha256[65];
  if (!readStamp(entry, out.version, sizeof(out.version), sha256, sizeof(sha256))) out.version[0] = '\0';
}

DownloadResult checkRelease(const CatalogEntry& entry, Release& out, const CancelCheck& cancelled) {
  out = Release{};
  const std::string url = releaseUrl(entry);
  wantedAsset = entry.asset;
  for (int attempt = 1; attempt <= kCheckAttempts; ++attempt) {
    // About 2 KB of fixed buffers, freed before the download starts.
    auto parser =
        makeUniqueNoThrow<ReleaseJsonParser>([](const char* name) { return std::strcmp(name, wantedAsset) == 0; });
    if (!parser) {
      LOG_ERR("OTHERFW", "OOM: release parser");
      return DownloadResult::Memory;
    }
    // The default transport checks GitHub's certificate. That matters here: this
    // answer carries the SHA-256 the downloaded file is held to.
    HttpDownloader::DownloadOptions options;
    options.shouldCancel = cancelled;
    const auto result = HttpDownloader::streamUrl(
        url,
        [&parser](const uint8_t* data, const size_t len) {
          parser->feed(reinterpret_cast<const char*>(data), len);
          return true;
        },
        nullptr, "", "", std::move(options));
    if (result == HttpDownloader::ABORTED || (cancelled && cancelled())) return DownloadResult::Cancelled;
    if (result == HttpDownloader::OK) {
      if (!parser->foundTag() || !parser->foundFirmware() || !isSha256Text(parser->getFirmwareSha256()) ||
          !isReleaseAssetUrl(entry, parser->getFirmwareUrl()) || parser->getFirmwareSize() < kMinImageBytes) {
        LOG_ERR("OTHERFW", "%s: no usable %s in release '%s' (size=%zu sha256=%s)", entry.repo, entry.asset,
                parser->getTagName(), parser->getFirmwareSize(), parser->getFirmwareSha256());
        return DownloadResult::NoRelease;
      }
      snprintf(out.tag, sizeof(out.tag), "%s", parser->getTagName());
      snprintf(out.sha256, sizeof(out.sha256), "%s", parser->getFirmwareSha256());
      out.bytes = parser->getFirmwareSize();
      out.url = parser->getFirmwareUrl();
      LOG_INF("OTHERFW", "%s %s: %zu bytes", entry.name, out.tag, out.bytes);
      return out.bytes + kShimRoom > spareSlotSize() ? DownloadResult::TooLarge : DownloadResult::Ok;
    }
    LOG_ERR("OTHERFW", "Release check failed (%d), try %d of %d", static_cast<int>(result), attempt, kCheckAttempts);
    if (attempt < kCheckAttempts && waitCancelled(cancelled, 1500)) return DownloadResult::Cancelled;
  }
  return DownloadResult::Network;
}

bool holdsRelease(const CatalogEntry& entry, const Release& release) {
  EntryStatus status;
  readEntryStatus(entry, AppInfo{}, status);
  if (status.state == EntryState::NotDownloaded || status.bytes != release.bytes) return false;
  char tag[sizeof(EntryStatus::version)];
  char sha256[65];
  return readStamp(entry, tag, sizeof(tag), sha256, sizeof(sha256)) && std::strcmp(sha256, release.sha256) == 0;
}

DownloadResult download(const CatalogEntry& entry, const Release& release, HttpDownloader::ProgressCallback progress,
                        const CancelCheck& cancelled, HttpDownloader::FailureInfo& failure) {
  if (!Storage.ensureDirectoryExists(kFolder)) return DownloadResult::CardError;
  Check check{&release};
  HttpDownloader::DownloadOptions options;
  options.shouldCancel = cancelled;
  // As for CrossInk's own updates: the C3 has the memory for wolfSSL, which has
  // no CA bundle, so the SHA-256 from the verified release record decides.
  options.transport = HttpDownloader::Transport::WOLFSSL;
  options.expectedBytes = release.bytes;
  options.checkFreeSpace = true;
  options.stageAsPart = true;  // an older copy stays until the new one has passed
  options.validateWithContext = verifyStaged;
  options.validationContext = &check;
  options.failure = &failure;
  const auto result =
      HttpDownloader::downloadToFile(release.url, entry.path, std::move(progress), nullptr, "", "", std::move(options));
  using firmware_flash::Result;
  switch (result) {
    case HttpDownloader::OK:
      writeStamp(entry, release);
      return DownloadResult::Ok;
    case HttpDownloader::ABORTED:
      return DownloadResult::Cancelled;
    case HttpDownloader::INSUFFICIENT_SPACE:
      return DownloadResult::CardFull;
    case HttpDownloader::FILE_ERROR:
      return DownloadResult::CardError;
    default:
      break;
  }
  if (check.result == Result::OK) {
    // Refused before the file was whole: the server announced another size.
    return failure.total != 0 && failure.total != release.bytes ? DownloadResult::Mismatch : DownloadResult::Network;
  }
  if (check.result == Result::OOM) return DownloadResult::Memory;
  if (check.result == Result::BAD_SHA || check.result == Result::BAD_CHECKSUM) return DownloadResult::Mismatch;
  return check.result == Result::TOO_LARGE ? DownloadResult::TooLarge : DownloadResult::Unusable;
}

}  // namespace other_firmware
