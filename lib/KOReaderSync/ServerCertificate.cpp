#include "ServerCertificate.h"

#include <Arduino.h>
#include <FetchOrigin.h>
#include <HalStorage.h>
#include <KOReaderCredentialStore.h>
#include <Logging.h>
#include <SecureClient.h>
#include <TrustedTime.h>

#include <atomic>
#include <cstdlib>
#include <cstring>

namespace ServerCertificate {
namespace {
constexpr char TAG[] = "SrvCert";
constexpr uint32_t CLOCK_SYNC_TIMEOUT_MS = 5000;
constexpr uint32_t CLOCK_RETRY_MS = 60000;

// The file's text, kept from its first use until restart: SecureClient holds
// this pointer through a handshake, and the download worker and the main loop
// can both be connecting. Costs the file's size, and only when there is one.
std::atomic<const char*> loadedPem{nullptr};

// Refuses every connection: an empty trust list verifies nothing.
constexpr char REFUSE_ALL[] = "";

const char* pem() {
  if (const char* loaded = loadedPem.load()) return loaded;
  if (!Storage.exists(PATH)) return nullptr;

  FsFile file;
  if (!Storage.openFileForRead(TAG, PATH, file)) {
    LOG_ERR(TAG, "Cannot open %s", PATH);
    return REFUSE_ALL;
  }
  const size_t size = file.size();
  if (size == 0 || size > MAX_BYTES) {
    LOG_ERR(TAG, "%s is %u bytes (limit %u)", PATH, static_cast<unsigned>(size), static_cast<unsigned>(MAX_BYTES));
    file.close();
    return REFUSE_ALL;
  }
  // malloc: ownership moves to loadedPem for the rest of the boot.
  char* text = static_cast<char*>(malloc(size + 1));
  if (!text) {
    LOG_ERR(TAG, "No memory for %s (%u bytes)", PATH, static_cast<unsigned>(size));
    file.close();
    return REFUSE_ALL;
  }
  const bool complete = file.read(text, size) == static_cast<int>(size);
  file.close();
  text[size] = '\0';
  if (!complete || !strstr(text, "-----BEGIN CERTIFICATE-----")) {
    LOG_ERR(TAG, "%s holds no PEM certificate", PATH);
    free(text);
    return REFUSE_ALL;
  }
  const char* expected = nullptr;
  if (!loadedPem.compare_exchange_strong(expected, text)) {
    free(text);  // the other task read it first
    return expected;
  }
  LOG_INF(TAG, "Checking the sync server's certificate against %s", PATH);
  return text;
}

// Certificates carry dates, so a reader without the time refuses good ones.
void ensureClock() {
  static std::atomic<uint32_t> lastTry{0};
  if (trustedtime::wallNow() != 0) return;
  const uint32_t now = millis();
  const uint32_t last = lastTry.load();
  if (last != 0 && now - last < CLOCK_RETRY_MS) return;
  lastTry.store(now ? now : 1);
  if (!trustedtime::syncNow(CLOCK_SYNC_TIMEOUT_MS)) LOG_ERR(TAG, "Clock not set; certificate dates may be refused");
}
}  // namespace

Mode apply(freeink::SecureHttpClient& http, const std::string& url) {
  const std::string origin = freeink::fetchOrigin(url);
  if (origin.compare(0, 8, "https://") != 0 || origin != freeink::fetchOrigin(KOREADER_STORE.getBaseUrl())) {
    http.setInsecure();
    return Mode::NotApplicable;
  }
  const char* const trusted = pem();
  if (!trusted) {
    http.setInsecure();
    return Mode::Unchecked;
  }
  http.setCACert(trusted);
  if (trusted == REFUSE_ALL) return Mode::Unreadable;
  ensureClock();
  return Mode::Checked;
}

bool wasRefused(const std::string& url, const uint32_t timeoutMs) {
  const std::string origin = freeink::fetchOrigin(url);  // always ends in :port
  const size_t portAt = origin.rfind(':');
  if (origin.compare(0, 8, "https://") != 0 || portAt <= 8) return false;
  const std::string host = origin.substr(8, portAt - 8);
  freeink::SecureClient client;
  client.setInsecure();
  client.setTimeout(timeoutMs);
  const bool answered =
      client.connect(host.c_str(), static_cast<uint16_t>(strtoul(origin.c_str() + portAt + 1, nullptr, 10))) == 1;
  client.stop();
  return answered;
}

}  // namespace ServerCertificate
