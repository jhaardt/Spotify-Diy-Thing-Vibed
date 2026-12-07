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

SpotifyArduino *spotify_refresh;

// Built from the device's current IP when the login starts, like upstream:
// "https://<ip>/callback/", URL-encoded. The Spotify app needs this exact URI.
char callbackURI[64];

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

static void sendHttpsResponse(esp_tls_t *tls, const char *status, const char *body)
{
  char response[256];
  const size_t bodyLength = strlen(body);
  const int responseLength = snprintf(
      response,
      sizeof(response),
      "HTTP/1.1 %s\r\nContent-Type: text/plain; charset=utf-8\r\nContent-Length: %u\r\nConnection: close\r\n\r\n%s",
      status,
      static_cast<unsigned int>(bodyLength),
      body);
  if (responseLength < 0 || static_cast<size_t>(responseLength) >= sizeof(response))
  {
    Serial.println("Unable to format HTTPS callback response");
    return;
  }

  size_t sent = 0;
  while (sent < static_cast<size_t>(responseLength))
  {
    const ssize_t written = esp_tls_conn_write(
        tls, response + sent, static_cast<size_t>(responseLength) - sent);
    if (written <= 0)
      return;
    sent += static_cast<size_t>(written);
  }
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
    sendHttpsResponse(tls, "414 URI Too Long", "Request URI is too long");
    esp_tls_server_session_delete(tls);
    return;
  }

  *lineEnd = '\0';
  if (lineEnd > httpsRequestLine && lineEnd[-1] == '\r')
    lineEnd[-1] = '\0';

  if (strncmp(httpsRequestLine, "GET ", 4) != 0)
  {
    sendHttpsResponse(tls, "405 Method Not Allowed", "Only GET is supported");
    esp_tls_server_session_delete(tls);
    return;
  }

  char *requestTarget = httpsRequestLine + 4;
  char *targetEnd = strchr(requestTarget, ' ');
  if (targetEnd == NULL)
  {
    sendHttpsResponse(tls, "400 Bad Request", "Invalid request");
    esp_tls_server_session_delete(tls);
    return;
  }
  *targetEnd = '\0';

  const char *query = strchr(requestTarget, '?');
  const size_t pathLength = query == NULL
                                ? strlen(requestTarget)
                                : static_cast<size_t>(query - requestTarget);
  if (pathLength != strlen("/callback/") ||
      memcmp(requestTarget, "/callback/", pathLength) != 0)
  {
    sendHttpsResponse(tls, "404 Not Found", "Not found");
    esp_tls_server_session_delete(tls);
    return;
  }

  if (!extractAuthorizationCode(requestTarget, authorizationCode, sizeof(authorizationCode)))
  {
    sendHttpsResponse(tls, "400 Bad Request", "Missing or invalid authorization code");
    esp_tls_server_session_delete(tls);
    return;
  }

  const char *token = spotify_refresh->requestAccessTokens(authorizationCode, callbackURI);
  if (token == NULL)
  {
    sendHttpsResponse(tls, "502 Bad Gateway", "Failed to get Spotify token");
    esp_tls_server_session_delete(tls);
    return;
  }

  const size_t tokenLength = strlen(token);
  if (tokenLength >= sizeof(refreshToken))
  {
    sendHttpsResponse(tls, "500 Internal Server Error", "Spotify token is too long");
    esp_tls_server_session_delete(tls);
    return;
  }

  memcpy(refreshToken, token, tokenLength + 1);
  haveRefreshToken = true;
  sendHttpsResponse(tls, "200 OK", "Got Token, your device should be ready");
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
      listen(listenSocket, 1) < 0)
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
  char webpage[1150];
  char scope[] = "user-read-playback-state%20user-modify-playback-state";

  const char *webpageTemplate =
    R"(
<!DOCTYPE html>
<html>
  <head>
    <meta charset="utf-8">
    <meta http-equiv="X-UA-Compatible" content="IE=edge">
    <meta name="viewport" content="width=device-width, initial-scale=1.0, maximum-scale=1.0, user-scalable=no" />
  </head>
  <body onload='decode()'>
    <div>
      Click here to auth the device: <a href="https://accounts.spotify.com/authorize?client_id=%s&response_type=code&redirect_uri=%s&scope=%s">spotify Auth</a>
    </div>
    </br>
    <div>
      Make sure to add <span style="font-weight:bold;" id="uri"> %s </span> to the "redirect URIs" in the <a href="https://developer.spotify.com/dashboard/applications">Spotify Developers Dashboard</a>
    </div>
  </body>
  <script>
    function decode() {
        document.getElementById('uri').innerText = decodeURIComponent(document.getElementById('uri').innerText);
    }
</script>
</html>
)";
  
  sprintf(webpage, webpageTemplate, clientIdRefresh, callbackURI, scope, callbackURI);
  server.send(200, "text/html", webpage);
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
  Serial.printf("Spotify Redirect URI: https://%s/callback/\n", deviceIP.c_str());

  server.on("/", handleRoot);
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
    delay(1);
  }

  stopHttpsCallbackServer();
  server.stop();
  return true;
}
