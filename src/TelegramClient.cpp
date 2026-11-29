#include "TelegramClient.h"

#include <ESP8266WiFi.h>
#include <errno.h>

#include "Constants.h"

#define TELEGRAM_HOST "api.telegram.org"
#define TELEGRAM_PORT 443

// Nesting depth allowed while parsing a response. Fields the filter skips still
// count; a typical update is up to ~8 levels deep (result -> message ->
// reply_to_message -> entities -> user). A deeper update fails to parse and is
// skipped, it can not block the queue.
#define TELEGRAM_JSON_NESTING_LIMIT 12

// Size of the buffer that groups request bytes into TLS records.
#define REQUEST_BUFFER_SIZE 256

#ifdef YESVITLO_DEBUG
  #define TG_LOG(msg) Serial.println(F(msg))
#else
  #define TG_LOG(msg)
#endif

TelegramClient telegram;

namespace {

// Root certificate of the api.telegram.org chain:
//   api.telegram.org -> GoDaddy TLS Intermediate CA DV - R1v1
//   -> GoDaddy TLS Root CA - R1 -> Go Daddy Root Certificate Authority - G2
// Valid until 2037-12-31. Kept in flash; BearSSL parses it into heap once.
const char TELEGRAM_ROOT_CA[] PROGMEM = R"=EOF=(
-----BEGIN CERTIFICATE-----
MIIDxTCCAq2gAwIBAgIBADANBgkqhkiG9w0BAQsFADCBgzELMAkGA1UEBhMCVVMx
EDAOBgNVBAgTB0FyaXpvbmExEzARBgNVBAcTClNjb3R0c2RhbGUxGjAYBgNVBAoT
EUdvRGFkZHkuY29tLCBJbmMuMTEwLwYDVQQDEyhHbyBEYWRkeSBSb290IENlcnRp
ZmljYXRlIEF1dGhvcml0eSAtIEcyMB4XDTA5MDkwMTAwMDAwMFoXDTM3MTIzMTIz
NTk1OVowgYMxCzAJBgNVBAYTAlVTMRAwDgYDVQQIEwdBcml6b25hMRMwEQYDVQQH
EwpTY290dHNkYWxlMRowGAYDVQQKExFHb0RhZGR5LmNvbSwgSW5jLjExMC8GA1UE
AxMoR28gRGFkZHkgUm9vdCBDZXJ0aWZpY2F0ZSBBdXRob3JpdHkgLSBHMjCCASIw
DQYJKoZIhvcNAQEBBQADggEPADCCAQoCggEBAL9xYgjx+lk09xvJGKP3gElY6SKD
E6bFIEMBO4Tx5oVJnyfq9oQbTqC023CYxzIBsQU+B07u9PpPL1kwIuerGVZr4oAH
/PMWdYA5UXvl+TW2dE6pjYIT5LY/qQOD+qK+ihVqf94Lw7YZFAXK6sOoBJQ7Rnwy
DfMAZiLIjWltNowRGLfTshxgtDj6AozO091GB94KPutdfMh8+7ArU6SSYmlRJQVh
GkSBjCypQ5Yj36w6gZoOKcUcqeldHraenjAKOc7xiID7S13MMuyFYkMlNAJWJwGR
tDtwKj9useiciAF9n9T521NtYJ2/LOdYq7hfRvzOxBsDPAnrSTFcaUaz4EcCAwEA
AaNCMEAwDwYDVR0TAQH/BAUwAwEB/zAOBgNVHQ8BAf8EBAMCAQYwHQYDVR0OBBYE
FDqahQcQZyi27/a9BUFuIMGU2g/eMA0GCSqGSIb3DQEBCwUAA4IBAQCZ21151fmX
WWcDYfF+OwYxdS2hII5PZYe096acvNjpL9DbWu7PdIxztDhC2gV7+AJ1uP2lsdeu
9tfeE8tTEH6KRtGX+rcuKxGrkLAngPnon1rpN5+r5N9ss4UXnT3ZJE95kTXWXwTr
gIOrmgIttRD02JDHBHNA7XIloKmf7J6raBKZV8aPEjoJpL1E/QYVN8Gb5DKj7Tjo
2GTzLH4U/ALqn83/B2gX2yKQOC16jdFU8WnjXzPKej17CuPKf1855eJ1usV2GDPO
LPAvTK33sefOT6jEm0pUBsV/fdUID+Ic/n4XuKxe9tQWskMJDE32p2u0mYRlynqI
4uJEvlz36hz1
-----END CERTIFICATE-----
)=EOF=";

