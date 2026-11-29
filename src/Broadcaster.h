#ifndef BROADCASTER_H
#define BROADCASTER_H

#include <Arduino.h>

#include "Constants.h"
#include "SubscriberStore.h"

// Sends one text to every subscriber without blocking loop(): each call to
// loop() sends at most one message, so Telegram updates (and later the web
// panel) are still served while a broadcast runs.
//
// Order: groups first (one message reaches many people), then private chats,
// then up to BROADCAST_RETRY_PASSES passes over the chats whose send failed
// with a transient error.
//
// Error handling per subscriber:
// - bot blocked / kicked, chat not found: the subscriber is removed;
// - group upgraded to a supergroup: the subscriber gets the new chat id and
//   the message is sent again;
// - 429 Too Many Requests: the broadcast pauses for retry_after seconds;
// - network error: the broadcast pauses (growing backoff) and retries the same
//   chat; a network outage never removes or skips anyone;
// - Telegram server error (5xx): the chat is retried in a later pass;
// - any other error (e.g. a deleted forum topic): logged and skipped.
//
// The state is saved to BROADCAST_FILENAME every BROADCAST_CHECKPOINT_EVERY
// subscribers, so a broadcast interrupted by a reboot continues from the last
// checkpoint (the few chats after it may get the message twice).
class Broadcaster {
public:
  // Progress of the running broadcast, or the result of the last one.
  struct Stats {
    const char* phase;   // "idle", "groups", "private", "retry"
    uint8_t retryPass;   // 1..BROADCAST_RETRY_PASSES while phase is "retry"
    uint16_t cursor;     // Next slot looked at in the current phase
    uint16_t sent;
    uint16_t failed;
    uint16_t removed;
    uint32_t pausedForMs; // Remaining pause (rate limit, network backoff), 0 = sending
  };

  // Result of the last broadcast that ended since boot. Kept in RAM only.
  struct LastResult {
    bool valid;          // A broadcast ended since boot
    bool cancelled;      // Replaced by a newer broadcast before it was done
    time_t endedAt;      // Wall clock, 0 when the clock was not set
    uint16_t sent;
    uint16_t failed;
    uint16_t removed;
  };

  // Resumes a broadcast saved before a reboot. Call after the file system and
  // the subscriber store are ready.
  void begin();

  // Starts broadcasting `text` (truncated to BROADCAST_TEXT_SIZE - 1 bytes).
  // A running broadcast is cancelled: its text is out of date.
  void start(const String& text);

  // Does one step of the running broadcast: sends at most one message.
  void loop();

  bool isActive() const { return state.phase != Phase::Idle; }

  Stats stats() const;
  const LastResult& lastResult() const { return last; }

private:
  enum class Phase : uint8_t { Idle, Groups, Private, Retry };

  // Saved to BROADCAST_FILENAME as raw bytes.
  struct State {
    uint32_t magic;
    uint8_t version;
    Phase phase;
    uint8_t retryPass;  // 1..BROADCAST_RETRY_PASSES while phase is Retry
    uint8_t reserved;
    uint16_t cursor;    // Next slot to look at in the current phase
    uint16_t sent;
    uint16_t failed;    // Not delivered: permanent error or retries exhausted
    uint16_t removed;   // Unreachable chats removed from the subscribers
    char text[BROADCAST_TEXT_SIZE];
    uint8_t retry[(SUBSCRIBERS_MAX + 7) / 8]; // Slots to send again in the next retry pass
  };

  bool findTarget(uint16_t& slot, SubscriberRecord& record);
  void send(uint16_t slot, const SubscriberRecord& record);
  void advance(uint16_t slot);
  void nextPhase();
  void finish();
  void recordResult(bool cancelled);
  void pause(unsigned long ms);
  void save();

  // The store never has more than SUBSCRIBERS_MAX slots; the bounds checks
  // only guard the array against a slot number that breaks that rule.
  bool retryBit(uint16_t slot) const {
    return slot < SUBSCRIBERS_MAX && ((state.retry[slot >> 3] >> (slot & 7)) & 1);
  }
  void setRetryBit(uint16_t slot) {
    if (slot < SUBSCRIBERS_MAX) state.retry[slot >> 3] |= (uint8_t)(1 << (slot & 7));
  }
  void clearRetryBit(uint16_t slot) {
    if (slot < SUBSCRIBERS_MAX) state.retry[slot >> 3] &= (uint8_t)~(1 << (slot & 7));
  }
  uint16_t retryCount() const;
  // Clears the retry bits of slots that no longer hold a subscriber.
  void dropFreeRetrySlots();

  State state = {};
  LastResult last = {};
  unsigned long pauseStart = 0;
  unsigned long pauseMs = 0;
  unsigned long backoffMs = BROADCAST_BACKOFF_MIN_MS;
  uint16_t sinceCheckpoint = 0;
};

extern Broadcaster broadcaster;

#endif
