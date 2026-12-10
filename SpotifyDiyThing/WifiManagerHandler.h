
// Number of seconds after reset during which a
// subseqent reset will be considered a double reset.
#define DRD_TIMEOUT 10

// RTC Memory Address for the DoubleResetDetector to use
#define DRD_ADDRESS 0


DoubleResetDetector* drd;

char clientId[50];
char clientSecret[50];

//flag for saving data
bool shouldSaveConfig = false;

//callback notifying us of the need to save config
void saveConfigCallback () {
  Serial.println("Should save config");
  shouldSaveConfig = true;
}

// The portal only sets up the WiFi; the Spotify app details and the refresh
// token are entered on the Spotify setup page (refreshToken.h). It runs
// non-blocking so serviceSetupScreen() (SpotifyDiyThing.ino) can open the
// settings menu while it is shown.
void setupWiFiManager(bool forceConfig, void (*configModeCallback)(WiFiManager *myWiFiManager)){
  WiFiManager wm;
  wm.setConfigPortalBlocking(false);
  //set config save notify callback
  wm.setSaveConfigCallback(saveConfigCallback);
  //set callback that gets called when connecting to previous WiFi fails, and enters Access Point mode
  wm.setAPCallback(configModeCallback);

  // Same look as the display (webStyle.h); font and CSS are served by the device
  wm.setTitle("Spotify DIY Thing");
  wm.setCustomHeadElement(WEB_STYLE_LINK);
  wm.setWebServerCallback([&wm]() { addWebStyleRoutes(*wm.server); });

  bool connected;
  if (forceConfig) {
    // IF we forced config this time, lets stop the double reset so it doesn't get stuck in a loop
    drd->stop();
    connected = wm.startConfigPortal("SpotifyDIY", "thing123");
  } else {
    connected = wm.autoConnect("SpotifyDIY", "thing123");
  }

  // Non-blocking: both return false while the portal is open
  while (!connected && wm.getConfigPortalActive()) {
    connected = wm.process();
    serviceSetupScreen();
    delay(1);
  }

  if (!connected) {
    Serial.println("failed to connect and hit timeout");
    delay(3000);
    // if we still have not connected restart and try all over again
    ESP.restart();
    delay(5000);
  }

  // New WiFi saved (WiFiManager keeps it itself): start again cleanly on it
  if (shouldSaveConfig)
  {
    drd->stop();
    ESP.restart();
    delay(5000);
  }

}
