#ifndef WIFIMANAGER_H
#define WIFIMANAGER_H

#include <ESP8266WiFi.h>
#include <DNSServer.h>

#include "Constants.h"

// Keeps the device on the network without ever blocking loop().
//
// - With a WiFi network in the config: station mode. The SDK reconnects on its
//   own after a drop; the bot simply waits until the network is back. The
//   setup access point is NOT opened automatically, only with the button.
// - Without a WiFi network in the config (fresh device, factory reset): the
//   setup access point SETUP_AP_SSID_PREFIX + chip id, password
//   SETUP_AP_PASSWORD, with a captive portal that sends every page to the
//   setup page at 192.168.4.1. It stays open until the config is saved.
// - openSetupAp() (FLASH button): opens the same access point next to the
//   station connection. It closes after SETUP_AP_IDLE_TIMEOUT_MS without
//   clients. While a client is connected and the station is not, station
//   reconnect attempts are paused: they make the radio hop channels and drop
//   the phone that is filling in the setup page. The pause lasts at most
//   SETUP_AP_STATION_PAUSE_MS, so a client left connected can not keep the
//   bot offline; it is not repeated until all clients have left.
//
// Also starts NTP and announces the hostname over mDNS (http://<hostname>.local).
class WifiManager {
public:
  // Call after loadConfig().
  void begin();
  void loop();

  // Opens the setup access point (no-op when it is already open).
  void openSetupAp();

  bool isConnected() const { return WiFi.status() == WL_CONNECTED; }
  bool isSetupApActive() const { return apActive; }
  // The wall clock was set by NTP. TLS certificate checks (Telegram) and the
  // power change times need it.
  bool isTimeSynced() const { return timeSynced; }

  const char* setupApSsid() const { return apSsid; }

private:
  void startAp(bool closeWhenIdle);
  void stopAp();
  void pauseStation();
  void resumeStation();

  DNSServer dns;
  char apSsid[24] = "";
  bool apActive = false;
  bool apCloseWhenIdle = false;
  unsigned long apIdleSince = 0;
  unsigned long lastApCheck = 0;
  bool stationPaused = false;
  unsigned long stationPausedAt = 0;
  bool stationPauseUsed = false; // The pause timed out, no new one until all clients leave
  bool wasConnected = false;
  bool mdnsStarted = false;
  bool timeSynced = false;
};

extern WifiManager wifiManager;

#endif