// Response filters: only these fields are stored in the JsonDocument, the rest
// of the response is skipped while it is read from the socket.
const char STATUS_FILTER[] PROGMEM =
  R"({"ok":true,"error_code":true,"description":true,)"
  R"("parameters":{"retry_after":true,"migrate_to_chat_id":true}})";

const char UPDATE_FILTER[] PROGMEM =
  R"({"ok":true,"error_code":true,"description":true,"parameters":{"retry_after":true},)"
  R"("result":[{"update_id":true,)"
  R"("message":{"chat":{"id":true,"type":true,"title":true},"from":{"id":true,"first_name":true},)"
  R"("sender_chat":{"id":true},"text":true,"message_thread_id":true,"is_topic_message":true},)"
  R"("channel_post":{"chat":{"id":true,"type":true,"title":true},"text":true},)"
  R"("my_chat_member":{"chat":{"id":true,"type":true,"title":true},"from":{"first_name":true},)"
  R"("new_chat_member":{"status":true}}}]})";

const char GET_ME_FILTER[] PROGMEM =
  R"({"ok":true,"error_code":true,"description":true,)"
  R"("parameters":{"retry_after":true},"result":{"username":true}})";

const char CHAT_MEMBER_FILTER[] PROGMEM =
  R"({"ok":true,"error_code":true,"description":true,)"
  R"("parameters":{"retry_after":true,"migrate_to_chat_id":true},"result":{"status":true}})";

// Used when an update could not be parsed in full: only its id is needed to
// skip it.
const char UPDATE_ID_FILTER[] PROGMEM =
  R"({"ok":true,"error_code":true,"description":true,"result":[{"update_id":true}]})";

const char HEX_DIGITS[] PROGMEM = "0123456789abcdef";

bool containsIgnoreCase(const char* haystack, PGM_P needle) {
  const size_t length = strlen_P(needle);
  for (; *haystack; haystack++) {
    if (!strncasecmp_P(haystack, needle, length)) return true;
  }
  return false;
}

TelegramChatType parseChatType(const char* type) {
  if (!type) return TelegramChatType::Unknown;
  if (!strcmp_P(type, PSTR("private"))) return TelegramChatType::Private;
  if (!strcmp_P(type, PSTR("group"))) return TelegramChatType::Group;
  if (!strcmp_P(type, PSTR("supergroup"))) return TelegramChatType::Supergroup;
  if (!strcmp_P(type, PSTR("channel"))) return TelegramChatType::Channel;
  return TelegramChatType::Unknown;
}

void copyString(String& target, JsonVariantConst value) {
  const char* s = value.as<const char*>();
  if (s) {
    target = s;
  } else {
    target = String();
  }
}

} // namespace

// ---------------------------------------------------------------------------
// TelegramResult / TelegramUpdate
// ---------------------------------------------------------------------------

bool TelegramResult::isChatUnreachable() const {
  if (status != TelegramStatus::ApiError) return false;
  // 403: blocked by the user, kicked from the group, user deactivated, ...
  if (errorCode == 403) return true;
  // 400 is also used for problems with the request itself (bad markup, wrong
  // thread id, group migrated), so only the "chat does not exist" case counts.
  if (errorCode == 400 && strstr_P(description, PSTR("chat not found"))) return true;
  return false;
}

bool TelegramResult::isTransient() const {
  switch (status) {
    case TelegramStatus::NetworkError:
    case TelegramStatus::ServerError:
      return true;
    case TelegramStatus::ApiError:
      return errorCode == 429 || errorCode >= 500;
    default:
      return false;
  }
}

