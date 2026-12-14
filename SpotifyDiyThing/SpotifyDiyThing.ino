/*******************************************************************
    Displays Album Art on a 320 x 240 ESP32.

    Parts:
    ESP32 With Built in 320x240 LCD with Touch Screen (ESP32-2432S028R)
    https://github.com/witnessmenow/Spotify-Diy-Thing#hardware-required

 *******************************************************************/

// ----------------------------
// Display type
// ---------------------------

// This project currently supports the following displays
// (Uncomment the required #define)

// 1. Cheap yellow display (Using TFT-eSPI library)
// #define YELLOW_DISPLAY

// 2. Matrix Displays (Like the ESP32 Trinity)
// #define MATRIX_DISPLAY

// If no defines are set, it will default to CYD
#if !defined(YELLOW_DISPLAY) && !defined(MATRIX_DISPLAY)
#define YELLOW_DISPLAY // Default to Yellow Display for display type
#endif

// ----------------------------
// Library Defines - Need to be defined before library import
// ----------------------------

#define ESP_DRD_USE_SPIFFS true

// ----------------------------
// Standard Libraries
// ----------------------------
#include <WiFi.h>
#include <WiFiClientSecure.h>

#include <FS.h>
#include "SPIFFS.h"

// ----------------------------
// Additional Libraries - each one of these will need to be installed.
// ----------------------------

#include <WiFiManager.h>
// Captive portal for configuring the WiFi

// If installing from the library manager (Search for "WifiManager")
// https://github.com/tzapu/WiFiManager

#include <ESP_DoubleResetDetector.h>
// A library for checking if the reset button has been pressed twice
// Can be used to enable config mode
// Can be installed from the library manager (Search for "ESP_DoubleResetDetector")
// https://github.com/khoih-prog/ESP_DoubleResetDetector

#include <SpotifyArduino.h>

// Older Arduino ESP32 cores (< 3.x) lack useBuiltinCACertBundle()
#if !defined(ESP_ARDUINO_VERSION_MAJOR) || ESP_ARDUINO_VERSION_MAJOR < 3
#include <SpotifyArduinoCert.h>
#endif

#include <ArduinoJson.h>

WiFiClientSecure client;

// SpotifyArduino -> KeepAliveClient (reuses the connection) -> YieldingClient
// (sleeps while waiting) -> WiFiClientSecure
#include "yieldingClient.h"
YieldingClient yieldingNet(client);
#include "keepAliveClient.h"
KeepAliveClient spotifyNet(yieldingNet); // what SpotifyArduino talks through

// Called from the waiting loops of the WiFi setup page and the Spotify login
// (WifiManagerHandler.h, refreshToken.h) so the settings menu opens there too
void serviceSetupScreen();

//------- Replace the following! ------

// Country code, including this is advisable
#define SPOTIFY_MARKET "IE"
//------- ---------------------- ------

// ----------------------------
// Internal includes
// ----------------------------
#include "refreshToken.h"

#include "perfStats.h" // empty unless built with -DPERF_STATS

#include "spotifyDisplay.h"

#include "coverArchive.h"

#include "settings.h"

#include "spotifyLogic.h"

#include "configFile.h"

#include "serialPrint.h"

#include "WifiManagerHandler.h"

// ----------------------------
// Display Handling Code
// ----------------------------

#if defined YELLOW_DISPLAY

#include "cheapYellowLCD.h"
CheapYellowDisplay cyd;
SpotifyDisplay *spotifyDisplay = &cyd;

#elif defined MATRIX_DISPLAY
#include "matrixDisplay.h"
MatrixDisplay matrixDisplay;
SpotifyDisplay *spotifyDisplay = &matrixDisplay;

#endif
// ----------------------------

void drawWifiManagerMessage(WiFiManager *myWiFiManager)
{
  spotifyDisplay->drawWifiManagerMessage(myWiFiManager);
}

