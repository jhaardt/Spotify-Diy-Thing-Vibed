#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <WiFiClient.h>
#include <WiFiClientSecure.h>
#include <esp_tls.h>
#include <lwip/sockets.h>
#include <fcntl.h>
#include <errno.h>
#include <unistd.h>
#include <sys/time.h>
#include "tlsCredentials.h"
#include "webStyle.h"

SpotifyArduino *spotify_refresh;

// Built from the device's current IP when the login starts, like upstream:
// "https://<ip>/callback/", URL-encoded. The Spotify app needs this exact URI.
char callbackURI[64];
char callbackURIPlain[48]; // the same, readable, for the setup page

bool haveRefreshToken = false;
char refreshToken[400];

char *clientIdRefresh;

WebServer server(80);
static int httpsListenSocket = -1;
static esp_tls_cfg_server_t httpsTlsConfig = {};
static char httpsRequestLine[4096];
static char authorizationCode[2048];

// ESP-IDF's HTTP server has a 512-byte URI cap; Spotify's callback can exceed it.
static int hexDigitValue(char digit)
{
  if (digit >= '0' && digit <= '9')
    return digit - '0';
  if (digit >= 'a' && digit <= 'f')
    return digit - 'a' + 10;
  if (digit >= 'A' && digit <= 'F')
    return digit - 'A' + 10;
  return -1;
}

static bool extractAuthorizationCode(const char *requestTarget, char *code, size_t codeCapacity)
{
  const char *pair = strchr(requestTarget, '?');
  if (pair == NULL)
    return false;
  ++pair;

  while (*pair != '\0')
  {
    const char *pairEnd = strchr(pair, '&');
    if (pairEnd == NULL)
      pairEnd = pair + strlen(pair);

    const char *equals = static_cast<const char *>(memchr(pair, '=', pairEnd - pair));
    if (equals != NULL && equals - pair == 4 && memcmp(pair, "code", 4) == 0)
    {
      const char *value = equals + 1;
      size_t outputLength = 0;
      while (value < pairEnd)
      {
        char decoded = *value++;
        if (decoded == '+')
        {
          decoded = ' ';
        }
        else if (decoded == '%')
        {
          if (pairEnd - value < 2)
            return false;
          const int high = hexDigitValue(value[0]);
          const int low = hexDigitValue(value[1]);
          if (high < 0 || low < 0)
            return false;
          decoded = static_cast<char>((high << 4) | low);
          value += 2;
        }

        if (decoded == '\0' || outputLength + 1 >= codeCapacity)
          return false;
        code[outputLength++] = decoded;
      }

      code[outputLength] = '\0';
      return outputLength > 0;
    }

    pair = *pairEnd == '&' ? pairEnd + 1 : pairEnd;
  }

  return false;
}

static bool writeHttps(esp_tls_t *tls, const char *data, size_t length)
{
  size_t sent = 0;
  while (sent < length)
  {
    const ssize_t written = esp_tls_conn_write(tls, data + sent, length - sent);
    if (written <= 0)
      return false;
    sent += static_cast<size_t>(written);
  }
  return true;
}

static void sendHttpsResponse(esp_tls_t *tls, const char *status, const char *contentType,
                              const char *body, size_t bodyLength, int cacheSeconds = 0)
{
  char header[256];
  const int headerLength = snprintf(
      header,
      sizeof(header),
      "HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %u\r\nCache-Control: max-age=%d\r\nConnection: close\r\n\r\n",
      status,
      contentType,
      static_cast<unsigned int>(bodyLength),
      cacheSeconds);
  if (headerLength < 0 || static_cast<size_t>(headerLength) >= sizeof(header))
  {
    Serial.println("Unable to format HTTPS callback response");
    return;
  }

  if (writeHttps(tls, header, static_cast<size_t>(headerLength)))
    writeHttps(tls, body, bodyLength); // PROGMEM is memory-mapped on the ESP32
}

// A small page in the style of the setup pages (webStyle.h)
static void sendHttpsPage(esp_tls_t *tls, const char *status, const char *heading, const char *message)
{
  static char page[1024];
  const int length = snprintf(
      page,
      sizeof(page),
      "<!DOCTYPE html><html><head><meta charset='utf-8'>"
      "<meta name='viewport' content='width=device-width,initial-scale=1'>"
      "<title>Spotify DIY Thing</title>%s</head><body><div class='wrap'>"
      "<h1>%s</h1><h3>Spotify DIY Thing</h3><p>%s</p></div></body></html>",
      WEB_STYLE_LINK,
      heading,
      message);
  if (length < 0 || static_cast<size_t>(length) >= sizeof(page))
  {
    Serial.println("Unable to format HTTPS callback page");
    return;
  }
  sendHttpsResponse(tls, status, "text/html; charset=utf-8", page, static_cast<size_t>(length));
}

