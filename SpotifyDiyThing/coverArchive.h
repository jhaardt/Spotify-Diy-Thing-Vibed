#ifndef COVER_ARCHIVE_H
#define COVER_ARCHIVE_H

#include <FS.h>
#include <SPIFFS.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

// ----------------------------------------------------------------------------
// Album cover archive for the screensaver
//
// Keeps copies of recent album covers on SPIFFS as /ss0.jpg ... /ss23.jpg in a
// ring buffer. Until all slots are filled every new album is saved; after
// that only every COVER_ARCHIVE_EVERY-th one, replacing the oldest cover. A
// cover that is already in the archive is neither saved again nor counted, so
// the slots always hold different albums.
//
// Writer: the Spotify polling task, right after an album-art download. It
// still owns the download file then (the main loop only touches it once the
// result is posted), so copying it can't race the rename to /album.jpg.
// Reader: the screensaver on the main loop. coverArchiveMutex keeps it from
// decoding a slot while that slot is being replaced. New covers are written
// to a temp file and renamed into place, so a power cut never leaves a
// half-written slot.
// ----------------------------------------------------------------------------

#ifndef COVER_ARCHIVE_SLOTS
#define COVER_ARCHIVE_SLOTS 24
#endif
#ifndef COVER_ARCHIVE_EVERY
#define COVER_ARCHIVE_EVERY 5
#endif

const char *COVER_ARCHIVE_INDEX = "/ss_index.bin";
const char *COVER_ARCHIVE_TEMP = "/ss_tmp.jpg";
const size_t COVER_ARCHIVE_MIN_FREE = 100 * 1024; // always left free for album-art downloads
const uint32_t COVER_ARCHIVE_MAGIC = 0x31415643;  // "CVA1"
#define COVER_ARCHIVE_ID_LENGTH 48

struct CoverArchiveIndex
{
  uint32_t magic;
  uint32_t newAlbums; // new albums counted so far; decides which get saved
  uint8_t nextSlot;   // oldest slot, replaced next
  char ids[COVER_ARCHIVE_SLOTS][COVER_ARCHIVE_ID_LENGTH];
  char lastId[COVER_ARCHIVE_ID_LENGTH]; // last album counted, so a re-download isn't counted twice
};

CoverArchiveIndex coverArchive; // polling task only (after coverArchiveSetup)
SemaphoreHandle_t coverArchiveMutex = NULL;

// Bit n set: /ss<n>.jpg exists. Kept in RAM because SPIFFS.exists() on a
// missing file scans the whole filesystem (~60 ms), and those flash reads stall
// both cores: the screensaver must never do that while it runs.
// Written by the polling task only (after setup), read by the main loop.
volatile uint32_t coverArchiveFilled = 0;
static_assert(COVER_ARCHIVE_SLOTS <= 32, "coverArchiveFilled has one bit per slot");

void coverArchiveSlotPath(int slot, char *out, size_t outSize)
{
  snprintf(out, outSize, "/ss%d.jpg", slot);
}

bool coverArchiveLock(TickType_t timeoutTicks)
{
  return coverArchiveMutex != NULL && xSemaphoreTake(coverArchiveMutex, timeoutTicks) == pdTRUE;
}

void coverArchiveUnlock()
{
  xSemaphoreGive(coverArchiveMutex);
}

// The cover's image id: the last part of its URL (i.scdn.co/image/<id>)
static void coverArchiveIdFromUrl(const char *url, char *out, size_t outSize)
{
  const char *slash = strrchr(url, '/');
  snprintf(out, outSize, "%s", slash != NULL ? slash + 1 : url);
}

static void coverArchiveSaveIndex()
{
  fs::File f = SPIFFS.open(COVER_ARCHIVE_INDEX, "w");
  if (!f)
  {
    Serial.println("Cover archive: index write failed");
    return;
  }
  f.write((const uint8_t *)&coverArchive, sizeof(coverArchive));
  f.close();
}

