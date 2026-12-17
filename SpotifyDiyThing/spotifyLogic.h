#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

// ----------------------------------------------------------------------------
// Threading model
//
// All Spotify network traffic (polling, play/pause/next/previous and album-art
// downloads) runs on a background FreeRTOS task. The main loop only draws and
// handles touch input, so it never blocks on the network.
//
// The main loop sends commands to the task through `commandQueue`. Results come
// back through `commandResultQueue`, and the latest playback state through
// `playbackQueue`.
//
// Play/pause is applied to the screen immediately (optimistically). Each
// playback command carries a generation number; snapshots from polls that
// started before the latest command finished are dropped, so a slow poll can
// never undo a tap. If a command fails, the screen reverts.
// ----------------------------------------------------------------------------

SpotifyDisplay *sp_Display;

SpotifyArduino spotify(spotifyNet, NULL, NULL);

#define ALBUM_ART_URL_LENGTH 200

struct PlaybackSnapshot
{
  int status;
  uint32_t generation;
  bool hasTrack;
  char trackUri[SPOTIFY_URI_CHAR_LENGTH];
  char trackName[SPOTIFY_NAME_CHAR_LENGTH];
  char albumUri[SPOTIFY_URI_CHAR_LENGTH];
  char albumName[SPOTIFY_NAME_CHAR_LENGTH];
  char artistNames[SPOTIFY_MAX_NUM_ARTISTS][SPOTIFY_NAME_CHAR_LENGTH];
  char artistUris[SPOTIFY_MAX_NUM_ARTISTS][SPOTIFY_URI_CHAR_LENGTH];
  int numArtists;
  int albumImageHeights[SPOTIFY_NUM_ALBUM_IMAGES];
  int albumImageWidths[SPOTIFY_NUM_ALBUM_IMAGES];
  char albumImageUrls[SPOTIFY_NUM_ALBUM_IMAGES][ALBUM_ART_URL_LENGTH];
  int numImages;
  bool isPlaying;
  long progressMs;
  long durationMs;
  SpotifyPlayingType currentlyPlayingType;
};

enum SpotifyCommandType : uint8_t
{
  CMD_REFRESH,
  CMD_PLAY,
  CMD_PAUSE,
  CMD_NEXT,
  CMD_PREVIOUS,
  CMD_DOWNLOAD_IMAGE,
  CMD_LIST_DEVICES, // answer goes to deviceListQueue
  CMD_TRANSFER      // move playback to the device in url (its id) and play
};

// Spotify Connect devices for the Spotify page of the menu
#define MAX_SPOTIFY_DEVICES 8
#define DEVICE_ID_LENGTH 48
#define DEVICE_NAME_LENGTH 64

struct DeviceEntry
{
  char id[DEVICE_ID_LENGTH];
  char name[DEVICE_NAME_LENGTH];
  bool isActive;
  bool isRestricted; // can't be controlled through the Web API
};

struct DeviceList
{
  int status; // HTTP status of the request, -1 offline / failed, 0 not loaded yet
  int count;
  DeviceEntry devices[MAX_SPOTIFY_DEVICES];
};

// Separates id and name of the locked device in a CMD_PLAY command's url
const char LOCKED_DEVICE_SEPARATOR = '\x1F';

struct SpotifyCommand
{
  SpotifyCommandType type;
  uint32_t generation;
  char url[ALBUM_ART_URL_LENGTH];
};

struct SpotifyCommandResult
{
  SpotifyCommandType type;
  uint32_t generation;
  bool success;
  char url[ALBUM_ART_URL_LENGTH];
};

QueueHandle_t playbackQueue = NULL;
QueueHandle_t commandQueue = NULL;
QueueHandle_t commandResultQueue = NULL;
QueueHandle_t deviceListQueue = NULL;
SemaphoreHandle_t spotifyClientMutex = NULL;
TaskHandle_t spotifyPollingTaskHandle = NULL;
PlaybackSnapshot spotifyPlaybackResponse; // only used by the polling task

// Generation of the last playback command issued (main loop) and the last one
// executed (polling task).
uint32_t issuedCommandGeneration = 0;
volatile uint32_t completedCommandGeneration = 0;

bool currentPlaybackIsPlaying = false;

// Progress bar state (main loop only)
bool progressRunning = false;      // bar advances on its own while playing
unsigned long songStartMillis = 0; // millis() at which the song was at 0 ms
long pausedProgressMs = 0;         // position while paused
long songDuration = 0;
unsigned long nextTrackEndRefreshAt = 0;
const unsigned long trackEndRefreshInterval = 2000;

// After a successful play/pause, Spotify can briefly still report the old
// state. Until this time, conflicting play state is ignored and re-polled.
unsigned long playbackSettleUntil = 0;
unsigned long repollAt = 0;
bool repollScheduled = false;

// Album art download state (main loop only)
bool imageDownloadNeeded = false;
bool imageDownloadInFlight = false;
unsigned long nextImageAttemptAt = 0;
unsigned long imageRetryDelay = 0;
char lastImageAttemptUrl[ALBUM_ART_URL_LENGTH] = "";

char lastTrackUri[200];

// Spotify rate limits the app (429, Retry-After ~2 h): 2 s polling around the
// clock got it blocked again and again; upstream's 5 s ran for years. Taps don't
// wait for this: a command polls delayAfterCommand later and the progress bar
// runs on a local clock.
unsigned long delayBetweenRequests = 5000;        // Time between polls (5 seconds)
unsigned long delayBetweenRequestsIdle = 10000;   // ... while paused for slowPollingAfter or the screensaver is on;
                                                  // how long music started elsewhere takes to wake the screensaver
