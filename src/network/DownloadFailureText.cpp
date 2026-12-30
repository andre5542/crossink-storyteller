#include "DownloadFailureText.h"

#include <I18n.h>

#include <cstdint>
#include <cstdio>
#include <cstring>

namespace {

// Megabytes to the nearest tenth ("10.4"), without floating-point printf.
void formatMegabytes(char* out, const size_t size, const size_t bytes) {
  const uint64_t tenths = (static_cast<uint64_t>(bytes) * 10 + 512 * 1024) / (1024 * 1024);
  snprintf(out, size, "%u.%u", static_cast<unsigned>(tenths / 10), static_cast<unsigned>(tenths % 10));
}

std::string transferText(const HttpDownloader::FailureInfo& failure) {
  char text[160];
  switch (failure.cause) {
    case HttpDownloader::FailureCause::UNREACHABLE:
      return tr(STR_DOWNLOAD_FAILED_UNREACHABLE);
    case HttpDownloader::FailureCause::NOT_FOUND:
      return tr(STR_DOWNLOAD_FAILED_NOT_FOUND);
    case HttpDownloader::FailureCause::SERVER_ERROR:
      snprintf(text, sizeof(text), tr(STR_DOWNLOAD_FAILED_SERVER_FORMAT), failure.status);
      return text;
    case HttpDownloader::FailureCause::HTTP_STATUS:
      snprintf(text, sizeof(text), tr(STR_DOWNLOAD_FAILED_HTTP_FORMAT), failure.status);
      return text;
    case HttpDownloader::FailureCause::CONNECTION_LOST:
      return tr(STR_DOWNLOAD_FAILED_CONNECTION_LOST);
    case HttpDownloader::FailureCause::DAMAGED:
      return tr(STR_DOWNLOAD_FAILED_DAMAGED);
    case HttpDownloader::FailureCause::NONE:
      break;
  }
  return tr(STR_DOWNLOAD_FAILED);
}

std::string cardText(const HttpDownloader::FailureInfo& failure) {
  // A write says how far the file got, as a card that stops at the same point
  // every time is a different problem from one that fails at random.
  const char* step = HttpDownloader::lastFileErrorStep();
  const auto is = [step](const char* name) { return step && strcmp(step, name) == 0; };
  if (is("write") || is("sync")) {
    char got[16];
    formatMegabytes(got, sizeof(got), failure.received);
    char text[160];
    if (failure.total > 0) {
      char of[16];
      formatMegabytes(of, sizeof(of), failure.total);
      snprintf(text, sizeof(text), tr(STR_DOWNLOAD_FAILED_CARD_WRITE_FORMAT), got, of);
    } else {
      snprintf(text, sizeof(text), tr(STR_DOWNLOAD_FAILED_CARD_WRITE_AT_FORMAT), got);
    }
    return text;
  }
  if (is("open") || is("stage") || is("partial") || is("recover")) return tr(STR_DOWNLOAD_FAILED_CARD_CREATE);
  if (is("close")) return tr(STR_DOWNLOAD_FAILED_CARD_FINISH);
  if (is("publish")) return tr(STR_DOWNLOAD_FAILED_CARD_MOVE);
  return tr(STR_DOWNLOAD_FAILED);
}

}  // namespace

std::string downloadFailureText(const HttpDownloader::DownloadError result,
                                const HttpDownloader::FailureInfo& failure) {
  switch (result) {
    case HttpDownloader::INSUFFICIENT_SPACE:
      return tr(STR_SD_CARD_FULL);
    case HttpDownloader::HTTP_ERROR:
      return transferText(failure);
    case HttpDownloader::FILE_ERROR:
      return cardText(failure);
    default:
      return tr(STR_DOWNLOAD_FAILED);
  }
}

void downloadSizeText(char* out, const size_t size, const size_t received, const size_t total) {
  if (total == 0 && received < 1024 * 1024) {
    snprintf(out, size, "%u KB", static_cast<unsigned>(received / 1024));
    return;
  }
  char done[16];
  formatMegabytes(done, sizeof(done), received);
  if (total > 0) {
    char all[16];
    formatMegabytes(all, sizeof(all), total);
    snprintf(out, size, tr(STR_DOWNLOAD_SIZE_MB_FORMAT), done, all);
  } else {
    snprintf(out, size, tr(STR_DOWNLOAD_SIZE_SO_FAR_MB_FORMAT), done);
  }
}
