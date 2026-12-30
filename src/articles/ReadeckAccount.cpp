#include "ReadeckAccount.h"

#include <ArduinoJson.h>
#include <FilePublication.h>
#include <HalStorage.h>
#include <KOReaderCredentialStore.h>
#include <Logging.h>

#include <algorithm>
#include <string_view>

#include "Articles.h"
#include "ReadeckAddress.h"
#include "network/HttpRedirectPolicy.h"
#include "util/PluginHttp.h"
#include "util/PluginLocations.h"

namespace readeck {
namespace {

constexpr char DEVICE_GRANT[] = "urn:ietf:params:oauth:grant-type:device_code";
constexpr char SCOPES[] = "bookmarks:read bookmarks:write profile:read";
constexpr size_t MAX_JSON_RESPONSE = 4 * 1024;
// The login and approval pages answer in HTML; only their status matters.
constexpr size_t MAX_PAGE_RESPONSE = 48 * 1024;
constexpr size_t MAX_CONFIG_BYTES = 2 * 1024;
constexpr uint32_t TIMEOUT_MS = 15000;

const std::string EMPTY;

int post(const std::string& url, const JsonDocument& body, JsonDocument& answer, const ShouldStop& shouldStop) {
  std::string text;
  serializeJson(body, text);
  String response;
  const int status = pluginhttp::request(nullptr, url, "POST", text,
                                         {{"Content-Type", "application/json"}, {"Accept", "application/json"}},
                                         response, MAX_JSON_RESPONSE, nullptr, shouldStop, TIMEOUT_MS);
  if (status > 0 && deserializeJson(answer, response) != DeserializationError::Ok) answer.clear();
  return status;
}

// Posts a login-page form. `cookie` is sent when set and otherwise receives the
// session cookie; `location` receives where the answer redirects to.
int postForm(const std::string& url, const std::string& form, std::string& cookie, std::string& location,
             const ShouldStop& shouldStop) {
  pluginhttp::Headers headers = {{"Content-Type", "application/x-www-form-urlencoded"}};
  if (!cookie.empty()) headers.emplace_back("Cookie", cookie);
  String page;
  pluginhttp::Headers answer;
  const int status = pluginhttp::request(nullptr, url, "POST", form, headers, page, MAX_PAGE_RESPONSE, &answer,
                                         shouldStop, TIMEOUT_MS);
  location.clear();
  for (const auto& header : answer) {
    if (HttpRedirectPolicy::equalsIgnoreCase(header.first, "location")) location = header.second;
    if (cookie.empty() && HttpRedirectPolicy::equalsIgnoreCase(header.first, "set-cookie"))
      cookie = header.second.substr(0, header.second.find(';'));
  }
  return status;
}

bool leadsToLogin(const std::string& location) { return location.find("/login") != std::string::npos; }

// Keeps what the plugin's own web page has set and changes only `key`.
// Its list addresses need exclude_labels to exist, even empty.
bool savePluginConfig(const std::string& dir, const char* key, const std::string& value) {
  const std::string path = dir + "/config.json";
  JsonDocument config;
  std::string raw;
  if (Storage.exists(path.c_str())) {
    if (!Storage.readFileToString("RDK", path, MAX_CONFIG_BYTES, raw)) return false;  // its settings would be lost
    if (deserializeJson(config, raw) != DeserializationError::Ok || !config.is<JsonObject>()) config.clear();
  }
  config[key] = value;
  for (const char* labels : {"auto_labels", "ignore_labels", "exclude_labels"})
    if (config[labels].isNull()) config[labels] = "";
  if (config["archive_finished"].isNull()) config["archive_finished"] = "0";
  if (config.overflowed() || measureJson(config) > MAX_CONFIG_BYTES) return false;

  std::string text, staged;
  serializeJson(config, text);
  HalFile file;
  if (!FilePublication::recover() || !FilePublication::stagePath(path, "readeck-config", staged) ||
      !Storage.openFileForWrite("RDK", staged, file))
    return false;
  const bool written = file.write(text.data(), text.size()) == text.size() && file.sync();
  const bool closed = file.close();
  return written && closed && FilePublication::publish(staged.c_str(), path.c_str());
}

}  // namespace

bool saveAutoLabels(const std::string& labels) {
  const std::string dir = PluginLocations::findPluginDir(articles::PLUGIN);
  return !dir.empty() && savePluginConfig(dir, "auto_labels", labels);
}

void wipe(std::string& secret) {
  volatile char* bytes = secret.data();
  for (size_t i = 0; i < secret.size(); ++i) bytes[i] = 0;
  secret.clear();
}

const std::string& storytellerUsername() {
  return KOREADER_STORE.isStoryteller() ? KOREADER_STORE.getUsername() : EMPTY;
}
const std::string& storytellerPassword() {
  return KOREADER_STORE.isStoryteller() ? KOREADER_STORE.getPassword() : EMPTY;
}

std::string proposedServer() {
  const std::string dir = PluginLocations::findPluginDir(articles::PLUGIN);
  if (!dir.empty()) {
    pluginhttp::Headers config;
    pluginhttp::loadConfigFile(dir + "/config.json", config);
    for (const auto& entry : config)
      if (entry.first == "server" && !entry.second.empty()) return entry.second;
  }
  return KOREADER_STORE.isStoryteller() ? addressBeside(KOREADER_STORE.getBaseUrl()) : std::string{};
}

std::string cleanServer(const std::string& typed) {
  const size_t first = typed.find_first_not_of(' ');
  if (first == std::string::npos) return {};
  std::string server = typed.substr(first, typed.find_last_not_of(' ') - first + 1);
  if (server.find("://") == std::string::npos) server.insert(0, "http://");
  while (!server.empty() && server.back() == '/') server.pop_back();
  HttpRedirectPolicy::Url parsed;
  return HttpRedirectPolicy::parseUrl(server, parsed) && pluginhttp::validRequest(server, "GET") &&
                 server.find_first_of("?#{}") == std::string::npos
             ? server
             : std::string{};
}

Result requestCode(const std::string& server, DeviceCode& code, const ShouldStop& shouldStop) {
  code = DeviceCode{};
  {
    // Before a password goes anywhere: is this a Readeck that signs apps in?
    String info;
    const int status = pluginhttp::request(nullptr, server + "/api/info", "GET", "", {{"Accept", "application/json"}},
                                           info, MAX_JSON_RESPONSE, nullptr, shouldStop, TIMEOUT_MS);
    if (status < 0) return Result::NoAnswer;
    JsonDocument doc;
    bool signsAppsIn = false;
    if (status == 200 && deserializeJson(doc, info) == DeserializationError::Ok)
      for (const JsonVariantConst feature : doc["features"].as<JsonArrayConst>()) signsAppsIn |= feature == "oauth";
    if (!signsAppsIn) return Result::NotReadeck;
  }
  {
    JsonDocument app, client;
    app["client_name"] = "CrossInk";
    app["client_uri"] = "https://github.com/andre5542/crossInk-storyteller";
    app["software_id"] = "crossink-articles";
    app["software_version"] = "1";
    app["grant_types"].add(DEVICE_GRANT);
    const int status = post(server + "/api/oauth/client", app, client, shouldStop);
    code.clientId = client["client_id"] | "";
    if (status < 0) return Result::NoAnswer;
    if (status != 201 || code.clientId.empty()) {
      LOG_ERR("RDK", "App registration refused: %d", status);
      return Result::Unexpected;
    }
  }
  JsonDocument ask, device;
  ask["client_id"] = code.clientId;
  ask["scope"] = SCOPES;
  const int status = post(server + "/api/oauth/device", ask, device, shouldStop);
  if (status < 0) return Result::NoAnswer;
  code.deviceCode = device["device_code"] | "";
  code.userCode = device["user_code"] | "";
  code.address = device["verification_uri"] | "";
  code.addressWithCode = device["verification_uri_complete"] | "";
  code.intervalMs = std::clamp<uint32_t>(device["interval"] | 5, 1, 60) * 1000;
  code.lifetimeMs = std::clamp<uint32_t>(device["expires_in"] | 300, 30, 3600) * 1000;
  if (status != 200 || code.deviceCode.empty() || code.userCode.empty() || code.address.empty()) {
    LOG_ERR("RDK", "Code request refused: %d", status);
    return Result::Unexpected;
  }
  return Result::Waiting;
}

Result signIn(const std::string& server, const std::string& username, const std::string& password, DeviceCode& code,
              const ShouldStop& shouldStop) {
  const Result requested = requestCode(server, code, shouldStop);
  if (requested != Result::Waiting) return requested;

  std::string cookie, location;
  std::string form =
      "username=" + pluginhttp::urlEncodeQuery(username) + "&password=" + pluginhttp::urlEncodeQuery(password);
  int status = postForm(server + "/login", form, cookie, location, shouldStop);
  wipe(form);
  if (status == 401 || status == 403 || status == 422) return Result::Refused;
  if (status < 0) return Result::NoAnswer;
  if (status != 303 || cookie.empty()) {
    LOG_ERR("RDK", "Sign-in page answered %d", status);
    return Result::NeedsCode;
  }
  if (leadsToLogin(location)) {
    LOG_INF("RDK", "Readeck asks for a second step");
    return Result::NeedsCode;
  }

  const std::string approval = "user_code=" + pluginhttp::urlEncodeQuery(code.userCode) + "&granted=true";
  status = postForm(server + "/device", approval, cookie, location, shouldStop);
  wipe(cookie);
  if (status != 303 || leadsToLogin(location)) {
    LOG_ERR("RDK", "Code approval answered %d", status);
    return Result::NeedsCode;
  }
  const Result collected = collectToken(server, code, shouldStop);
  return collected == Result::Waiting ? Result::NeedsCode : collected;
}

Result collectToken(const std::string& server, const DeviceCode& code, const ShouldStop& shouldStop) {
  JsonDocument ask, answer;
  ask["grant_type"] = DEVICE_GRANT;
  ask["client_id"] = code.clientId;
  ask["device_code"] = code.deviceCode;
  const int status = post(server + "/api/oauth/token", ask, answer, shouldStop);
  // A dropped answer is not a refusal, and Readeck hands out the same token again.
  if (status < 0 || status >= 500) return Result::Waiting;
  if (status < 200 || status >= 300) {
    const std::string_view error = answer["error"] | "";
    if (error == "authorization_pending" || error == "slow_down") return Result::Waiting;
    if (error == "access_denied") return Result::Declined;
    if (error == "expired_token") return Result::Expired;
    LOG_ERR("RDK", "Token refused: %d", status);
    return Result::Unexpected;
  }
  const std::string token = answer["access_token"] | "";
  if (token.empty()) return Result::Unexpected;
  const std::string dir = PluginLocations::findPluginDir(articles::PLUGIN);
  // The address first: a token without it could be offered to the old server.
  if (dir.empty() || !savePluginConfig(dir, "server", server) ||
      !pluginhttp::saveTokenToFile(dir + "/token.json", "access_token", token)) {
    LOG_ERR("RDK", "Cannot save the Readeck sign-in");
    return Result::SaveFailed;
  }
  LOG_INF("RDK", "Signed in to Readeck");
  return Result::SignedIn;
}

}  // namespace readeck
