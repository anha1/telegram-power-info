#include "WebPanel.h"

#include <ArduinoJson.h>
#include <LittleFS.h>
#include <memory>
#include <new>

#include "Broadcaster.h"
#include "Config.h"
#include "EepromUtils.h"
#include "MessageHandler.h"
#include "SubscriberStore.h"
#include "TelegramClient.h"
#include "WebPanelPage.h"
#include "WifiManager.h"

#define SCAN_MAX_CANDIDATES 64 // Scan results considered for the list (sorted in a fixed array)
#define EXPORT_CHUNK_SIZE 1024 // Export bytes collected before they are sent as one chunk

#define STRINGIFY_(x) #x
#define STRINGIFY(x) STRINGIFY_(x)

WebPanel webPanel;

namespace {

const char CHANGE_HEADER[] = "X-Requested-With";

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

// Appends `text` as a JSON string literal. Subscriber names come from Telegram
// users, so everything that could break the JSON is escaped.
void appendJsonString(String& out, const char* text) {
  out += '"';
  for (const char* p = text; *p; p++) {
    const char c = *p;
    if (c == '"' || c == '\\') {
      out += '\\';
      out += c;
    } else if ((uint8_t)c < 0x20) {
      char escaped[7];
      snprintf(escaped, sizeof(escaped), "\\u%04x", (unsigned)c);
      out += escaped;
    } else {
      out += c;
    }
  }
  out += '"';
}

// Copies UTF-8 `src` into `dst` (`size` bytes incl. NUL) in lower case, for a
// search that ignores case. Covers ASCII and the Cyrillic letters (Ukrainian
// included); both cases of these letters have the same length in UTF-8.
void foldCase(char* dst, size_t size, const char* src) {
  size_t i = 0;
  while (src[i] != '\0' && i + 1 < size) {
    const uint8_t c = (uint8_t)src[i];
    const uint8_t next = (uint8_t)src[i + 1];
    if (c >= 'A' && c <= 'Z') {
      dst[i] = (char)(c + 32);
      i++;
    } else if (c == 0xD0 && next >= 0x80 && next <= 0xAF && i + 2 < size) {
      if (next < 0x90) {        // Ѐ..Џ (Є, І, Ї, Ё) -> ѐ..џ
        dst[i] = (char)0xD1;
        dst[i + 1] = (char)(next + 0x10);
      } else if (next < 0xA0) { // А..П -> а..п
        dst[i] = (char)0xD0;
        dst[i + 1] = (char)(next + 0x20);
      } else {                  // Р..Я -> р..я
        dst[i] = (char)0xD1;
        dst[i + 1] = (char)(next - 0x20);
      }
      i += 2;
    } else if (c == 0xD2 && next == 0x90 && i + 2 < size) { // Ґ -> ґ
      dst[i] = (char)0xD2;
      dst[i + 1] = (char)0x91;
      i += 2;
    } else {
      dst[i] = (char)c;
      i++;
    }
  }
  dst[i] = '\0';
}

// Parses an optional forum topic id; empty means no topic. Returns nullptr or
// an error message.
const __FlashStringHelper* parseThreadId(const String& text, int64_t chatId, int32_t& threadId) {
  threadId = 0;
  if (text.length() == 0) {
    return nullptr;
  }
  int64_t value;
  if (!parseChatId(text, value) || value < 0 || value > INT32_MAX) {
    return F("Topic id must be a positive number or empty");
  }
  if (value != 0 && chatId > 0) {
    return F("Only groups have topics");
  }
  threadId = (int32_t)value;
  return nullptr;
}

struct ListContext {
  String* json;
  const char* query;  // Folded search text, empty = everything
  uint32_t first;     // Index of the first match on the requested page
  uint16_t matched;
  uint16_t groups;    // Groups and channels in the whole list
  uint16_t onPage;
};

bool listVisitor(uint16_t, const SubscriberRecord& record, void* context) {
  ListContext& list = *static_cast<ListContext*>(context);
  if (record.isGroup()) {
    list.groups++;
  }

  // lltoa writes the digits at the end of the buffer and returns their start.
  char digits[24];
  const char* id = lltoa(record.chatId, digits, sizeof(digits), 10);
  if (list.query[0] != '\0' && strstr(id, list.query) == nullptr) {
    char name[SUBSCRIBER_NAME_SIZE];
    foldCase(name, sizeof(name), record.name);
    if (strstr(name, list.query) == nullptr) {
      return true;
    }
  }

  if (list.matched >= list.first && list.onPage < PANEL_PAGE_SIZE) {
    String& out = *list.json;
    if (list.onPage > 0) {
      out += ',';
    }
    out += F("{\"id\":\"");
    out += id;
    out += F("\",\"thread\":");
    out += record.threadId;
    out += F(",\"name\":");
    appendJsonString(out, record.name);
    out += '}';
    list.onPage++;
  }
  list.matched++;
  return true; // Keep going: the totals need the whole list
}

struct ExportContext {
  ESP8266WebServer* server;
  String* chunk;
  uint16_t count;
};

bool exportVisitor(uint16_t, const SubscriberRecord& record, void* context) {
  ExportContext& out = *static_cast<ExportContext*>(context);
  String& chunk = *out.chunk;
  if (out.count > 0) {
    chunk += ',';
  }
  chunk += F("\n{\"chat_id\":\"");
  chunk += chatIdToString(record.chatId);
  chunk += F("\",\"thread_id\":");
  chunk += record.threadId;
  chunk += F(",\"name\":");
  appendJsonString(chunk, record.name);
  chunk += '}';
  out.count++;
  if (chunk.length() >= EXPORT_CHUNK_SIZE) {
    out.server->sendContent(chunk);
    chunk = "";
  }
  return true;
}

} // namespace