void TelegramUpdate::clear() {
  updateId = 0;
  type = TelegramUpdateType::None;
  chatId = 0;
  chatType = TelegramChatType::Unknown;
  chatTitle = String();
  fromId = 0;
  senderChatId = 0;
  fromName = String();
  text = String();
  messageThreadId = 0;
  isTopicMessage = false;
  memberStatus = String();
}

// ---------------------------------------------------------------------------
// RequestWriter: groups small writes into larger TLS records, or only counts
// bytes when created without a client (used for Content-Length).
// ---------------------------------------------------------------------------

class TelegramClient::RequestWriter {
public:
  // Counting mode: nothing is sent, only length() is updated.
  RequestWriter() : client(nullptr), buffer(nullptr), capacity(0) {}

  RequestWriter(Client& client, uint8_t* buffer, size_t capacity)
    : client(&client), buffer(buffer), capacity(capacity) {}

  void write(char c) {
    total++;
    if (!client) return;
    buffer[used++] = (uint8_t)c;
    if (used == capacity) flush();
  }

  void print(const char* s) {
    while (*s) write(*s++);
  }

  void print(const __FlashStringHelper* s) {
    PGM_P p = reinterpret_cast<PGM_P>(s);
    char c;
    while ((c = (char)pgm_read_byte(p++)) != 0) write(c);
  }

  void print(int64_t value) {
    char digits[24];
    print(lltoa(value, digits, sizeof(digits), 10));
  }

  // Writes `s` as a quoted JSON string. UTF-8 is passed through unchanged.
  void printJsonString(const char* p) {
    write('"');
    for (; *p; p++) {
      const char c = *p;
      switch (c) {
        case '"':  write('\\'); write('"'); break;
        case '\\': write('\\'); write('\\'); break;
        case '\n': write('\\'); write('n'); break;
        case '\r': write('\\'); write('r'); break;
        case '\t': write('\\'); write('t'); break;
        default:
          if ((uint8_t)c < 0x20) {
            write('\\'); write('u'); write('0'); write('0');
            write((char)pgm_read_byte(HEX_DIGITS + ((uint8_t)c >> 4)));
            write((char)pgm_read_byte(HEX_DIGITS + ((uint8_t)c & 0x0F)));
          } else {
            write(c);
          }
      }
    }
    write('"');
  }

  // Sends buffered bytes. Returns false if any write so far has failed.
  bool flush() {
    if (client && used > 0 && !failed) {
      if (client->write(buffer, used) != used) failed = true;
    }
    used = 0;
    return !failed;
  }

  size_t length() const { return total; }

private:
  Client* client;
  uint8_t* buffer;
  size_t capacity;
  size_t used = 0;
  size_t total = 0;
  bool failed = false;
};

// ---------------------------------------------------------------------------
// BodyStream: exposes an HTTP response body as a Stream for ArduinoJson.
// Handles Content-Length, chunked and close-delimited bodies, and stops at
// the end of the body so the connection can be reused for the next request.
// ---------------------------------------------------------------------------

class TelegramClient::BodyStream : public Stream {
public:
  enum Mode : uint8_t { Length, Chunked, UntilClose };

  BodyStream(Client& client, Mode mode, int32_t contentLength)
    : client(client), mode(mode), remaining(mode == Length ? contentLength : 0) {
    // read() blocks with its own inactivity timeout, Stream must not add one.
    setTimeout(0);
    if (mode == Length && remaining <= 0) done = true;
  }

  int read() override {
    if (done || error) return -1;
    if (mode == Chunked && remaining == 0) {
      if (!startNextChunk() || done) return -1;
    }
    const int c = readRaw();
    if (c < 0) {
      if (mode == UntilClose) done = true; else error = true;
      return -1;
    }
    if (mode != UntilClose) {
      remaining--;
      if (mode == Length && remaining == 0) done = true;
    }
    return c;
  }

  int available() override { return (done || error) ? 0 : 1; }
  int peek() override { return -1; } // Not used by ArduinoJson
  size_t write(uint8_t) override { return 0; }

