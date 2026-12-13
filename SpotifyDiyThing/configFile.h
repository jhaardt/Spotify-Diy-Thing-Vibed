#define SPOTIFY_CONFIG_JSON "/spotify_diy_config.json"

#define REFRESH_TOKEN_LABEL "refreshToken"
#define CLIENT_ID_LABEL "clientId"
#define CLIENT_SECRET_LABEL "clientSecret"

// Copies a JSON string into a fixed buffer, cut to fit (a missing or non-string value gives "")
static void copyConfigValue(char *destination, size_t destinationSize, JsonVariantConst value) {
  snprintf(destination, destinationSize, "%s", value.is<const char *>() ? value.as<const char *>() : "");
}

bool fetchConfigFile(char *refreshToken, size_t refreshTokenSize, char *clientId, size_t clientIdSize,
                     char *clientSecret, size_t clientSecretSize) {
  if (SPIFFS.exists(SPOTIFY_CONFIG_JSON)) {
    //file exists, reading and loading
    Serial.println("reading config file");
    File configFile = SPIFFS.open(SPOTIFY_CONFIG_JSON, "r");
    if (configFile) {
      Serial.println("opened config file");
      StaticJsonDocument<512> json;
      DeserializationError error = deserializeJson(json, configFile);
      configFile.close();
      if (!error) {
        Serial.println("\nparsed json");

        if (json.containsKey(REFRESH_TOKEN_LABEL)) {
          copyConfigValue(refreshToken, refreshTokenSize, json[REFRESH_TOKEN_LABEL]);
        }

        if (json.containsKey(CLIENT_ID_LABEL) && json.containsKey(CLIENT_SECRET_LABEL)) {
          copyConfigValue(clientId, clientIdSize, json[CLIENT_ID_LABEL]);
          copyConfigValue(clientSecret, clientSecretSize, json[CLIENT_SECRET_LABEL]);
        } else {
          Serial.println("Config missing client ID or Secret");
          return false;
        }

        return true;

      } else {
        Serial.println("failed to load json config");
        return false;
      }
    } else {
      Serial.println("Failed to open config file");
      return false;
    }
  } else {
    Serial.println("Config file does not exist");
    return false;
  }
}

void saveConfigFile(char *refreshToken, char *clientId, char *clientSecret) {
  Serial.println(F("Saving config"));
  StaticJsonDocument<512> json;
  json[REFRESH_TOKEN_LABEL] = refreshToken;
  json[CLIENT_ID_LABEL] = clientId;
  json[CLIENT_SECRET_LABEL] = clientSecret;

  File configFile = SPIFFS.open(SPOTIFY_CONFIG_JSON, "w");
  if (!configFile) {
    Serial.println("failed to open config file for writing");
    return;
  }

  if (serializeJson(json, configFile) == 0) {
    Serial.println(F("Failed to write to file"));
  }
  configFile.close();
}
