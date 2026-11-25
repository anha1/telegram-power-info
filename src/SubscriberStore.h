#ifndef SUBSCRIBERSTORE_H
#define SUBSCRIBERSTORE_H

#include <Arduino.h>
#include <FS.h>

#include "Constants.h"

// Subscriber list stored in LittleFS as fixed-size records, so it never has to
// be loaded into RAM as a whole: every operation streams the file through a
// small buffer, and the RAM cost does not depend on the number of subscribers.
//
// File layout (SUBSCRIBERS_FILENAME):
//   SubscriberFileHeader (8 bytes)
//   SubscriberRecord[slotCount] (64 bytes each)
// A slot is either used or free (all zeros). A removed subscriber frees its
// slot, and the next added subscriber reuses the first free slot, so slot
// numbers of other subscribers never change. This makes a slot number a stable
// cursor for a broadcast that runs while subscribers are added or removed.
//
// Power-loss safety: LittleFS commits a file change when the file is closed,
// so a power loss in the middle of a write leaves the previous version of the
// file. Every change here is a single record write followed by close.

#define SUBSCRIBER_NAME_SIZE 48 // Bytes incl. the terminating NUL; UTF-8, truncated at a character boundary

#define SUBSCRIBER_FLAG_USED 0x01

// Exact on-disk layout (little-endian, written as raw bytes).
struct SubscriberRecord {
  int64_t chatId;                  // Private chats are positive, groups and channels negative
  int32_t threadId;                // Forum topic for messages to a group, 0 = no topic
  uint8_t flags;                   // SUBSCRIBER_FLAG_*
  uint8_t reserved[3];             // Always 0, kept for future flags
  char name[SUBSCRIBER_NAME_SIZE]; // User first name or group title, NUL-terminated

  bool isUsed() const { return (flags & SUBSCRIBER_FLAG_USED) != 0 && chatId != 0; }
  bool isGroup() const { return chatId < 0; }

  // Stores `name` truncated to fit, without cutting a multi-byte character.
  void setName(const char* value);
  // True when `value`, truncated the same way as setName does, equals the stored name.
  bool hasName(const char* value) const;

  void clear() { memset(this, 0, sizeof(*this)); }
};

static_assert(sizeof(SubscriberRecord) == 64, "SubscriberRecord must stay 64 bytes, it is the on-disk format");

enum class StoreStatus : uint8_t {
  Ok,
  Exists,   // add(): the chat is already in the list, nothing was changed
  NotFound, // The chat or slot is not in the list
  Full,     // No free slot and the file already has SUBSCRIBERS_MAX slots
  IoError   // The file could not be read or written
};

// What merge() did with one record of the batch.
enum class MergeResult : uint8_t {
  Added,
  Updated,   // Already in the list, its name or thread changed
  Unchanged, // Already in the list with the same name and thread
  Duplicate, // The same chat id appeared earlier in the batch, skipped
  Invalid,   // Chat id 0, skipped
  Full,      // No room left, not added
  Failed     // Write error, not saved
};

class SubscriberStore {
public:
  // Called for each record by forEach(). Return false to stop the iteration.
  // The callback must not modify the store.
  typedef bool (*Visitor)(uint16_t slot, const SubscriberRecord& record, void* context);

  // Opens the file and counts the subscribers. A file with an unknown format is
  // renamed to SUBSCRIBERS_BAD_FILENAME and the store starts empty. Returns
  // false only when the file exists but can not be read.
  bool begin();

  uint16_t count() const { return used; }        // Subscribers in the list
  uint16_t slotCount() const { return slots; }   // Slots in the file, used and free
  uint16_t capacity() const { return SUBSCRIBERS_MAX; }

  // Returns the slot of `chatId` and copies its record into `record` (when not
  // null), or -1 when the chat is not in the list or the file can not be read.
  int32_t find(int64_t chatId, SubscriberRecord* record = nullptr);

  // Finds the first used slot at or after `slot`. On success updates `slot`
  // and fills `record`. Returns false when there are no more subscribers.
  // Meant for broadcasts: pass the found slot + 1 to get the next subscriber.
  bool readNext(uint16_t& slot, SubscriberRecord& record);

  // Calls `visit` for every used record in slot order, starting at `firstSlot`.
  // Returns false on a read error.
  bool forEach(Visitor visit, void* context, uint16_t firstSlot = 0);

  // Adds a chat. Returns Exists (and changes nothing) when it is already in the
  // list. `slot`, when not null, receives the slot of the new or existing record.
  StoreStatus add(int64_t chatId, const char* name, int32_t threadId = 0, uint16_t* slot = nullptr);

  // Overwrites the record in `slot`, e.g. after changing its name or thread.
  // The slot must be used and hold the same chat id.
  StoreStatus update(uint16_t slot, const SubscriberRecord& record);

  StoreStatus remove(int64_t chatId);

  // Frees `slot` only if it still holds `chatId`: protects a broadcast cursor
  // from removing a record that was replaced in the meantime.
  StoreStatus removeSlot(uint16_t slot, int64_t chatId);

  // Moves the subscriber in `slot` from `oldChatId` to `newChatId` (a group was
  // upgraded to a supergroup), keeping its name and thread. When `newChatId` is
  // already in the list, the old record is removed instead and Exists is
  // returned. NotFound when `slot` no longer holds `oldChatId`.
  StoreStatus changeChatId(uint16_t slot, int64_t oldChatId, int64_t newChatId);

  // Removes all subscribers (deletes the file).
  StoreStatus clear();

  // Imports a batch: chats that are not in the list are added (an empty name
  // becomes "Guest"), chats that are get the thread and, when not empty, the
  // name from the batch. Nobody is removed. Takes one scan of the file and one
  // commit for the whole batch, so a large import does not rescan the file for
  // every record. `records` (chatId, threadId, name) are overwritten with the
  // records as stored; `results` receives one entry per record. Returns
  // IoError when the file could not be read or written (see `results` for
  // what was saved), otherwise Ok.
  StoreStatus merge(SubscriberRecord* records, uint8_t count, MergeResult* results);

private:
  // Visits every slot in [firstSlot, slots), free ones too.
  bool scan(Visitor visit, void* context, uint16_t firstSlot);
  bool readSlot(uint16_t slot, SubscriberRecord& record);
  bool writeSlot(uint16_t slot, const SubscriberRecord& record);
  // Opens the file for writing, creating it with its header when missing.
  File openForWrite();

  uint16_t slots = 0;
  uint16_t used = 0;
};

const char* storeStatusToString(StoreStatus status);

extern SubscriberStore subscribers;

#endif
