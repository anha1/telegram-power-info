#include "SubscriberStore.h"

#include <LittleFS.h>

// "YSUB" read as a little-endian uint32
#define SUBSCRIBERS_FILE_MAGIC 0x42555359UL
#define SUBSCRIBERS_FILE_VERSION 1

// Records read from flash per batch while scanning: 8 * 64 = 512 bytes of stack.
#define SCAN_BATCH 8

SubscriberStore subscribers;

namespace {

struct SubscriberFileHeader {
  uint32_t magic;
  uint8_t version;
  uint8_t recordSize;
  uint16_t reserved;
};

static_assert(sizeof(SubscriberFileHeader) == 8, "SubscriberFileHeader is part of the on-disk format");

size_t slotOffset(uint16_t slot) {
  return sizeof(SubscriberFileHeader) + (size_t)slot * sizeof(SubscriberRecord);
}

// Copies `src` into a SUBSCRIBER_NAME_SIZE buffer: control characters become
// spaces (a name is printed on one line), the text is cut without splitting a
// UTF-8 character, and the rest of the buffer is zero-filled.
void copyName(char* dst, const char* src) {
  memset(dst, 0, SUBSCRIBER_NAME_SIZE);
  if (src == nullptr) return;

  size_t length = strlen(src);
  if (length > SUBSCRIBER_NAME_SIZE - 1) {
    length = SUBSCRIBER_NAME_SIZE - 1;
    // src[length] is the first byte left out; if it continues a multi-byte
    // character, that character is incomplete and is left out as well.
    while (length > 0 && ((uint8_t)src[length] & 0xC0) == 0x80) {
      length--;
    }
  }

  for (size_t i = 0; i < length; i++) {
    dst[i] = ((uint8_t)src[i] < 0x20) ? ' ' : src[i];
  }
}

struct FindContext {
  int64_t chatId;
  int32_t slot;
  SubscriberRecord* record;
};

bool findVisitor(uint16_t slot, const SubscriberRecord& record, void* context) {
  FindContext& find = *static_cast<FindContext*>(context);
  if (record.chatId != find.chatId) return true;
  find.slot = slot;
  if (find.record != nullptr) *find.record = record;
  return false;
}

struct NextContext {
  int32_t slot;
  SubscriberRecord* record;
};

bool nextVisitor(uint16_t slot, const SubscriberRecord& record, void* context) {
  NextContext& next = *static_cast<NextContext*>(context);
  next.slot = slot;
  *next.record = record;
  return false;
}

struct AddContext {
  int64_t chatId;
  int32_t existingSlot;
  int32_t freeSlot;
};

// Visits free slots too: looks for the chat and remembers the first free slot.
bool addVisitor(uint16_t slot, const SubscriberRecord& record, void* context) {
  AddContext& add = *static_cast<AddContext*>(context);
  if (record.isUsed()) {
    if (record.chatId == add.chatId) {
      add.existingSlot = slot;
      return false;
    }
  } else if (add.freeSlot < 0) {
    add.freeSlot = slot;
  }
  return true;
}

bool countVisitor(uint16_t, const SubscriberRecord&, void* context) {
  (*static_cast<uint16_t*>(context))++;
  return true;
}

struct MergeContext {
  SubscriberRecord* records;
  uint8_t count;
  const bool* skip;   // Duplicate or invalid records, not looked up
  int32_t* existing;  // Slot of each record in the list, -1 when not found
  bool* changed;      // The stored record differs from the merged one
  int32_t* freeSlots; // The first free slots, at most `count`
  uint8_t freeCount;
};

// Visits free slots too: finds the records of the batch that are already in
// the list (and merges them into the stored version) and collects free slots.
bool mergeVisitor(uint16_t slot, const SubscriberRecord& record, void* context) {
  MergeContext& merge = *static_cast<MergeContext*>(context);
  if (!record.isUsed()) {
    if (merge.freeCount < merge.count) {
      merge.freeSlots[merge.freeCount++] = slot;
    }
    return true;
  }
  for (uint8_t i = 0; i < merge.count; i++) {
    SubscriberRecord& wanted = merge.records[i];
    if (merge.skip[i] || merge.existing[i] >= 0 || wanted.chatId != record.chatId) {
      continue;
    }
    SubscriberRecord stored = record; // Keeps the stored flags
    stored.threadId = wanted.threadId;
    if (wanted.name[0] != '\0') {
      memcpy(stored.name, wanted.name, SUBSCRIBER_NAME_SIZE);
    }
    merge.existing[i] = slot;
    merge.changed[i] = stored.threadId != record.threadId ||
                       strncmp(stored.name, record.name, SUBSCRIBER_NAME_SIZE) != 0;
    wanted = stored;
    break; // Chat ids are unique in the batch
  }
  return true;
}

} // namespace

