#ifndef SETTINGS_H
#define SETTINGS_H

// ----------------------------------------------------------------------------
// User settings changed in the on-device menu (BOOT button, see the CYD
// display). Stored on SPIFFS separately from the Spotify config so the
// secrets file is never rewritten for a UI preference.
//
// Also the "boot action": the menu can't run the WiFi portal or the Spotify
// login while the polling task owns the network, so it stores what to do in
// RTC memory (survives ESP.restart(), not a power cycle) and restarts.
// ----------------------------------------------------------------------------

#include <ArduinoJson.h>
#include <FS.h>
#include "SPIFFS.h"

#define SETTINGS_JSON "/settings.json"

// Screensaver start delays offered in the menu, in seconds
const uint16_t SCREENSAVER_DELAY_STEPS[] = {30, 60, 120, 180, 240, 300, 360, 480, 600, 900, 1200, 1800, 2700, 3600};
const int SCREENSAVER_DELAY_STEP_COUNT = sizeof(SCREENSAVER_DELAY_STEPS) / sizeof(SCREENSAVER_DELAY_STEPS[0]);

// Screensaver looks offered in the menu
enum ScreensaverStyle : uint8_t
{
  SCREENSAVER_SHAPES = 0, // drifting triangles and covers (screensaver.h)
  SCREENSAVER_ARCADE = 1, // covers in formation, shot by a cannon (arcadeScreensaver.h)
  SCREENSAVER_MEMORY = 2, // pairs game with covers as cards (memoryScreensaver.h)
  SCREENSAVER_RANDOM = 3, // one of the above, picked each time it starts
};

struct UserSettings
{
  uint8_t rotation = 1;           // TFT rotation 0..3; 1 = the original landscape
  bool screensaverEnabled = true;
  uint8_t screensaverStyle = SCREENSAVER_RANDOM;
  uint16_t screensaverSeconds = 360; // one of SCREENSAVER_DELAY_STEPS
  // Spotify device locked on the Spotify page: play on the CYD always starts
  // there. Empty = play where Spotify is playing / was last. The name is shown
  // in the menu and used as a fallback match, in case Spotify hands the device
  // a new id.
  char lockedDeviceId[48] = "";
  char lockedDeviceName[64] = "";
};

UserSettings userSettings;

static bool validScreensaverSeconds(int seconds)
{
  for (int i = 0; i < SCREENSAVER_DELAY_STEP_COUNT; i++)
  {
    if (SCREENSAVER_DELAY_STEPS[i] == seconds)
    {
      return true;
    }
  }
  return false;
}

void loadUserSettings()
{
  File file = SPIFFS.open(SETTINGS_JSON, "r");
  if (!file)
  {
    return; // defaults
  }

  StaticJsonDocument<512> json;
  DeserializationError error = deserializeJson(json, file);
  file.close();
  if (error)
  {
    Serial.println("Settings file unreadable, using defaults");
    return;
  }

  int rotation = json["rotation"] | 1;
  if (rotation >= 0 && rotation <= 3)
  {
    userSettings.rotation = rotation;
  }
  userSettings.screensaverEnabled = json["screensaver"] | true;
  int style = json["screensaverStyle"] | (int)SCREENSAVER_RANDOM;
  userSettings.screensaverStyle = (style >= SCREENSAVER_SHAPES && style <= SCREENSAVER_RANDOM) ? style : SCREENSAVER_RANDOM;
  int seconds = json["screensaverSeconds"] | 360;
  if (validScreensaverSeconds(seconds))
  {
    userSettings.screensaverSeconds = seconds;
  }
  snprintf(userSettings.lockedDeviceId, sizeof(userSettings.lockedDeviceId), "%s", json["lockedDeviceId"] | "");
  snprintf(userSettings.lockedDeviceName, sizeof(userSettings.lockedDeviceName), "%s", json["lockedDeviceName"] | "");
}

void saveUserSettings()
{
  StaticJsonDocument<512> json;
  json["rotation"] = userSettings.rotation;
  json["screensaver"] = userSettings.screensaverEnabled;
  json["screensaverSeconds"] = userSettings.screensaverSeconds;
  json["screensaverStyle"] = userSettings.screensaverStyle;
  json["lockedDeviceId"] = (const char *)userSettings.lockedDeviceId; // pointers: not copied into the document
  json["lockedDeviceName"] = (const char *)userSettings.lockedDeviceName;

  File file = SPIFFS.open(SETTINGS_JSON, "w");
  if (!file)
  {
    Serial.println("Failed to open settings file for writing");
    return;
  }
  if (serializeJson(json, file) == 0)
  {
    Serial.println("Failed to write settings file");
  }
  file.close();
}

unsigned long screensaverDelayMs()
{
#ifdef SCREENSAVER_DELAY_MS
  return SCREENSAVER_DELAY_MS; // build flag override for testing
#else
  return (unsigned long)userSettings.screensaverSeconds * 1000UL;
#endif
}

// ---- Boot action requested from the menu ----

enum BootAction : uint32_t
{
  BOOT_ACTION_NONE = 0,
  BOOT_ACTION_WIFI_SETUP = 0x57494649,    // "WIFI"
  BOOT_ACTION_SPOTIFY_LOGIN = 0x4C4F474E, // "LOGN"
};

RTC_NOINIT_ATTR uint32_t pendingBootAction;

// Returns the action stored before the last restart and clears it, so a
// reset during the WiFi portal or the login boots normally.
BootAction takeBootAction()
{
  uint32_t action = pendingBootAction;
  pendingBootAction = BOOT_ACTION_NONE;
  if (action == BOOT_ACTION_WIFI_SETUP || action == BOOT_ACTION_SPOTIFY_LOGIN)
  {
    return (BootAction)action;
  }
  return BOOT_ACTION_NONE;
}

void restartWithBootAction(BootAction action)
{
  pendingBootAction = action;
  Serial.println("Restarting for menu action");
  delay(100);
  ESP.restart();
}

#endif