const unsigned long slowPollingAfter = 10UL * 60 * 1000; // paused and untouched this long -> delayBetweenRequestsIdle
volatile bool slowPolling = false;                // set by the main loop, read by the polling task
unsigned long lastPlayingOrTouchAt = 0;           // main loop only
unsigned long delayAfterFirstError = 2000;        // Quick retry after a single failed poll
unsigned long delayBetweenErrorRetries = 10000;   // Backoff when errors keep happening
unsigned long delayAfterCommand = 400;            // Poll this soon after a command so the screen catches up
unsigned long playbackSettleTime = 2500;          // See playbackSettleUntil
unsigned long wifiReconnectInterval = 30000;      // How long to wait before forcing a WiFi reconnect
const unsigned long imageRetryMinDelay = 2000;
const unsigned long imageRetryMaxDelay = 30000;

// Paused this long (no touch) -> screensaver: screensaverDelayMs() in settings.h
unsigned long screensaverIdleSince = 0; // last time playing or touched (main loop only)

unsigned long delayBetweenProgressUpdates = 50;  // Progress bar refresh interval; the bar is drawn with sub-pixel
                                                 // precision and only redrawn when it actually moved
unsigned long progressDueTime = 0;               // time when the next progress redraw is due
bool wasIdleLogged = false;

static bool timeReached(unsigned long deadline)
{
  return (long)(millis() - deadline) >= 0;
}

// Spotify answered 429 Too Many Requests: no API request until its Retry-After
// has passed (polling task only). Retrying sooner, as the 10 s error backoff
// did, only keeps the limit going: the device showed a stale paused track and
// ignored play for hours.
const long rateLimitDefaultSeconds = 30; // 429 without Retry-After
const long rateLimitMaxSeconds = 86400;  // sanity cap; Spotify asked for ~2 h after a night of retries
bool rateLimitActive = false;
unsigned long rateLimitUntil = 0;
volatile bool spotifyRateLimited = false; // for the main loop

// After every Spotify request
static void checkRateLimit()
{
  long seconds;
  if (!spotifyNet.takeRateLimit(seconds))
  {
    return;
  }
  long waitSeconds = seconds <= 0 ? rateLimitDefaultSeconds : seconds;
  if (waitSeconds > rateLimitMaxSeconds)
  {
    waitSeconds = rateLimitMaxSeconds;
  }
  Serial.printf("Spotify rate limit (429, Retry-After %ld s): no requests for %ld s\n", seconds, waitSeconds);
  rateLimitUntil = millis() + (unsigned long)waitSeconds * 1000UL;
  rateLimitActive = true;
  spotifyRateLimited = true;
}

static bool waitingForRateLimit()
{
  if (rateLimitActive && timeReached(rateLimitUntil))
  {
    Serial.println("Spotify rate limit over");
    rateLimitActive = false;
    spotifyRateLimited = false;
  }
  return rateLimitActive;
}

bool lockSpotifyClient(TickType_t timeoutTicks = pdMS_TO_TICKS(5000))
{
  return spotifyClientMutex != NULL && xSemaphoreTake(spotifyClientMutex, timeoutTicks) == pdTRUE;
}

void unlockSpotifyClient()
{
  xSemaphoreGive(spotifyClientMutex);
}

void copySpotifyText(char *destination, size_t destinationSize, const char *source)
{
  if (source == NULL)
  {
    destination[0] = '\0';
    return;
  }

  snprintf(destination, destinationSize, "%s", source);
}

static bool isPlaybackCommand(SpotifyCommandType type)
{
  return type == CMD_PLAY || type == CMD_PAUSE || type == CMD_NEXT || type == CMD_PREVIOUS || type == CMD_TRANSFER;
}

// Queues a command for the background task. Never blocks.
bool sendSpotifyCommand(SpotifyCommandType type, const char *url = NULL)
{
  if (commandQueue == NULL)
  {
    return false;
  }

  SpotifyCommand command = {};
  command.type = type;
  if (isPlaybackCommand(type))
  {
    command.generation = issuedCommandGeneration + 1;
  }
  copySpotifyText(command.url, sizeof(command.url), url);

  if (xQueueSend(commandQueue, &command, 0) != pdTRUE)
  {
    return false;
  }

  if (isPlaybackCommand(type))
  {
    issuedCommandGeneration = command.generation;
  }
  return true;
}

void requestSpotifyUpdate()
{
  sendSpotifyCommand(CMD_REFRESH);
}

static long currentProgressMs()
{
  if (!progressRunning)
  {
    return pausedProgressMs;
  }

  long progress = (long)(millis() - songStartMillis);
  if (songDuration > 0 && progress > songDuration)
  {
    progress = songDuration;
  }
  return progress < 0 ? 0 : progress;
}

static void setProgress(long progressMs, bool running)
{
  if (progressMs < 0)
  {
    progressMs = 0;
  }
  if (songDuration > 0 && progressMs > songDuration)
  {
    progressMs = songDuration;
  }

  pausedProgressMs = progressMs;
  songStartMillis = millis() - (unsigned long)progressMs;
  progressRunning = running;
  progressDueTime = millis() + delayBetweenProgressUpdates;
  if (songDuration > 0)
  {
    sp_Display->displayTrackProgress(progressMs, songDuration);
  }
}

