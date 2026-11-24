#ifndef SETUPBUTTON_H
#define SETUPBUTTON_H

#include <Arduino.h>

#include "Constants.h"

// The FLASH button (GPIO0) as a setup button, acting on release:
// - held SETUP_BUTTON_AP_MS..SETUP_BUTTON_RESET_MS: opens the setup access
//   point (the config is kept, the bot keeps working);
// - held SETUP_BUTTON_RESET_MS or longer: factory reset - deletes the config
//   (WiFi, token, passwords) and reboots into the setup access point. The
//   subscribers are kept.
// The module LED shows what a release would do: on = setup access point,
// fast blinking = factory reset.
void setupButtonBegin();
void setupButtonLoop();

#endif