static void sendHttpsError(esp_tls_t *tls, const char *status, const char *problem)
{
  char message[256];
  snprintf(message, sizeof(message), "%s Go back to the setup page on the device's address and try again.", problem);
  sendHttpsPage(tls, status, "Something went wrong", message);
}

static void handleHttpsClient(int clientSocket)
{
  esp_tls_t *tls = esp_tls_init();
  if (tls == NULL)
  {
    Serial.println("Unable to allocate HTTPS callback session");
    close(clientSocket);
    return;
  }

  if (esp_tls_server_session_create(&httpsTlsConfig, clientSocket, tls) != 0)
  {
    Serial.println("HTTPS callback TLS handshake failed");
    esp_tls_conn_destroy(tls);
    return;
  }

  size_t received = 0;
  char *lineEnd = NULL;
  while (received < sizeof(httpsRequestLine) - 1)
  {
    const ssize_t bytesRead = esp_tls_conn_read(
        tls, httpsRequestLine + received, sizeof(httpsRequestLine) - 1 - received);
    if (bytesRead <= 0)
      break;

    received += static_cast<size_t>(bytesRead);
    lineEnd = static_cast<char *>(memchr(httpsRequestLine, '\n', received));
    if (lineEnd != NULL)
      break;
  }

  if (lineEnd == NULL)
  {
    sendHttpsError(tls, "414 URI Too Long", "The request was too long.");
    esp_tls_server_session_delete(tls);
    return;
  }

  *lineEnd = '\0';
  if (lineEnd > httpsRequestLine && lineEnd[-1] == '\r')
    lineEnd[-1] = '\0';

  if (strncmp(httpsRequestLine, "GET ", 4) != 0)
  {
    sendHttpsError(tls, "405 Method Not Allowed", "Only GET is supported.");
    esp_tls_server_session_delete(tls);
    return;
  }

  char *requestTarget = httpsRequestLine + 4;
  char *targetEnd = strchr(requestTarget, ' ');
  if (targetEnd == NULL)
  {
    sendHttpsError(tls, "400 Bad Request", "The request was invalid.");
    esp_tls_server_session_delete(tls);
    return;
  }
  *targetEnd = '\0';

  const char *query = strchr(requestTarget, '?');
  const size_t pathLength = query == NULL
                                ? strlen(requestTarget)
                                : static_cast<size_t>(query - requestTarget);

  // Stylesheet and font for the result page
  if (pathLength == strlen("/style.css") && memcmp(requestTarget, "/style.css", pathLength) == 0)
  {
    sendHttpsResponse(tls, "200 OK", "text/css", WEB_STYLE_CSS, strlen(WEB_STYLE_CSS), 86400);
    esp_tls_server_session_delete(tls);
    return;
  }
  if (pathLength == strlen("/jost.woff") && memcmp(requestTarget, "/jost.woff", pathLength) == 0)
  {
    sendHttpsResponse(tls, "200 OK", "font/woff", reinterpret_cast<const char *>(JOST_WOFF), JOST_WOFF_LENGTH, 604800);
    esp_tls_server_session_delete(tls);
    return;
  }

  if (pathLength != strlen("/callback/") ||
      memcmp(requestTarget, "/callback/", pathLength) != 0)
  {
    sendHttpsError(tls, "404 Not Found", "This page doesn't exist.");
    esp_tls_server_session_delete(tls);
    return;
  }

  if (!extractAuthorizationCode(requestTarget, authorizationCode, sizeof(authorizationCode)))
  {
    sendHttpsError(tls, "400 Bad Request", "Spotify didn't send a valid login code.");
    esp_tls_server_session_delete(tls);
    return;
  }

  const char *token = spotify_refresh->requestAccessTokens(authorizationCode, callbackURI);
  if (token == NULL)
  {
    sendHttpsError(tls, "502 Bad Gateway", "Spotify didn't accept the login. Check the Client ID, Client secret and Redirect URI.");
    esp_tls_server_session_delete(tls);
    return;
  }

  const size_t tokenLength = strlen(token);
  if (tokenLength >= sizeof(refreshToken))
  {
    sendHttpsError(tls, "500 Internal Server Error", "The Spotify token is too long.");
    esp_tls_server_session_delete(tls);
    return;
  }

  memcpy(refreshToken, token, tokenLength + 1);
  haveRefreshToken = true;
  sendHttpsPage(tls, "200 OK", "All set",
                "The device is logged in to Spotify and shows what you're playing. You can close this page.");
  esp_tls_server_session_delete(tls);
}

