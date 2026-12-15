#ifndef KEEP_ALIVE_CLIENT_H
#define KEEP_ALIVE_CLIENT_H

#include <Client.h>

// ----------------------------------------------------------------------------
// Keeps the TLS connection to a host open between SpotifyArduino's requests.
//
// The library sends every request as HTTP/1.0, connects first and calls
// stop() when done, so each poll (every 2 s) paid for a full TLS handshake:
// ~500 ms of the ~800 ms a poll took. Spotify keeps HTTP/1.0 connections open
// when the request asks for it, and then always sends a Content-Length.
//
// This wrapper sits between the library and the YieldingClient:
// - adds "Connection: keep-alive" after the request line it writes,
// - follows the response as the library reads it (status, Content-Length,
//   Connection header, body bytes),
// - on stop(): keeps the connection if the server agreed to keep it open,
//   after reading and dropping whatever the library left unread (player
//   commands only read the status line; JSON can end before the body does);
//   otherwise closes it as before,
// - on connect() to the same host: reuses the open connection if it is still
//   up and nothing unexpected is waiting in it,
// - gives up on a reused connection that stays silent for REUSED_SILENCE_MS
//   (the server dropped it without the ESP noticing): reads then fail at
//   once instead of after the library's 5 s timeout, and the next request
//   connects afresh.
// Anything it can't follow closes the connection, i.e. falls back to the old
// behaviour. Only one request runs at a time (spotifyClientMutex).
// ----------------------------------------------------------------------------

class KeepAliveClient : public Client
{
public:
  explicit KeepAliveClient(Client &inner) : inner(inner) {}

  // Counters for the benchmark report (perfStats.h)
  uint32_t newConnections = 0;
  uint32_t reusedConnections = 0;
  uint32_t droppedConnections = 0; // reused but silent

  // A response had status 429 (Too Many Requests) since the last call: true once,
  // with the seconds from its Retry-After header (-1: none)
  bool takeRateLimit(long &seconds)
  {
    if (!rateLimited)
    {
      return false;
    }
    rateLimited = false;
    seconds = retryAfter;
    return true;
  }

  int connect(IPAddress ip, uint16_t port) override
  {
    closeConnection(); // only host names are reused
    return inner.connect(ip, port);
  }

  int connect(const char *host, uint16_t port) override
  {
    if (kept && port == openPort && strcmp(host, openHost) == 0 && inner.connected() && inner.available() == 0)
    {
      reusedConnections++;
      startRequest(true);
      return 1;
    }

    closeConnection();
    int result = inner.connect(host, port);
    if (result)
    {
      newConnections++;
      snprintf(openHost, sizeof(openHost), "%s", host);
      openPort = port;
      startRequest(false);
    }
    return result;
  }

  size_t write(uint8_t b) override { return write(&b, 1); }

  size_t write(const uint8_t *buf, size_t size) override
  {
    if (!headerPending)
    {
      return inner.write(buf, size);
    }
    // Insert the header right after the request line ("GET /v1/... HTTP/1.0\r\n")
    const uint8_t *lineEnd = (const uint8_t *)memchr(buf, '\n', size);
    if (lineEnd == NULL)
    {
      return inner.write(buf, size);
    }
    size_t head = lineEnd - buf + 1;
    size_t written = inner.write(buf, head);
    headerPending = false;
    static const char header[] = "Connection: keep-alive\r\n";
    inner.write((const uint8_t *)header, sizeof(header) - 1);
    if (head < size)
    {
      written += inner.write(buf + head, size - head);
    }
    sentAt = millis();
    return written;
  }

  int available() override
  {
    int n = inner.available();
    if (n <= 0)
    {
      checkSilence();
    }
    return n;
  }

  int read() override
  {
    int c = inner.read();
    if (c >= 0)
    {
      uint8_t b = (uint8_t)c;
      follow(&b, 1);
    }
    else
    {
      checkSilence();
    }
    return c;
  }

  int read(uint8_t *buf, size_t size) override
  {
    int n = inner.read(buf, size);
    if (n > 0)
    {
      follow(buf, n);
    }
    else
    {
      checkSilence();
    }
    return n;
  }

  int peek() override { return inner.peek(); }
  void flush() override { inner.flush(); }
  uint8_t connected() override { return inner.connected(); }
  operator bool() override { return (bool)inner; }

  // The library is done with this request
  void stop() override
  {
    if (!kept && responseComplete())
    {
      kept = true;
      return;
    }
    closeConnection();
  }

private:
  Client &inner;

