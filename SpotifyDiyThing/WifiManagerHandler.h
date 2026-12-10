
// Number of seconds after reset during which a
// subseqent reset will be considered a double reset.
#define DRD_TIMEOUT 10

// RTC Memory Address for the DoubleResetDetector to use
#define DRD_ADDRESS 0

#define WM_CLIENT_ID_LABEL "clientID"
#define WM_CLIENT_SECRET_LABEL "clientSecret"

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

// The portal runs non-blocking so serviceSetupScreen() (SpotifyDiyThing.ino)
// can open the settings menu while it is shown. A refresh token is no longer
// asked for here: the Spotify setup page (refreshToken.h) takes one instead.
void setupWiFiManager(bool forceConfig, char *refreshToken, void (*saveConfig)(char *, char *, char *), void (*configModeCallback)(WiFiManager *myWiFiManager)){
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

  WiFiManagerParameter clientIdParam(WM_CLIENT_ID_LABEL, "Client ID", clientId, 40);
  WiFiManagerParameter clientSecretParam(WM_CLIENT_SECRET_LABEL, "Client Secret", clientSecret, 40);

  wm.addParameter(&clientIdParam);
  wm.addParameter(&clientSecretParam);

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

  //save the custom parameters to FS
  if (shouldSaveConfig)
  {
    // A refresh token belongs to one Spotify app: drop it when the app changes,
    // so the Spotify setup page opens after the restart
    if (strcmp(clientId, clientIdParam.getValue()) != 0) {
      refreshToken[0] = '\0';
    }

    strncpy(clientId, clientIdParam.getValue(), 40);
    clientId[40] = '\0';
    strncpy(clientSecret, clientSecretParam.getValue(), 40);
    clientSecret[40] = '\0';

    saveConfig(refreshToken, clientId, clientSecret);
    drd->stop();
    ESP.restart();
    delay(5000);
  }

}
