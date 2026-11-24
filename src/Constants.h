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
#define USER_ADMIN_ID "YOUR ID" // For now there are no methods to receive the bot owner ID. So put your ID here
#define BOTtoken "BOT TOKEN" // use yours token received from the Bot_father

// WiFi settings
#define WIFI_SSID "WIFI SSID" // use yours WiFi SSID (name)
#define WIFI_PASSWORD "WIFI PASSWORD" // use yours WiFi password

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