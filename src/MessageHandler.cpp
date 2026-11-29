#include "MessageHandler.h"

#include "Config.h"

// Admin chat id from the config; 0 when it is not set, then nobody can use the
// admin commands.
static int64_t adminChatId = 0;

// The bot command menu is registered once per boot, after the first successful
// request (the network may not be up when the firmware starts).
static bool commandsRegistered = false;

// Result of the last getUpdates request, shown in the web setup page.
static bool hasPolled = false;
static TelegramResult lastPollResult;

// The bot's username without '@', read with getMe before the first poll.
// Telegram usernames are at most 32 characters.
static char botUsername[33] = "";

static bool isAdmin(int64_t chatId)
{
  return adminChatId != 0 && chatId == adminChatId;
}

// True when `text` is the bot command `command`, optionally followed by
// "@ThisBotName" and/or arguments.
static bool isCommand(const String& text, const char* command)
{
  if (!text.startsWith(command))
  {
    return false;
  }
  const size_t length = strlen(command);
  if (text.length() == length || text[length] == ' ')
  {
    return true;
  }
  if (text[length] != '@')
  {
    return false;
  }
  // "/stop@SomeBot": only a command addressed to this bot counts. In a group
  // the bot may see commands meant for the other bots there.
  const char* mention = text.c_str() + length + 1;
  const size_t nameLength = strlen(botUsername);
  if (nameLength == 0 || strncasecmp(mention, botUsername, nameLength) != 0)
  {
    return false;
  }
  return mention[nameLength] == '\0' || mention[nameLength] == ' ';
}

// The text after the command and the first space, trimmed.
static String commandArgs(const String& text)
{
  int spaceIdx = text.indexOf(' ');
  if (spaceIdx < 0)
  {
    return String();
  }
  String args = text.substring(spaceIdx + 1);
  args.trim();
  return args;
}

// Adds the chat to the subscribers (only /start does this), or refreshes its
// saved name. An empty name (unknown sender) never overwrites a saved one.
static void subscribeChat(int64_t chatId, const String& name)
{
  SubscriberRecord record;
  int32_t slot = subscribers.find(chatId, &record);
  if (slot < 0)
  {
    StoreStatus status = subscribers.add(chatId, name.length() > 0 ? name.c_str() : "Guest");
    if (status != StoreStatus::Ok && status != StoreStatus::Exists)
    {
      Serial.print("Failed to add subscriber: ");
      Serial.println(storeStatusToString(status));
    }
    return;
  }

  if (name.length() > 0 && !record.hasName(name.c_str()))
  {
    record.setName(name.c_str());
    subscribers.update((uint16_t)slot, record);
  }
}

// Refreshes the saved name of a chat that is already subscribed. Never adds a
// chat: a user who sent /stop stays unsubscribed until the next /start.
static void refreshChatName(int64_t chatId, const String& name)
{
  if (name.length() == 0)
  {
    return;
  }
  SubscriberRecord record;
  int32_t slot = subscribers.find(chatId, &record);
  if (slot >= 0 && !record.hasName(name.c_str()))
  {
    record.setName(name.c_str());
    subscribers.update((uint16_t)slot, record);
  }
}

// Sends a message, retrying a few times when the failure is transient (network,
// rate limit, Telegram server error).
static TelegramResult sendWithRetry(int64_t chatId, int32_t threadId, const String& message, const char* parse_mode)
{
  TelegramResult result;
  for (int attempt = 1; attempt <= SEND_MAX_ATTEMPTS; attempt++)
  {
    result = telegram.sendMessage(chatId, message, parse_mode, threadId);
    if (result.ok() || !result.isTransient() || attempt == SEND_MAX_ATTEMPTS)
    {
      break;
    }
    unsigned long waitMs = SEND_RETRY_DELAY_MS;
    if (result.retryAfter > 0)
    {
      waitMs = min((unsigned long)result.retryAfter * 1000UL, (unsigned long)SEND_MAX_RETRY_WAIT_MS);
    }
    delay(waitMs);
  }

  if (!result.ok())
  {
    Serial.print("Error sending message to: ");
    Serial.println(chatIdToString(chatId));
  }
  return result;
}

