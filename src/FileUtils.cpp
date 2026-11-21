#include "FileUtils.h"

TelegramData telegramData;

void initializeFileSystem() {
  // Disable auto-format so a failed mount is logged explicitly. A mount failure
  // is expected on a fresh device or on the first boot after migrating from
  // SPIFFS (the old SPIFFS data is not readable by LittleFS and will be erased).
  LittleFSConfig cfg;
  cfg.setAutoFormat(false);
  LittleFS.setConfig(cfg);

  if (!LittleFS.begin()) {
    Serial.println("Failed to mount LittleFS (fresh device or SPIFFS migration), formatting...");
    if (LittleFS.format()) {
        Serial.println("File system formatted successfully. Trying to mount again...");
        if(LittleFS.begin()) {
            Serial.println("File system mounted successfully after formatting.");
        } else {
            Serial.println("Failed to mount file system after formatting.");
            return;
        }
    } else {
        Serial.println("Failed to format the file system.");
        return;
    }
  } else {
      Serial.println("File system mounted successfully on first attempt.");
  }

  // A leftover temp file means power was lost during a write. The main file is
  // still the last complete version, so the partial temp file is discarded.
  if (LittleFS.exists(TELEGRAM_DATA_TMP_FILENAME)) {
    Serial.println("Removing stale temp data file left by an interrupted write");
    LittleFS.remove(TELEGRAM_DATA_TMP_FILENAME);
  }
}

bool createTelegramDataFile()
{
  telegramData.adminId = USER_ADMIN_ID;
  telegramData.users.clear();
  telegramData.threads.clear();

  if (!saveTelegramDataToFile())
  {
    return false;
  }

  return true;
}

bool readTelegramDataFromFile() {
  File file = LittleFS.open(TELEGRAM_DATA_FILENAME, "r");
  if (!file) {
    Serial.println("Failed to open users file. Create new");
    return createTelegramDataFile();
  }

  // Parse directly from the file stream: no intermediate buffer of the full
  // file size is allocated.
  JsonDocument doc;
  DeserializationError error = deserializeJson(doc, file);
  file.close();
  if (error) {
    Serial.print("Failed to parse users file: ");
    Serial.println(error.c_str());
    return false;
  }

  telegramData.adminId = doc["adminId"].as<String>();

  // Clear the vectors before populating with new data
  telegramData.users.clear();
  for (JsonObject user : doc["users"].as<JsonArray>()) {
    telegramData.users.push_back({user["chat_id"].as<String>(), user["name"].as<String>()});
  }

  telegramData.threads.clear();
  for (JsonObject thread : doc["threads"].as<JsonArray>()) {
    telegramData.threads.push_back({thread["chat_id"].as<String>(), thread["thread_id"].as<String>()});
  }

  return true;
}

bool saveTelegramDataToFile() {
  JsonDocument doc;

  doc["adminId"] = telegramData.adminId;

  JsonArray users = doc["users"].to<JsonArray>();
  for (auto& user : telegramData.users) {
    JsonObject userObj = users.add<JsonObject>();
    userObj["chat_id"] = user.first;
    userObj["name"] = user.second;
  }

  JsonArray threads = doc["threads"].to<JsonArray>();
  for (auto& thread : telegramData.threads) {
    JsonObject threadObj = threads.add<JsonObject>();
    threadObj["chat_id"] = thread.first;
    threadObj["thread_id"] = thread.second;
  }

  if (doc.overflowed()) {
    Serial.println("Not enough memory to build users data");
    return false;
  }

  // Atomic write: serialize into a temp file first, then rename it over the
  // main file. LittleFS rename is atomic, so a power loss at any point leaves
  // either the old or the new complete file, never a truncated one.
  File file = LittleFS.open(TELEGRAM_DATA_TMP_FILENAME, "w");
  if (!file) {
    Serial.println("Failed to open temp users file for writing");
    return false;
  }

  size_t expected = measureJson(doc);
  size_t written = serializeJson(doc, file);
  file.close();

  if (written != expected) {
    Serial.println("Failed to write users file (file system full?)");
    LittleFS.remove(TELEGRAM_DATA_TMP_FILENAME);
    return false;
  }

  if (!LittleFS.rename(TELEGRAM_DATA_TMP_FILENAME, TELEGRAM_DATA_FILENAME)) {
    Serial.println("Failed to replace users file with the new version");
    LittleFS.remove(TELEGRAM_DATA_TMP_FILENAME);
    return false;
  }

  return true;
}

void addSubscribedUser(String chat_id, String user_name) {
  #ifdef YESVITLO_DEBUG
    Serial.println("User to add: ");
    Serial.print("ID: ");
    Serial.println(chat_id);
    Serial.print("Name: ");
    Serial.println(user_name);
  #endif

  for (auto& user : telegramData.users) {
    if (user.first == chat_id) {
      #ifdef YESVITLO_DEBUG
        Serial.println("User is in the list");
      #endif
      // If user is already in the list, update the name.
      // But if the name is Guest, do not update it
      if ( user.second != user_name && user_name != "Guest")
      {
        user.second = user_name;
        saveTelegramDataToFile();
      }
      return;
    }
  }

  // Add new user
  telegramData.users.push_back({chat_id, user_name});
  saveTelegramDataToFile();
}

void removeSubscribedUser(String chat_id) {
  for (auto it = telegramData.users.begin(); it != telegramData.users.end(); ++it) {
    if (it->first == chat_id) {
      telegramData.users.erase(it);
      saveTelegramDataToFile();
      return;
    }
  }
  Serial.println("User not found");
}

void addThreadForGroup(String chat_id, String thread_id) {
  #ifdef YESVITLO_DEBUG
    Serial.print("Adding thread ");
    Serial.print(thread_id);
    Serial.print(" for group ");
    Serial.println(chat_id);

  #endif
  for (auto& thread : telegramData.threads) {
    if (thread.first == chat_id) {
      if(thread.second != thread_id)
      {
        thread.second = thread_id;
        saveTelegramDataToFile();
      }
      return;
    }
  }

  telegramData.threads.push_back({chat_id, thread_id});
  saveTelegramDataToFile();
}

void removeThreadForGroup(String chat_id) {
  for (auto it = telegramData.threads.begin(); it != telegramData.threads.end(); ++it) {
    if (it->first == chat_id) {
      telegramData.threads.erase(it);
      saveTelegramDataToFile();
      return;
    }
  }
  Serial.println("Thread not found");
}
