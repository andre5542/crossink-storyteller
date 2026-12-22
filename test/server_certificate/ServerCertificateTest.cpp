#include <HalStorage.h>
#include <SecureClient.h>
#include <TrustedTime.h>
#include <gtest/gtest.h>

#include "KOReaderSync/ServerCertificate.h"
#include "stubs/Arduino.h"
#include "stubs/KOReaderCredentialStore.h"

using ServerCertificate::Mode;

namespace {
constexpr char SERVER[] = "https://storyteller.local:8443/opds/v1";
constexpr char PEM[] = "-----BEGIN CERTIFICATE-----\nAAAA\n-----END CERTIFICATE-----\n";

struct Applied {
  freeink::SecureHttpClient http;
  Mode mode;
};
Applied applyTo(const std::string& url) {
  Applied result;
  result.mode = ServerCertificate::apply(result.http, url);
  return result;
}
}  // namespace

// One test, in order: the file is read once and kept until the reader restarts.
TEST(ServerCertificate, FollowsTheFileOnTheCard) {
  // No file: https works unchecked, as before the check existed.
  auto now = applyTo(SERVER);
  EXPECT_EQ(now.mode, Mode::Unchecked);
  EXPECT_TRUE(now.http.insecure);
  EXPECT_EQ(testClock.attempts, 0);

  // A file that cannot be used refuses the server; it never means "unchecked".
  testCard.present = true;
  const auto expectRefused = [](const char* why) {
    SCOPED_TRACE(why);
    const auto result = applyTo(SERVER);
    EXPECT_EQ(result.mode, Mode::Unreadable);
    EXPECT_FALSE(result.http.insecure);
    ASSERT_NE(result.http.ca, nullptr);
    EXPECT_STREQ(result.http.ca, "");
  };
  expectRefused("empty");
  testCard.text = "not a certificate";
  expectRefused("no PEM certificate");
  testCard.text = PEM + std::string(ServerCertificate::MAX_BYTES, ' ');
  expectRefused("too large");
  testCard.text = PEM;
  testCard.shortRead = true;
  expectRefused("short read");
  testCard.shortRead = false;
  testCard.opens = false;
  expectRefused("cannot open");
  testCard.opens = true;

  // Other servers and plain http keep their policy even with a file present.
  for (const char* other : {"https://example.org/opds", "https://storyteller.local/opds",
                            "http://storyteller.local:8443", "https://storyteller.local.example.org:8443/"}) {
    SCOPED_TRACE(other);
    now = applyTo(other);
    EXPECT_EQ(now.mode, Mode::NotApplicable);
    EXPECT_TRUE(now.http.insecure);
    EXPECT_EQ(now.http.ca, nullptr);
  }

  // A good file: checked, with the clock set first (certificates have dates).
  // A failed time sync is not repeated for every request.
  testClock.syncs = false;
  now = applyTo("HTTPS://Storyteller.local:8443/api/v2/token");
  EXPECT_EQ(now.mode, Mode::Checked);
  EXPECT_FALSE(now.http.insecure);
  EXPECT_STREQ(now.http.ca, PEM);
  EXPECT_EQ(testClock.attempts, 1);
  applyTo(SERVER);
  EXPECT_EQ(testClock.attempts, 1);
  testMillis += 60000;
  testClock.syncs = true;
  applyTo(SERVER);
  applyTo(SERVER);
  EXPECT_EQ(testClock.attempts, 2);

  // The same text is lent to every later connection, so it must not move.
  testCard.present = false;
  EXPECT_EQ(applyTo(SERVER).http.ca, now.http.ca);

  KOREADER_STORE.baseUrl = "http://storyteller.local:8001";
  EXPECT_EQ(applyTo("http://storyteller.local:8001/opds/v1").mode, Mode::NotApplicable);
}

TEST(ServerCertificate, TellsARefusedCertificateFromADeadServer) {
  testTls = {};
  EXPECT_FALSE(ServerCertificate::wasRefused(SERVER, 1000));
  testTls.answers = true;
  EXPECT_TRUE(ServerCertificate::wasRefused(SERVER, 1000));
  EXPECT_EQ(testTls.host, "storyteller.local");
  EXPECT_EQ(testTls.port, 8443);
  EXPECT_TRUE(ServerCertificate::wasRefused("https://storyteller.example.org", 1000));
  EXPECT_EQ(testTls.port, 443);
  EXPECT_FALSE(ServerCertificate::wasRefused("http://storyteller.local:8001", 1000));
}
