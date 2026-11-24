#include "Constants.h"
#include "WifiManager.h"
#include "FileUtils.h"
#include "EepromUtils.h"
#include "MessageHandler.h"
#include "ExternalPowerChecker.h"
#include "Broadcaster.h"

// Set settings in Constants.h

unsigned long bot_lasttime; // last time Telegram updates were polled

void setup() {
  // General
  Serial.begin(115200);
  Serial.println();

  pinMode(EXTERNAL_POWER_PROBE_PIN, INPUT);
  configTime(0, 0, "pool.ntp.org"); // get UTC time via NTP
  setupTelegram();

  // EEPROM (1)
  initializeEEPROM();

  // File system and subscribers. A storage failure is logged but does not stop
  // the bot: /showstatus and the admin commands keep working.
  if (!initializeFileSystem() || !subscribers.begin())
  {
    Serial.println("Subscriber storage is not available");
  }
  // Continues a broadcast that a reboot interrupted
  broadcaster.begin();

  // Wifi:
  initializeWiFi();

  // RTC initialization for correct time
  Serial.print("Retrieving time: ");
  time_t now = time(nullptr);
  Serial.println(now);
  while (now < 24 * 3600) {
    Serial.print(".");
    delay(100);
    now = time(nullptr);
  }
  Serial.println();
  Serial.print("Time: ");
  Serial.println(now);

  // EEPROM (2)
  initializeEEPROMData();

  // Telegram bot
  registerBotCommands();
}

// Every step is short: the power check is a pin read, a broadcast step sends at
// most one message, and a poll handles a bounded number of updates.
void loop() {
  readExternalPower();
  broadcaster.loop();

  if (millis() - bot_lasttime > BOT_MTBS)
  {
    updateNewMessages();
    bot_lasttime = millis();
  }
}