  static const long MAX_DRAIN_BYTES = 4096; // more unread body than this: just close
  static const unsigned long DRAIN_TIMEOUT_MS = 500;
  static const unsigned long REUSED_SILENCE_MS = 2500; // normal replies take 0.2..1.2 s

  char openHost[48] = "";
  uint16_t openPort = 0;
  bool kept = false;          // open and idle between requests
  bool headerPending = false; // the keep-alive header is still to be written
  bool reused = false;        // this request runs on a kept connection
  unsigned long sentAt = 0;   // when the request line went out

  // The response as read so far
  long bytesRead = 0;
  bool statusSeen = false;
  bool headersDone = false;
  bool serverKeepsAlive = false;
  int status = 0;
  long contentLength = -1; // -1: no Content-Length header
  long retryAfter = -1;    // -1: no Retry-After header
  bool rateLimited = false; // see takeRateLimit
  long bodyRead = 0;
  char line[64];
  size_t lineLength = 0;


  void startRequest(bool onKeptConnection)
  {
    kept = false;
    reused = onKeptConnection;
    headerPending = true;
    sentAt = millis();
    bytesRead = 0;
    statusSeen = false;
    headersDone = false;
    serverKeepsAlive = false;
    status = 0;
    contentLength = -1;
    retryAfter = -1;
    bodyRead = 0;
    lineLength = 0;
  }

  void closeConnection()
  {
    kept = false;
    reused = false;
    headerPending = false;
    openHost[0] = '\0';
    inner.stop();
  }

  // A kept connection the server has dropped: nothing ever arrives
  void checkSilence()
  {
    if (reused && bytesRead == 0 && !headerPending && millis() - sentAt > REUSED_SILENCE_MS)
    {
      droppedConnections++;
      closeConnection(); // connected() is false now, so the library stops waiting
    }
  }

  void follow(const uint8_t *data, size_t size)
  {
    bytesRead += size;
    size_t i = 0;
    while (i < size && !headersDone)
    {
      char c = (char)data[i++];
      if (c == '\n')
      {
        line[lineLength] = '\0';
        if (lineLength > 0 && line[lineLength - 1] == '\r')
        {
          line[--lineLength] = '\0';
        }
        headerLine();
        lineLength = 0;
      }
      else if (lineLength < sizeof(line) - 1)
      {
        line[lineLength++] = (char)tolower((unsigned char)c);
      }
    }
    bodyRead += size - i;
  }

  void headerLine()
  {
    if (!statusSeen)
    {
      statusSeen = true;
      if (strncmp(line, "http/1.", 7) == 0 && lineLength > 9)
      {
        status = atoi(line + 9);
        if (status == 429)
        {
          rateLimited = true;
        }
      }
      return;
    }
    if (lineLength == 0)
    {
      headersDone = true;
    }
    else if (strncmp(line, "content-length:", 15) == 0)
    {
      contentLength = atol(line + 15);
    }
    else if (strncmp(line, "retry-after:", 12) == 0)
    {
      retryAfter = atol(line + 12);
    }
    else if (strncmp(line, "connection:", 11) == 0)
    {
      serverKeepsAlive = strstr(line + 11, "keep-alive") != NULL;
    }
  }

  bool responseComplete()
  {
    // Headers first, also from a closed connection: Retry-After must be seen
    if (!statusSeen || status <= 0 || !drainHeaders() || !serverKeepsAlive || !inner.connected())
    {
      return false;
    }
    if (contentLength < 0)
    {
      return (status == 204 || status == 304) && inner.available() == 0;
    }
    return drainBody() && inner.available() == 0;
  }

  // Reads and drops bytes until done() (follow() keeps the state up to date)
  template <typename Done>
  bool drain(Done done)
  {
    unsigned long start = millis();
    uint8_t scrap[64];
    while (!done())
    {
      if (millis() - start > DRAIN_TIMEOUT_MS || (!inner.connected() && inner.available() <= 0))
      {
        return false;
      }
      // Byte by byte through the headers, so no body byte is taken as one
      size_t wanted = headersDone ? (size_t)min((long)sizeof(scrap), contentLength - bodyRead) : 1;
      read(scrap, wanted); // the YieldingClient below sleeps a tick when nothing came
    }
    return true;
  }

  bool drainHeaders()
  {
    return drain([this]() { return headersDone; });
  }

  bool drainBody()
  {
    if (contentLength - bodyRead > MAX_DRAIN_BYTES)
    {
      return false;
    }
    return drain([this]() { return bodyRead >= contentLength; }) && bodyRead == contentLength;
  }
};

#endif
