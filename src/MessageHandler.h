#ifndef MESSAGEHANDLER_H
#define MESSAGEHANDLER_H

#include <Arduino.h>

#include "Constants.h"
#include "SubscriberStore.h"
#include "EepromUtils.h"
#include "TelegramClient.h"

// Reads the bot token and the admin chat id from the config.
void setupTelegram();
// Sets the bot command menu. Called by updateNewMessages() until it succeeds.
bool registerBotCommands();

// Handles pending Telegram updates. Call only while the network is up.
void updateNewMessages();
// Result of the last getUpdates request as a short English text, for the web
// status page ("Not checked yet", "OK", "Error 401: Unauthorized ...").
String telegramPollStatus();
void handleUpdate(const TelegramUpdate& update);

void showStartMessage(int64_t chatId);
void showStatus(int64_t chatId);
void showAllData(int64_t chatId, const String& args);
void clearAllSubscribers(int64_t chatId);
void addSubscriber(int64_t chatId, const String& args);
void removeSubscriber(int64_t chatId, const String& args);
void setThread(int64_t chatId, const String& args);

// Sends a message to one chat. A message to a group goes to the topic saved for
// that group with /setthread.
bool sendMessage(int64_t chatId, const String& message, const char* parse_mode = nullptr);

String getDuration(time_t now, time_t time);

#endif
