// The KOSync tests never select a Storyteller server, but KOReaderSyncClient
// links against these entry points. Real coverage lives in the simulator.
#include "StorytellerSync.h"

namespace StorytellerSync {
ScopedAbort::ScopedAbort(KOReaderSyncClient::ShouldAbort, void*) {}
ScopedAbort::~ScopedAbort() {}

Error authenticate() { return KOReaderSyncClient::SERVER_ERROR; }

Error getProgress(const std::string&, const KOReaderMetadata*, KOReaderProgress&) {
  return KOReaderSyncClient::SERVER_ERROR;
}

Error updateProgress(const KOReaderProgress&) { return KOReaderSyncClient::SERVER_ERROR; }
}  // namespace StorytellerSync

// The trust policy has its own test (test/server_certificate).
#include "ServerCertificate.h"

namespace ServerCertificate {
Mode apply(freeink::SecureHttpClient& http, const std::string&) {
  http.setInsecure();
  return Mode::NotApplicable;
}
}  // namespace ServerCertificate
