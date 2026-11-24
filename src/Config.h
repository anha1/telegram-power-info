#ifndef CONFIG_H
#define CONFIG_H

#include <Arduino.h>

#include "Constants.h"

// Device settings entered in the web setup page and stored in CONFIG_FILENAME
// as JSON. Read once at boot into the global `config`; a change is saved to the
// file and applied by a reboot, so the rest of the firmware can treat the
// values as constant.
//
// Sizes are in bytes incl. the terminating NUL (UTF-8 text).
#define CONFIG_SSID_SIZE 33          // 802.11 limit: 32 bytes
#define CONFIG_WIFI_PASSWORD_SIZE 65 // WPA2: 8..63 characters, or a 64 hex digit key
#define CONFIG_TOKEN_SIZE 64         // Bot tokens are ~46 characters
#define CONFIG_PANEL_PASSWORD_SIZE 33
#define CONFIG_LOCATION_SIZE 96
#define CONFIG_HOSTNAME_SIZE 33

#define CONFIG_PANEL_PASSWORD_MIN 4

struct Config {
  char wifiSsid[CONFIG_SSID_SIZE];
  char wifiPassword[CONFIG_WIFI_PASSWORD_SIZE]; // Empty for an open network
  char botToken[CONFIG_TOKEN_SIZE];             // Empty: Telegram is disabled
  int64_t adminChatId;                          // 0: nobody can use the admin commands
  char panelPassword[CONFIG_PANEL_PASSWORD_SIZE];
  char location[CONFIG_LOCATION_SIZE];          // Completes "...чи є світло " in the /start message
  char hostname[CONFIG_HOSTNAME_SIZE];          // DHCP and mDNS name: http://<hostname>.local

  // Resets every field to its default (no WiFi, no token).
  void setDefaults();

  // The device knows which WiFi network to join. Without it the device starts
  // the setup access point.
  bool hasWifi() const { return wifiSsid[0] != '\0'; }
  bool hasToken() const { return botToken[0] != '\0'; }

  // Checks every field. Returns nullptr when the config can be saved, or a
  // short English message naming the first invalid field.
  const char* validate() const;
};

extern Config config;

// Reads CONFIG_FILENAME into `config`. A missing file leaves the defaults; a
// file that can not be parsed is renamed to CONFIG_BAD_FILENAME. Returns true
// when a config file was loaded.
bool loadConfig();

// Validates `newConfig` and writes it to CONFIG_FILENAME atomically. The global
// `config` is not changed: the new values take effect after a reboot.
bool saveConfig(const Config& newConfig);

// Deletes CONFIG_FILENAME (factory reset). Subscribers are kept.
bool deleteConfig();

// Telegram bot token format: "<bot id>:<secret>".
bool isValidBotToken(const char* token);

#endif