void setupTelegram()
{
  telegram.begin(config.botToken);
  if (!config.hasToken())
  {
    Serial.println("Bot token is not set, Telegram is disabled");
  }

  adminChatId = config.adminChatId;
  if (adminChatId == 0)
  {
    Serial.println("Admin chat id is not set, admin commands are disabled");
  }
}

bool registerBotCommands()
{
  return telegram.setMyCommands(F("["
                                  "{\"command\":\"showstatus\",\"description\":\"Покаже поточний статус чи є світло\"},"
                                  "{\"command\":\"start\",\"description\":\"Почати\"},"
                                  "{\"command\":\"stop\",\"description\":\"Відписатися від сповіщень\"}"
                                  "]")).ok();
}

String telegramPollStatus()
{
  if (!hasPolled)
  {
    return F("Not checked yet");
  }
  switch (lastPollResult.status)
  {
    case TelegramStatus::Ok:
      return F("OK");
    case TelegramStatus::NetworkError:
      return F("Network error, can not reach Telegram");
    case TelegramStatus::ServerError:
      return "Telegram server error (HTTP " + String(lastPollResult.errorCode) + ")";
    case TelegramStatus::ParseError:
      return F("Could not parse the Telegram response");
    case TelegramStatus::ApiError:
      break;
  }
  String text = "Error " + String(lastPollResult.errorCode);
  if (lastPollResult.description[0] != '\0')
  {
    text += ": ";
    text += lastPollResult.description;
  }
  if (lastPollResult.errorCode == 401 || lastPollResult.errorCode == 404)
  {
    text += F(" (check the bot token)");
  }
  return text;
}

void updateNewMessages()
{
  #ifdef YESVITLO_DEBUG
    Serial.print("Free Heap before get updates: ");
    Serial.println(ESP.getFreeHeap());
  #endif

  // Commands addressed as /command@name are matched against the username, so
  // updates wait until it is known.
  if (botUsername[0] == '\0')
  {
    TelegramResult result = telegram.getMe(botUsername, sizeof(botUsername));
    if (!result.ok() || botUsername[0] == '\0')
    {
      hasPolled = true;
      lastPollResult = result;
      return;
    }
    Serial.print("Bot username: @");
    Serial.println(botUsername);
  }

  // Bounded, so a long queue collected while the bot was offline does not
  // delay the power check; the rest is processed on the next polls.
  for (int i = 0; i < TELEGRAM_UPDATES_PER_POLL; i++)
  {
    TelegramUpdate update;
    TelegramResult result = telegram.getNextUpdate(update);
    // Only the first request of a poll says whether Telegram is reachable
    if (i == 0)
    {
      hasPolled = true;
      lastPollResult = result;
    }
    if (!result.ok() || update.type == TelegramUpdateType::None)
    {
      break;
    }
    handleUpdate(update);
  }

  if (lastPollResult.ok() && !commandsRegistered)
  {
    commandsRegistered = registerBotCommands();
  }

  #ifdef YESVITLO_DEBUG
    Serial.print("Free Heap after get updates: ");
    Serial.println(ESP.getFreeHeap());
  #endif
}

// The bot's own membership changed. "kicked" in a private chat means the user
// blocked the bot ("Delete and block"); "left"/"kicked" in a group or channel
// means the bot was removed. Either way the chat can not get messages any more.
// Being added to a group does not subscribe it: that takes /start.
static void handleMembershipChange(const TelegramUpdate& update)
{
  if (update.memberStatus != "kicked" && update.memberStatus != "left")
  {
    return;
  }
  if (subscribers.remove(update.chatId) == StoreStatus::Ok)
  {
    Serial.print("Bot was blocked or removed, unsubscribed: ");
    Serial.println(chatIdToString(update.chatId));
  }
}

// True when the sender of `update` may unsubscribe its group or channel: a
// group admin (also an anonymous one), or the bot admin.
static bool canManageChat(const TelegramUpdate& update)
{
  if (update.type == TelegramUpdateType::ChannelPost)
  {
    return true; // Only channel admins can post
  }
  if (update.senderChatId == update.chatId)
  {
    return true; // Sent on behalf of the group itself: an anonymous admin
  }
  if (update.fromId == 0)
  {
    return false;
  }
  if (isAdmin(update.fromId))
  {
    return true;
  }
  char status[16];
  TelegramResult result = telegram.getChatMemberStatus(update.chatId, update.fromId, status, sizeof(status));
  return result.ok() && (strcmp(status, "creator") == 0 || strcmp(status, "administrator") == 0);
}