// Updates the screen to the given play state right away: pause icon and
// progress bar. Used both for taps and for reverting failed commands.
static void applyLocalPlaybackState(bool playing)
{
  setProgress(currentProgressMs(), playing);
  currentPlaybackIsPlaying = playing;
  sp_Display->setPlaybackPaused(!playing);
}

void toggleSpotifyPlayback()
{
  bool shouldPlay = !currentPlaybackIsPlaying;
  // Play carries the locked device (if any): playback starts there
  char locked[DEVICE_ID_LENGTH + DEVICE_NAME_LENGTH + 1] = "";
  if (userSettings.lockedDeviceId[0] != '\0')
  {
    snprintf(locked, sizeof(locked), "%s%c%s", userSettings.lockedDeviceId, LOCKED_DEVICE_SEPARATOR,
             userSettings.lockedDeviceName);
  }
  if (!sendSpotifyCommand(shouldPlay ? CMD_PLAY : CMD_PAUSE, shouldPlay ? locked : NULL))
  {
    Serial.println("Spotify command queue full, ignoring play/pause");
    return;
  }

  applyLocalPlaybackState(shouldPlay);
}

void skipSpotifyTrack(bool next)
{
  if (!sendSpotifyCommand(next ? CMD_NEXT : CMD_PREVIOUS))
  {
    Serial.println("Spotify command queue full, ignoring track change");
    return;
  }

  // Both next and previous start a song from the beginning
  setProgress(0, currentPlaybackIsPlaying);
}

void spotifySetup(SpotifyDisplay *theDisplay, const char *clientId, const char *clientSecret)
{
  sp_Display = theDisplay;
  client.setTimeout(SPOTIFY_TIMEOUT); // the library's own call only reaches the wrapper
#if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
  client.useBuiltinCACertBundle();
#else
  client.setCACert(spotify_server_cert);
#endif
  spotify.lateInit(clientId, clientSecret);

  lastTrackUri[0] = '\0';
}

bool isSameTrack(const char *trackUri)
{
  return strcmp(lastTrackUri, trackUri) == 0;
}

void setTrackUri(const char *trackUri)
{
  copySpotifyText(lastTrackUri, sizeof(lastTrackUri), trackUri);
}

void spotifyRefreshToken(const char *refreshToken)
{
  spotify.setRefreshToken(refreshToken);

  // If you want to enable some extra debugging
  // uncomment the "#define SPOTIFY_DEBUG" in SpotifyArduino.h

  Serial.println("Refreshing Access Tokens");
  if (!spotify.refreshAccessToken())
  {
    Serial.println("Failed to get access tokens");
  }
}

// ----------------------------------------------------------------------------
// Background task
// ----------------------------------------------------------------------------

void handleCurrentlyPlaying(CurrentlyPlaying currentlyPlaying)
{
  uint32_t generation = spotifyPlaybackResponse.generation;
  memset(&spotifyPlaybackResponse, 0, sizeof(spotifyPlaybackResponse));
  spotifyPlaybackResponse.generation = generation;
  spotifyPlaybackResponse.isPlaying = currentlyPlaying.isPlaying;
  spotifyPlaybackResponse.hasTrack = currentlyPlaying.trackUri != NULL;
  if (!spotifyPlaybackResponse.hasTrack)
  {
    return;
  }

  copySpotifyText(spotifyPlaybackResponse.trackUri, sizeof(spotifyPlaybackResponse.trackUri), currentlyPlaying.trackUri);
  copySpotifyText(spotifyPlaybackResponse.trackName, sizeof(spotifyPlaybackResponse.trackName), currentlyPlaying.trackName);
  copySpotifyText(spotifyPlaybackResponse.albumUri, sizeof(spotifyPlaybackResponse.albumUri), currentlyPlaying.albumUri);
  copySpotifyText(spotifyPlaybackResponse.albumName, sizeof(spotifyPlaybackResponse.albumName), currentlyPlaying.albumName);

  spotifyPlaybackResponse.numArtists = constrain(currentlyPlaying.numArtists, 0, SPOTIFY_MAX_NUM_ARTISTS);
  for (int i = 0; i < spotifyPlaybackResponse.numArtists; i++)
  {
    copySpotifyText(spotifyPlaybackResponse.artistNames[i], sizeof(spotifyPlaybackResponse.artistNames[i]), currentlyPlaying.artists[i].artistName);
    copySpotifyText(spotifyPlaybackResponse.artistUris[i], sizeof(spotifyPlaybackResponse.artistUris[i]), currentlyPlaying.artists[i].artistUri);
  }

  spotifyPlaybackResponse.numImages = constrain(currentlyPlaying.numImages, 0, SPOTIFY_NUM_ALBUM_IMAGES);
  for (int i = 0; i < spotifyPlaybackResponse.numImages; i++)
  {
    spotifyPlaybackResponse.albumImageHeights[i] = currentlyPlaying.albumImages[i].height;
    spotifyPlaybackResponse.albumImageWidths[i] = currentlyPlaying.albumImages[i].width;
    copySpotifyText(spotifyPlaybackResponse.albumImageUrls[i], sizeof(spotifyPlaybackResponse.albumImageUrls[i]), currentlyPlaying.albumImages[i].url);
  }

  spotifyPlaybackResponse.progressMs = currentlyPlaying.progressMs;
  spotifyPlaybackResponse.durationMs = currentlyPlaying.durationMs;
  spotifyPlaybackResponse.currentlyPlayingType = currentlyPlaying.currentlyPlayingType;
}

