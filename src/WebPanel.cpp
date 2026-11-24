#include "WebPanel.h"

#include <ArduinoJson.h>

#include "Config.h"
#include "MessageHandler.h"
#include "TelegramClient.h"
#include "WebPanelPage.h"
#include "WifiManager.h"

#define SCAN_MAX_CANDIDATES 64 // Scan results considered for the list (sorted in a fixed array)

WebPanel webPanel;

namespace {

// Copies `value` into `dst` when it fits (`size` incl. NUL). Never truncates:
// a cut password or token would be saved without any error.
bool setField(char* dst, size_t size, const String& value) {
  if (value.length() >= size) {
    return false;
  }
  memcpy(dst, value.c_str(), value.length() + 1);
  return true;
}

String trimmed(const String& value) {
  String result = value;
  result.trim();
  return result;
}

} // namespace

void WebPanel::begin() {
  server.on("/", HTTP_GET, [this]() { handleRoot(); });
  server.on("/api/status", HTTP_GET, [this]() { handleStatus(); });
  server.on("/api/config", HTTP_GET, [this]() { handleGetConfig(); });
  server.on("/api/config", HTTP_POST, [this]() { handleSaveConfig(); });
  server.on("/api/scan", HTTP_GET, [this]() { handleScan(); });
  server.onNotFound([this]() { handleNotFound(); });
  server.begin();
  Serial.println(F("Web panel: listening on port 80"));
}

void WebPanel::loop() {
  server.handleClient();
  if (restartPending && millis() - restartRequestedAt >= RESTART_DELAY_MS) {
    Serial.println(F("Rebooting to apply the settings"));
    delay(50);
    ESP.restart();
  }
}

void WebPanel::scheduleRestart() {
  restartPending = true;
  restartRequestedAt = millis();
}

bool WebPanel::isFromSetupAp() {
  return wifiManager.isSetupApActive() && server.client().localIP() == WiFi.softAPIP();
}

bool WebPanel::authorize() {
  if (isFromSetupAp()) {
    return true;
  }
  if (config.panelPassword[0] == '\0') {
    server.send(403, F("text/plain"),
                F("The panel password is not set. Hold the FLASH button for 5-15 s and use the setup network."));
    return false;
  }
  if (server.authenticate(PANEL_USER, config.panelPassword)) {
    return true;
  }
  server.requestAuthentication(BASIC_AUTH, "Ye Svitlo");
  return false;
}

void WebPanel::sendJson(int code, const String& json) {
  server.sendHeader(F("Cache-Control"), F("no-store"));
  server.send(code, F("application/json"), json);
}

void WebPanel::sendError(int code, const char* message) {
  JsonDocument doc;
  doc["ok"] = false;
  doc["error"] = message;
  String json;
  serializeJson(doc, json);
  sendJson(code, json);
}

void WebPanel::handleRoot() {
  if (!authorize()) {
    return;
  }
  server.sendHeader(F("Cache-Control"), F("no-store"));
  server.send_P(200, PSTR("text/html; charset=utf-8"), SETUP_PAGE);
}

void WebPanel::handleStatus() {
  if (!authorize()) {
    return;
  }
  const bool connected = wifiManager.isConnected();

  JsonDocument doc;
  JsonObject wifi = doc["wifi"].to<JsonObject>();
  wifi["configured"] = config.hasWifi();
  wifi["connected"] = connected;
  wifi["ssid"] = config.wifiSsid;
  if (connected) {
    wifi["ip"] = WiFi.localIP().toString();
    wifi["rssi"] = WiFi.RSSI();
  }

  JsonObject ap = doc["ap"].to<JsonObject>();
  ap["active"] = wifiManager.isSetupApActive();
  ap["ssid"] = wifiManager.setupApSsid();
  ap["clients"] = wifiManager.isSetupApActive() ? WiFi.softAPgetStationNum() : 0;

  doc["time_synced"] = wifiManager.isTimeSynced();
  if (!config.hasToken()) {
    doc["telegram"] = F("Not configured");
  } else if (!connected) {
    doc["telegram"] = F("Waiting for the network");
  } else if (!wifiManager.isTimeSynced()) {
    doc["telegram"] = F("Waiting for the clock");
  } else {
    doc["telegram"] = telegramPollStatus();
  }
  doc["uptime_s"] = (uint32_t)(micros64() / 1000000ULL);
  doc["free_heap"] = ESP.getFreeHeap();

  String json;
  serializeJson(doc, json);
  sendJson(200, json);
}

void WebPanel::handleGetConfig() {
  if (!authorize()) {
    return;
  }
  JsonDocument doc;
  doc["ssid"] = config.wifiSsid;
  doc["has_wifi_password"] = config.wifiPassword[0] != '\0';
  doc["has_token"] = config.hasToken();
  doc["admin_chat_id"] = config.adminChatId != 0 ? chatIdToString(config.adminChatId) : String();
  doc["has_panel_password"] = config.panelPassword[0] != '\0';
  doc["location"] = config.location;
  doc["hostname"] = config.hostname;

  String json;
  serializeJson(doc, json);
  sendJson(200, json);
}

