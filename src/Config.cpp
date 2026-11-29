#include "Config.h"

#include <ArduinoJson.h>
#include <LittleFS.h>

#include "FileUtils.h"
#include "TelegramClient.h"

#define CONFIG_FILE_VERSION 1

Config config;

namespace {

void copyField(char* dst, size_t size, const char* src) {
  strlcpy(dst, src ? src : "", size);
}

bool isValidHostname(const char* name) {
  const size_t length = strlen(name);
  if (length == 0 || length >= CONFIG_HOSTNAME_SIZE || name[0] == '-' || name[length - 1] == '-') {
    return false;
  }
  for (size_t i = 0; i < length; i++) {
    const char c = name[i];
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) {
      return false;
    }
  }
  return true;
}

// Printable text without control characters (they would break the JSON
// config, the HTML page or the Telegram message).
bool hasControlChars(const char* text) {
  for (; *text; text++) {
    if ((uint8_t)*text < 0x20 || *text == 0x7F) {
      return true;
    }
  }
  return false;
}

} // namespace

void Config::setDefaults() {
  memset(this, 0, sizeof(*this));
  copyField(location, sizeof(location), DEFAULT_LOCATION);
  copyField(hostname, sizeof(hostname), DEFAULT_HOSTNAME);
}

bool isValidBotToken(const char* token) {
  // "123456789:AA..." - digits, a colon, then [A-Za-z0-9_-]
  const char* p = token;
  if (!isdigit((uint8_t)*p)) {
    return false;
  }
  while (isdigit((uint8_t)*p)) p++;
  if (*p++ != ':') {
    return false;
  }
  const char* secret = p;
  for (; *p; p++) {
    if (!isalnum((uint8_t)*p) && *p != '_' && *p != '-') {
      return false;
    }
  }
  return p - secret >= 30 && (size_t)(p - token) < CONFIG_TOKEN_SIZE;
}

const char* Config::validate() const {
  const size_t ssidLength = strlen(wifiSsid);
  if (ssidLength == 0 || ssidLength >= CONFIG_SSID_SIZE) {
    return "WiFi network name must be 1..32 bytes";
  }
  const size_t passwordLength = strlen(wifiPassword);
  if (passwordLength != 0 && (passwordLength < 8 || passwordLength >= CONFIG_WIFI_PASSWORD_SIZE)) {
    return "WiFi password must be empty (open network) or 8..64 characters";
  }
  if (botToken[0] != '\0' && !isValidBotToken(botToken)) { // Empty: Telegram is disabled
    return "Bot token is not valid, it looks like 123456789:AAE...";
  }
  if (adminChatId < 0) {
    return "Admin chat id must be a user id (a positive number) or empty";
  }
  const size_t panelLength = strlen(panelPassword);
  if (panelLength < CONFIG_PANEL_PASSWORD_MIN || panelLength >= CONFIG_PANEL_PASSWORD_SIZE || hasControlChars(panelPassword)) {
    return "Panel password must be 4..32 characters";
  }
  const size_t locationLength = strlen(location);
  if (locationLength == 0 || locationLength >= CONFIG_LOCATION_SIZE || hasControlChars(location)) {
    return "Location must be 1..95 bytes of text";
  }
  if (!isValidHostname(hostname)) {
    return "Hostname must be 1..32 of a-z, 0-9 and '-', not starting or ending with '-'";
  }
  return nullptr;
}

bool loadConfig() {
  config.setDefaults();
  if (!LittleFS.exists(CONFIG_FILENAME)) {
    Serial.println(F("Config: no config file, using defaults"));
    return false;
  }

  File file = LittleFS.open(CONFIG_FILENAME, "r");
  if (!file) {
    Serial.println(F("Config: can not open the config file"));
    return false;
  }
  JsonDocument doc;
  const DeserializationError error = deserializeJson(doc, file);
  file.close();
  if (error || !doc.is<JsonObject>()) {
    Serial.print(F("Config: can not parse the config file, moved to " CONFIG_BAD_FILENAME ": "));
    Serial.println(error.c_str());
    LittleFS.remove(CONFIG_BAD_FILENAME);
    LittleFS.rename(CONFIG_FILENAME, CONFIG_BAD_FILENAME);
    return false;
  }

  copyField(config.wifiSsid, sizeof(config.wifiSsid), doc["wifi_ssid"] | "");
  copyField(config.wifiPassword, sizeof(config.wifiPassword), doc["wifi_password"] | "");
  copyField(config.botToken, sizeof(config.botToken), doc["bot_token"] | "");
  copyField(config.panelPassword, sizeof(config.panelPassword), doc["panel_password"] | "");
  copyField(config.location, sizeof(config.location), doc["location"] | DEFAULT_LOCATION);
  copyField(config.hostname, sizeof(config.hostname), doc["hostname"] | DEFAULT_HOSTNAME);

  // Stored as a string: a JSON number may lose precision in other tools
  int64_t adminId = 0;
  if (!parseChatId(String(doc["admin_chat_id"] | "0"), adminId) || adminId < 0) {
    adminId = 0;
  }
  config.adminChatId = adminId;

  Serial.println(F("Config: loaded"));
  return true;
}

bool saveConfig(const Config& newConfig) {
  if (newConfig.validate() != nullptr) {
    return false;
  }

  JsonDocument doc;
  doc["version"] = CONFIG_FILE_VERSION;
  doc["wifi_ssid"] = newConfig.wifiSsid;
  doc["wifi_password"] = newConfig.wifiPassword;
  doc["bot_token"] = newConfig.botToken;
  doc["admin_chat_id"] = newConfig.adminChatId != 0 ? chatIdToString(newConfig.adminChatId) : String();
  doc["panel_password"] = newConfig.panelPassword;
  doc["location"] = newConfig.location;
  doc["hostname"] = newConfig.hostname;

  String json;
  json.reserve(measureJson(doc) + 1);
  serializeJson(doc, json);
  const bool saved = writeFileAtomic(CONFIG_FILENAME, json.c_str(), json.length());
  Serial.println(saved ? F("Config: saved") : F("Config: failed to save"));
  return saved;
}

bool deleteConfig() {
  if (!LittleFS.exists(CONFIG_FILENAME)) {
    return true;
  }
  return LittleFS.remove(CONFIG_FILENAME);
}