static bool startHttpsCallbackServer()
{
  httpsTlsConfig.servercert_buf = reinterpret_cast<const unsigned char *>(tlsServerCert);
  httpsTlsConfig.servercert_bytes = sizeof(tlsServerCert);
  httpsTlsConfig.serverkey_buf = reinterpret_cast<const unsigned char *>(tlsServerKey);
  httpsTlsConfig.serverkey_bytes = sizeof(tlsServerKey);
  httpsTlsConfig.tls_handshake_timeout_ms = 15000;

  const int listenSocket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (listenSocket < 0)
  {
    Serial.printf("Unable to create HTTPS callback socket: %d\n", errno);
    return false;
  }

  int reuseAddress = 1;
  if (setsockopt(listenSocket, SOL_SOCKET, SO_REUSEADDR, &reuseAddress, sizeof(reuseAddress)) < 0)
  {
    Serial.printf("Unable to configure HTTPS callback socket: %d\n", errno);
    close(listenSocket);
    return false;
  }

  sockaddr_in address = {};
  address.sin_family = AF_INET;
  address.sin_port = htons(443);
  address.sin_addr.s_addr = htonl(INADDR_ANY);
  if (bind(listenSocket, reinterpret_cast<sockaddr *>(&address), sizeof(address)) < 0 ||
      listen(listenSocket, 4) < 0) // page, stylesheet and font may arrive together
  {
    Serial.printf("Unable to listen for HTTPS callbacks: %d\n", errno);
    close(listenSocket);
    return false;
  }

  const int socketFlags = fcntl(listenSocket, F_GETFL, 0);
  if (socketFlags < 0 || fcntl(listenSocket, F_SETFL, socketFlags | O_NONBLOCK) < 0)
  {
    Serial.printf("Unable to configure HTTPS callback listener: %d\n", errno);
    close(listenSocket);
    return false;
  }

  httpsListenSocket = listenSocket;
  Serial.println("HTTPS Spotify callback listener ready on port 443");
  return true;
}

static void serviceHttpsCallback()
{
  sockaddr_in clientAddress = {};
  socklen_t addressLength = sizeof(clientAddress);
  const int clientSocket = accept(
      httpsListenSocket, reinterpret_cast<sockaddr *>(&clientAddress), &addressLength);
  if (clientSocket < 0)
  {
    if (errno != EAGAIN && errno != EWOULDBLOCK)
      Serial.printf("HTTPS callback accept failed: %d\n", errno);
    return;
  }

  const int clientFlags = fcntl(clientSocket, F_GETFL, 0);
  if (clientFlags < 0 || fcntl(clientSocket, F_SETFL, clientFlags & ~O_NONBLOCK) < 0)
  {
    Serial.printf("Unable to configure HTTPS callback connection: %d\n", errno);
    close(clientSocket);
    return;
  }

  timeval receiveTimeout = {};
  receiveTimeout.tv_sec = 15;
  if (setsockopt(clientSocket, SOL_SOCKET, SO_RCVTIMEO, &receiveTimeout, sizeof(receiveTimeout)) < 0)
  {
    Serial.printf("Unable to set HTTPS callback timeout: %d\n", errno);
    close(clientSocket);
    return;
  }
  handleHttpsClient(clientSocket);
}

static void stopHttpsCallbackServer()
{
  if (httpsListenSocket >= 0)
  {
    close(httpsListenSocket);
    httpsListenSocket = -1;
  }
}