static void stopSubscription(const TelegramUpdate& update)
{
  const int64_t chatId = update.chatId;
  const bool isPrivate = chatId > 0;
  if (!isPrivate && !canManageChat(update))
  {
    sendMessage(chatId, F("Відписати групу від сповіщень може лише адміністратор групи."));
    return;
  }

  SubscriberRecord record;
  if (subscribers.find(chatId, &record) < 0)
  {
    sendMessage(chatId, isPrivate ? F("Ви не підписані на сповіщення. Щоб підписатися, надішліть /start")
                                  : F("Група не підписана на сповіщення. Щоб підписати, надішліть /start"));
    return;
  }
  if (subscribers.remove(chatId) != StoreStatus::Ok)
  {
    sendMessage(chatId, F("Щось пішло не так, спробуйте пізніше."));
    return;
  }
  // The record is gone, so reply to the topic it had saved
  sendWithRetry(chatId, record.threadId,
                isPrivate ? F("Ви відписалися від сповіщень. Щоб підписатися знову, надішліть /start")
                          : F("Групу відписано від сповіщень. Щоб підписати знову, надішліть /start"),
                nullptr);
}

// /setthread sent by the bot admin inside a group: notifications for the group
// go to the topic the command was sent in (the General topic clears the thread).
static void setThreadHere(const TelegramUpdate& update)
{
  SubscriberRecord record;
  int32_t slot = subscribers.find(update.chatId, &record);
  const int32_t threadId = update.isTopicMessage ? update.messageThreadId : 0;
  if (slot < 0)
  {
    sendWithRetry(update.chatId, threadId, "The group is not subscribed, send /start first", nullptr);
    return;
  }

  record.threadId = threadId;
  if (subscribers.update((uint16_t)slot, record) == StoreStatus::Ok)
  {
    sendWithRetry(update.chatId, threadId,
                  threadId != 0 ? "Done, notifications go to this topic" : "Done, notifications go to the General topic",
                  nullptr);
  }
  else
  {
    sendWithRetry(update.chatId, threadId, "Something wrong, please try again (later?)", nullptr);
  }
}

void handleUpdate(const TelegramUpdate& update)
{
  if (update.type == TelegramUpdateType::MyChatMember)
  {
    handleMembershipChange(update);
    return;
  }
  if (update.type != TelegramUpdateType::Message && update.type != TelegramUpdateType::ChannelPost)
  {
    return;
  }

  const int64_t chatId = update.chatId;
  const String& text = update.text;
  // Groups and channels are named by their title, private chats by the user name
  const String& chatTitle = update.chatTitle.length() > 0 ? update.chatTitle : update.fromName;

  #ifdef YESVITLO_DEBUG
    Serial.print("Chat ID: ");
    Serial.println(chatIdToString(chatId));
    Serial.print("Chat Title: ");
    Serial.println(chatTitle);
    Serial.print("Text: ");
    Serial.println(text);
  #endif

  if (isCommand(text, "/start"))
  {
    subscribeChat(chatId, chatTitle);
    showStartMessage(chatId);
    return;
  }
  if (isCommand(text, "/stop"))
  {
    stopSubscription(update);
    return;
  }

  refreshChatName(chatId, chatTitle);

  if (isCommand(text, "/showstatus"))
  {
    showStatus(chatId);
  }
  else if (chatId < 0)
  {
    // In a group only /setthread is an admin command, the others would show
    // admin data to the whole group
    if (isCommand(text, "/setthread") && isAdmin(update.fromId))
    {
      const String args = commandArgs(text);
      if (args.length() == 0)
      {
        setThreadHere(update);
      }
      else
      {
        setThread(chatId, args);
      }
    }
  }
  else if (!isAdmin(chatId))
  {
    return;
  }
  else if (isCommand(text, "/clearallsubscribers"))
  {
    clearAllSubscribers(chatId);
  }
  else if (isCommand(text, "/showalldata"))
  {
    showAllData(chatId, commandArgs(text));
  }
  else if (isCommand(text, "/addsubscriber"))
  {
    addSubscriber(chatId, commandArgs(text));
  }
  else if (isCommand(text, "/removesubscriber"))
  {
    removeSubscriber(chatId, commandArgs(text));
  }
  else if (isCommand(text, "/setthread"))
  {
    setThread(chatId, commandArgs(text));
  }
}