// ---------------------------------------------------------------------------
// SubscriberRecord
// ---------------------------------------------------------------------------

void SubscriberRecord::setName(const char* value) {
  copyName(name, value);
}

bool SubscriberRecord::hasName(const char* value) const {
  char truncated[SUBSCRIBER_NAME_SIZE];
  copyName(truncated, value);
  return strncmp(name, truncated, SUBSCRIBER_NAME_SIZE) == 0;
}

// ---------------------------------------------------------------------------
// SubscriberStore
// ---------------------------------------------------------------------------

bool SubscriberStore::begin() {
  slots = 0;
  used = 0;

  if (!LittleFS.exists(SUBSCRIBERS_FILENAME)) {
    Serial.println(F("No subscriber file, starting with an empty list"));
    return true;
  }

  File file = LittleFS.open(SUBSCRIBERS_FILENAME, "r");
  if (!file) {
    Serial.println(F("Failed to open the subscriber file"));
    return false;
  }
  const size_t size = file.size();
  SubscriberFileHeader header = {};
  const bool headerRead = size >= sizeof(header) &&
                          (size_t)file.read((uint8_t*)&header, sizeof(header)) == sizeof(header);
  file.close();

  if (size == 0) {
    // Power was lost right after the file was created, before its first write
    // was committed: there is nothing to keep.
    LittleFS.remove(SUBSCRIBERS_FILENAME);
    return true;
  }
  if (size >= sizeof(header) && !headerRead) {
    Serial.println(F("Failed to read the subscriber file"));
    return false;
  }

  const bool valid = headerRead &&
                     header.magic == SUBSCRIBERS_FILE_MAGIC &&
                     header.version == SUBSCRIBERS_FILE_VERSION &&
                     header.recordSize == sizeof(SubscriberRecord);
  if (!valid) {
    // Keep the unknown file for manual inspection instead of deleting it.
    Serial.println(F("Subscriber file has an unknown format, moved to " SUBSCRIBERS_BAD_FILENAME
                     ", starting with an empty list"));
    LittleFS.remove(SUBSCRIBERS_BAD_FILENAME);
    LittleFS.rename(SUBSCRIBERS_FILENAME, SUBSCRIBERS_BAD_FILENAME);
    return true;
  }

  const size_t dataSize = size - sizeof(header);
  if (dataSize % sizeof(SubscriberRecord) != 0) {
    // Can not happen with LittleFS commits, but a partial tail is harmless: it
    // is ignored and overwritten by the next appended record.
    Serial.println(F("Subscriber file ends with a partial record, ignored"));
  }
  const size_t records = dataSize / sizeof(SubscriberRecord);
  if (records > SUBSCRIBERS_MAX) {
    // The file was written by a firmware with a larger SUBSCRIBERS_MAX. Other
    // modules size their per-slot data by SUBSCRIBERS_MAX, so the slots past it
    // are ignored; new subscribers may overwrite them.
    Serial.print(F("Subscriber file has "));
    Serial.print(records);
    Serial.print(F(" slots, only the first "));
    Serial.print(SUBSCRIBERS_MAX);
    Serial.println(F(" (SUBSCRIBERS_MAX) are used"));
    slots = SUBSCRIBERS_MAX;
  } else {
    slots = (uint16_t)records;
  }

  uint16_t counted = 0;
  if (!forEach(countVisitor, &counted)) {
    slots = 0;
    Serial.println(F("Failed to read the subscriber file"));
    return false;
  }
  used = counted;

  Serial.print(F("Subscribers: "));
  Serial.print(used);
  Serial.print(F(", slots: "));
  Serial.println(slots);
  return true;
}