// Call once SPIFFS is mounted, before the polling task starts.
void coverArchiveSetup()
{
  coverArchiveMutex = xSemaphoreCreateMutex();

  memset(&coverArchive, 0, sizeof(coverArchive));
  fs::File f = SPIFFS.open(COVER_ARCHIVE_INDEX, "r");
  bool loaded = f && f.size() == sizeof(coverArchive) &&
                f.read((uint8_t *)&coverArchive, sizeof(coverArchive)) == sizeof(coverArchive) &&
                coverArchive.magic == COVER_ARCHIVE_MAGIC && coverArchive.nextSlot < COVER_ARCHIVE_SLOTS;
  if (f)
  {
    f.close();
  }
  if (!loaded)
  {
    // Missing, damaged or from a build with another slot count: start over.
    // Leftover cover files still show and get replaced in ring order.
    memset(&coverArchive, 0, sizeof(coverArchive));
    coverArchive.magic = COVER_ARCHIVE_MAGIC;
  }

  char path[16];
  int stored = 0;
  for (int i = 0; i < COVER_ARCHIVE_SLOTS; i++)
  {
    coverArchive.ids[i][COVER_ARCHIVE_ID_LENGTH - 1] = '\0';
    coverArchiveSlotPath(i, path, sizeof(path));
    if (!SPIFFS.exists(path))
    {
      coverArchive.ids[i][0] = '\0'; // e.g. power cut between remove and rename
    }
    else
    {
      stored++;
      coverArchiveFilled |= 1UL << i;
    }
  }
  coverArchive.lastId[COVER_ARCHIVE_ID_LENGTH - 1] = '\0';
  SPIFFS.remove(COVER_ARCHIVE_TEMP);

  Serial.printf("Cover archive: %d of %d covers stored\n", stored, COVER_ARCHIVE_SLOTS);
}

static bool coverArchiveCopyToTemp(const char *sourcePath, size_t reclaimable)
{
  fs::File in = SPIFFS.open(sourcePath, "r");
  if (!in)
  {
    return false;
  }

  size_t size = in.size();
  size_t freeBytes = SPIFFS.totalBytes() - SPIFFS.usedBytes();
  if (size == 0 || freeBytes + reclaimable < size + COVER_ARCHIVE_MIN_FREE)
  {
    in.close();
    Serial.println("Cover archive: not enough space, cover not saved");
    return false;
  }

  fs::File out = SPIFFS.open(COVER_ARCHIVE_TEMP, "w");
  if (!out)
  {
    in.close();
    return false;
  }

  static uint8_t buffer[1024]; // static: keeps the polling task's stack small
  size_t copied = 0;
  bool ok = true;
  while (copied < size)
  {
    int n = in.read(buffer, sizeof(buffer));
    if (n <= 0 || out.write(buffer, n) != (size_t)n)
    {
      ok = false;
      break;
    }
    copied += n;
  }
  in.close();
  out.close();

  if (!ok)
  {
    SPIFFS.remove(COVER_ARCHIVE_TEMP);
  }
  return ok;
}

// Polling task: before an album-art download, deletes the oldest archived
// covers until `needed` bytes are free (a full SPIFFS cuts downloads short,
// and a cut JPEG doesn't decode). Older builds archived 640 px covers, which
// filled it up.
void coverArchiveMakeRoom(size_t needed)
{
  if (coverArchiveMutex == NULL)
  {
    return;
  }
  bool changed = false;
  for (int tries = 0; tries < COVER_ARCHIVE_SLOTS && SPIFFS.totalBytes() - SPIFFS.usedBytes() < needed; tries++)
  {
    // Oldest first: nextSlot, then onwards in ring order
    int slot = -1;
    for (int i = 0; i < COVER_ARCHIVE_SLOTS; i++)
    {
      int candidate = (coverArchive.nextSlot + i) % COVER_ARCHIVE_SLOTS;
      if (coverArchiveFilled & (1UL << candidate))
      {
        slot = candidate;
        break;
      }
    }
    if (slot < 0 || !coverArchiveLock(pdMS_TO_TICKS(2000)))
    {
      break;
    }
    char path[16];
    coverArchiveSlotPath(slot, path, sizeof(path));
    SPIFFS.remove(path);
    coverArchiveFilled &= ~(1UL << slot);
    coverArchiveUnlock();
    coverArchive.ids[slot][0] = '\0';
    changed = true;
    Serial.printf("Cover archive: removed slot %d for space\n", slot);
  }
  if (changed)
  {
    coverArchiveSaveIndex();
  }
}