  // Reads and discards the rest of the body. Returns true when the whole body
  // was received, i.e. the connection is ready for the next request.
  bool drain() {
    while (read() >= 0) {}
    return done && !error;
  }

  // Reads one header/chunk-size line, without the trailing CR LF. Longer lines
  // are truncated to fit `size`. Returns false on timeout or disconnect.
  static bool readLine(Client& client, char* line, size_t size) {
    size_t len = 0;
    for (;;) {
      const int c = readRaw(client);
      if (c < 0) return false;
      if (c == '\n') break;
      if (c != '\r' && len + 1 < size) line[len++] = (char)c;
    }
    line[len] = '\0';
    return true;
  }

private:
  int readRaw() { return readRaw(client); }

  static int readRaw(Client& client) {
    const unsigned long start = millis();
    for (;;) {
      uint8_t c;
      const int n = client.read(&c, 1);
      if (n == 1) return c;
      if (n < 0) return -1; // Connection closed and nothing left in the buffer
      if (millis() - start >= TELEGRAM_TIMEOUT_MS) return -1;
      delay(1);
    }
  }

  bool startNextChunk() {
    char line[24];
    if (!firstChunk) {
      // Each chunk's data is followed by CR LF
      if (!readLine(client, line, sizeof(line)) || line[0] != '\0') {
        error = true;
        return false;
      }
    }
    firstChunk = false;
    if (!readLine(client, line, sizeof(line))) {
      error = true;
      return false;
    }
    char* end = nullptr;
    const long size = strtol(line, &end, 16);
    if (end == line || size < 0) {
      error = true;
      return false;
    }
    if (size == 0) {
      // Last chunk: skip optional trailers up to the empty line
      do {
        if (!readLine(client, line, sizeof(line))) {
          error = true;
          return false;
        }
      } while (line[0] != '\0');
      done = true;
      return true;
    }
    remaining = size;
    return true;
  }

  Client& client;
  Mode mode;
  int32_t remaining;
  bool firstChunk = true;
  bool done = false;
  bool error = false;
};

// ---------------------------------------------------------------------------
// TelegramClient
// ---------------------------------------------------------------------------

void TelegramClient::begin(const char* botToken) {
  token = botToken;

  // Parsed once and kept for the lifetime of the firmware.
  static BearSSL::X509List* trustAnchors = new BearSSL::X509List(TELEGRAM_ROOT_CA);
  // Lets a reconnect resume the previous TLS session (much cheaper handshake).
  static BearSSL::Session session;

  client.setTrustAnchors(trustAnchors);
  client.setSession(&session);
}

void TelegramClient::disconnect() {
  client.stop();
}

bool TelegramClient::ensureConnected(bool& reused) {
  reused = false;
  if (WiFi.status() != WL_CONNECTED) {
    client.stop();
    return false;
  }

  if (client.connected()) {
    // Unread bytes mean the previous response was not consumed completely,
    // reading the next response from this connection would be out of sync.
    if (client.available() == 0) {
      reused = true;
      return true;
    }
    TG_LOG("Telegram: unexpected data on idle connection, reconnecting");
  }
  client.stop();

  if (!client.connect(TELEGRAM_HOST, TELEGRAM_PORT)) {
    char error[64];
    client.getLastSSLError(error, sizeof(error));
    Serial.print(F("Telegram: connection failed: "));
    Serial.print(error);
    Serial.print(F(", free heap: "));
    Serial.println(ESP.getFreeHeap());
    client.stop();
    return false;
  }
  return true;
}

TelegramResult TelegramClient::post(const char* method, BodyWriterFn writeBody, const void* bodyContext,
                                    JsonDocument& response, const __FlashStringHelper* filterJson) {
  bool canRetry = false;
  TelegramResult result = sendRequestOnce(method, writeBody, bodyContext, response, filterJson, canRetry);
  if (canRetry) {
    TG_LOG("Telegram: kept-alive connection was closed by the server, retrying on a new one");
    result = sendRequestOnce(method, writeBody, bodyContext, response, filterJson, canRetry);
  }
  return result;
}

