#ifndef WEBPANEL_H
#define WEBPANEL_H

#include <ESP8266WebServer.h>

#include "Constants.h"

// HTTP server on port 80 with the setup page and its JSON API:
//   GET  /             setup page (WebPanelPage.h)
//   GET  /api/status   WiFi, setup access point, clock, Telegram, uptime, heap
//   GET  /api/config   current settings without the secrets
//   GET  /api/scan     WiFi networks; {"scanning":true} until the scan is done
//   POST /api/config   validates and saves the settings, then reboots
//
// Access: clients of the setup access point are trusted (they know its
// password, and opening it takes the button or a device without a config).
// On the home network every request needs Basic Auth PANEL_USER / the panel
// password. Plain HTTP: the password is only as safe as the local network.
//
// In the setup access point unknown URLs are redirected to the setup page, so
// phones open it automatically (captive portal).
class WebPanel {
public:
  // Call after wifiManager.begin().
  void begin();
  void loop();

  // Reboots after RESTART_DELAY_MS, letting the current response finish.
  void scheduleRestart();

private:
  bool isFromSetupAp();
  bool authorize();
  void sendJson(int code, const String& json);
  void sendError(int code, const char* message);

  void handleRoot();
  void handleStatus();
  void handleGetConfig();
  void handleScan();
  void handleSaveConfig();
  void handleNotFound();

  ESP8266WebServer server{80};
  bool restartPending = false;
  unsigned long restartRequestedAt = 0;
};

extern WebPanel webPanel;

#endif
