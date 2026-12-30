#pragma once

#include <cstddef>
#include <string>

#include "HttpDownloader.h"

// Why a file did not download, in the reader's words: what the server or the
// line did, or which step the SD card failed and how far the file got. For
// every result but OK, ABORTED and FILE_EXISTS.
std::string downloadFailureText(HttpDownloader::DownloadError result, const HttpDownloader::FailureInfo& failure);

// "4.4 of 16.5 MB", or "4.4 MB" when the server does not say how much there is.
void downloadSizeText(char* out, size_t size, size_t received, size_t total);
