#include "WifiManager.h"

#include <ESP8266mDNS.h>

#include "Config.h"

#define DNS_PORT 53
#define AP_CHECK_INTERVAL_MS 500

WifiManager wifiManager;

void WifiManager::begin() {
  snprintf(apSsid, sizeof(apSsid), SETUP_AP_SSID_PREFIX "%04X", (unsigned)(ESP.getChipId() & 0xFFFF));

  // The config file is the only place for WiFi credentials: never let the SDK
  // store them in its own flash area (it would also auto-connect with them).
  WiFi.persistent(false);
  WiFi.setAutoReconnect(true);
  WiFi.hostname(config.hostname);

  // Non-blocking: the clock is set in the background once the network is up
  configTime(0, 0, "pool.ntp.org", "time.google.com");

  if (config.hasWifi()) {
    Serial.print(F("WiFi: connecting to "));
    Serial.println(config.wifiSsid);
    WiFi.mode(WIFI_STA);
    WiFi.begin(config.wifiSsid, config.wifiPassword);
  } else {
    Serial.println(F("WiFi: no network configured"));
    startAp(false);
  }
}

void WifiManager::openSetupAp() {
  if (apActive) {
    apIdleSince = millis(); // Restart the idle timeout
    return;
  }
  startAp(config.hasWifi());
}

void WifiManager::startAp(bool closeWhenIdle) {
  // AP+STA even without a configured network: scanning for networks for the
  // setup page needs the station interface.
  WiFi.mode(WIFI_AP_STA);
  if (!config.hasWifi()) {
    // Drops credentials the SDK may still hold from an older firmware (it
    // stored them in flash), so the station does not join a network on its
    // own. Only the current config is cleared, the flash copy is not written.
    WiFi.disconnect();
  }
  if (!WiFi.softAP(apSsid, SETUP_AP_PASSWORD)) {
    Serial.println(F("WiFi: failed to start the setup access point"));
    return;
  }
  dns.setErrorReplyCode(DNSReplyCode::NoError);
  dns.start(DNS_PORT, "*", WiFi.softAPIP());

  apActive = true;
  apCloseWhenIdle = closeWhenIdle;
  apIdleSince = millis();
  Serial.print(F("WiFi: setup access point "));
  Serial.print(apSsid);
  Serial.print(F(" at http://"));
  Serial.println(WiFi.softAPIP());
}

void WifiManager::stopAp() {
  dns.stop();
  WiFi.softAPdisconnect(true);
  apActive = false;
  stationPauseUsed = false;
  if (stationPaused) {
    resumeStation();
  }
  Serial.println(F("WiFi: setup access point closed"));
}

void WifiManager::pauseStation() {
  stationPaused = true;
  stationPausedAt = millis();
  WiFi.setAutoReconnect(false);
  WiFi.disconnect();
  Serial.println(F("WiFi: setup client connected, station reconnects paused"));
}

void WifiManager::resumeStation() {
  stationPaused = false;
  WiFi.setAutoReconnect(true);
  WiFi.begin(config.wifiSsid, config.wifiPassword);
  Serial.println(F("WiFi: station reconnects resumed"));
}

void WifiManager::loop() {
  if (apActive) {
    dns.processNextRequest();

    if (millis() - lastApCheck >= AP_CHECK_INTERVAL_MS) {
      lastApCheck = millis();
      const uint8_t clients = WiFi.softAPgetStationNum();

      if (config.hasWifi()) {
        if (clients == 0) {
          stationPauseUsed = false;
          if (stationPaused) {
            resumeStation();
          }
        } else if (stationPaused) {
          if (millis() - stationPausedAt >= SETUP_AP_STATION_PAUSE_MS) {
            Serial.println(F("WiFi: setup client still connected, station pause timed out"));
            stationPauseUsed = true;
            resumeStation();
          }
        } else if (!stationPauseUsed && !isConnected()) {
          pauseStation();
        }
      }

      if (clients > 0) {
        apIdleSince = millis();
      } else if (apCloseWhenIdle && millis() - apIdleSince >= SETUP_AP_IDLE_TIMEOUT_MS) {
        stopAp();
      }
    }
  }

  const bool connected = isConnected();
  if (connected != wasConnected) {
    wasConnected = connected;
    if (connected) {
      Serial.print(F("WiFi: connected, IP "));
      Serial.println(WiFi.localIP());
      if (!mdnsStarted && MDNS.begin(config.hostname)) {
        MDNS.addService("http", "tcp", 80);
        mdnsStarted = true;
      }
    } else {
      Serial.println(F("WiFi: disconnected"));
    }
  }
  if (mdnsStarted) {
    MDNS.update();
  }

  if (!timeSynced && time(nullptr) >= (time_t)MIN_VALID_TIME) {
    timeSynced = true;
    Serial.print(F("Time synced: "));
    Serial.println((uint32_t)time(nullptr));
  }
}
