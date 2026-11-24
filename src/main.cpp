#include "Constants.h"
#include "Config.h"
#include "WifiManager.h"
#include "WebPanel.h"
#include "SetupButton.h"
#include "FileUtils.h"
#include "EepromUtils.h"
#include "MessageHandler.h"
#include "ExternalPowerChecker.h"
#include "Broadcaster.h"

// Settings are entered in the web setup page (see Config.h); Constants.h only
// holds defaults and limits.

unsigned long bot_lasttime; // last time Telegram updates were polled
bool isPowerStateLoaded = false;

void setup() {
  // General
  Serial.begin(115200);
  Serial.println();

  pinMode(EXTERNAL_POWER_PROBE_PIN, INPUT);
  setupButtonBegin();

  // EEPROM (1): the power state is read once the clock is set, see loop()
  initializeEEPROM();

  // File system, config and subscribers. A storage failure is logged but does
  // not stop the device: it still starts the setup access point.
  const bool hasFileSystem = initializeFileSystem();
  if (hasFileSystem) {
    loadConfig();
  } else {
    config.setDefaults();
  }
  if (!hasFileSystem || !subscribers.begin())
  {
    Serial.println("Subscriber storage is not available");
  }
  // Continues a broadcast that a reboot interrupted
  broadcaster.begin();

  setupTelegram();

  // Network: neither call waits for a connection
  wifiManager.begin();
  webPanel.begin();
}

// Every step is short: the button and power checks are pin reads, the web
// panel serves at most one request, a broadcast step sends at most one message,
// and a poll handles a bounded number of updates.
void loop() {
  setupButtonLoop();
  wifiManager.loop();
  webPanel.loop();

  // The power change times need the wall clock. Until NTP sets it (the first
  // time the network is up) power changes are not tracked; the state saved in
  // EEPROM is compared with the pin once the clock is valid.
  if (!wifiManager.isTimeSynced()) {
    return;
  }
  if (!isPowerStateLoaded) {
    initializeEEPROMData();
    isPowerStateLoaded = true;
  }
  readExternalPower();

  if (!config.hasToken() || !wifiManager.isConnected()) {
    return;
  }
  broadcaster.loop();

  if (millis() - bot_lasttime > BOT_MTBS)
  {
    updateNewMessages();
    bot_lasttime = millis();
  }
}
