#include "Broadcaster.h"

#include <ESP8266WiFi.h>
#include <LittleFS.h>

#include "FileUtils.h"
#include "TelegramClient.h"

// "YBRC" read as a little-endian uint32
#define BROADCAST_FILE_MAGIC 0x43524259UL
#define BROADCAST_FILE_VERSION 1

Broadcaster broadcaster;

namespace {

// Copies `src` into `dst` (`size` bytes incl. NUL) without cutting a
// multi-byte UTF-8 character.
void copyUtf8(char* dst, size_t size, const char* src) {
  size_t length = strlen(src);
  if (length > size - 1) {
    length = size - 1;
    while (length > 0 && ((uint8_t)src[length] & 0xC0) == 0x80) {
      length--;
    }
  }
  memcpy(dst, src, length);
  dst[length] = '\0';
}

} // namespace

void Broadcaster::begin() {
  state = {};
  if (!LittleFS.exists(BROADCAST_FILENAME)) {
    return;
  }

  File file = LittleFS.open(BROADCAST_FILENAME, "r");
  const bool read = file && file.size() == sizeof(State) &&
                    (size_t)file.read((uint8_t*)&state, sizeof(State)) == sizeof(State);
  if (file) {
    file.close();
  }

  const bool valid = read &&
                     state.magic == BROADCAST_FILE_MAGIC &&
                     state.version == BROADCAST_FILE_VERSION &&
                     state.phase >= Phase::Groups && state.phase <= Phase::Retry;
  if (!valid) {
    Serial.println(F("Broadcast: saved state is not valid, dropped"));
    state = {};
    LittleFS.remove(BROADCAST_FILENAME);
    return;
  }

  state.text[BROADCAST_TEXT_SIZE - 1] = '\0'; // Never trust a string read from flash
  Serial.print(F("Broadcast: resuming after reboot at slot "));
  Serial.println(state.cursor);
}

void Broadcaster::start(const String& text) {
  if (isActive()) {
    Serial.println(F("Broadcast: cancelled, a newer one replaces it"));
    recordResult(true);
  }

  state = {};
  state.magic = BROADCAST_FILE_MAGIC;
  state.version = BROADCAST_FILE_VERSION;
  state.phase = Phase::Groups;
  copyUtf8(state.text, sizeof(state.text), text.c_str());

  pauseMs = 0;
  backoffMs = BROADCAST_BACKOFF_MIN_MS;
  sinceCheckpoint = 0;
  save();

  Serial.print(F("Broadcast: started, subscribers: "));
  Serial.println(subscribers.count());
}

void Broadcaster::loop() {
  if (!isActive()) {
    return;
  }
  if (pauseMs != 0) {
    if (millis() - pauseStart < pauseMs) {
      return;
    }
    pauseMs = 0;
  }
  if (WiFi.status() != WL_CONNECTED) {
    return; // Wait for the connection, nobody is skipped
  }

  uint16_t slot = state.cursor;
  SubscriberRecord record;
  if (!findTarget(slot, record)) {
    return;
  }
  send(slot, record);
}

// Finds the first subscriber at or after `slot` that the current phase sends to.
// Moves to the next phase when there is none. Returns false when nothing should
// be sent in this step.
bool Broadcaster::findTarget(uint16_t& slot, SubscriberRecord& record) {
  struct Context {
    Broadcaster* self;
    int32_t slot;
    SubscriberRecord* record;
  } context = { this, -1, &record };

  const bool read = subscribers.forEach([](uint16_t s, const SubscriberRecord& r, void* ctx) {
    Context& c = *static_cast<Context*>(ctx);
    bool wanted;
    switch (c.self->state.phase) {
      case Phase::Groups:  wanted = r.isGroup(); break;
      case Phase::Private: wanted = !r.isGroup(); break;
      default:             wanted = c.self->retryBit(s); break;
    }
    if (!wanted) {
      return true;
    }
    c.slot = s;
    *c.record = r;
    return false;
  }, &context, slot);

  if (!read) {
    Serial.println(F("Broadcast: failed to read the subscriber list"));
    pause(backoffMs);
    backoffMs = min(backoffMs * 2, (unsigned long)BROADCAST_BACKOFF_MAX_MS);
    return false;
  }
  if (context.slot < 0) {
    nextPhase();
    return false;
  }
  slot = (uint16_t)context.slot;
  return true;
}

void Broadcaster::send(uint16_t slot, const SubscriberRecord& record) {
  const TelegramResult result = telegram.sendMessage(record.chatId, state.text, nullptr, record.threadId);

  // ParseError comes only with HTTP 200: Telegram accepted the message, the
  // bot just could not read the reply. Sending again would duplicate it.
  if (result.ok() || result.status == TelegramStatus::ParseError) {
    state.sent++;
    backoffMs = BROADCAST_BACKOFF_MIN_MS;
    advance(slot);
    return;
  }

  if (result.migrateToChatId != 0) {
    const StoreStatus status = subscribers.changeChatId(slot, record.chatId, result.migrateToChatId);
    Serial.print(F("Broadcast: group migrated to "));
    Serial.print(chatIdToString(result.migrateToChatId));
    Serial.print(F(": "));
    Serial.println(storeStatusToString(status));
    if (status == StoreStatus::Ok) {
      return; // The same slot now holds the new chat id, send to it on the next step
    }
    // Exists: the new chat is a subscriber already and gets the message from its own slot
    advance(slot);
    if (status == StoreStatus::IoError) {
      setRetryBit(slot);
    }
    return;
  }

  if (result.isChatUnreachable()) {
    if (subscribers.removeSlot(slot, record.chatId) == StoreStatus::Ok) {
      state.removed++;
      Serial.print(F("Broadcast: chat is unreachable, removed: "));
      Serial.println(chatIdToString(record.chatId));
    }
    advance(slot);
    return;
  }

  if (result.status == TelegramStatus::ApiError && result.errorCode == 429) {
    // Rate limited: wait as long as Telegram asks, then send to the same chat
    const unsigned long waitS = result.retryAfter > 0 ? result.retryAfter : 1;
    pause(min(waitS, 3600UL) * 1000UL);
    return;
  }

  if (result.status == TelegramStatus::NetworkError) {
    // Most likely no internet: hold the cursor and try the same chat again
    pause(backoffMs);
    backoffMs = min(backoffMs * 2, (unsigned long)BROADCAST_BACKOFF_MAX_MS);
    return;
  }

  if (result.isTransient()) {
    // Telegram server error: retry this chat in a later pass, slow down meanwhile
    advance(slot);
    setRetryBit(slot);
    pause(backoffMs);
    backoffMs = min(backoffMs * 2, (unsigned long)BROADCAST_BACKOFF_MAX_MS);
    return;
  }

  // The request itself was rejected (e.g. the forum topic was deleted), sending
  // it again would fail the same way.
  state.failed++;
  Serial.print(F("Broadcast: not delivered to "));
  Serial.println(chatIdToString(record.chatId));
  advance(slot);
}

