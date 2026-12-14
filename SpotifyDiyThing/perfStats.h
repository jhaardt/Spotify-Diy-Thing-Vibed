#ifndef PERF_STATS_H
#define PERF_STATS_H

// ----------------------------------------------------------------------------
// Performance counters for benchmarking, compiled in only with -DPERF_STATS
// (e.g. PLATFORMIO_BUILD_FLAGS=-DPERF_STATS pio run -t upload). Without the
// flag every macro is empty and nothing of this ends up in the firmware.
//
// PERF_SCOPE(PERF_X) times the rest of the enclosing block. Each timer is
// written from one core only (see the list), so no locking is needed.
// "perf" over serial prints all timers, heap and stack headroom and starts a
// new window; scripts/perf_test.py drives a fixed scenario with the test
// commands in handleSerialCommands (SpotifyDiyThing.ino).
// ----------------------------------------------------------------------------

#ifdef PERF_STATS

#include <esp_heap_caps.h>

enum PerfTimerId : uint8_t
{
  // core 1 (loop)
  PERF_LOOP,        // loop() without its delay
  PERF_INPUT,       // checkForInput (touch, menu, screensaver frames)
  PERF_UPDATE,      // updateCurrentlyPlaying (queues, snapshot -> screen)
  PERF_PROGRESS,    // a progress bar redraw that changed pixels
  PERF_TRACK_TEXT,  // printCurrentlyPlayingToScreen
  PERF_COVER,       // decoding a cover to the screen
  PERF_SS_FRAME,    // a screensaver frame (update calls that drew something)
  PERF_MENU_DRAW,   // drawing a whole menu page
  PERF_REDRAW,      // redrawPlayerScreen (menu / screensaver closed)
  // core 0 (polling task)
  PERF_POLL,        // getCurrentlyPlaying request
  PERF_COMMAND,     // play / pause / next / previous / transfer request
  PERF_IMAGE,       // album art download
  PERF_DEVICES,     // device list request
  PERF_TIMER_COUNT
};

static const char *const PERF_TIMER_NAMES[PERF_TIMER_COUNT] = {
    "loop", "input", "update", "progress", "track_text", "cover", "ss_frame",
    "menu_draw", "redraw", "poll", "command", "image", "devices"};

// A screensaver update shorter than this only checked its frame timer
static const uint32_t PERF_SS_FRAME_MIN_US = 300;

struct PerfTimer
{
  uint32_t count;
  uint64_t totalUs;
  uint32_t maxUs;
};

PerfTimer perfTimers[PERF_TIMER_COUNT];
unsigned long perfWindowStart = 0;
bool perfSkipLoop = false; // the loop() that printed a report: not part of the new window

void perfRecord(PerfTimerId id, uint32_t us)
{
  if (id == PERF_SS_FRAME && us < PERF_SS_FRAME_MIN_US)
  {
    return;
  }
  if (id == PERF_LOOP && perfSkipLoop)
  {
    perfSkipLoop = false;
    return;
  }
  PerfTimer &t = perfTimers[id];
  t.count++;
  t.totalUs += us;
  if (us > t.maxUs)
  {
    t.maxUs = us;
  }
}

struct PerfScope
{
  PerfTimerId id;
  uint32_t start;
  explicit PerfScope(PerfTimerId timer) : id(timer), start(micros()) {}
  ~PerfScope() { perfRecord(id, micros() - start); }
};

#define PERF_CONCAT2(a, b) a##b
#define PERF_CONCAT(a, b) PERF_CONCAT2(a, b)
#define PERF_SCOPE(id) PerfScope PERF_CONCAT(perfScope_, __LINE__)(id)

extern TaskHandle_t spotifyPollingTaskHandle;
extern KeepAliveClient spotifyNet;

// One block of "PERF ..." lines for the window since the last report
void perfReport()
{
  unsigned long windowMs = millis() - perfWindowStart;
  Serial.printf("PERF window ms=%lu\n", windowMs);
  for (int i = 0; i < PERF_TIMER_COUNT; i++)
  {
    PerfTimer t = perfTimers[i];
    uint32_t avg = t.count > 0 ? (uint32_t)(t.totalUs / t.count) : 0;
    Serial.printf("PERF timer %s n=%u avg_us=%u max_us=%u total_ms=%u\n", PERF_TIMER_NAMES[i], t.count, avg, t.maxUs,
                  (uint32_t)(t.totalUs / 1000));
  }
  Serial.printf("PERF heap free=%u min=%u largest=%u\n", ESP.getFreeHeap(), ESP.getMinFreeHeap(),
                heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
  UBaseType_t taskStack = spotifyPollingTaskHandle != NULL ? uxTaskGetStackHighWaterMark(spotifyPollingTaskHandle) : 0;
  Serial.printf("PERF stack task_free=%u loop_free=%u\n", (unsigned)taskStack,
                (unsigned)uxTaskGetStackHighWaterMark(NULL));
  Serial.printf("PERF net new=%u reused=%u dropped=%u\n", spotifyNet.newConnections, spotifyNet.reusedConnections,
                spotifyNet.droppedConnections);
  spotifyNet.newConnections = 0;
  spotifyNet.reusedConnections = 0;
  spotifyNet.droppedConnections = 0;
  Serial.println("PERF end");

  memset(perfTimers, 0, sizeof(perfTimers));
  perfWindowStart = millis();
  perfSkipLoop = true;
}

#else

#define PERF_SCOPE(id)

#endif

#endif