// A subscriber is removed only when Telegram reports that the chat is
// permanently unreachable (bot blocked or kicked, chat deleted); a network
// problem never removes anyone.
bool sendMessage(int64_t chatId, const String& message, const char* parse_mode)
{
  int32_t threadId = 0;
  if (chatId < 0) // Only groups have topics
  {
    SubscriberRecord record;
    if (subscribers.find(chatId, &record) >= 0)
    {
      threadId = record.threadId;
    }
  }

  TelegramResult result = sendWithRetry(chatId, threadId, message, parse_mode);
  if (result.ok())
  {
    return true;
  }
  if (result.isChatUnreachable() && subscribers.remove(chatId) == StoreStatus::Ok)
  {
    Serial.println("Chat is unreachable, removed from subscribers");
  }
  return false;
}

void showStartMessage(int64_t chatId)
{
  String welcome = F("Привіт, я бот який підкаже чи є світло ");
  welcome += config.location;
  welcome += F(".\n");
  welcome += "Можете надіслати мені одну з команд.\n";
  welcome += "/showstatus : Покаже поточний статус чи є світло\n";
  welcome += F("/stop : Відписатися від сповіщень\n");
  if (isAdmin(chatId))
  {
    welcome += "/showalldata [page] : Показати підписників (сторінками)\n";
    welcome += "/clearallsubscribers : Видалити всіх підписників\n";
    welcome += "/addsubscriber {chat_id} {user_name} : Додати підписника\n";
    welcome += "/removesubscriber {chat_id} : Видалити окремого підписника\n";
    welcome += "/setthread {chat_id} {thread_id} : Встановити thread_id для групи (0 - прибрати)\n";
    welcome += F("/setthread (у гілці групи) : Надсилати сповіщення групи в цю гілку\n");
  }
  // Plain text: the "_" in the parameter names would break Markdown parsing
  sendMessage(chatId, welcome);
}

void showStatus(int64_t chatId)
{
  if (!isEepromValid(data)) {
    Serial.println("EEPROM error!");
    isEepromError = true;
    return;
  }

  time_t now = time(nullptr);
  String durationText = getDuration(now, data.time);

  // The announced (debounced) state, not the raw pin: a flicker in progress
  // must not contradict the last notification.
  if (data.isPowerOn) {
    sendMessage(chatId, MSG_POWER_ON_STATUS + durationText);
  } else {
    sendMessage(chatId, MSG_POWER_OFF_STATUS + durationText);
  }
}

void clearAllSubscribers(int64_t chatId)
{
  if (subscribers.clear() == StoreStatus::Ok)
  {
    sendMessage(chatId, "All users removed");
  }
  else
  {
    sendMessage(chatId, "Something wrong, please try again (later?)");
  }
}

namespace {

struct PageContext {
  String* text;
  uint16_t index;  // Index of the current subscriber among all subscribers
  uint16_t first;  // First index on the requested page
  uint16_t groups; // Groups and channels in the whole list
};

bool appendToPage(uint16_t, const SubscriberRecord& record, void* context)
{
  PageContext& page = *static_cast<PageContext*>(context);
  if (record.isGroup())
  {
    page.groups++;
  }
  if (page.index >= page.first && page.index < page.first + SUBSCRIBERS_PAGE_SIZE)
  {
    *page.text += chatIdToString(record.chatId);
    if (record.threadId != 0)
    {
      *page.text += " #";
      *page.text += record.threadId;
    }
    *page.text += ' ';
    *page.text += record.name;
    *page.text += '\n';
  }
  page.index++;
  return true; // Keep going: the group count needs the whole list
}

} // namespace