// Returns true if the poll succeeded.
static bool pollCurrentlyPlaying()
{
  if (!lockSpotifyClient())
  {
    Serial.println("Failed to lock Spotify client");
    return false;
  }

  memset(&spotifyPlaybackResponse, 0, sizeof(spotifyPlaybackResponse));
  spotifyPlaybackResponse.generation = completedCommandGeneration;
  int status;
  {
    PERF_SCOPE(PERF_POLL);
    status = spotify.getCurrentlyPlaying(handleCurrentlyPlaying, SPOTIFY_MARKET);
  }
  unlockSpotifyClient();

  if (status != 200 && status != 204)
  {
    // Heap too: TLS needs a large free block, which the screensavers compete for
    Serial.printf("Spotify polling error: %d (heap %u, largest block %u)\n", status,
                  (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMaxAllocHeap());
    return false;
  }

  spotifyPlaybackResponse.status = status;
  xQueueOverwrite(playbackQueue, &spotifyPlaybackResponse);
  return true;
}

// Device chosen by pickResumeDevice / pickLockedDeviceByName (polling task only)
char resumeDeviceId[DEVICE_ID_LENGTH];
bool resumeDeviceIsActive;
char lockedPlayId[DEVICE_ID_LENGTH];     // from the CMD_PLAY command
char lockedPlayName[DEVICE_NAME_LENGTH]; // matched if the id no longer works

static bool pickResumeDevice(SpotifyDevice device, int index, int numDevices)
{
  if (device.id == NULL || device.isRestricted)
  {
    return true; // can't be controlled through the API, keep looking
  }

  // Take the active device if there is one, otherwise the first usable one
  if (resumeDeviceId[0] == '\0' || (device.isActive && !resumeDeviceIsActive))
  {
    copySpotifyText(resumeDeviceId, sizeof(resumeDeviceId), device.id);
    resumeDeviceIsActive = device.isActive;
  }
  return !device.isActive;
}

static bool pickLockedDeviceByName(SpotifyDevice device, int index, int numDevices)
{
  if (device.id == NULL || device.isRestricted || device.name == NULL || strcmp(device.name, lockedPlayName) != 0)
  {
    return true;
  }
  copySpotifyText(resumeDeviceId, sizeof(resumeDeviceId), device.id);
  return false;
}

// Splits "id<separator>name" from a CMD_PLAY command into lockedPlayId / Name
static void setLockedPlayDevice(const char *idAndName)
{
  lockedPlayId[0] = '\0';
  lockedPlayName[0] = '\0';
  const char *separator = strchr(idAndName, LOCKED_DEVICE_SEPARATOR);
  if (separator == NULL)
  {
    return;
  }
  snprintf(lockedPlayId, sizeof(lockedPlayId), "%.*s", (int)(separator - idAndName), idAndName);
  copySpotifyText(lockedPlayName, sizeof(lockedPlayName), separator + 1);
}

// Starts playback on the locked device: by id, else (Spotify can hand a
// device a new id) the online device with its name. Caller holds the lock.
static bool playOnLockedDevice()
{
  if (lockedPlayId[0] != '\0' && spotify.transferPlayback(lockedPlayId, true))
  {
    return true;
  }
  if (lockedPlayName[0] == '\0')
  {
    return false;
  }
  resumeDeviceId[0] = '\0';
  if (spotify.getDevices(pickLockedDeviceByName) != 200 || resumeDeviceId[0] == '\0')
  {
    return false;
  }
  return spotify.transferPlayback(resumeDeviceId, true);
}

// After a long pause (e.g. paused on the PC), Spotify drops the "active
// device": currently-playing returns 204 and a plain play() fails with 404
// "No active device". The PC app is still listed under /me/player/devices,
// so transfer playback there with play=true. (Not play(deviceId): the library
// builds "?device_id=<40 chars>" in a 50-byte buffer.) Caller holds the lock.
static bool resumeOnAvailableDevice()
{
  resumeDeviceId[0] = '\0';
  resumeDeviceIsActive = false;
  int status = spotify.getDevices(pickResumeDevice);
  if (status != 200 || resumeDeviceId[0] == '\0')
  {
    Serial.print("No Spotify device to resume on, status ");
    Serial.println(status);
    return false;
  }

  Serial.println("Play failed, resuming on an available device");
  return spotify.transferPlayback(resumeDeviceId, true);
}

static bool executePlaybackCommand(const SpotifyCommand &command)
{
  PERF_SCOPE(PERF_COMMAND);
  if (!lockSpotifyClient())
  {
    Serial.println("Failed to lock Spotify client for command");
    return false;
  }

  bool ok = false;
  switch (command.type)
  {
  case CMD_PLAY:
    // Locked device first; if it is offline, play where Spotify is
    setLockedPlayDevice(command.url);
    if (lockedPlayId[0] != '\0')
    {
      ok = playOnLockedDevice();
      if (!ok)
      {
        Serial.println("Locked device not available, playing on the current device");
      }
    }
    ok = ok || spotify.play() || resumeOnAvailableDevice();
    break;
  case CMD_TRANSFER:
    ok = spotify.transferPlayback(command.url, true);
    break;
  case CMD_PAUSE:
    ok = spotify.pause();
    break;
  case CMD_NEXT:
    ok = spotify.nextTrack();
    break;
  case CMD_PREVIOUS:
    ok = spotify.previousTrack();
    break;
  default:
    break;
  }
  unlockSpotifyClient();
  return ok;
}

static bool downloadAlbumArt(char *url)
{
  PERF_SCOPE(PERF_IMAGE);
  if (SPIFFS.exists(ALBUM_ART_DOWNLOAD))
  {
    SPIFFS.remove(ALBUM_ART_DOWNLOAD);
  }
  coverArchiveMakeRoom(ALBUM_ART_MIN_FREE);

  fs::File f = SPIFFS.open(ALBUM_ART_DOWNLOAD, "w");
  if (!f)
  {
    Serial.println("Album art file open failed");
    return false;
  }

  if (!lockSpotifyClient())
  {
    f.close();
    Serial.println("Failed to lock Spotify client for album art");
    return false;
  }
#if !defined(ESP_ARDUINO_VERSION_MAJOR) || ESP_ARDUINO_VERSION_MAJOR < 3
  client.setCACert(spotify_image_server_cert);
#endif
  bool gotImage = spotify.getImage(url, &f);
#if !defined(ESP_ARDUINO_VERSION_MAJOR) || ESP_ARDUINO_VERSION_MAJOR < 3
  client.setCACert(spotify_server_cert);
#endif
  unlockSpotifyClient();

  f.flush(); // size() only counts what has reached SPIFFS
  size_t size = f.size();
  f.close();
  Serial.printf("Album art download: %s, %u bytes, %u bytes free\n", gotImage ? "ok" : "failed",
                (unsigned)size, (unsigned)(SPIFFS.totalBytes() - SPIFFS.usedBytes()));

  if (!gotImage || size == 0)
  {
    SPIFFS.remove(ALBUM_ART_DOWNLOAD);
    return false;
  }
  return true;
}

// Polling task only; static so the ~1 KB list is not on the task's stack
DeviceList taskDeviceList;

static bool collectDevice(SpotifyDevice device, int index, int numDevices)
{
  if (device.id == NULL)
  {
    return true;
  }
  DeviceEntry &entry = taskDeviceList.devices[taskDeviceList.count++];
  copySpotifyText(entry.id, sizeof(entry.id), device.id);
  copySpotifyText(entry.name, sizeof(entry.name), device.name);
  entry.isActive = device.isActive;
  entry.isRestricted = device.isRestricted;
  return taskDeviceList.count < MAX_SPOTIFY_DEVICES;
}

static void listDevices(bool connected)
{
  PERF_SCOPE(PERF_DEVICES);
  memset(&taskDeviceList, 0, sizeof(taskDeviceList)); // zeroed: the main loop compares lists with memcmp
  taskDeviceList.status = -1;
  if (waitingForRateLimit())
  {
    taskDeviceList.status = 429; // not asked: Spotify would only answer 429 again
  }
  else if (connected && lockSpotifyClient())
  {
    taskDeviceList.status = spotify.getDevices(collectDevice);
    unlockSpotifyClient();
  }
  if (taskDeviceList.status != 200)
  {
    Serial.print("Spotify device list failed: ");
    Serial.println(taskDeviceList.status);
    taskDeviceList.count = 0;
    if (taskDeviceList.status == 0)
    {
      taskDeviceList.status = -1; // 0 means "not loaded yet" on the main side
    }
  }
  xQueueOverwrite(deviceListQueue, &taskDeviceList);
}

static void postCommandResult(const SpotifyCommand &command, bool success)
{
  SpotifyCommandResult result = {};
  result.type = command.type;
  result.generation = command.generation;
  result.success = success;
  copySpotifyText(result.url, sizeof(result.url), command.url);
  if (xQueueSend(commandResultQueue, &result, pdMS_TO_TICKS(1000)) != pdTRUE)
  {
    Serial.println("Failed to report Spotify command result");
  }
}

void spotifyPollingTask(void *parameter)
{
  unsigned long nextPollAt = 0;
  unsigned long wifiLostSince = 0;
  int consecutivePollErrors = 0;

  for (;;)
  {
    long waitMs = (long)(nextPollAt - millis());
    if (waitMs < 0)
    {
      waitMs = 0;
    }

    SpotifyCommand command;
    if (xQueueReceive(commandQueue, &command, pdMS_TO_TICKS(waitMs)) == pdTRUE)
    {
      bool connected = WiFi.status() == WL_CONNECTED;
      switch (command.type)
      {
      case CMD_REFRESH:
        nextPollAt = millis();
        break;

      case CMD_DOWNLOAD_IMAGE:
      {
        bool ok = connected && downloadAlbumArt(command.url);
        checkRateLimit();
        if (ok)
        {
          // Before posting: the main loop renames the file once it has the result
          coverArchiveOffer(command.url, ALBUM_ART_DOWNLOAD);
        }
        postCommandResult(command, ok);
        break;
      }

      case CMD_LIST_DEVICES:
        listDevices(connected);
        checkRateLimit();
        break;

      default:
      {
        bool limited = waitingForRateLimit();
        bool ok = connected && !limited && executePlaybackCommand(command);
        checkRateLimit();
        if (!ok)
        {
          Serial.println(limited ? "Spotify playback command skipped: rate limited" : "Spotify playback command failed");
        }
        completedCommandGeneration = command.generation;
        postCommandResult(command, ok);
        // Give Spotify a moment to apply the change, then refresh. Any
        // further queued commands still run first.
        nextPollAt = millis() + delayAfterCommand;
        if (rateLimitActive && !timeReached(rateLimitUntil))
        {
          nextPollAt = rateLimitUntil;
        }
        break;
      }
      }
      continue;
    }

    // Poll is due
    if (WiFi.status() != WL_CONNECTED)
    {
      if (wifiLostSince == 0)
      {
        wifiLostSince = millis();
        Serial.println("WiFi disconnected");
      }
      else if (millis() - wifiLostSince > wifiReconnectInterval)
      {
        Serial.println("Reconnecting WiFi");
        WiFi.reconnect();
        wifiLostSince = millis();
      }
      nextPollAt = millis() + 1000;
      continue;
    }
    if (wifiLostSince != 0)
    {
      Serial.println("WiFi reconnected");
      wifiLostSince = 0;
    }

    if (waitingForRateLimit())
    {
      nextPollAt = rateLimitUntil;
      continue;
    }

    // A single failure is usually a hiccup: retry quickly, then back off.
    bool polled = pollCurrentlyPlaying();
    checkRateLimit();
    if (rateLimitActive)
    {
      nextPollAt = rateLimitUntil;
    }
    else if (polled)
    {
      consecutivePollErrors = 0;
      nextPollAt = millis() + (slowPolling ? delayBetweenRequestsIdle : delayBetweenRequests);
    }
    else
    {
      consecutivePollErrors++;
      nextPollAt = millis() + (consecutivePollErrors == 1 ? delayAfterFirstError : delayBetweenErrorRetries);
    }
  }
}

bool startSpotifyPollingTask()
{
  spotifyClientMutex = xSemaphoreCreateMutex();
  playbackQueue = xQueueCreate(1, sizeof(PlaybackSnapshot));
  commandQueue = xQueueCreate(8, sizeof(SpotifyCommand));
  commandResultQueue = xQueueCreate(8, sizeof(SpotifyCommandResult));
  deviceListQueue = xQueueCreate(1, sizeof(DeviceList));
  if (spotifyClientMutex == NULL || playbackQueue == NULL || commandQueue == NULL || commandResultQueue == NULL ||
      deviceListQueue == NULL)
  {
    Serial.println("Failed to create Spotify task synchronization");
    return false;
  }

  SPIFFS.remove(ALBUM_ART_DOWNLOAD);
  coverArchiveSetup();
  screensaverIdleSince = millis(); // setup (OAuth, WiFi portal) can take a while

  // Pinned to core 0 (with the WiFi/lwIP tasks) so the TLS handshake of every
  // request never competes with loop() and the screensaver on core 1.
  BaseType_t taskCreated = xTaskCreatePinnedToCore(spotifyPollingTask, "spotify-poll", 12288, NULL, 1,
                                                   &spotifyPollingTaskHandle, 0);
  if (taskCreated != pdPASS)
  {
    Serial.println("Failed to create Spotify polling task");
    return false;
  }

  return true;
}

// ----------------------------------------------------------------------------
// Main loop side
// ----------------------------------------------------------------------------

// Spotify devices for the menu's Spotify page (main loop only). The version
// goes up whenever the list or the transfer state changes, so the page knows
// when to redraw.
DeviceList spotifyDevices = {};
uint32_t spotifyDevicesVersion = 0;
unsigned long deviceRefreshAt = 0;
bool deviceRefreshScheduled = false;

enum DeviceTransferState : uint8_t
{
  TRANSFER_NONE,
  TRANSFER_PENDING,
  TRANSFER_FAILED,
};
DeviceTransferState deviceTransferState = TRANSFER_NONE;
char transferDeviceId[DEVICE_ID_LENGTH] = ""; // device of the last transfer

void requestSpotifyDevices()
{
  sendSpotifyCommand(CMD_LIST_DEVICES);
}

// Moves playback to the device and starts playing
bool transferSpotifyPlayback(const DeviceEntry &device)
{
  if (!sendSpotifyCommand(CMD_TRANSFER, device.id))
  {
    Serial.println("Spotify command queue full, ignoring device change");
    return false;
  }
  copySpotifyText(transferDeviceId, sizeof(transferDeviceId), device.id);
  deviceTransferState = TRANSFER_PENDING;
  spotifyDevicesVersion++;
  applyLocalPlaybackState(true);
  return true;
}

static void scheduleDeviceRefresh(unsigned long at)
{
  deviceRefreshAt = at;
  deviceRefreshScheduled = true;
}

static void scheduleRepoll(unsigned long at)
{
  if (!repollScheduled || (long)(at - repollAt) < 0)
  {
    repollAt = at;
    repollScheduled = true;
  }
}

// Downloads happen one at a time so the background task never writes the
// download file while the main loop is moving it into place.
static void serviceAlbumArt()
{
  if (!imageDownloadNeeded || imageDownloadInFlight || !timeReached(nextImageAttemptAt))
  {
    return;
  }

  const char *url = sp_Display->getAlbumArtUrl();
  if (url[0] == '\0')
  {
    imageDownloadNeeded = false;
    return;
  }

  if (strcmp(url, lastImageAttemptUrl) != 0)
  {
    imageRetryDelay = 0;
  }

  if (sendSpotifyCommand(CMD_DOWNLOAD_IMAGE, url))
  {
    copySpotifyText(lastImageAttemptUrl, sizeof(lastImageAttemptUrl), url);
    imageDownloadInFlight = true;
  }
}

static void imageAttemptFailed(const char *reason)
{
  Serial.print("Album art failed: ");
  Serial.println(reason);
  imageRetryDelay = imageRetryDelay == 0 ? imageRetryMinDelay : min(imageRetryDelay * 2, imageRetryMaxDelay);
  nextImageAttemptAt = millis() + imageRetryDelay;
}

static void installDownloadedImage()
{
  // SPIFFS can't rename onto an existing file: move the old cover aside
  // first and put it back if the new one can't take its place
  const char *ALBUM_ART_OLD = "/album_old.jpg";
  if (SPIFFS.exists(ALBUM_ART_OLD))
  {
    SPIFFS.remove(ALBUM_ART_OLD); // left over from a power cut mid-swap
  }
  const bool hadOld = SPIFFS.exists(ALBUM_ART) && SPIFFS.rename(ALBUM_ART, ALBUM_ART_OLD);
  if (!SPIFFS.rename(ALBUM_ART_DOWNLOAD, ALBUM_ART))
  {
    if (hadOld)
    {
      SPIFFS.rename(ALBUM_ART_OLD, ALBUM_ART);
    }
    imageAttemptFailed("rename");
    return;
  }
  if (hadOld)
  {
    SPIFFS.remove(ALBUM_ART_OLD);
  }

  sp_Display->clearImage();
  int result = sp_Display->displayImage();
  if (result != 1)
  {
    Serial.print("Album art decode result: ");
    Serial.println(result);
    imageAttemptFailed("decode");
    return;
  }

  imageDownloadNeeded = false;
  imageRetryDelay = 0;
  sp_Display->setPlaybackPaused(!currentPlaybackIsPlaying);
}

static void handleCommandResult(const SpotifyCommandResult &result)
{
  switch (result.type)
  {
  case CMD_DOWNLOAD_IMAGE:
    imageDownloadInFlight = false;
    if (strcmp(result.url, sp_Display->getAlbumArtUrl()) != 0)
    {
      // The album changed while downloading; serviceAlbumArt fetches the new one
      SPIFFS.remove(ALBUM_ART_DOWNLOAD);
      return;
    }
    if (result.success)
    {
      installDownloadedImage();
    }
    else
    {
      imageAttemptFailed("download");
    }
    break;

  case CMD_TRANSFER:
    deviceTransferState = result.success ? TRANSFER_NONE : TRANSFER_FAILED;
    spotifyDevicesVersion++;
    // Spotify shows the new active device after a moment
    scheduleDeviceRefresh(millis() + 1500);
    if (result.success)
    {
      playbackSettleUntil = millis() + playbackSettleTime;
    }
    else if (result.generation == issuedCommandGeneration)
    {
      playbackSettleUntil = millis(); // the next poll shows the real state
      requestSpotifyUpdate();
    }
    break;

  case CMD_PLAY:
  case CMD_PAUSE:
    if (result.success)
    {
      playbackSettleUntil = millis() + playbackSettleTime;
    }
    else if (result.generation == issuedCommandGeneration)
    {
      // Nothing newer was tapped, so undo the optimistic change and let the
      // next poll confirm the real state.
      applyLocalPlaybackState(result.type == CMD_PAUSE);
      playbackSettleUntil = millis();
      requestSpotifyUpdate();
    }
    break;

  default:
    if (!result.success)
    {
      requestSpotifyUpdate();
    }
    break;
  }
}

void displayPlaybackSnapshot(const PlaybackSnapshot &snapshot)
{
  // Started before our latest command was sent to Spotify: outdated
  if (snapshot.generation != issuedCommandGeneration)
  {
    return;
  }

  bool snapshotPlaying = snapshot.status == 200 && snapshot.isPlaying;
  bool settling = !timeReached(playbackSettleUntil);
  bool trustPlayState = !(settling && snapshotPlaying != currentPlaybackIsPlaying);
  if (!trustPlayState)
  {
    scheduleRepoll(playbackSettleUntil);
  }

  if (snapshot.status == 204)
  {
    if (!trustPlayState)
    {
      return;
    }
    currentPlaybackIsPlaying = false;
    progressRunning = false;
    sp_Display->setPlaybackPaused(true);
    if (!wasIdleLogged)
    {
      Serial.println("Doesn't seem to be anything playing");
      wasIdleLogged = true;
    }
    return;
  }

  if (snapshot.status != 200)
  {
    return;
  }

  wasIdleLogged = false;
  if (trustPlayState)
  {
    currentPlaybackIsPlaying = snapshot.isPlaying;
  }
  if (!snapshot.hasTrack)
  {
    return;
  }

  CurrentlyPlaying currentlyPlaying = {};
  currentlyPlaying.trackUri = (char *)snapshot.trackUri;
  currentlyPlaying.trackName = (char *)snapshot.trackName;
  currentlyPlaying.albumUri = (char *)snapshot.albumUri;
  currentlyPlaying.albumName = (char *)snapshot.albumName;
  currentlyPlaying.numArtists = snapshot.numArtists;
  for (int i = 0; i < snapshot.numArtists; i++)
  {
    currentlyPlaying.artists[i].artistName = (char *)snapshot.artistNames[i];
    currentlyPlaying.artists[i].artistUri = (char *)snapshot.artistUris[i];
  }
  currentlyPlaying.numImages = snapshot.numImages;
  for (int i = 0; i < snapshot.numImages; i++)
  {
    currentlyPlaying.albumImages[i].height = snapshot.albumImageHeights[i];
    currentlyPlaying.albumImages[i].width = snapshot.albumImageWidths[i];
    currentlyPlaying.albumImages[i].url = (char *)snapshot.albumImageUrls[i];
  }
  currentlyPlaying.isPlaying = snapshot.isPlaying;
  currentlyPlaying.progressMs = snapshot.progressMs;
  currentlyPlaying.durationMs = snapshot.durationMs;
  currentlyPlaying.currentlyPlayingType = snapshot.currentlyPlayingType;

  bool trackChanged = !isSameTrack(currentlyPlaying.trackUri);
  if (trackChanged)
  {
    setTrackUri(currentlyPlaying.trackUri);
    sp_Display->printCurrentlyPlayingToScreen(currentlyPlaying);
  }

  if (sp_Display->processImageInfo(currentlyPlaying))
  {
    // New album: keep the old cover on screen until the new one has
    // downloaded, unless there is no art at all.
    if (sp_Display->getAlbumArtUrl()[0] == '\0')
    {
      sp_Display->clearImage();
      imageDownloadNeeded = false;
    }
    else
    {
      imageDownloadNeeded = true;
      if (strcmp(sp_Display->getAlbumArtUrl(), lastImageAttemptUrl) != 0)
      {
        nextImageAttemptAt = millis();
      }
    }
  }

  songDuration = currentlyPlaying.durationMs;
  if (trackChanged || trustPlayState)
  {
    bool running = currentPlaybackIsPlaying;
    long drift = labs(currentProgressMs() - currentlyPlaying.progressMs);
    // Only snap the bar when it is noticeably off, so it doesn't jitter
    if (trackChanged || running != progressRunning || drift > 1500 || !running)
    {
      setProgress(currentlyPlaying.progressMs, running);
    }
  }

  sp_Display->setPlaybackPaused(!currentPlaybackIsPlaying);
}

void updateProgressBar()
{
  if (!progressRunning || songDuration <= 0 || !timeReached(progressDueTime))
  {
    return;
  }

  long songProgress = currentProgressMs();
  sp_Display->displayTrackProgress(songProgress, songDuration);
  progressDueTime = millis() + delayBetweenProgressUpdates;

  // Fetch the next song as soon as this one ends instead of waiting for the
  // next regular poll. Keeps checking every couple of seconds until Spotify
  // reports the new song.
  if (songProgress >= songDuration && timeReached(nextTrackEndRefreshAt))
  {
    nextTrackEndRefreshAt = millis() + trackEndRefreshInterval;
    scheduleRepoll(millis() + 500);
  }
}

// ----------------------------------------------------------------------------
// Screensaver: starts after screensaverDelayMs() of pause / nothing playing without
// a touch. A touch (handled by the display) or playback resuming wakes it.
// ----------------------------------------------------------------------------

void noteUserActivity()
{
  screensaverIdleSince = millis();
  lastPlayingOrTouchAt = millis();
  slowPolling = false;
}

// After the display redrew the player screen from saved state (screensaver
// or menu closed): put back the play/pause overlay and progress bar.
void restorePlaybackOverlay()
{
  sp_Display->setPlaybackPaused(!currentPlaybackIsPlaying);
  if (songDuration > 0)
  {
    sp_Display->displayTrackProgress(currentProgressMs(), songDuration);
  }
  requestSpotifyUpdate();
}

void wakeScreensaver()
{
  screensaverIdleSince = millis();
  lastPlayingOrTouchAt = millis();
  if (!sp_Display->isScreensaverActive())
  {
    return;
  }

  slowPolling = false;
  sp_Display->stopScreensaver(); // redraws cover, text and buttons
  restorePlaybackOverlay();
}

void updateScreensaver()
{
  if (currentPlaybackIsPlaying)
  {
    slowPolling = false;
    wakeScreensaver();
    return;
  }
  slowPolling = sp_Display->isScreensaverActive() || timeReached(lastPlayingOrTouchAt + slowPollingAfter);

  if (sp_Display->isMenuActive() || !userSettings.screensaverEnabled)
  {
    screensaverIdleSince = millis(); // count the delay from when the menu closes / it is enabled
    return;
  }

  if (!sp_Display->isScreensaverActive() && timeReached(screensaverIdleSince + screensaverDelayMs()))
  {
    Serial.println("Paused for a while, starting screensaver");
    sp_Display->startScreensaver();
    slowPolling = true;
  }
}

void updateCurrentlyPlaying(boolean forceUpdate)
{
  PERF_SCOPE(PERF_UPDATE);
  if (forceUpdate)
  {
    Serial.println("Forcing Spotify update");
    imageDownloadNeeded = sp_Display->getAlbumArtUrl()[0] != '\0';
    nextImageAttemptAt = millis();
    requestSpotifyUpdate();
  }

  SpotifyCommandResult result;
  while (commandResultQueue != NULL && xQueueReceive(commandResultQueue, &result, 0) == pdTRUE)
  {
    handleCommandResult(result);
  }

  static DeviceList receivedDevices; // static: ~1 KB
  if (deviceListQueue != NULL && xQueueReceive(deviceListQueue, &receivedDevices, 0) == pdTRUE &&
      memcmp(&receivedDevices, &spotifyDevices, sizeof(DeviceList)) != 0)
  {
    spotifyDevices = receivedDevices;
    spotifyDevicesVersion++;
  }
  if (deviceRefreshScheduled && timeReached(deviceRefreshAt))
  {
    deviceRefreshScheduled = false;
    requestSpotifyDevices();
  }

  PlaybackSnapshot snapshot;
  if (playbackQueue != NULL && xQueueReceive(playbackQueue, &snapshot, 0) == pdTRUE)
  {
    displayPlaybackSnapshot(snapshot);
  }

  if (repollScheduled && timeReached(repollAt))
  {
    repollScheduled = false;
    requestSpotifyUpdate();
  }

  serviceAlbumArt();
}