// Polling task: a cover for url was just downloaded to sourcePath.
void coverArchiveOffer(const char *url, const char *sourcePath)
{
  if (coverArchiveMutex == NULL || url == NULL || url[0] == '\0')
  {
    return;
  }

  char id[COVER_ARCHIVE_ID_LENGTH];
  coverArchiveIdFromUrl(url, id, sizeof(id));
  if (strcmp(id, coverArchive.lastId) == 0)
  {
    return; // same album downloaded again (retry, forced refresh)
  }
  snprintf(coverArchive.lastId, sizeof(coverArchive.lastId), "%s", id);

  int emptySlot = -1;
  for (int i = 0; i < COVER_ARCHIVE_SLOTS; i++)
  {
    if (strcmp(coverArchive.ids[i], id) == 0)
    {
      return; // already saved
    }
    if (emptySlot < 0 && !(coverArchiveFilled & (1UL << i))) // file check: keeps covers whose id was lost
    {
      emptySlot = i;
    }
  }

  // Until all slots are filled, every new album is saved. After that only
  // every COVER_ARCHIVE_EVERY-th one, replacing the oldest.
  bool full = emptySlot < 0;
  if (full)
  {
    coverArchive.newAlbums++;
    if (coverArchive.newAlbums % COVER_ARCHIVE_EVERY != 0)
    {
      coverArchiveSaveIndex();
      return;
    }
  }
  else
  {
    coverArchive.newAlbums = 0; // the count starts once the archive is full
  }

  int slot = full ? coverArchive.nextSlot : emptySlot;
  char path[16];
  coverArchiveSlotPath(slot, path, sizeof(path));

  size_t oldSize = 0;
  fs::File old = SPIFFS.open(path, "r");
  if (old)
  {
    oldSize = old.size();
    old.close();
  }

  if (!coverArchiveCopyToTemp(sourcePath, oldSize))
  {
    coverArchive.newAlbums -= full ? 1 : 0; // try again with the next new album
    coverArchiveSaveIndex();
    return;
  }

  if (!coverArchiveLock(pdMS_TO_TICKS(2000)))
  {
    SPIFFS.remove(COVER_ARCHIVE_TEMP);
    coverArchive.newAlbums -= full ? 1 : 0;
    coverArchiveSaveIndex();
    return;
  }
  SPIFFS.remove(path);
  bool renamed = SPIFFS.rename(COVER_ARCHIVE_TEMP, path);
  coverArchiveUnlock();

  if (!renamed)
  {
    SPIFFS.remove(COVER_ARCHIVE_TEMP);
    coverArchive.ids[slot][0] = '\0';
    coverArchiveFilled &= ~(1UL << slot);
    coverArchiveSaveIndex();
    Serial.println("Cover archive: rename failed");
    return;
  }

  snprintf(coverArchive.ids[slot], sizeof(coverArchive.ids[slot]), "%s", id);
  coverArchiveFilled |= 1UL << slot;
  if (full)
  {
    coverArchive.nextSlot = (slot + 1) % COVER_ARCHIVE_SLOTS; // while filling, slot 0 stays the oldest
  }
  coverArchiveSaveIndex();
  Serial.printf("Cover archive: saved cover in slot %d\n", slot);
}

#endif