void handleRoot()
{
  static char webpage[2800];
  const char scope[] = "user-read-playback-state%20user-modify-playback-state";

  const char *webpageTemplate =
      "<!DOCTYPE html><html><head><meta charset='utf-8'>"
      "<meta name='viewport' content='width=device-width,initial-scale=1'>"
      "<title>Connect Spotify</title>%s</head><body><div class='wrap'>"
      "<h1>Connect Spotify</h1><h3>Spotify DIY Thing</h3>"
      "<div class='step'><span class='n'>1</span><div>Open your app in the "
      "<a href='https://developer.spotify.com/dashboard' target='_blank' rel='noopener'>Spotify Developer Dashboard</a>, "
      "go to <b>Settings</b>, add this <b>Redirect URI</b> and save:</div></div>"
      "<span class='value' id='uri'>%s</span>"
      "<button class='btn2' onclick='copyUri(this)'>Copy</button>"
      "<div class='step'><span class='n'>2</span><div>Log in and allow access.</div></div>"
      "<a class='btn' href='https://accounts.spotify.com/authorize?client_id=%s&response_type=code&redirect_uri=%s&scope=%s'>"
      "Log in with Spotify</a>"
      "<p class='note'>Your browser then warns about the certificate, because the device uses its own. "
      "Check you're on your home network and continue.</p>"
      "<hr><h4>Already have a refresh token?</h4>"
      "<form method='post' action='/token'>"
      "<input name='refreshToken' maxlength='399' autocomplete='off' placeholder='Refresh token' required>"
      "<button class='btn2' type='submit'>Use this token</button></form>"
      "<p class='note'>It must come from the same Spotify app (Client ID).</p>"
      "</div><script>"
      "function copyUri(b){var r=document.createRange();r.selectNodeContents(document.getElementById('uri'));"
      "var s=getSelection();s.removeAllRanges();s.addRange(r);var ok=false;"
      "try{ok=document.execCommand('copy')}catch(e){}"
      "b.textContent=ok?'Copied':'Selected, copy it now'}"
      "</script></body></html>";

  const int length = snprintf(webpage, sizeof(webpage), webpageTemplate, WEB_STYLE_LINK, callbackURIPlain,
                              clientIdRefresh, callbackURI, scope);
  if (length < 0 || static_cast<size_t>(length) >= sizeof(webpage))
  {
    Serial.println("Setup page too long");
    server.send(500, "text/plain", "Setup page too long");
    return;
  }
  server.send(200, "text/html", webpage);
}

// A small page on the HTTP server, in the style of the setup page
static void sendHttpPage(int code, const char *heading, const char *message)
{
  static char page[1024];
  snprintf(page, sizeof(page),
           "<!DOCTYPE html><html><head><meta charset='utf-8'>"
           "<meta name='viewport' content='width=device-width,initial-scale=1'>"
           "<title>Spotify DIY Thing</title>%s</head><body><div class='wrap'>"
           "<h1>%s</h1><h3>Spotify DIY Thing</h3><p>%s</p></div></body></html>",
           WEB_STYLE_LINK, heading, message);
  server.send(code, "text/html", page);
}

// "Already have a refresh token?" form on the setup page. The token is
// checked with Spotify before it is kept, and never logged.
void handleTokenForm()
{
  String token = server.arg("refreshToken");
  token.trim();
  if (token.length() == 0 || token.length() >= sizeof(refreshToken))
  {
    sendHttpPage(400, "Something went wrong",
                 "That doesn't look like a refresh token. <a href='/'>Back to the setup page</a>");
    return;
  }

  spotify_refresh->setRefreshToken(token.c_str());
  if (!spotify_refresh->refreshAccessToken())
  {
    sendHttpPage(400, "Something went wrong",
                 "Spotify didn't accept this token. Check it belongs to the same Spotify app (Client ID). "
                 "<a href='/'>Back to the setup page</a>");
    return;
  }

  memcpy(refreshToken, token.c_str(), token.length() + 1);
  haveRefreshToken = true;
  sendHttpPage(200, "All set",
               "The device is logged in to Spotify and shows what you're playing. You can close this page.");
}

void handleNotFound()
{
  server.send(404, "text/plain", "File Not Found");
}

bool launchRefreshTokenFlow(SpotifyArduino *spotifyObj, char *clientId){
  spotify_refresh = spotifyObj;
  clientIdRefresh = clientId;

  const String deviceIP = WiFi.localIP().toString();
  snprintf(callbackURI, sizeof(callbackURI), "https%%3A%%2F%%2F%s%%2Fcallback%%2F",
           deviceIP.c_str());
  snprintf(callbackURIPlain, sizeof(callbackURIPlain), "https://%s/callback/", deviceIP.c_str());
  Serial.printf("Spotify Redirect URI: https://%s/callback/\n", deviceIP.c_str());

  server.on("/", handleRoot);
  server.on("/token", HTTP_POST, handleTokenForm);
  addWebStyleRoutes(server);
  server.onNotFound(handleNotFound);
  server.begin();

  if (!startHttpsCallbackServer())
  {
    server.stop();
    return false;
  }

  delay(100);

  while(!haveRefreshToken){
    server.handleClient();
    serviceHttpsCallback();
    serviceSetupScreen(); // settings menu (SpotifyDiyThing.ino)
    delay(1);
  }

  // Let the browser load the result page's stylesheet and font
  const unsigned long loggedInAt = millis();
  while (millis() - loggedInAt < 5000)
  {
    server.handleClient(); // the token form's result page is served over HTTP
    serviceHttpsCallback();
    delay(1);
  }

  stopHttpsCallbackServer();
  server.stop();
  return true;
}