void setup()
{
  Serial.begin(115200);

  // Set by the settings menu (BOOT button) before it restarted the device
  BootAction bootAction = takeBootAction();

  bool forceConfig = false;
  if (bootAction == BOOT_ACTION_WIFI_SETUP)
  {
    Serial.println(F("WiFi setup requested from the menu"));
    forceConfig = true;
  }

  // Reset pressed twice within DRD_TIMEOUT: start normally, then open the
  // settings menu (it has WiFi setup and Spotify login). If WiFi can't
  // connect, WiFiManager still opens its setup page by itself.
  drd = new DoubleResetDetector(DRD_TIMEOUT, DRD_ADDRESS);
  bool openMenuAtStart = drd->detectDoubleReset();
  if (openMenuAtStart)
  {
    Serial.println(F("Double reset detected, opening the settings menu after start"));
  }

  spotifyDisplay->displaySetup(&spotify);

  // Initialise SPIFFS, if this fails try .begin(true)
  // NOTE: I believe this formats it though it will erase everything on
  // spiffs already! In this example that is not a problem.
  // I have found once I used the true flag once, I could use it
  // without the true flag after that.
  bool spiffsInitSuccess = SPIFFS.begin(false) || SPIFFS.begin(true);
  if (!spiffsInitSuccess)
  {
    Serial.println("SPIFFS initialisation failed!");
    while (1)
      yield(); // Stay here twiddling thumbs waiting
  }
  Serial.println("\r\nInitialisation done.");

  loadUserSettings();
#if defined YELLOW_DISPLAY
  cyd.setUserRotation(userSettings.rotation);
#endif

  refreshToken[0] = '\0';
  // No config yet (or no Spotify app details): the Spotify setup page below
  // asks for them once WiFi is up, so this no longer opens the WiFi portal
  if (!fetchConfigFile(refreshToken, sizeof(refreshToken), clientId, sizeof(clientId), clientSecret,
                       sizeof(clientSecret)))
  {
    clientId[0] = '\0';
    clientSecret[0] = '\0';
  }

  setupWiFiManager(forceConfig, &drawWifiManagerMessage);

  // If we are here we should be connected to the Wifi
  Serial.print("IP address: ");
  Serial.println(WiFi.localIP());

  spotifySetup(spotifyDisplay, clientId, clientSecret);

  // Log in again: requested from the settings menu (BOOT button)
  bool forceRefreshToken = bootAction == BOOT_ACTION_SPOTIFY_LOGIN;
  if (forceRefreshToken)
  {
    Serial.println("Spotify login requested from the menu");
  }

  // Spotify setup page: no app details or refresh token yet, or log in again
  if (forceRefreshToken || refreshToken[0] == '\0' || clientId[0] == '\0' || clientSecret[0] == '\0')
  {

    spotifyDisplay->drawRefreshTokenMessage();
    Serial.println("Launching refresh token flow");
    if (launchRefreshTokenFlow(&spotify, clientId, clientSecret,
                               []() { saveConfigFile(refreshToken, clientId, clientSecret); }))
    {
      saveConfigFile(refreshToken, clientId, clientSecret);
    }
  }

  spotifyRefreshToken(refreshToken);

  spotifyDisplay->showDefaultScreen();

  if (!startSpotifyPollingTask())
  {
    Serial.println("Unable to start Spotify polling task");
    while (true)
    {
      delay(1000);
    }
  }

  if (openMenuAtStart)
  {
    spotifyDisplay->openSettingsMenu();
  }
}

#if defined(PERF_STATS) && defined(YELLOW_DISPLAY)
// Benchmark commands for scripts/perf_test.py; each answers "PERF ok <command>"
bool handlePerfCommand(const char *line)
{
  if (strcmp(line, "perf") == 0)
  {
    perfReport();
    return true;
  }
  if (strcmp(line, "playing") == 0)
  {
    Serial.printf("PERF playing %d\n", currentPlaybackIsPlaying ? 1 : 0);
    return true;
  }
  if (strcmp(line, "toggle") == 0)
  {
    toggleSpotifyPlayback();
  }
  else if (strcmp(line, "play") == 0 || strcmp(line, "pause") == 0)
  {
    if (currentPlaybackIsPlaying != (line[1] == 'l'))
    {
      toggleSpotifyPlayback();
    }
  }
  else if (strcmp(line, "next") == 0 || strcmp(line, "prev") == 0)
  {
    skipSpotifyTrack(line[0] == 'n');
  }
  else if (strncmp(line, "ss", 2) == 0 && line[2] >= '0' && line[2] <= '2' && line[3] == '\0')
  {
    cyd.perfStartScreensaver(line[2] - '0');
  }
  else if (strcmp(line, "wake") == 0)
  {
    wakeScreensaver();
  }
  else if (strcmp(line, "devices") == 0)
  {
    cyd.perfOpenDevicePage();
  }
  else if (strcmp(line, "close") == 0)
  {
    cyd.perfCloseMenu();
  }
  else
  {
    return false;
  }
  Serial.printf("PERF ok %s\n", line);
  return true;
}
#endif

// "menu" + newline over USB serial opens the settings menu. The flasher
// page's "Open settings menu" button sends it (GitHubPages/index.html) and
// waits for one of the two replies, so keep their wording in sync.
void handleSerialCommands()
{
  static char line[16];
  static size_t length = 0;
  while (Serial.available() > 0)
  {
    char c = Serial.read();
    if (c != '\n' && c != '\r')
    {
      if (length < sizeof(line) - 1)
      {
        line[length++] = c;
      }
      continue;
    }
    line[length] = '\0';
    length = 0;
#if defined(PERF_STATS) && defined(YELLOW_DISPLAY)
    if (handlePerfCommand(line))
    {
      continue;
    }
#endif
    if (strcmp(line, "menu") != 0)
    {
      continue;
    }
    if (spotifyDisplay->isMenuActive())
    {
      Serial.println(F("Settings menu already open"));
    }
    else
    {
      spotifyDisplay->openSettingsMenu(); // logs "Settings menu opened"
    }
  }
}

// While a setup screen waits for the user: BOOT, a tap on "Menu" or "menu"
// over serial opens the settings menu, as on the player screen
void serviceSetupScreen()
{
  handleSerialCommands();
  spotifyDisplay->serviceSetupScreen();
}

void loop()
{
  { // timed block (PERF_STATS builds): the work, not the delay
    PERF_SCOPE(PERF_LOOP);
    handleSerialCommands();

    drd->loop();

    spotifyDisplay->checkForInput();

    updateCurrentlyPlaying(false);

    updateProgressBar();

    updateScreensaver();
  }
  // The screensaver paces its own frames; a long sleep here would cap its frame rate
  delay(spotifyDisplay->isScreensaverActive() ? 1 : 15);
}