// `canRetry` is set when the request failed only because a kept-alive
// connection had been closed by the server while idle. The server did not
// process the request then, so it is safe to repeat it on a new connection.
// A timeout is never retried: the request may have been processed, and
// repeating it could duplicate a message.
TelegramResult TelegramClient::sendRequestOnce(const char* method, BodyWriterFn writeBody, const void* bodyContext,
                                               JsonDocument& response, const __FlashStringHelper* filterJson,
                                               bool& canRetry) {
  TelegramResult result;
  canRetry = false;
  response.clear();

  bool reused = false;
  if (!ensureConnected(reused)) {
    return result;
  }

  {
    // Measure the body first: Content-Length must precede it.
    RequestWriter counter;
    writeBody(counter, bodyContext);

    uint8_t buffer[REQUEST_BUFFER_SIZE];
    RequestWriter out(client, buffer, sizeof(buffer));
    out.print(F("POST /bot"));
    out.print(token.c_str());
    out.write('/');
    out.print(method);
    out.print(F(" HTTP/1.1\r\nHost: " TELEGRAM_HOST "\r\nContent-Type: application/json\r\nContent-Length: "));
    out.print((int64_t)counter.length());
    out.print(F("\r\nConnection: keep-alive\r\n\r\n"));
    writeBody(out, bodyContext);
    if (!out.flush()) {
      canRetry = reused;
      client.stop();
      return result;
    }
  }

  // Status line, e.g. "HTTP/1.1 200 OK"
  char line[96];
  if (!BodyStream::readLine(client, line, sizeof(line))) {
    canRetry = reused && !client.connected();
    client.stop();
    return result;
  }
  const char* space = strchr(line, ' ');
  const int httpStatus = space ? atoi(space + 1) : 0;
  if (httpStatus <= 0) {
    client.stop();
    return result;
  }
  // From here on a response has started: the request must not be repeated
  // automatically, because Telegram may already have processed it.
  result.errorCode = httpStatus;

  int32_t contentLength = -1;
  bool chunked = false;
  bool closeAfter = false;
  for (;;) {
    if (!BodyStream::readLine(client, line, sizeof(line))) {
      client.stop();
      return result;
    }
    if (line[0] == '\0') break; // End of headers
    if (!strncasecmp_P(line, PSTR("Content-Length:"), 15)) {
      contentLength = atol(line + 15);
    } else if (!strncasecmp_P(line, PSTR("Transfer-Encoding:"), 18)) {
      chunked = containsIgnoreCase(line + 18, PSTR("chunked"));
    } else if (!strncasecmp_P(line, PSTR("Connection:"), 11)) {
      closeAfter = containsIgnoreCase(line + 11, PSTR("close"));
    }
  }

  BodyStream::Mode mode = chunked ? BodyStream::Chunked
                        : (contentLength >= 0 ? BodyStream::Length : BodyStream::UntilClose);
  BodyStream body(client, mode, contentLength);

  JsonDocument filter;
  deserializeJson(filter, filterJson);
  const DeserializationError parseError = deserializeJson(
    response, body,
    DeserializationOption::Filter(filter),
    DeserializationOption::NestingLimit(TELEGRAM_JSON_NESTING_LIMIT));
  const bool bodyComplete = body.drain();

  if (!bodyComplete || closeAfter || mode == BodyStream::UntilClose) {
    client.stop();
  }
  if (!bodyComplete) {
    return result; // NetworkError: the response was cut off
  }

  if (parseError) {
    Serial.print(F("Telegram: failed to parse response of "));
    Serial.print(method);
    Serial.print(F(": "));
    Serial.println(parseError.c_str());
    // A complete 200 response that can not be parsed means the bot itself
    // could not handle it (usually not enough heap). Anything else is a server
    // side problem, e.g. an HTML error page from the proxy.
    result.status = (httpStatus == 200) ? TelegramStatus::ParseError : TelegramStatus::ServerError;
    return result;
  }

  if (response["ok"] | false) {
    result.status = TelegramStatus::Ok;
    result.errorCode = 0;
    return result;
  }

  result.status = TelegramStatus::ApiError;
  result.errorCode = response["error_code"] | httpStatus;
  result.retryAfter = response["parameters"]["retry_after"] | 0;
  result.migrateToChatId = response["parameters"]["migrate_to_chat_id"] | (int64_t)0;
  const char* description = response["description"] | "";
  strncpy(result.description, description, sizeof(result.description) - 1);
  result.description[sizeof(result.description) - 1] = '\0';

  Serial.print(F("Telegram: "));
  Serial.print(method);
  Serial.print(F(" failed: "));
  Serial.print(result.errorCode);
  Serial.print(' ');
  Serial.println(result.description);
  return result;
}

