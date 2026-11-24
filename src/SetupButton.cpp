#include "SetupButton.h"

#include "Config.h"
#include "WifiManager.h"

#define BUTTON_DEBOUNCE_MS 50
#define LED_BLINK_MS 100

namespace {

bool isHeld = false;            // Debounced button state
unsigned long pressedAt = 0;    // millis() of the debounced press
unsigned long changedAt = 0;    // millis() of the last raw pin change
bool lastRaw = false;

void setLed(bool on) {
  digitalWrite(STATUS_LED_PIN, on ? LOW : HIGH);
}

void onRelease(unsigned long heldMs) {
  setLed(false);
  if (heldMs >= SETUP_BUTTON_RESET_MS) {
    Serial.println(F("Setup button: factory reset"));
    if (!deleteConfig()) {
      Serial.println(F("Setup button: failed to delete the config"));
      return;
    }
    delay(100);
    ESP.restart();
  } else if (heldMs >= SETUP_BUTTON_AP_MS) {
    Serial.println(F("Setup button: opening the setup access point"));
    wifiManager.openSetupAp();
  }
}

} // namespace

void setupButtonBegin() {
  // GPIO0 has an external pull-up on most boards; the internal one keeps the
  // pin from floating when it does not.
  pinMode(SETUP_BUTTON_PIN, INPUT_PULLUP);
  pinMode(STATUS_LED_PIN, OUTPUT);
  setLed(false);
}

void setupButtonLoop() {
  const unsigned long now = millis();
  const bool raw = digitalRead(SETUP_BUTTON_PIN) == LOW;
  if (raw != lastRaw) {
    lastRaw = raw;
    changedAt = now;
  }

  if (raw != isHeld && now - changedAt >= BUTTON_DEBOUNCE_MS) {
    isHeld = raw;
    if (isHeld) {
      pressedAt = changedAt;
    } else {
      onRelease(changedAt - pressedAt);
    }
  }

  if (isHeld) {
    const unsigned long heldMs = now - pressedAt;
    if (heldMs >= SETUP_BUTTON_RESET_MS) {
      setLed((now / LED_BLINK_MS) % 2 == 0);
    } else {
      setLed(heldMs >= SETUP_BUTTON_AP_MS);
    }
  }
}
