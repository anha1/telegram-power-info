#ifndef CONSTANTS_H
#define CONSTANTS_H

// DEBUG settings
//#define YESVITLO_DEBUG 1 // uncomment to receive debug messages from bot

// EEPROM settings
#define EEPROM_ADDR 0 
#define MAGIC_NUMBER 0xCAFEBABE

// Telegram settings
#define MAX_MESSAGE_LENGTH 4096 // Telegram limit for the text of one message
#define TELEGRAM_TIMEOUT_MS 10000 // Max wait for the next byte of a Telegram response
#define TELEGRAM_UPDATES_PER_POLL 20 // Max incoming messages handled per poll, the rest wait for the next poll
#define SEND_MAX_ATTEMPTS 3 // Attempts per message when the failure is transient (network, rate limit)
#define SEND_RETRY_DELAY_MS 1000 // Pause between attempts
#define SEND_MAX_RETRY_WAIT_MS 30000 // Upper bound for the pause Telegram asks for with retry_after

// Configuration (see Config.h). WiFi, bot token, admin id and the panel
// password are entered in the web setup page, never compiled in.
#define CONFIG_FILENAME "/config.json"
#define CONFIG_BAD_FILENAME "/config.bad"        // A config file that can not be parsed is moved here
#define DEFAULT_LOCATION "в Добрій Оселі"         // Completes "...чи є світло " in the /start message
#define DEFAULT_HOSTNAME "ye-svitlo"              // http://ye-svitlo.local

// WiFi and the setup access point (see WifiManager.h)
#define SETUP_AP_SSID_PREFIX "YeSvitlo-"          // Followed by 4 hex digits of the chip id
#define SETUP_AP_PASSWORD "yesvitlo"              // WPA2, at least 8 characters
#define SETUP_AP_IDLE_TIMEOUT_MS 600000UL         // An AP opened with the button closes after 10 min without clients
#define SETUP_AP_STATION_PAUSE_MS 300000UL        // Max time station reconnects wait for a setup client (5 min)
#define WIFI_SCAN_MAX_RESULTS 20                  // Networks listed in the setup page, strongest first

// Setup button: the FLASH button on GPIO0 (pulled up, pressed = LOW). Only
// works after boot: holding it while the chip starts enters the flash mode.
#define SETUP_BUTTON_PIN 0
#define SETUP_BUTTON_AP_MS 5000                   // Hold 5..15 s: open the setup access point
#define SETUP_BUTTON_RESET_MS 15000               // Hold 15+ s: delete the config and reboot
#define STATUS_LED_PIN 2                          // Blue LED of the ESP-12 module, LOW = on

// Web panel (see WebPanel.h)
#define PANEL_USER "admin"                        // Basic Auth user, the password is set in the setup page
#define RESTART_DELAY_MS 1500                     // Lets the HTTP response leave before a reboot
#define PANEL_PAGE_SIZE 25                        // Subscribers per page of the web panel list
#define PANEL_SEARCH_MAX 47                       // Max bytes of a subscriber search query
#define PANEL_EXPORT_FILENAME "ye-svitlo-subscribers.json"

// Wall clock: NTP time below this is treated as "not synced yet" (2024-01-01)
#define MIN_VALID_TIME 1704067200UL

// Text messages
#define MSG_POWER_ON "🟢 З'явилося світло 💡\nЧас відсутності: "
#define MSG_POWER_OFF "🔴 Світло зникло 🔦\nЧас присутності: "
#define MSG_POWER_ON_STATUS "🟢 Зараз світло є 💡\nвже: "
#define MSG_POWER_OFF_STATUS "🔴 Зараз світла немає 🔦\nвже: "

// Power probe pin
#define EXTERNAL_POWER_PROBE_PIN 4 // GPIO4
#define POWER_DEBOUNCE_MS 3000     // A new power state must stay stable this long before it is announced

// Subscriber storage
#define SUBSCRIBERS_FILENAME "/subs.bin"         // Fixed-size subscriber records, see SubscriberStore.h
#define SUBSCRIBERS_BAD_FILENAME "/subs.bad"     // A subscriber file with an unknown format is moved here
#define SUBSCRIBERS_MAX 2000                     // Max subscribers (64 bytes of flash each)
#define SUBSCRIBERS_PAGE_SIZE 30                 // Subscribers per /showalldata message, keeps it under 4096 chars
#define SUBSCRIBERS_MERGE_MAX 20                 // Records per import batch (SubscriberStore::merge, web import)

// Broadcast (see Broadcaster.h)
#define BROADCAST_FILENAME "/broadcast.bin"      // State of the running broadcast, to resume it after a reboot
#define BROADCAST_TEXT_SIZE 512                  // Max broadcast text in bytes, incl. the terminating NUL
#define BROADCAST_RETRY_PASSES 2                 // Extra passes over subscribers whose send failed transiently
#define BROADCAST_RETRY_PASS_DELAY_MS 10000      // Pause before each retry pass
#define BROADCAST_BACKOFF_MIN_MS 2000            // First pause after a network error, doubled up to the max
#define BROADCAST_BACKOFF_MAX_MS 60000
#define BROADCAST_CHECKPOINT_EVERY 10            // Save the broadcast state after this many subscribers

#define BOT_MTBS 5000                                 // time between Telegram update polls, 5 seconds


#endif // CONSTANTS_H