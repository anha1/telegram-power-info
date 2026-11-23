#include "MessageHandler.h"

// Admin chat id parsed from USER_ADMIN_ID; 0 when it is not set, then nobody
// can use the admin commands.
static int64_t adminChatId = 0;

static bool isAdmin(int64_t chatId)
{
  return adminChatId != 0 && chatId == adminChatId;
}

// True when `text` is the bot command `command`, optionally followed by
// "@BotName" and/or arguments.
static bool isCommand(const String& text, const char* command)
{
  if (!text.startsWith(command))
  {
    return false;
  }
  const size_t length = strlen(command);
  return text.length() == length || text[length] == ' ' || text[length] == '@';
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

// Adds the chat to the subscribers, or refreshes its saved name. An empty name
// (unknown sender) never overwrites a saved one.
static void rememberChat(int64_t chatId, const String& name)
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
  telegram.begin(BOTtoken);

  if (!parseChatId(USER_ADMIN_ID, adminChatId) || adminChatId == 0)
  {
    adminChatId = 0;
    Serial.println("USER_ADMIN_ID is not a valid chat id, admin commands are disabled");
  }
}

void registerBotCommands()
{
  telegram.setMyCommands(F("["
                           "{\"command\":\"showstatus\",\"description\":\"Покаже поточний статус чи є світло\"},"
                           "{\"command\":\"start\",\"description\":\"Почати\"}"
                           "]"));
}

void updateNewMessages()
{
  #ifdef YESVITLO_DEBUG
    Serial.print("Free Heap before get updates: ");
    Serial.println(ESP.getFreeHeap());
  #endif

  // Bounded, so a long queue collected while the bot was offline does not
  // delay the power check; the rest is processed on the next polls.
  for (int i = 0; i < TELEGRAM_UPDATES_PER_POLL; i++)
  {
    TelegramUpdate update;
    TelegramResult result = telegram.getNextUpdate(update);
    if (!result.ok() || update.type == TelegramUpdateType::None)
    {
      break;
    }
    handleUpdate(update);
  }

  #ifdef YESVITLO_DEBUG
    Serial.print("Free Heap after get updates: ");
    Serial.println(ESP.getFreeHeap());
  #endif
}

void handleUpdate(const TelegramUpdate& update)
{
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

  rememberChat(chatId, chatTitle);

  if (isCommand(text, "/start"))
  {
    showStartMessage(chatId);
  }
  else if (isCommand(text, "/showstatus"))
  {
    showStatus(chatId);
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

void sendMessageToAllSubscribedUsers(const String& message)
{
  // Wait until Telegram is reachable, so a short network outage right after
  // the power change does not make every send fail.
  while (!telegram.getMe().ok())
  {
    delay(1000);
  }

  unsigned int sentInWindow = 0;
  SubscriberRecord record;
  // Slots do not move when a subscriber is removed, so removing one during the
  // loop does not skip the next.
  for (uint16_t slot = 0; subscribers.readNext(slot, record); slot++)
  {
    if (sentInWindow >= MESSAGES_LIMIT_PER_SECOND)
    {
      delay(BULK_MESSAGES_MTBS);
      sentInWindow = 0;
    }

    TelegramResult result = sendWithRetry(record.chatId, record.threadId, message, nullptr);
    sentInWindow++;

    if (!result.ok() && result.isChatUnreachable() &&
        subscribers.removeSlot(slot, record.chatId) == StoreStatus::Ok)
    {
      Serial.println("Chat is unreachable, removed from subscribers");
    }
  }
}

void showStartMessage(int64_t chatId)
{
  String welcome = "Привіт, я бот який підкаже чи є світло в Добрій Оселі.\n";
  welcome += "Можете надіслати мені одну з команд.\n";
  welcome += "/showstatus : Покаже поточний статус чи є світло\n";
  if (isAdmin(chatId))
  {
    welcome += "/showalldata [page] : Показати підписників (сторінками)\n";
    welcome += "/clearallsubscribers : Видалити всіх підписників\n";
    welcome += "/addsubscriber {chat_id} {user_name} : Додати підписника\n";
    welcome += "/removesubscriber {chat_id} : Видалити окремого підписника\n";
    welcome += "/setthread {chat_id} {thread_id} : Встановити thread_id для групи (0 - прибрати)\n";
  }
  // Plain text: the "_" in the parameter names would break Markdown parsing
  sendMessage(chatId, welcome);
}

void showStatus(int64_t chatId)
{
  EEPROM.get(EEPROM_ADDR, data);
  if (!isEepromValid(data)) {
    Serial.println("EEPROM error!");
    isEepromError = true;
    return;
  } else {
    isEepromError = false;
  }

  time_t now = time(nullptr);
  String durationText = getDuration(now, data.time);

  boolean isPowerNow = digitalRead(EXTERNAL_POWER_PROBE_PIN) == HIGH;
  if (isPowerNow) {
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