void WebPanel::begin() {
  server.collectHeaders(CHANGE_HEADER);
  server.on("/", HTTP_GET, [this]() { handleRoot(); });
  server.on("/api/status", HTTP_GET, [this]() { handleStatus(); });
  server.on("/api/config", HTTP_GET, [this]() { handleGetConfig(); });
  server.on("/api/config", HTTP_POST, [this]() { handleSaveConfig(); });
  server.on("/api/scan", HTTP_GET, [this]() { handleScan(); });
  server.on("/api/subscribers", HTTP_GET, [this]() { handleListSubscribers(); });
  server.on("/api/subscribers/add", HTTP_POST, [this]() { handleAddSubscriber(); });
  server.on("/api/subscribers/update", HTTP_POST, [this]() { handleUpdateSubscriber(); });
  server.on("/api/subscribers/remove", HTTP_POST, [this]() { handleRemoveSubscriber(); });
  server.on("/api/subscribers/export", HTTP_GET, [this]() { handleExport(); });
  server.on("/api/subscribers/import", HTTP_POST, [this]() { handleImport(); });
  server.on("/api/reboot", HTTP_POST, [this]() { handleReboot(); });
  server.onNotFound([this]() { handleNotFound(); });
  server.begin();
  Serial.println(F("Web panel: listening on port 80"));
}

