#pragma once

#include <SecureHttpClient.h>

#include <cstddef>
#include <cstdint>
#include <string>

// Optional certificate check for the sync server (Settings > System > Sync
// Server). No CA bundle ships for wolfSSL, so an https:// server is normally
// encrypted but not verified. When the reader's owner puts the certificate
// authority that signed the server's certificate (or a self-signed server
// certificate) on the card at PATH, every connection to that server must
// present a certificate signed by it, for the address entered, or it is
// refused. Other servers, plain http, and a card without the file are
// unaffected.
namespace ServerCertificate {

constexpr char PATH[] = "/sync-server-ca.pem";
// A few PEM certificates; one is 0.7 to 2 KB.
constexpr size_t MAX_BYTES = 8 * 1024;

enum class Mode : unsigned char {
  NotApplicable,  // plain http, or another server
  Unchecked,      // https, no certificate file on the card
  Checked,        // https, verified against the file
  Unreadable,     // the file is there but unusable: connections are refused
};

// Sets the trust policy on `http` for a request to `url`. Call it where
// setInsecure() would go, before begin().
Mode apply(freeink::SecureHttpClient& http, const std::string& url);

// After a Checked request to `url` got no answer: true when the server does
// complete a TLS handshake once its certificate is ignored, so the certificate
// was the reason. Sends no request and no credentials.
bool wasRefused(const std::string& url, uint32_t timeoutMs);

}  // namespace ServerCertificate