int32_t SubscriberStore::find(int64_t chatId, SubscriberRecord* record) {
  if (chatId == 0) return -1;
  FindContext context = { chatId, -1, record };
  if (!forEach(findVisitor, &context)) return -1;
  return context.slot;
}

bool SubscriberStore::readNext(uint16_t& slot, SubscriberRecord& record) {
  NextContext context = { -1, &record };
  if (!forEach(nextVisitor, &context, slot) || context.slot < 0) return false;
  slot = (uint16_t)context.slot;
  return true;
}

bool SubscriberStore::forEach(Visitor visit, void* context, uint16_t firstSlot) {
  struct UsedOnly {
    Visitor visit;
    void* context;
  } usedOnly = { visit, context };

  return scan([](uint16_t slot, const SubscriberRecord& record, void* ctx) {
    const UsedOnly& inner = *static_cast<UsedOnly*>(ctx);
    return !record.isUsed() || inner.visit(slot, record, inner.context);
  }, &usedOnly, firstSlot);
}

bool SubscriberStore::scan(Visitor visit, void* context, uint16_t firstSlot) {
  if (firstSlot >= slots) return true;

  File file = LittleFS.open(SUBSCRIBERS_FILENAME, "r");
  if (!file) return false;
  if (!file.seek(slotOffset(firstSlot))) {
    file.close();
    return false;
  }

  SubscriberRecord batch[SCAN_BATCH];
  uint16_t slot = firstSlot;
  while (slot < slots) {
    const uint16_t batchCount = (slots - slot) < SCAN_BATCH ? (slots - slot) : SCAN_BATCH;
    const size_t bytes = batchCount * sizeof(SubscriberRecord);
    if ((size_t)file.read((uint8_t*)batch, bytes) != bytes) {
      file.close();
      return false;
    }
    for (uint16_t i = 0; i < batchCount; i++) {
      batch[i].name[SUBSCRIBER_NAME_SIZE - 1] = '\0'; // Never trust a string read from flash
      if (!visit(slot + i, batch[i], context)) {
        file.close();
        return true;
      }
    }
    slot += batchCount;
    yield(); // A long scan must not starve WiFi or trip the watchdog
  }

  file.close();
  return true;
}

StoreStatus SubscriberStore::add(int64_t chatId, const char* name, int32_t threadId, uint16_t* slot) {
  if (chatId == 0) return StoreStatus::NotFound;

  AddContext context = { chatId, -1, -1 };
  if (!scan(addVisitor, &context, 0)) return StoreStatus::IoError;

  if (context.existingSlot >= 0) {
    if (slot != nullptr) *slot = (uint16_t)context.existingSlot;
    return StoreStatus::Exists;
  }

  uint16_t target;
  if (context.freeSlot >= 0) {
    target = (uint16_t)context.freeSlot;
  } else if (slots < SUBSCRIBERS_MAX) {
    target = slots; // Append
  } else {
    return StoreStatus::Full;
  }

  SubscriberRecord record;
  record.clear();
  record.chatId = chatId;
  record.threadId = threadId;
  record.flags = SUBSCRIBER_FLAG_USED;
  record.setName(name);

  if (!writeSlot(target, record)) return StoreStatus::IoError;
  if (target == slots) slots++;
  used++;
  if (slot != nullptr) *slot = target;
  return StoreStatus::Ok;
}