void WebPanel::loop() {
  server.handleClient();
  if (restartPending && millis() - restartRequestedAt >= RESTART_DELAY_MS) {
    Serial.println(F("Rebooting (web panel)"));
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

bool WebPanel::authorizeChange() {
  if (!authorize()) {
    return false;
  }
  if (!server.hasHeader(CHANGE_HEADER)) {
    sendError(403, F("Missing the X-Requested-With header"));
    return false;
  }
  return true;
}

void WebPanel::sendJson(int code, const String& json) {
  server.sendHeader(F("Cache-Control"), F("no-store"));
  server.send(code, F("application/json"), json);
}

void WebPanel::sendError(int code, const char* message) {
  String json = F("{\"ok\":false,\"error\":");
  appendJsonString(json, message);
  json += '}';
  sendJson(code, json);
}

void WebPanel::sendError(int code, const __FlashStringHelper* message) {
  sendError(code, String(message).c_str());
}

void WebPanel::sendOk() {
  sendJson(200, F("{\"ok\":true}"));
}

void WebPanel::handleRoot() {
  if (!authorize()) {
    return;
  }
  server.sendHeader(F("Cache-Control"), F("no-store"));
  server.send_P(200, PSTR("text/html; charset=utf-8"), PANEL_PAGE);
}

void WebPanel::handleStatus() {
  if (!authorize()) {
    return;
  }
  const bool connected = wifiManager.isConnected();
  const bool timeSynced = wifiManager.isTimeSynced();

  JsonDocument doc;
  if (timeSynced) {
    doc["time"] = (uint32_t)time(nullptr);
  }

  // The announced (debounced) state, as in /showstatus
  JsonObject power = doc["power"].to<JsonObject>();
  const bool powerKnown = timeSynced && isEepromValid(data);
  power["known"] = powerKnown;
  if (powerKnown) {
    power["on"] = data.isPowerOn;
    power["since"] = (uint32_t)data.time;
  }
  power["pin"] = digitalRead(EXTERNAL_POWER_PROBE_PIN) == HIGH;

  JsonObject broadcast = doc["broadcast"].to<JsonObject>();
  const Broadcaster::Stats stats = broadcaster.stats();
  broadcast["active"] = broadcaster.isActive();
  if (broadcaster.isActive()) {
    broadcast["phase"] = stats.phase;
    broadcast["retry_pass"] = stats.retryPass;
    broadcast["cursor"] = stats.cursor;
    broadcast["slots"] = subscribers.slotCount();
    broadcast["sent"] = stats.sent;
    broadcast["failed"] = stats.failed;
    broadcast["removed"] = stats.removed;
    broadcast["paused_s"] = (stats.pausedForMs + 999) / 1000;
  }
  const Broadcaster::LastResult& last = broadcaster.lastResult();
  if (last.valid) {
    JsonObject lastJson = broadcast["last"].to<JsonObject>();
    lastJson["cancelled"] = last.cancelled;
    if (last.endedAt != 0) {
      lastJson["ended_at"] = (uint32_t)last.endedAt;
    }
    lastJson["sent"] = last.sent;
    lastJson["failed"] = last.failed;
    lastJson["removed"] = last.removed;
  }

  JsonObject subs = doc["subscribers"].to<JsonObject>();
  subs["count"] = subscribers.count();
  subs["capacity"] = subscribers.capacity();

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

  doc["time_synced"] = timeSynced;
  if (!config.hasToken()) {
    doc["telegram"] = F("Not configured");
  } else if (!connected) {
    doc["telegram"] = F("Waiting for the network");
  } else if (!timeSynced) {
    doc["telegram"] = F("Waiting for the clock");
  } else {
    doc["telegram"] = telegramPollStatus();
  }

  FSInfo fs;
  if (LittleFS.info(fs)) {
    JsonObject storage = doc["storage"].to<JsonObject>();
    storage["used"] = (uint32_t)fs.usedBytes;
    storage["total"] = (uint32_t)fs.totalBytes;
  }

  doc["uptime_s"] = (uint32_t)(micros64() / 1000000ULL);
  doc["free_heap"] = ESP.getFreeHeap();
  doc["max_block"] = ESP.getMaxFreeBlockSize();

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
  if (!authorizeChange()) {
    return;
  }

  // Starts from the saved config: an empty secret field keeps the saved value
  Config next = config;

  const String ssid = server.arg(F("ssid"));
  const bool ssidChanged = ssid != config.wifiSsid;
  if (!setField(next.wifiSsid, sizeof(next.wifiSsid), ssid)) {
    sendError(400, F("WiFi network name is too long"));
    return;
  }

  const String wifiPassword = server.arg(F("wifi_password"));
  if (wifiPassword.length() > 0 || ssidChanged) {
    // A new network with an empty password is an open network
    if (!setField(next.wifiPassword, sizeof(next.wifiPassword), wifiPassword)) {
      sendError(400, F("WiFi password is too long"));
      return;
    }
  }

  const String token = trimmed(server.arg(F("bot_token")));
  if (token.length() > 0 && !setField(next.botToken, sizeof(next.botToken), token)) {
    sendError(400, F("Bot token is too long"));
    return;
  }

  const String adminId = trimmed(server.arg(F("admin_chat_id")));
  next.adminChatId = 0;
  if (adminId.length() > 0 && !parseChatId(adminId, next.adminChatId)) {
    sendError(400, F("Admin chat id must be a number"));
    return;
  }

  const String panelPassword = server.arg(F("panel_password"));
  if (panelPassword.length() > 0 && !setField(next.panelPassword, sizeof(next.panelPassword), panelPassword)) {
    sendError(400, F("Panel password is too long"));
    return;
  }

  if (!setField(next.location, sizeof(next.location), trimmed(server.arg(F("location"))))) {
    sendError(400, F("Location is too long"));
    return;
  }

  String hostname = trimmed(server.arg(F("hostname")));
  hostname.toLowerCase();
  if (!setField(next.hostname, sizeof(next.hostname), hostname)) {
    sendError(400, F("Hostname is too long"));
    return;
  }

  const char* error = next.validate();
  if (error != nullptr) {
    sendError(400, error);
    return;
  }

  // The location is read where it is used, so it applies at once. Everything
  // else is read at boot and needs a reboot.
  const bool needsRestart = strcmp(next.wifiSsid, config.wifiSsid) != 0 ||
                            strcmp(next.wifiPassword, config.wifiPassword) != 0 ||
                            strcmp(next.botToken, config.botToken) != 0 ||
                            next.adminChatId != config.adminChatId ||
                            strcmp(next.panelPassword, config.panelPassword) != 0 ||
                            strcmp(next.hostname, config.hostname) != 0;

  // A new token is checked when Telegram is reachable. Without internet (a
  // fresh device in the setup access point) it is saved unchecked.
  const __FlashStringHelper* warning = nullptr;
  if (strcmp(next.botToken, config.botToken) != 0) {
    if (wifiManager.isConnected() && wifiManager.isTimeSynced()) {
      const TelegramResult check = telegram.checkToken(next.botToken);
      if (check.status == TelegramStatus::ApiError) {
        sendError(400, F("Telegram rejected the bot token, check it in @BotFather"));
        return;
      }
      if (!check.ok()) {
        warning = F("Telegram was not reachable, the bot token was not checked.");
      }
    } else {
      warning = F("No internet yet, the bot token was not checked.");
    }
  }

  if (!saveConfig(next)) {
    sendError(500, F("Could not write the config file"));
    return;
  }
  if (!needsRestart) {
    config = next;
  }

  JsonDocument doc;
  doc["ok"] = true;
  doc["restart"] = needsRestart;
  doc["hostname"] = next.hostname;
  if (warning != nullptr) {
    doc["warning"] = warning;
  }
  String json;
  serializeJson(doc, json);
  sendJson(200, json);
  if (needsRestart) {
    scheduleRestart();
  }
}

void WebPanel::handleListSubscribers() {
  if (!authorize()) {
    return;
  }

  long page = server.arg(F("page")).toInt();
  if (page < 1) {
    page = 1;
  }
  String rawQuery = trimmed(server.arg(F("q")));
  if (rawQuery.length() > PANEL_SEARCH_MAX) {
    rawQuery.remove(PANEL_SEARCH_MAX);
  }
  char query[PANEL_SEARCH_MAX + 1];
  foldCase(query, sizeof(query), rawQuery.c_str());

  String json;
  json.reserve(PANEL_PAGE_SIZE * 120 + 160);
  ListContext list;
  for (int attempt = 0; attempt < 2; attempt++) {
    json = F("{\"items\":[");
    list = { &json, query, (uint32_t)(page - 1) * PANEL_PAGE_SIZE, 0, 0, 0 };
    if (!subscribers.forEach(listVisitor, &list)) {
      sendError(500, F("Could not read the subscriber list"));
      return;
    }
    // A page past the end (e.g. its last subscriber was just removed): show
    // the last page instead
    if (list.onPage > 0 || list.matched == 0) {
      break;
    }
    page = (list.matched + PANEL_PAGE_SIZE - 1) / PANEL_PAGE_SIZE;
  }

  const long pages = list.matched == 0 ? 1 : (list.matched + PANEL_PAGE_SIZE - 1) / PANEL_PAGE_SIZE;
  json += F("],\"page\":");
  json += page;
  json += F(",\"pages\":");
  json += pages;
  json += F(",\"matched\":");
  json += list.matched;
  json += F(",\"total\":");
  json += subscribers.count();
  json += F(",\"groups\":");
  json += list.groups;
  json += F(",\"capacity\":");
  json += subscribers.capacity();
  json += '}';
  sendJson(200, json);
}

void WebPanel::handleAddSubscriber() {
  if (!authorizeChange()) {
    return;
  }
  int64_t chatId;
  if (!parseChatId(trimmed(server.arg(F("chat_id"))), chatId) || chatId == 0) {
    sendError(400, F("Chat id must be a non-zero number"));
    return;
  }
  int32_t threadId;
  const __FlashStringHelper* error = parseThreadId(trimmed(server.arg(F("thread_id"))), chatId, threadId);
  if (error != nullptr) {
    sendError(400, error);
    return;
  }
  const String name = trimmed(server.arg(F("name")));

  switch (subscribers.add(chatId, name.length() > 0 ? name.c_str() : "Guest", threadId)) {
    case StoreStatus::Ok:
      Serial.print(F("Web panel: subscriber added: "));
      Serial.println(chatIdToString(chatId));
      sendOk();
      return;
    case StoreStatus::Exists:
      sendError(409, F("This chat is already in the list"));
      return;
    case StoreStatus::Full:
      sendError(400, F("The subscriber list is full"));
      return;
    default:
      sendError(500, F("Could not write the subscriber list"));
      return;
  }
}

void WebPanel::handleUpdateSubscriber() {
  if (!authorizeChange()) {
    return;
  }
  int64_t chatId;
  if (!parseChatId(trimmed(server.arg(F("chat_id"))), chatId) || chatId == 0) {
    sendError(400, F("Chat id must be a non-zero number"));
    return;
  }
  int32_t threadId;
  const __FlashStringHelper* error = parseThreadId(trimmed(server.arg(F("thread_id"))), chatId, threadId);
  if (error != nullptr) {
    sendError(400, error);
    return;
  }

  SubscriberRecord record;
  const int32_t slot = subscribers.find(chatId, &record);
  if (slot < 0) {
    sendError(404, F("This chat is not in the list any more"));
    return;
  }
  record.threadId = threadId;
  const String name = trimmed(server.arg(F("name")));
  if (name.length() > 0) {
    record.setName(name.c_str());
  }
  const StoreStatus status = subscribers.update((uint16_t)slot, record);
  if (status == StoreStatus::Ok) {
    sendOk();
  } else if (status == StoreStatus::NotFound) {
    sendError(404, F("This chat is not in the list any more"));
  } else {
    sendError(500, F("Could not write the subscriber list"));
  }
}

void WebPanel::handleRemoveSubscriber() {
  if (!authorizeChange()) {
    return;
  }
  int64_t chatId;
  if (!parseChatId(trimmed(server.arg(F("chat_id"))), chatId) || chatId == 0) {
    sendError(400, F("Chat id must be a non-zero number"));
    return;
  }
  const StoreStatus status = subscribers.remove(chatId);
  if (status == StoreStatus::Ok) {
    Serial.print(F("Web panel: subscriber removed: "));
    Serial.println(chatIdToString(chatId));
    sendOk();
  } else if (status == StoreStatus::NotFound) {
    sendError(404, F("This chat is not in the list any more"));
  } else {
    sendError(500, F("Could not write the subscriber list"));
  }
}

// Streams the list in chunks, so its size in RAM does not depend on the number
// of subscribers. A read error in the middle can not change the HTTP status any
// more; the file then ends with "complete": false.
void WebPanel::handleExport() {
  if (!authorize()) {
    return;
  }
  server.sendHeader(F("Cache-Control"), F("no-store"));
  server.sendHeader(F("Content-Disposition"), F("attachment; filename=\"" PANEL_EXPORT_FILENAME "\""));
  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.send(200, F("application/json"), String());

  String chunk;
  chunk.reserve(EXPORT_CHUNK_SIZE + 160);
  chunk = F("{\"version\":1,\"subscribers\":[");
  ExportContext context = { &server, &chunk, 0 };
  const bool complete = subscribers.forEach(exportVisitor, &context);
  chunk += F("\n],\"count\":");
  chunk += context.count;
  chunk += F(",\"complete\":");
  chunk += complete ? F("true") : F("false");
  chunk += F("}\n");
  server.sendContent(chunk);
}

// One batch of an import: the page reads the file and sends it in batches of
// SUBSCRIBERS_MERGE_MAX records, so the device never holds the whole file.
void WebPanel::handleImport() {
  if (!authorizeChange()) {
    return;
  }

  JsonDocument doc;
  const DeserializationError parseError = deserializeJson(doc, server.arg(F("plain")));
  if (parseError || !doc.is<JsonArray>()) {
    sendError(400, F("The batch must be a JSON array"));
    return;
  }
  JsonArray items = doc.as<JsonArray>();
  const size_t count = items.size();
  if (count == 0 || count > SUBSCRIBERS_MERGE_MAX) {
    sendError(400, F("A batch must have 1.." STRINGIFY(SUBSCRIBERS_MERGE_MAX) " records"));
    return;
  }

  std::unique_ptr<SubscriberRecord[]> records(new (std::nothrow) SubscriberRecord[count]);
  if (!records) {
    sendError(503, F("Not enough memory, try again"));
    return;
  }
  MergeResult results[SUBSCRIBERS_MERGE_MAX];

  size_t i = 0;
  for (JsonObject item : items) {
    SubscriberRecord& record = records[i++];
    record.clear();
    int64_t chatId = 0;
    int32_t threadId = 0;
    const char* idText = item["chat_id"] | "";
    const int64_t threadValue = item["thread_id"] | (int64_t)0;
    // Chat id 0 marks the record as invalid, merge() skips it
    if (parseChatId(String(idText), chatId) && chatId != 0 &&
        threadValue >= 0 && threadValue <= INT32_MAX && (threadValue == 0 || chatId < 0)) {
      threadId = (int32_t)threadValue;
    } else {
      chatId = 0;
    }
    record.chatId = chatId;
    record.threadId = threadId;
    record.setName(item["name"] | ""); // Empty keeps the saved name
  }
  doc.clear(); // The records hold everything now

  const StoreStatus status = subscribers.merge(records.get(), (uint8_t)count, results);

  uint16_t added = 0, updated = 0, unchanged = 0, skipped = 0, full = 0, failed = 0;
  for (size_t k = 0; k < count; k++) {
    switch (results[k]) {
      case MergeResult::Added:     added++; break;
      case MergeResult::Updated:   updated++; break;
      case MergeResult::Unchanged: unchanged++; break;
      case MergeResult::Duplicate:
      case MergeResult::Invalid:   skipped++; break;
      case MergeResult::Full:      full++; break;
      case MergeResult::Failed:    failed++; break;
    }
  }

  String json = F("{\"ok\":");
  json += status == StoreStatus::Ok ? F("true") : F("false");
  if (status != StoreStatus::Ok) {
    json += F(",\"error\":\"Could not write the subscriber list\"");
  }
  json += F(",\"added\":");
  json += added;
  json += F(",\"updated\":");
  json += updated;
  json += F(",\"unchanged\":");
  json += unchanged;
  json += F(",\"skipped\":");
  json += skipped;
  json += F(",\"full\":");
  json += full;
  json += F(",\"failed\":");
  json += failed;
  json += '}';
  sendJson(status == StoreStatus::Ok ? 200 : 500, json);
}

void WebPanel::handleReboot() {
  if (!authorizeChange()) {
    return;
  }
  sendOk();
  scheduleRestart();
}

void WebPanel::handleNotFound() {
  // Captive portal: any address typed or probed by a phone in the setup
  // access point leads to the panel
  if (isFromSetupAp() && server.hostHeader() != WiFi.softAPIP().toString()) {
    server.sendHeader(F("Location"), String(F("http://")) + WiFi.softAPIP().toString() + '/', true);
    server.send(302, F("text/plain"), String());
    return;
  }
  server.send(404, F("text/plain"), F("Not found"));
}
