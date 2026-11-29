### ESP8266 Telegram Power Info

This project sends messages to a Telegram chat when the power goes out or comes back on.

## Description and Infrastructure Requirements

The project is based on the ESP8266 board. WiFi connectivity is required at the time of the status changes to be able to send messages, so some kind of UPS is required for your WiFi router. The ESP8266 also requires backup power to send the message. There are two ways to achieve this:

### Approach 1. Using a Li-Ion Battery for the ESP8266

This can be done using a regular 3.7V Li-Ion battery and a charging board (e.g., TC4056). Please see this [video](https://www.youtube.com/watch?v=Lk__xTxLlY0) for details. To reduce the supply voltage to 3.3V, a voltage regulator like the MCP1700-3302E can be used, as detailed in this [video](https://www.youtube.com/watch?v=Z-36HflHotU). To power the ESP8266, two MCP1700-3302E regulators can be used in parallel. Alternatively, a DC-DC module based on the AMS1117 can be used, but it may provide less than 3V, causing the ESP8266 to work unstably.

Be cautious when working with batteries, as short circuits can be dangerous. A single 5V power adapter can be used both to charge the ESP8266 battery and to detect power outages.

### Materials Required:
- ESP8266 board
- TC4056/TP4056/TP4057 charging module with protection (ensure the module has protection)
- Two MCP1700-3302E voltage regulators or a DC-DC module based on AMS1117
- Two resistors: R1 = 1K, R2 = 2K (or other values with the same ratio; e.g., two 1K resistors in series)
- Electrolytic capacitor (~1000µF, mind the polarity) if using MCP1700-3302E
- Ceramic capacitor (~100nF, any type) if using MCP1700-3302E
- Phone USB charger and MicroUSB/Type-C cable

![Diagram](ESP8266-12.png)

### Approach 2. Using Two Power Supplies with ESP8266 with USB Input

You can use two 5V power supplies: one connected directly to detect power loss, and another connected to a UPS to power the ESP8266. Ensure that the grounds of both supplies are connected.

Backup power is required only for sending messages (even 1 minute is sufficient) and is not required for the entire duration of the power outage.

![Schematic](schematic.png)

A voltage divider circuit (two resistors, where 2*R1 = R2) is used to reduce the power probe voltage to 3.3V. Please do not apply 5V directly to an input pin.

### ESP8266 Without USB

#### Required Connections for ESP8266 Without USB:

1. Connect GND and GPIO15 using a 10kΩ resistor
2. Connect VCC and CH_PD using a 10kΩ resistor
3. Connect VCC and REST using a 10kΩ resistor

#### Before Firmware Upload to ESP8266:

1. Connect VCC and GPIO0 using a 10kΩ resistor
2. Connect GND and GPIO0 using a button (firmware button)
3. Connect VCC and REST using a button (reset button)
4. Connect VCC and 3.3V output from the USB UART converter
5. Connect GND to the GND output from the USB UART converter
6. Connect TXD (GPIO1) to RXD output from the USB UART converter
7. Connect RXD (GPIO3) to TXD output from the USB UART converter

#### Firmware Upload Procedure:

1. Connect the USB UART converter to the computer
2. Press and hold the Reset button
3. Press and hold the Firmware button
4. Release the Reset button
5. Release the Firmware button
6. Upload the firmware using VSCode:
6.1. Open platformio.ini and check com port number
6.2. Open PlatformIO from the left sidebar. Install PlatformIO if needed. Restart VSCode after installation
6.3. Select "Upload" or "Upload and Monitor" to upload firmware.

![Diagram](ESP8266_firmware.png)

### Telegram Settings

You need to create a bot in Telegram that will send the messages using @BotFather. Add the bot to the chat.

### Bot Settings

No secrets are compiled into the firmware. WiFi, the bot token, the admin chat id, the web panel password, the location shown in the `/start` greeting and the hostname are entered in a web setup page and saved to `/config.json` on the device. `Constants.h` only holds defaults and limits.

**First setup:**

1. Flash the firmware and power the device. Without a saved configuration it opens the WiFi network `YeSvitlo-XXXX` (password `yesvitlo`).
2. Connect to it with a phone or laptop. The setup page opens by itself; if it does not, open `http://192.168.4.1`.
3. Pick your WiFi network (the **Scan** button lists nearby networks), enter its password, the bot token, your Telegram user id as the admin chat id, a panel password and the location, then press **Save**. The device reboots.
4. The device joins your WiFi. The web panel is now at `http://ye-svitlo.local` (or the IP address your router gave the device), protected with the user name `admin` and the panel password.

The bot token may be left empty on the first setup to get the device online first: Telegram stays off until a token is saved. Leave a password or token field empty to keep the saved value. A new bot token is checked with Telegram when the device is online. A new location applies at once; any other change reboots the device.

**Web panel** (`http://ye-svitlo.local`):

- **Dashboard** - the power state and how long it has lasted, the running broadcast (progress, pauses) and the result of the last one since boot, WiFi, Telegram, storage and free heap.
- **Subscribers** - the list, 25 per page, with search by name or chat id; add a chat by id (with a forum topic id for a group), change the name or topic, remove.
- **Settings** - the settings above.
- **Service** - export the subscriber list to a JSON file, import such a file (merged: new chats are added, existing ones get the name and topic from the file, nobody is removed), reboot.

**FLASH button (GPIO0), held after the device has started:**

- 5 to 15 seconds: opens the setup network `YeSvitlo-XXXX` next to the normal WiFi connection, without changing anything. Use it when the WiFi password changed or the panel password is lost. Clients of the setup network do not need the panel password. The setup network closes after 10 minutes without clients, or when saved settings reboot the device. While a client is connected and the normal WiFi is down, reconnects to it wait for up to 5 minutes, so the client is not dropped while it fills in the settings.
- 15 seconds or more: factory reset. Deletes the configuration and reboots into the setup network. The subscriber list is kept.

The blue LED of the module lights up at 5 seconds and blinks fast at 15 seconds. Holding the button while the device powers on starts the firmware upload mode instead.

If the configured WiFi is not available, the device keeps trying to reconnect and does not open the setup network on its own. Power changes are tracked once the device has set its clock over the internet after a boot.

### Service Messages

- `/start` - Subscribes the chat to the power notifications (a group is added under its title) and shows information about the bot and the available commands
- `/stop` - Unsubscribes the chat
- `/showstatus` - Shows the current power status

Only `/start` subscribes a chat; other messages do not. In a group, a command written as `/command@BotName` is handled only when `BotName` is this bot.

#### Admin Commands (the admin chat id is set in the web panel):

- `/showalldata [page]` - Shows the subscriber list, 30 per message (`chat_id [#thread_id] name` per line), with the total count and the number of groups. Without a page number shows the first page
- `/clearallsubscribers` - Deletes all subscribers
- `/addsubscriber {chat_id} {user_name}` - Adds a new subscriber, or updates the name of an existing one
- `/removesubscriber {chat_id}` - Deletes an individual subscriber
- `/setthread {chat_id} {thread_id}` - Sets the thread_id for a group that is divided into topics, so the bot writes to that topic (thread). The group must already be a subscriber. `thread_id` 0 removes the topic

### Telegram Connection

The bot talks to the Telegram Bot API through its own lightweight client (`TelegramClient`), not a third-party library:

- One TLS connection is kept open between requests, so a broadcast does not repeat the TLS handshake for every subscriber.
- Responses are parsed as a stream and only the needed fields are kept in RAM, so long messages or a long queue of messages collected while the bot was offline can not make it stop responding. An incoming message that is still too large to process is skipped instead of blocking all later messages.
- A subscriber is removed only when Telegram reports that their chat is unreachable (the bot was blocked or removed from the group, or the chat no longer exists). Network problems and Telegram server errors are retried a few times and never remove anyone.

### Data Storage

Subscribers are stored in `/subs.bin` on the LittleFS file system as fixed-size 64-byte records: chat id, group topic (thread) id and name (up to 47 bytes of UTF-8, longer names are cut). The list is never loaded into RAM as a whole; every operation reads the file through a 512-byte buffer, so the free memory does not depend on the number of subscribers. Up to 2000 subscribers fit (`SUBSCRIBERS_MAX` in `Constants.h`). If `SUBSCRIBERS_MAX` is lowered below the number of records already in the file, the records past the limit are ignored and may be overwritten by new subscribers.

Removing a subscriber frees their record, and the next new subscriber reuses it. Every change rewrites a single record, and LittleFS commits it only when the file is closed, so a power loss during a write keeps the previous version of the list.

A chat is added as a subscriber when it sends `/start` (a group is added under its title) and removed with `/stop`. The admin chat id is set in the web panel.

#### Upgrading From an Older Firmware

Older firmware versions stored data in `/telegram_data.json` (on SPIFFS in the oldest versions). The new firmware does not read that file, so after the upgrade the subscriber list is **empty**:

- Users have to send `/start` to the bot again to subscribe; other messages do not subscribe them.
- A group, together with its topic, has to be added by the admin: `/addsubscriber {group_chat_id} {name}`, then `/setthread {group_chat_id} {thread_id}`.

### ESP32

This project is also available for ESP32 [here](https://github.com/anha1/telegram-power-info).
