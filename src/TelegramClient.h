#ifndef TELEGRAMCLIENT_H
#define TELEGRAMCLIENT_H

#include <Arduino.h>
#include <ArduinoJson.h>
#include <WiFiClientSecure.h>

// Minimal Telegram Bot API client built for the ESP8266 RAM budget.
//
// Compared to a general purpose library it:
// - keeps one TLS connection open between requests (HTTP/1.1 keep-alive), so a
//   broadcast does not pay for a TLS handshake per message;
// - reads every response by its Content-Length (or chunked encoding) and parses
//   it as a stream through an ArduinoJson filter, so only the fields the bot
//   needs are stored in RAM and a long response is never truncated;
// - always advances the getUpdates offset, even past an update that could not
//   be parsed, so one oversized or malformed update can not block the queue;
// - reports why a request failed (network, Telegram error code, retry_after)
//   and never retries on its own, leaving that decision to the caller.

enum class TelegramStatus : uint8_t {
  Ok,           // Telegram answered with "ok": true
  NetworkError, // No WiFi, connection failed, or the response was incomplete
  ServerError,  // HTTP response without a valid Telegram JSON body (e.g. 502)
  ParseError,   // Complete 200 response the bot could not parse (usually not enough heap)
  ApiError      // Telegram answered with "ok": false, see errorCode
};

struct TelegramResult {
  TelegramStatus status = TelegramStatus::NetworkError;
  int errorCode = 0;           // Telegram error_code (same as the HTTP status), or HTTP status for ServerError
  uint32_t retryAfter = 0;     // Seconds to wait, set with error 429 (Too Many Requests)
  int64_t migrateToChatId = 0; // New chat id, set when a group was upgraded to a supergroup
  char description[64] = "";   // Telegram error description, truncated

  bool ok() const { return status == TelegramStatus::Ok; }

  // The chat can never receive messages from this bot again: the bot was
  // blocked or kicked, the user account was deleted, or the chat does not exist.
  bool isChatUnreachable() const;

  // Repeating the same request later may succeed: network problem, rate limit
  // or a Telegram server error.
  bool isTransient() const;
};

enum class TelegramChatType : uint8_t { Unknown, Private, Group, Supergroup, Channel };

enum class TelegramUpdateType : uint8_t {
  None,         // No pending update
  Unsupported,  // Update of a type the bot ignores, or one that could not be parsed
  Message,      // "message"
  ChannelPost,  // "channel_post"
  MyChatMember  // "my_chat_member": the bot's own membership in a chat changed
};

struct TelegramUpdate {
  int32_t updateId = 0;
  TelegramUpdateType type = TelegramUpdateType::None;
  int64_t chatId = 0;
  TelegramChatType chatType = TelegramChatType::Unknown;
  String chatTitle;            // Group or channel title, empty for private chats
  int64_t fromId = 0;          // Sender user id, 0 when there is no sender (channel posts)
  int64_t senderChatId = 0;    // Set when the message was sent on behalf of a chat (anonymous group admin, linked channel)
  String fromName;             // Sender first name, empty when there is no sender
  String text;                 // Message text, empty for non-text messages
  int32_t messageThreadId = 0; // Thread id, 0 when absent; a forum topic only when isTopicMessage is set
  bool isTopicMessage = false; // The message was sent to a forum topic
  String memberStatus;         // MyChatMember only: the bot's new status ("member", "kicked", "left", ...)

  void clear();
};

class TelegramClient {
public:
  // `token` is copied, the caller does not need to keep it alive.
  void begin(const char* token);

  // Fetches at most one pending update into `update`.
  // `update.type` is None when there is nothing to process. An update that could
  // not be parsed (e.g. too large for the available heap) is skipped and
  // returned as Unsupported, so the caller simply moves on to the next one.
  TelegramResult getNextUpdate(TelegramUpdate& update);

  // Sends a text message. `parseMode` may be nullptr; `threadId` 0 means no topic.
  // The text is JSON-escaped while it is written to the socket, no copy of the
  // request body is kept in RAM.
  TelegramResult sendMessage(int64_t chatId, const char* text, const char* parseMode = nullptr, int32_t threadId = 0);
  TelegramResult sendMessage(int64_t chatId, const String& text, const char* parseMode = nullptr, int32_t threadId = 0) {
    return sendMessage(chatId, text.c_str(), parseMode, threadId);
  }

  // Reads the status of `userId` in `chatId` ("creator", "administrator",
  // "member", "restricted", "left", "kicked") into `status`.
  TelegramResult getChatMemberStatus(int64_t chatId, int64_t userId, char* status, size_t statusSize);

  // Cheap request to check that the token is valid and Telegram is reachable.
  // Copies the bot's username (without '@') into `username` when it is given.
  TelegramResult getMe(char* username = nullptr, size_t usernameSize = 0);

  // Calls getMe with `candidateToken` instead of the current token, which is
  // restored afterwards. ApiError (401/404) means Telegram rejected the token.
  TelegramResult checkToken(const char* candidateToken);

  bool hasToken() const { return token.length() > 0; }

  // `commandsJson` is a JSON array of BotCommand objects stored in flash.
  TelegramResult setMyCommands(const __FlashStringHelper* commandsJson);

  // Closes the TLS connection, freeing its buffers (~20 KB of heap).
  void disconnect();

private:
  class RequestWriter;
  class BodyStream;

  // Writes the JSON body of a request. Called twice: once to measure the body
  // length for the Content-Length header, once to send it.
  typedef void (*BodyWriterFn)(RequestWriter& out, const void* context);

  static void writeUpdatesRequest(RequestWriter& out, const void* context);
  static void writeMessageRequest(RequestWriter& out, const void* context);
  static void writeCommandsRequest(RequestWriter& out, const void* context);
  static void writeChatMemberRequest(RequestWriter& out, const void* context);
  static void writeEmptyRequest(RequestWriter& out, const void* context);

  TelegramResult post(const char* method, BodyWriterFn writeBody, const void* bodyContext,
                      JsonDocument& response, const __FlashStringHelper* filterJson);
  TelegramResult sendRequestOnce(const char* method, BodyWriterFn writeBody, const void* bodyContext,
                                 JsonDocument& response, const __FlashStringHelper* filterJson,
                                 bool& canRetry);
  TelegramResult fetchUpdate(JsonDocument& response, const __FlashStringHelper* filterJson);
  bool ensureConnected(bool& reused);

  BearSSL::WiFiClientSecure client;
  String token;
  int32_t nextUpdateOffset = 0;
};

// Telegram chat ids do not fit into 32 bits, these helpers convert them to and
// from the decimal string form used by the rest of the firmware.
String chatIdToString(int64_t chatId);
bool parseChatId(const String& text, int64_t& chatId);

extern TelegramClient telegram;

#endif
