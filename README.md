# ESP8266 Telegram Power Info

An ESP8266 device that sends a Telegram message to its subscribers when the power goes out or comes back on.

- People subscribe by sending `/start` to the bot and unsubscribe with `/stop`. Groups (including forum topics) and channels can subscribe too.
- Every message says how long the previous state lasted, e.g. "🟢 З'явилося світло 💡 Час відсутності: ...".
- Everything is set up in a web page on the device: no passwords or tokens are compiled into the firmware.
- A web panel shows the power state and the broadcast progress, and manages the subscriber list (search, add, edit, remove, export, import).
- Built for the ESP8266 limits: the subscriber list is never loaded into RAM, and a broadcast to thousands of chats does not block the bot.

## Contents

- [Hardware](#hardware)
- [Enclosure](#enclosure)
- [Building and Flashing](#building-and-flashing)
- [First Setup](#first-setup)
- [Web Panel and Settings](#web-panel-and-settings)
- [Bot Commands](#bot-commands)
- [How Notifications Are Sent](#how-notifications-are-sent)
- [Data Storage](#data-storage)
- [Upgrading From an Older Firmware](#upgrading-from-an-older-firmware)
- [Customization](#customization)

## Hardware

WiFi must work at the moment the power changes, so the WiFi router needs a UPS. The ESP8266 also needs backup power to send the message. There are two ways to do this.

### Approach 1. A Li-Ion Battery for the ESP8266

This can be done with a regular 3.7V Li-Ion battery and a charging board (e.g., TC4056). See this [video](https://www.youtube.com/watch?v=Lk__xTxLlY0) for details. To reduce the supply voltage to 3.3V, a voltage regulator like the MCP1700-3302E can be used, as shown in this [video](https://www.youtube.com/watch?v=Z-36HflHotU). To power the ESP8266, two MCP1700-3302E regulators can be used in parallel. A DC-DC module based on the AMS1117 also works, but it may give less than 3V, and the ESP8266 then works unstably.

Be careful with batteries: a short circuit can be dangerous. A single 5V power adapter can both charge the battery and detect power outages.

**Materials:**

- ESP8266 board
- TC4056/TP4056/TP4057 charging module with protection (make sure the module has protection)
- Two MCP1700-3302E voltage regulators or a DC-DC module based on AMS1117
- Two resistors: R1 = 1K, R2 = 2K (or other values with the same ratio; e.g., two 1K resistors in series)
- Electrolytic capacitor (~1000µF, mind the polarity) if using MCP1700-3302E
- Ceramic capacitor (~100nF, any type) if using MCP1700-3302E
- Phone USB charger and MicroUSB/Type-C cable

![Diagram](ESP8266-12.png)

### Approach 2. Two Power Supplies, an ESP8266 Board With USB Input

Use two 5V power supplies: one connected directly, to detect power loss, and another connected to a UPS, to power the ESP8266. The grounds of both supplies must be connected.

Backup power is needed only to send the messages (even 1 minute is enough), not for the whole outage.

![Schematic](schematic.png)

### Power Probe

The power probe goes to **GPIO4** (`EXTERNAL_POWER_PROBE_PIN` in `Constants.h`): HIGH means the power is on. A voltage divider (two resistors, 2*R1 = R2) lowers the 5V of the probe to 3.3V. Do not apply 5V directly to an input pin.

A change is announced only after the new state has been stable for 3 seconds (`POWER_DEBOUNCE_MS`), so short flickers do not send messages.

### ESP8266 Without USB

**Required connections:**

1. Connect GND and GPIO15 using a 10kΩ resistor
2. Connect VCC and CH_PD using a 10kΩ resistor
3. Connect VCC and REST using a 10kΩ resistor

**For the firmware upload:**

1. Connect VCC and GPIO0 using a 10kΩ resistor
2. Connect GND and GPIO0 using a button (firmware button). The firmware also uses this button for the setup network and the factory reset, see [FLASH Button](#flash-button)
3. Connect VCC and REST using a button (reset button)
4. Connect VCC and the 3.3V output of the USB UART converter
5. Connect GND to the GND output of the USB UART converter
6. Connect TXD (GPIO1) to the RXD output of the USB UART converter
7. Connect RXD (GPIO3) to the TXD output of the USB UART converter

**To enter the firmware upload mode:**

1. Connect the USB UART converter to the computer
2. Press and hold the Reset button
3. Press and hold the Firmware button
4. Release the Reset button
5. Release the Firmware button

![Diagram](ESP8266_firmware.png)

## Enclosure

The [3d](3d/) folder has a 3D-printable enclosure for the device:

| File | Contents |
|---|---|
| [`esp8266 power bot.stl`](3d/esp8266%20power%20bot.stl) | The model, ready for a slicer. One body, 98.4 × 52.4 × 26 mm outside. |
| [`esp8266 poweron bot.f3d`](3d/esp8266%20poweron%20bot.f3d) | The Autodesk Fusion source. Open it to change the model, then export a new STL. |

The STL is in millimeters. Before printing, check that your board, charging module and wires fit, and change the model in Fusion if they do not.

## Building and Flashing

The project uses [PlatformIO](https://platformio.org/) (board `esp12e`, Arduino framework, LittleFS). The only library is ArduinoJson 7; PlatformIO installs it on its own.

1. Install VSCode and the PlatformIO extension. Restart VSCode after the installation.
2. Open the project folder and set `upload_port` in `platformio.ini` to the COM port of your board or USB UART converter.
3. Open PlatformIO from the left sidebar and select **Upload** (or **Upload and Monitor** to see the log at 115200 baud).

There is no file system image to upload. On the first boot the firmware formats the file system by itself.

## First Setup

1. Create a bot with [@BotFather](https://t.me/BotFather) and copy its token (looks like `123456789:AAE...`).
2. Find your Telegram user id (e.g. with [@userinfobot](https://t.me/userinfobot)). It becomes the admin chat id.
3. Power the device. Without a saved configuration it opens the WiFi network `YeSvitlo-XXXX` (password `yesvitlo`).
4. Connect to it with a phone or laptop. The setup page opens by itself; if it does not, open `http://192.168.4.1`.
5. Pick your WiFi network (the **Scan** button lists nearby networks) and enter its password, the bot token, the admin chat id, a panel password and the location, then press **Save**. The device reboots.
6. The device joins your WiFi. The web panel is now at `http://ye-svitlo.local` (or the IP address your router gave the device), protected with the user name `admin` and the panel password.
7. Send `/start` to your bot. You are now subscribed, and as the admin you also see the admin commands.

The bot token may be left empty in step 5 to get the device online first: Telegram stays off until a token is saved.

The device tracks power changes once it has set its clock over the internet (NTP) after a boot. If the power changed while the device was off, the change is announced after the boot.

## Web Panel and Settings

The panel is at `http://ye-svitlo.local` (the hostname can be changed in the settings). It has four tabs:

- **Dashboard** - the power state and how long it has lasted, the running broadcast (progress, pauses) and the result of the last one since boot, WiFi, Telegram, storage and free heap.
- **Subscribers** - the list, 25 per page, with search by name or chat id; add a chat by id (with a forum topic id for a group), change the name or topic, remove.
- **Settings** - WiFi, bot token, admin chat id, panel password, the location shown in the `/start` greeting ("...чи є світло в Добрій Оселі.") and the hostname.
- **Service** - export the subscriber list to a JSON file, import such a file (merged: new chats are added, existing ones get the name and topic from the file, nobody is removed), reboot.

Leave a password or token field empty to keep the saved value. A new bot token is checked with Telegram when the device is online. A new location applies at once; any other change reboots the device.

If the configured WiFi is not available, the device keeps trying to reconnect. It does not open the setup network on its own: use the FLASH button.

### FLASH Button

The FLASH button (GPIO0), held after the device has started:

- **5 to 15 seconds:** opens the setup network `YeSvitlo-XXXX` next to the normal WiFi connection, without changing anything. Use it when the WiFi password changed or the panel password is lost. Clients of the setup network do not need the panel password. The setup network closes after 10 minutes without clients, or when saved settings reboot the device. While a client is connected and the normal WiFi is down, reconnects to it wait for up to 5 minutes, so the client is not dropped while it fills in the settings.
- **15 seconds or more:** factory reset. Deletes the configuration and reboots into the setup network. The subscriber list is kept.

The blue LED of the module lights up at 5 seconds and blinks fast at 15 seconds. Holding the button while the device powers on starts the firmware upload mode instead.

## Bot Commands

**For everyone:**

- `/start` - subscribes the chat to the notifications and shows the available commands
- `/stop` - unsubscribes the chat
- `/showstatus` - shows whether there is power now and for how long

Only `/start` subscribes a chat; other messages do not. A user who blocks the bot ("Delete and block") is removed from the list.

**Groups and channels:**

- Add the bot to the group and send `/start` (or `/start@YourBot`). Adding the bot alone does not subscribe the group. The group is saved under its title.
- Only a group admin (also an anonymous one) or the bot admin can unsubscribe a group with `/stop`.
- A command written as `/command@BotName` is handled only when `BotName` is this bot, so commands meant for other bots in the group are ignored.
- In a group with topics, the bot admin can send `/setthread` (without arguments) inside a topic: the group's notifications then go to that topic. Sent in the General topic, it clears the saved topic.
- Removing the bot from a group or channel unsubscribes it.

**Admin commands** (in a private chat with the bot; the admin chat id is set in the web panel):

- `/showalldata [page]` - shows the subscriber list, 30 per message (`chat_id [#thread_id] name` per line), with the total count and the number of groups. Without a page number shows the first page
- `/clearallsubscribers` - deletes all subscribers
- `/addsubscriber {chat_id} {user_name}` - adds a new subscriber, or updates the name of an existing one
- `/removesubscriber {chat_id}` - deletes an individual subscriber
- `/setthread {chat_id} {thread_id}` - sets the topic (thread) for a group that is divided into topics, so the bot writes to that topic. The group must already be a subscriber. `thread_id` 0 removes the topic

## How Notifications Are Sent

A power change starts a broadcast to every subscriber. The bot keeps answering commands and the web panel keeps working while it runs, because each step sends only one message.

- **Order:** groups first (one message reaches many people), then private chats, then up to 2 retry passes over chats that failed with a Telegram server error.
- **Unreachable chats** (bot blocked or removed, chat deleted) are removed from the list. A group upgraded to a supergroup gets its new chat id, and the message is sent again.
- **Rate limits:** when Telegram asks to slow down (error 429), the broadcast waits as long as Telegram says.
- **No internet:** the broadcast pauses and tries the same chat again later. A network outage never removes or skips anyone.
- **Reboot:** the broadcast state is saved every 10 chats, so after a reboot it continues from the last save (a few chats may get the message twice).
- **A new power change** cancels a broadcast that is still running: its text is out of date.

Every chat is a separate request, so a broadcast to 1000 private chats takes minutes, not seconds. For a large audience, a Telegram channel subscribed to the bot (add the bot as a channel admin and post `/start` in the channel) reaches everyone with one message.

### Telegram Connection

The bot talks to the Telegram Bot API through its own lightweight client (`TelegramClient`), not a third-party library:

- One TLS connection is kept open between requests, so a broadcast does not repeat the TLS handshake for every subscriber.
- Responses are parsed as a stream and only the needed fields are kept in RAM, so long messages or a long queue of messages collected while the bot was offline can not make it stop responding. An incoming message that is still too large to process is skipped instead of blocking all later messages.
- A subscriber is removed only when Telegram reports that their chat is unreachable. Network problems and Telegram server errors are retried and never remove anyone.

## Data Storage

Everything is stored on the LittleFS file system of the device:

| File | Contents |
|---|---|
| `/config.json` | Settings from the setup page. A file that can not be read is moved to `/config.bad`. |
| `/subs.bin` | Subscribers. A file with an unknown format is moved to `/subs.bad`. |
| `/broadcast.bin` | State of the running broadcast, deleted when it ends. |

The power state and the time of the last change are kept in EEPROM.

Subscribers are stored as fixed-size 64-byte records: chat id, group topic (thread) id and name (up to 47 bytes of UTF-8, longer names are cut). The list is never loaded into RAM as a whole; every operation reads the file through a 512-byte buffer, so the free memory does not depend on the number of subscribers. Up to 2000 subscribers fit (`SUBSCRIBERS_MAX` in `Constants.h`). If `SUBSCRIBERS_MAX` is lowered below the number of records already in the file, the records past the limit are ignored and may be overwritten by new subscribers.

Removing a subscriber frees their record, and the next new subscriber reuses it. Every change rewrites a single record, and LittleFS commits it only when the file is closed, so a power loss during a write keeps the previous version of the list.

Use **Export** in the web panel to back up the subscriber list before experiments with the firmware.

## Upgrading From an Older Firmware

Older firmware versions stored data in `/telegram_data.json` (on SPIFFS in the oldest versions) and had the WiFi, token and admin id in `Constants.h`. The new firmware reads none of it:

- After flashing, the device starts the setup network: enter the settings as in [First Setup](#first-setup).
- The subscriber list starts **empty**. Users have to send `/start` to the bot again; other messages do not subscribe them.
- A group, together with its topic, has to be added by the admin: `/addsubscriber {group_chat_id} {name}`, then `/setthread {group_chat_id} {thread_id}` (or send `/start` in the group and `/setthread` in the topic).

## Customization

Things that are not in the web panel are set in `src/Constants.h` before building:

- `MSG_POWER_ON`, `MSG_POWER_OFF`, `MSG_POWER_ON_STATUS`, `MSG_POWER_OFF_STATUS` - message texts
- `EXTERNAL_POWER_PROBE_PIN`, `POWER_DEBOUNCE_MS` - power probe pin and debounce time
- `SUBSCRIBERS_MAX` - subscriber limit (64 bytes of flash each)
- `SETUP_AP_PASSWORD`, `SETUP_AP_IDLE_TIMEOUT_MS` - setup network password and timeout
- `DEFAULT_LOCATION`, `DEFAULT_HOSTNAME` - defaults shown in the setup page
- `YESVITLO_DEBUG` - uncomment for a detailed serial log

## ESP32

This project is also available for ESP32 [here](https://github.com/anha1/telegram-power-info).