StoreStatus SubscriberStore::update(uint16_t slot, const SubscriberRecord& record) {
  SubscriberRecord current;
  if (slot >= slots) return StoreStatus::NotFound;
  if (!readSlot(slot, current)) return StoreStatus::IoError;
  if (!current.isUsed() || current.chatId != record.chatId) return StoreStatus::NotFound;

  SubscriberRecord updated = record;
  updated.flags |= SUBSCRIBER_FLAG_USED;
  updated.name[SUBSCRIBER_NAME_SIZE - 1] = '\0';
  return writeSlot(slot, updated) ? StoreStatus::Ok : StoreStatus::IoError;
}

StoreStatus SubscriberStore::remove(int64_t chatId) {
  const int32_t slot = find(chatId);
  if (slot < 0) return StoreStatus::NotFound;
  return removeSlot((uint16_t)slot, chatId);
}

StoreStatus SubscriberStore::removeSlot(uint16_t slot, int64_t chatId) {
  SubscriberRecord record;
  if (slot >= slots) return StoreStatus::NotFound;
  if (!readSlot(slot, record)) return StoreStatus::IoError;
  if (!record.isUsed() || record.chatId != chatId) return StoreStatus::NotFound;

  record.clear(); // A free slot is all zeros, the name is not left behind
  if (!writeSlot(slot, record)) return StoreStatus::IoError;
  used--;
  return StoreStatus::Ok;
}

StoreStatus SubscriberStore::changeChatId(uint16_t slot, int64_t oldChatId, int64_t newChatId) {
  if (newChatId == 0 || slot >= slots) return StoreStatus::NotFound;
  SubscriberRecord record;
  if (!readSlot(slot, record)) return StoreStatus::IoError;
  if (!record.isUsed() || record.chatId != oldChatId) return StoreStatus::NotFound;

  if (find(newChatId) >= 0) {
    const StoreStatus status = removeSlot(slot, oldChatId);
    return status == StoreStatus::Ok ? StoreStatus::Exists : status;
  }

  record.chatId = newChatId;
  return writeSlot(slot, record) ? StoreStatus::Ok : StoreStatus::IoError;
}

StoreStatus SubscriberStore::clear() {
  if (LittleFS.exists(SUBSCRIBERS_FILENAME) && !LittleFS.remove(SUBSCRIBERS_FILENAME)) {
    return StoreStatus::IoError;
  }
  slots = 0;
  used = 0;
  return StoreStatus::Ok;
}