// ---------------------------------------------------------------------------
// API methods
// ---------------------------------------------------------------------------

namespace {

struct MessageRequest {
  int64_t chatId;
  const char* text;
  const char* parseMode;
  int32_t threadId;
};

struct ChatMemberRequest {
  int64_t chatId;
  int64_t userId;
};

} // namespace

void TelegramClient::writeUpdatesRequest(RequestWriter& out, const void* context) {
  const int32_t offset = *static_cast<const int32_t*>(context);
  out.print(F("{\"offset\":"));
  out.print((int64_t)offset);
  // One update per request keeps the parsed response small: a single message
  // can be up to 4096 characters (~8 KB of UTF-8 for Cyrillic text).
  out.print(F(",\"limit\":1,\"timeout\":0,"
              "\"allowed_updates\":[\"message\",\"channel_post\",\"my_chat_member\"]}"));
}

void TelegramClient::writeMessageRequest(RequestWriter& out, const void* context) {
  const MessageRequest& request = *static_cast<const MessageRequest*>(context);
  out.print(F("{\"chat_id\":"));
  out.print(request.chatId);
  out.print(F(",\"text\":"));
  out.printJsonString(request.text);
  if (request.parseMode && request.parseMode[0]) {
    out.print(F(",\"parse_mode\":\""));
    out.print(request.parseMode);
    out.write('"');
  }
  if (request.threadId != 0) {
    out.print(F(",\"message_thread_id\":"));
    out.print((int64_t)request.threadId);
  }
  out.write('}');
}

void TelegramClient::writeCommandsRequest(RequestWriter& out, const void* context) {
  out.print(F("{\"commands\":"));
  out.print(static_cast<const __FlashStringHelper*>(context));
  out.write('}');
}

void TelegramClient::writeChatMemberRequest(RequestWriter& out, const void* context) {
  const ChatMemberRequest& request = *static_cast<const ChatMemberRequest*>(context);
  out.print(F("{\"chat_id\":"));
  out.print(request.chatId);
  out.print(F(",\"user_id\":"));
  out.print(request.userId);
  out.write('}');
}

void TelegramClient::writeEmptyRequest(RequestWriter& out, const void*) {
  out.print(F("{}"));
}

TelegramResult TelegramClient::fetchUpdate(JsonDocument& response, const __FlashStringHelper* filterJson) {
  return post("getUpdates", writeUpdatesRequest, &nextUpdateOffset, response, filterJson);
}

