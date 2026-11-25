#ifndef WEBPANEL_H
#define WEBPANEL_H

#include <ESP8266WebServer.h>

#include "Constants.h"

// HTTP server on port 80 with the web panel (WebPanelPage.h) and its JSON API:
//   GET  /                         the panel page
//   GET  /api/status               power, broadcast, WiFi, Telegram, storage, heap
//   GET  /api/config               current settings without the secrets
//   POST /api/config               validates and saves the settings; reboots
//                                  unless only the location changed
//   GET  /api/scan                 WiFi networks; {"scanning":true} until done
//   GET  /api/subscribers          ?page=N&q=text: one page of the list, the
//                                  search matches the chat id or the name
//   POST /api/subscribers/add      chat_id, name, thread_id
//   POST /api/subscribers/update   chat_id, name (empty keeps it), thread_id
//   POST /api/subscribers/remove   chat_id
//   GET  /api/subscribers/export   the whole list as a JSON file, streamed
//   POST /api/subscribers/import   JSON array of up to SUBSCRIBERS_MERGE_MAX
//                                  {chat_id, thread_id, name}, merged into
//                                  the list (the page sends a file in batches)
//   POST /api/reboot
//
// Access: clients of the setup access point are trusted (they know its
// password, and opening it takes the button or a device without a config).
// On the home network every request needs Basic Auth PANEL_USER / the panel
// password. Plain HTTP: the password is only as safe as the local network.
// Every POST also needs the X-Requested-With header: a browser does not let
// another web site add it without the device's consent (CORS), so a page on
// the internet can not use the saved password to change anything here.
//
// In the setup access point unknown URLs are redirected to the panel, so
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
  // authorize() plus the X-Requested-With check for requests that change something.
  bool authorizeChange();
  void sendJson(int code, const String& json);
  void sendError(int code, const char* message);
  void sendError(int code, const __FlashStringHelper* message);
  void sendOk();

  void handleRoot();
  void handleStatus();
  void handleGetConfig();
  void handleScan();
  void handleSaveConfig();
  void handleListSubscribers();
  void handleAddSubscriber();
  void handleUpdateSubscriber();
  void handleRemoveSubscriber();
  void handleExport();
  void handleImport();
  void handleReboot();
  void handleNotFound();

  ESP8266WebServer server{80};
  bool restartPending = false;
  unsigned long restartRequestedAt = 0;
};

extern WebPanel webPanel;

#endif
