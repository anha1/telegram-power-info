#include "ExternalPowerChecker.h"

#include "Broadcaster.h"

namespace {

bool hasPendingChange = false;
unsigned long pendingSinceMs = 0; // millis() when the pin first showed the new state
time_t pendingSinceTime = 0;      // Wall clock of the same moment, becomes the change time

} // namespace

// Called on every loop(). A change of the pin is announced only after the new
// state has been stable for POWER_DEBOUNCE_MS, so short flickers do not start
// broadcasts. The change time is the moment the pin first changed.
void readExternalPower() {
  if (!isEepromValid(data)) {
    isEepromError = true;
    return;
  }

  const bool isPowerNow = digitalRead(EXTERNAL_POWER_PROBE_PIN) == HIGH;
  if (isPowerNow == data.isPowerOn) {
    #ifdef YESVITLO_DEBUG
      if (hasPendingChange) {
        Serial.println("Power change was a flicker, ignored");
      }
    #endif
    hasPendingChange = false;
    return;
  }

  if (!hasPendingChange) {
    hasPendingChange = true;
    pendingSinceMs = millis();
    pendingSinceTime = time(nullptr);
    return;
  }
  if (millis() - pendingSinceMs < POWER_DEBOUNCE_MS) {
    return;
  }
  hasPendingChange = false;

  const String durationText = getDuration(pendingSinceTime, data.time);
  #ifdef YESVITLO_DEBUG
    Serial.print("Power is ");
    Serial.print(isPowerNow ? "on" : "off");
    Serial.print(", duration: ");
    Serial.println(durationText);
  #endif

  // Saved before the broadcast starts: after a reboot the broadcast resumes
  // from its own file, and the same change is not announced twice.
  data.isPowerOn = isPowerNow;
  data.time = pendingSinceTime;
  EEPROM.put(EEPROM_ADDR, data);
  EEPROM.commit();

  broadcaster.start((isPowerNow ? MSG_POWER_ON : MSG_POWER_OFF) + durationText);
}