// Sends one page of the subscriber list: "chat_id [#thread] name" per line.
// A page is built in RAM, so its size is bounded by SUBSCRIBERS_PAGE_SIZE.
void showAllData(int64_t chatId, const String& args)
{
  long page = args.length() > 0 ? args.toInt() : 1;
  const uint16_t total = subscribers.count();
  const long pages = total == 0 ? 1 : (total + SUBSCRIBERS_PAGE_SIZE - 1) / SUBSCRIBERS_PAGE_SIZE;
  if (page < 1 || page > pages)
  {
    sendMessage(chatId, "Usage: /showalldata [page], pages: " + String(pages));
    return;
  }

  // Up to ~81 bytes per line: id (20) + " #thread" (12) + name (47) + separators,
  // plus the summary. The summary goes last, so the page is built in one buffer.
  String text;
  text.reserve(SUBSCRIBERS_PAGE_SIZE * 81 + 128);
  PageContext context = { &text, 0, (uint16_t)((page - 1) * SUBSCRIBERS_PAGE_SIZE), 0 };
  if (!subscribers.forEach(appendToPage, &context))
  {
    sendMessage(chatId, "Failed to read the subscriber list");
    return;
  }

  if (text.length() == 0)
  {
    text = "(empty)\n";
  }
  text += "\nPage " + String(page) + "/" + String(pages) + ". Subscribers: " + String(total) +
          " (groups: " + String(context.groups) + "), limit: " + String(subscribers.capacity());
  if (page < pages)
  {
    text += "\nNext: /showalldata " + String(page + 1);
  }
  sendMessage(chatId, text);
}

void addSubscriber(int64_t chatId, const String& args)
{
  int spaceIdx = args.indexOf(' ');
  String idText = spaceIdx < 0 ? args : args.substring(0, spaceIdx);
  String name = spaceIdx < 0 ? String() : args.substring(spaceIdx + 1);
  name.trim();

  int64_t newChatId;
  if (!parseChatId(idText, newChatId) || newChatId == 0)
  {
    sendMessage(chatId, "Usage: /addsubscriber {chat_id} {user_name}");
    return;
  }

  uint16_t slot;
  StoreStatus status = subscribers.add(newChatId, name.length() > 0 ? name.c_str() : "Guest", 0, &slot);
  if (status == StoreStatus::Ok)
  {
    sendMessage(chatId, "Subscriber added");
    return;
  }
  if (status != StoreStatus::Exists)
  {
    sendMessage(chatId, String("Subscriber not added: ") + storeStatusToString(status));
    return;
  }

  // Already subscribed: only the name can change
  SubscriberRecord record;
  if (name.length() > 0 && subscribers.find(newChatId, &record) >= 0 && !record.hasName(name.c_str()))
  {
    record.setName(name.c_str());
    if (subscribers.update(slot, record) == StoreStatus::Ok)
    {
      sendMessage(chatId, "Subscriber already exists, name updated");
      return;
    }
  }
  sendMessage(chatId, "Subscriber already exists");
}

void removeSubscriber(int64_t chatId, const String& args)
{
  int64_t removeChatId;
  if (!parseChatId(args, removeChatId))
  {
    sendMessage(chatId, "Usage: /removesubscriber {chat_id}");
    return;
  }

  StoreStatus status = subscribers.remove(removeChatId);
  if (status == StoreStatus::Ok)
  {
    sendMessage(chatId, "Subscriber removed");
  }
  else
  {
    sendMessage(chatId, String("Subscriber not removed: ") + storeStatusToString(status));
  }
}

void setThread(int64_t chatId, const String& args)
{
  int spaceIdx = args.indexOf(' ');
  int64_t groupId;
  int64_t threadId;
  if (spaceIdx < 0 ||
      !parseChatId(args.substring(0, spaceIdx), groupId) ||
      !parseChatId(args.substring(spaceIdx + 1), threadId) ||
      threadId < 0 || threadId > INT32_MAX)
  {
    sendMessage(chatId, "Usage: /setthread {chat_id} {thread_id}, thread_id 0 removes the thread");
    return;
  }

  SubscriberRecord record;
  int32_t slot = subscribers.find(groupId, &record);
  if (slot < 0)
  {
    sendMessage(chatId, "Subscriber not found, add it first with /addsubscriber");
    return;
  }

  record.threadId = (int32_t)threadId;
  if (subscribers.update((uint16_t)slot, record) == StoreStatus::Ok)
  {
    sendMessage(chatId, "Done");
  }
  else
  {
    sendMessage(chatId, "Something wrong, please try again (later?)");
  }
}

String getDuration(time_t now, time_t time)
{
  long timeDiff = now - time;
  int seconds = timeDiff % 60;
  int minutes = (timeDiff / 60) % 60;
  int hours = (timeDiff / 3600);

  return String(hours) + " год " + String(minutes) + " хв " + String(seconds) + " сек.";
}