// Marks `slot` as done in the current phase. A caller that wants the slot to be
// retried in the next pass sets its retry bit after this call.
void Broadcaster::advance(uint16_t slot) {
  if (state.phase == Phase::Retry) {
    clearRetryBit(slot);
  }
  state.cursor = slot + 1;
  if (++sinceCheckpoint >= BROADCAST_CHECKPOINT_EVERY) {
    save();
  }
}

void Broadcaster::nextPhase() {
  switch (state.phase) {
    case Phase::Groups:
      state.phase = Phase::Private;
      state.cursor = 0;
      save();
      return;

    case Phase::Private:
    case Phase::Retry:
      // A chat removed meanwhile (/stop, web panel) is neither retried nor
      // counted as failed, and a new chat in its slot is not mistaken for it.
      dropFreeRetrySlots();
      if (retryCount() > 0 && state.retryPass < BROADCAST_RETRY_PASSES) {
        state.phase = Phase::Retry;
        state.retryPass++;
        state.cursor = 0;
        save();
        Serial.print(F("Broadcast: retry pass "));
        Serial.print(state.retryPass);
        Serial.print(F(", chats: "));
        Serial.println(retryCount());
        pause(BROADCAST_RETRY_PASS_DELAY_MS);
        return;
      }
      finish();
      return;

    default:
      return;
  }
}

void Broadcaster::finish() {
  state.failed += retryCount();
  Serial.print(F("Broadcast: done, sent: "));
  Serial.print(state.sent);
  Serial.print(F(", failed: "));
  Serial.print(state.failed);
  Serial.print(F(", removed: "));
  Serial.println(state.removed);

  recordResult(false);
  state.phase = Phase::Idle;
  LittleFS.remove(BROADCAST_FILENAME);
}

void Broadcaster::recordResult(bool cancelled) {
  const time_t now = time(nullptr);
  last.valid = true;
  last.cancelled = cancelled;
  last.endedAt = now >= (time_t)MIN_VALID_TIME ? now : 0;
  last.sent = state.sent;
  last.failed = state.failed;
  last.removed = state.removed;
}

Broadcaster::Stats Broadcaster::stats() const {
  Stats stats = {};
  switch (state.phase) {
    case Phase::Idle:    stats.phase = "idle"; break;
    case Phase::Groups:  stats.phase = "groups"; break;
    case Phase::Private: stats.phase = "private"; break;
    case Phase::Retry:   stats.phase = "retry"; break;
  }
  stats.retryPass = state.retryPass;
  stats.cursor = state.cursor;
  stats.sent = state.sent;
  stats.failed = state.failed;
  stats.removed = state.removed;
  if (pauseMs != 0) {
    const unsigned long elapsed = millis() - pauseStart;
    stats.pausedForMs = elapsed < pauseMs ? pauseMs - elapsed : 0;
  }
  return stats;
}

void Broadcaster::pause(unsigned long ms) {
  pauseStart = millis();
  pauseMs = ms > 0 ? ms : 1;
}

void Broadcaster::save() {
  sinceCheckpoint = 0;
  if (!writeFileAtomic(BROADCAST_FILENAME, &state, sizeof(state))) {
    // Not fatal: the broadcast goes on, it just can not resume after a reboot
    Serial.println(F("Broadcast: failed to save the state"));
  }
}

void Broadcaster::dropFreeRetrySlots() {
  if (retryCount() == 0) {
    return; // Nothing to clear, skip the file scan
  }

  // forEach visits used slots only, in order: the bits between two visited
  // slots belong to free slots.
  struct Context {
    Broadcaster* self;
    uint16_t next; // First slot not checked yet
  } context = { this, 0 };

  const bool read = subscribers.forEach([](uint16_t s, const SubscriberRecord&, void* ctx) {
    Context& c = *static_cast<Context*>(ctx);
    for (; c.next < s; c.next++) {
      c.self->clearRetryBit(c.next);
    }
    c.next = s + 1;
    return true;
  }, &context);

  if (!read) {
    return; // Keep the bits: a read error must not drop chats from the retry
  }
  for (; context.next < SUBSCRIBERS_MAX; context.next++) {
    clearRetryBit(context.next);
  }
}

uint16_t Broadcaster::retryCount() const {
  uint16_t count = 0;
  for (size_t i = 0; i < sizeof(state.retry); i++) {
    count += __builtin_popcount(state.retry[i]);
  }
  return count;
}
