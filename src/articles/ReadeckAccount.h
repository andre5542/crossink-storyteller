#pragma once

#include <cstdint>
#include <functional>
#include <string>

// Signs this reader in to Readeck and leaves the result where the Readeck
// plugin looks for it (config.json and token.json in its folder).
//
// Readeck's API takes tokens only, and hands them out through the OAuth device
// flow: an app asks for a code and somebody signed in to Readeck approves it.
// signIn() does the approving too: it signs in on Readeck's own login page with
// the given name and password, approves its own code and forgets the session.
// The password is sent to `server` and nowhere else, and is neither stored nor
// logged. When Readeck wants more than a password (two-step sign-in), the code
// is left for the owner to approve on another device.
namespace readeck {

enum class Result : uint8_t {
  SignedIn,
  Waiting,     // the code is not approved yet; ask again after `intervalMs`
  NeedsCode,   // the password alone is not enough: show the code
  Refused,     // wrong name or password
  NoAnswer,    // nothing answers at the address
  NotReadeck,  // something answers, but not a Readeck that can sign apps in
  Declined,    // the owner declined the code
  Expired,     // the code ran out
  SaveFailed,  // signed in, but the card could not be written
  Unexpected,  // any other answer
};

struct DeviceCode {
  std::string clientId, deviceCode;
  std::string userCode;         // what the owner types
  std::string address;          // where they type it
  std::string addressWithCode;  // the same page with the code filled in, for the QR code
  uint32_t intervalMs = 5000;
  uint32_t lifetimeMs = 300000;
};

// The plugin's "download these tags" setting, comma-separated. Its web page
// shows and changes the same one.
bool saveAutoLabels(const std::string& labels);

// Overwrites a password's memory before letting it go.
void wipe(std::string& secret);

// What to offer before anything is sent: the address Readeck is already set to,
// else the Storyteller server's own machine on Readeck's port.
std::string proposedServer();
// The Storyteller name and password CrossInk already keeps, or empty.
const std::string& storytellerUsername();
const std::string& storytellerPassword();

// A typed address as the requests need it: scheme added, no trailing slash.
// Empty when it is not an address.
std::string cleanServer(const std::string& typed);

// Ends the wait for an answer as soon as it returns true.
using ShouldStop = std::function<bool()>;

// Checks that `server` is a Readeck and asks it for a code.
Result requestCode(const std::string& server, DeviceCode& code, const ShouldStop& shouldStop);
// requestCode(), then signs in with the password and approves the code.
Result signIn(const std::string& server, const std::string& username, const std::string& password, DeviceCode& code,
              const ShouldStop& shouldStop);
// Collects the token of an approved code and saves the plugin's files.
Result collectToken(const std::string& server, const DeviceCode& code, const ShouldStop& shouldStop);

}  // namespace readeck