TelegramResult TelegramClient::getNextUpdate(TelegramUpdate& update) {
  update.clear();
  JsonDocument response;
  TelegramResult result = fetchUpdate(response, FPSTR(UPDATE_FILTER));

  if (result.status == TelegramStatus::ParseError) {
    // The update did not fit into the available heap (or is malformed). Fetch
    // only its id and skip it, otherwise it would block every later update.
    response.clear();
    result = fetchUpdate(response, FPSTR(UPDATE_ID_FILTER));
    if (!result.ok()) return result;
    JsonVariantConst skipped = response["result"][0];
    if (skipped.isNull()) return result;
    update.updateId = skipped["update_id"] | 0;
    update.type = TelegramUpdateType::Unsupported;
    nextUpdateOffset = update.updateId + 1;
    Serial.print(F("Telegram: skipped update that could not be parsed: "));
    Serial.println(update.updateId);
    return result;
  }
  if (!result.ok()) return result;

  JsonVariantConst item = response["result"][0];
  if (item.isNull()) return result; // No pending updates

  update.updateId = item["update_id"] | 0;
  // Confirm the update on the next request, whatever happens to it here.
  nextUpdateOffset = update.updateId + 1;

  JsonVariantConst payload;
  if (!(payload = item["message"]).isNull()) {
    update.type = TelegramUpdateType::Message;
  } else if (!(payload = item["channel_post"]).isNull()) {
    update.type = TelegramUpdateType::ChannelPost;
  } else if (!(payload = item["my_chat_member"]).isNull()) {
    update.type = TelegramUpdateType::MyChatMember;
  } else {
    update.type = TelegramUpdateType::Unsupported;
    return result;
  }

  JsonVariantConst chat = payload["chat"];
  update.chatId = chat["id"] | (int64_t)0;
  update.chatType = parseChatType(chat["type"].as<const char*>());
  copyString(update.chatTitle, chat["title"]);
  update.fromId = payload["from"]["id"] | (int64_t)0;
  update.senderChatId = payload["sender_chat"]["id"] | (int64_t)0;
  copyString(update.fromName, payload["from"]["first_name"]);
  copyString(update.text, payload["text"]);
  update.messageThreadId = payload["message_thread_id"] | 0;
  update.isTopicMessage = payload["is_topic_message"] | false;
  copyString(update.memberStatus, payload["new_chat_member"]["status"]);
  return result;
}

TelegramResult TelegramClient::sendMessage(int64_t chatId, const char* text, const char* parseMode, int32_t threadId) {
  const MessageRequest request = { chatId, text ? text : "", parseMode, threadId };
  // The response echoes the whole message; the filter drops it while reading.
  JsonDocument response;
  return post("sendMessage", writeMessageRequest, &request, response, FPSTR(STATUS_FILTER));
}

TelegramResult TelegramClient::getChatMemberStatus(int64_t chatId, int64_t userId, char* status, size_t statusSize) {
  if (statusSize > 0) status[0] = '\0';
  const ChatMemberRequest request = { chatId, userId };
  JsonDocument response;
  TelegramResult result = post("getChatMember", writeChatMemberRequest, &request, response, FPSTR(CHAT_MEMBER_FILTER));
  if (result.ok() && statusSize > 0) {
    strncpy(status, response["result"]["status"] | "", statusSize - 1);
    status[statusSize - 1] = '\0';
  }
  return result;
}

TelegramResult TelegramClient::getMe(char* username, size_t usernameSize) {
  if (usernameSize > 0) username[0] = '\0';
  JsonDocument response;
  TelegramResult result = post("getMe", writeEmptyRequest, nullptr, response, FPSTR(GET_ME_FILTER));
  if (result.ok() && usernameSize > 0) {
    strncpy(username, response["result"]["username"] | "", usernameSize - 1);
    username[usernameSize - 1] = '\0';
  }
  return result;
}

TelegramResult TelegramClient::checkToken(const char* candidateToken) {
  // The same host serves every bot, so the kept-alive connection can be reused
  const String savedToken = token;
  token = candidateToken;
  const TelegramResult result = getMe();
  token = savedToken;
  return result;
}

TelegramResult TelegramClient::setMyCommands(const __FlashStringHelper* commandsJson) {
  JsonDocument response;
  return post("setMyCommands", writeCommandsRequest, commandsJson, response, FPSTR(STATUS_FILTER));
}

// ---------------------------------------------------------------------------
// Chat id helpers
// ---------------------------------------------------------------------------

String chatIdToString(int64_t chatId) {
  char digits[24];
  return String(lltoa(chatId, digits, sizeof(digits), 10));
}

bool parseChatId(const String& text, int64_t& chatId) {
  const char* start = text.c_str();
  while (*start == ' ') start++;
  char* end = nullptr;
  errno = 0;
  const long long value = strtoll(start, &end, 10);
  if (end == start || errno == ERANGE) return false;
  while (*end == ' ') end++;
  if (*end != '\0') return false;
  chatId = value;
  return true;
}