void WebPanel::handleScan() {
  if (!authorize()) {
    return;
  }
  const int8_t found = WiFi.scanComplete();
  if (found == WIFI_SCAN_RUNNING) {
    sendJson(200, F("{\"scanning\":true}"));
    return;
  }
  if (found < 0) { // Not started yet (or failed): start one in the background
    WiFi.scanNetworks(true, false);
    sendJson(200, F("{\"scanning\":true}"));
    return;
  }

  // Strongest first, each network name once, hidden networks skipped
  uint8_t order[SCAN_MAX_CANDIDATES];
  uint8_t count = 0;
  for (int i = 0; i < found && count < SCAN_MAX_CANDIDATES; i++) {
    if (WiFi.SSID(i).length() == 0) {
      continue;
    }
    bool duplicate = false;
    for (uint8_t j = 0; j < count; j++) {
      if (WiFi.SSID(order[j]) == WiFi.SSID(i)) {
        if (WiFi.RSSI(i) > WiFi.RSSI(order[j])) {
          order[j] = (uint8_t)i;
        }
        duplicate = true;
        break;
      }
    }
    if (!duplicate) {
      order[count++] = (uint8_t)i;
    }
  }
  for (uint8_t i = 1; i < count; i++) { // Insertion sort by RSSI, descending
    const uint8_t item = order[i];
    uint8_t j = i;
    while (j > 0 && WiFi.RSSI(order[j - 1]) < WiFi.RSSI(item)) {
      order[j] = order[j - 1];
      j--;
    }
    order[j] = item;
  }

  JsonDocument doc;
  JsonArray networks = doc["networks"].to<JsonArray>();
  for (uint8_t i = 0; i < count && i < WIFI_SCAN_MAX_RESULTS; i++) {
    JsonObject network = networks.add<JsonObject>();
    network["ssid"] = WiFi.SSID(order[i]);
    network["rssi"] = WiFi.RSSI(order[i]);
    network["open"] = WiFi.encryptionType(order[i]) == ENC_TYPE_NONE;
  }
  WiFi.scanDelete();

  String json;
  serializeJson(doc, json);
  sendJson(200, json);
}

void WebPanel::handleSaveConfig() {
  if (!authorize()) {
    return;
  }

  // Starts from the saved config: an empty secret field keeps the saved value
  Config next = config;

  const String ssid = server.arg(F("ssid"));
  const bool ssidChanged = ssid != config.wifiSsid;
  if (!setField(next.wifiSsid, sizeof(next.wifiSsid), ssid)) {
    sendError(400, "WiFi network name is too long");
    return;
  }

  const String wifiPassword = server.arg(F("wifi_password"));
  if (wifiPassword.length() > 0 || ssidChanged) {
    // A new network with an empty password is an open network
    if (!setField(next.wifiPassword, sizeof(next.wifiPassword), wifiPassword)) {
      sendError(400, "WiFi password is too long");
      return;
    }
  }

  const String token = trimmed(server.arg(F("bot_token")));
  if (token.length() > 0 && !setField(next.botToken, sizeof(next.botToken), token)) {
    sendError(400, "Bot token is too long");
    return;
  }

  const String adminId = trimmed(server.arg(F("admin_chat_id")));
  next.adminChatId = 0;
  if (adminId.length() > 0 && !parseChatId(adminId, next.adminChatId)) {
    sendError(400, "Admin chat id must be a number");
    return;
  }

  const String panelPassword = server.arg(F("panel_password"));
  if (panelPassword.length() > 0 && !setField(next.panelPassword, sizeof(next.panelPassword), panelPassword)) {
    sendError(400, "Panel password is too long");
    return;
  }

  if (!setField(next.location, sizeof(next.location), trimmed(server.arg(F("location"))))) {
    sendError(400, "Location is too long");
    return;
  }

  String hostname = trimmed(server.arg(F("hostname")));
  hostname.toLowerCase();
  if (!setField(next.hostname, sizeof(next.hostname), hostname)) {
    sendError(400, "Hostname is too long");
    return;
  }

  const char* error = next.validate();
  if (error != nullptr) {
    sendError(400, error);
    return;
  }

  // A new token is checked when Telegram is reachable. Without internet (a
  // fresh device in the setup access point) it is saved unchecked.
  const char* warning = nullptr;
  if (strcmp(next.botToken, config.botToken) != 0) {
    if (wifiManager.isConnected() && wifiManager.isTimeSynced()) {
      const TelegramResult check = telegram.checkToken(next.botToken);
      if (check.status == TelegramStatus::ApiError) {
        sendError(400, "Telegram rejected the bot token, check it in @BotFather");
        return;
      }
      if (!check.ok()) {
        warning = "Telegram was not reachable, the bot token was not checked.";
      }
    } else {
      warning = "No internet yet, the bot token was not checked.";
    }
  }

  if (!saveConfig(next)) {
    sendError(500, "Could not write the config file");
    return;
  }

  JsonDocument doc;
  doc["ok"] = true;
  doc["hostname"] = next.hostname;
  if (warning != nullptr) {
    doc["warning"] = warning;
  }
  String json;
  serializeJson(doc, json);
  sendJson(200, json);
  scheduleRestart();
}

void WebPanel::handleNotFound() {
  // Captive portal: any address typed or probed by a phone in the setup
  // access point leads to the setup page
  if (isFromSetupAp() && server.hostHeader() != WiFi.softAPIP().toString()) {
    server.sendHeader(F("Location"), String(F("http://")) + WiFi.softAPIP().toString() + '/', true);
    server.send(302, F("text/plain"), String());
    return;
  }
  server.send(404, F("text/plain"), F("Not found"));
}