StoreStatus SubscriberStore::merge(SubscriberRecord* records, uint8_t count, MergeResult* results) {
  if (count > SUBSCRIBERS_MERGE_MAX) {
    count = SUBSCRIBERS_MERGE_MAX; // Callers keep their batches within the limit
  }

  bool skip[SUBSCRIBERS_MERGE_MAX];
  int32_t existing[SUBSCRIBERS_MERGE_MAX];
  bool changed[SUBSCRIBERS_MERGE_MAX];
  int32_t freeSlots[SUBSCRIBERS_MERGE_MAX];

  for (uint8_t i = 0; i < count; i++) {
    existing[i] = -1;
    changed[i] = false;
    skip[i] = true;
    results[i] = MergeResult::Failed;
    if (records[i].chatId == 0) {
      results[i] = MergeResult::Invalid;
      continue;
    }
    bool duplicate = false;
    for (uint8_t j = 0; j < i && !duplicate; j++) {
      duplicate = records[j].chatId == records[i].chatId;
    }
    if (duplicate) {
      results[i] = MergeResult::Duplicate;
      continue;
    }
    skip[i] = false;
  }

  MergeContext context = { records, count, skip, existing, changed, freeSlots, 0 };
  if (!scan(mergeVisitor, &context, 0)) {
    return StoreStatus::IoError;
  }

  File file;
  bool opened = false;
  bool ioError = false;
  uint8_t nextFree = 0;
  for (uint8_t i = 0; i < count; i++) {
    if (skip[i]) {
      continue;
    }

    const bool isNew = existing[i] < 0;
    uint16_t target;
    if (!isNew) {
      if (!changed[i]) {
        results[i] = MergeResult::Unchanged;
        continue;
      }
      target = (uint16_t)existing[i];
    } else {
      if (nextFree < context.freeCount) {
        target = (uint16_t)freeSlots[nextFree++];
      } else if (slots < SUBSCRIBERS_MAX) {
        target = slots; // Append
      } else {
        results[i] = MergeResult::Full;
        continue;
      }
      SubscriberRecord& record = records[i];
      record.flags = SUBSCRIBER_FLAG_USED;
      memset(record.reserved, 0, sizeof(record.reserved));
      if (record.name[0] == '\0') {
        record.setName("Guest");
      }
    }

    if (!opened) {
      file = openForWrite();
      opened = true;
      ioError = !file;
    }
    if (ioError) {
      continue; // Stays Failed
    }
    if (!file.seek(slotOffset(target)) ||
        file.write((const uint8_t*)&records[i], sizeof(SubscriberRecord)) != sizeof(SubscriberRecord)) {
      Serial.println(F("Failed to write a subscriber record (file system full?)"));
      ioError = true;
      continue;
    }

    results[i] = isNew ? MergeResult::Added : MergeResult::Updated;
    if (isNew) {
      if (target == slots) slots++;
      used++;
    }
  }
  if (file) {
    file.close(); // Commits the whole batch
  }

  if (ioError) {
    begin(); // Re-reads the counters from what was actually committed
    return StoreStatus::IoError;
  }
  return StoreStatus::Ok;
}

bool SubscriberStore::readSlot(uint16_t slot, SubscriberRecord& record) {
  File file = LittleFS.open(SUBSCRIBERS_FILENAME, "r");
  if (!file) return false;
  const bool ok = file.seek(slotOffset(slot)) &&
                  (size_t)file.read((uint8_t*)&record, sizeof(record)) == sizeof(record);
  file.close();
  record.name[SUBSCRIBER_NAME_SIZE - 1] = '\0';
  return ok;
}

File SubscriberStore::openForWrite() {
  if (LittleFS.exists(SUBSCRIBERS_FILENAME)) {
    File file = LittleFS.open(SUBSCRIBERS_FILENAME, "r+");
    if (!file) {
      Serial.println(F("Failed to open the subscriber file for writing"));
    }
    return file;
  }

  File file = LittleFS.open(SUBSCRIBERS_FILENAME, "w");
  if (!file) {
    Serial.println(F("Failed to create the subscriber file"));
    return file;
  }
  const SubscriberFileHeader header = {
    SUBSCRIBERS_FILE_MAGIC, SUBSCRIBERS_FILE_VERSION, sizeof(SubscriberRecord), 0
  };
  if (file.write((const uint8_t*)&header, sizeof(header)) != sizeof(header)) {
    file.close();
    LittleFS.remove(SUBSCRIBERS_FILENAME);
    Serial.println(F("Failed to create the subscriber file (file system full?)"));
    return File();
  }
  return file;
}

// `slot` may be equal to slotCount() to append a record.
bool SubscriberStore::writeSlot(uint16_t slot, const SubscriberRecord& record) {
  File file = openForWrite();
  if (!file) {
    return false;
  }

  const bool ok = file.seek(slotOffset(slot)) &&
                  file.write((const uint8_t*)&record, sizeof(record)) == sizeof(record);
  file.close(); // Commits the change
  if (!ok) {
    Serial.println(F("Failed to write a subscriber record (file system full?)"));
  }
  return ok;
}

const char* storeStatusToString(StoreStatus status) {
  switch (status) {
    case StoreStatus::Ok:       return "ok";
    case StoreStatus::Exists:   return "already exists";
    case StoreStatus::NotFound: return "not found";
    case StoreStatus::Full:     return "list is full";
    case StoreStatus::IoError:  return "storage error";
  }
  return "unknown";
}
