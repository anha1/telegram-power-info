#include "FileUtils.h"

bool initializeFileSystem() {
  // Disable auto-format so a failed mount is logged explicitly. A mount failure
  // is expected on a fresh device or on the first boot after migrating from
  // SPIFFS (the old SPIFFS data is not readable by LittleFS and will be erased).
  LittleFSConfig cfg;
  cfg.setAutoFormat(false);
  LittleFS.setConfig(cfg);

  if (LittleFS.begin()) {
    Serial.println("File system mounted successfully on first attempt.");
    return true;
  }

  Serial.println("Failed to mount LittleFS (fresh device or SPIFFS migration), formatting...");
  if (!LittleFS.format()) {
    Serial.println("Failed to format the file system.");
    return false;
  }
  Serial.println("File system formatted successfully. Trying to mount again...");
  if (!LittleFS.begin()) {
    Serial.println("Failed to mount file system after formatting.");
    return false;
  }
  Serial.println("File system mounted successfully after formatting.");
  return true;
}

bool writeFileAtomic(const char* path, const void* data, size_t size) {
  char tmpPath[32];
  snprintf(tmpPath, sizeof(tmpPath), "%s.tmp", path);

  File file = LittleFS.open(tmpPath, "w");
  if (!file) {
    return false;
  }
  const bool written = file.write((const uint8_t*)data, size) == size;
  file.close();
  if (!written) {
    LittleFS.remove(tmpPath);
    return false;
  }
  // LittleFS rename replaces an existing target atomically
  return LittleFS.rename(tmpPath, path);
}
