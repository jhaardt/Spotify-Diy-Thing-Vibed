#ifndef SPOTIFYDISPLAY_H
#define SPOTIFYDISPLAY_H

#include <string.h>

// Album art currently shown on screen, and the temporary file the background
// task downloads into before it is swapped in.
const char *ALBUM_ART = "/album.jpg";
const char *ALBUM_ART_DOWNLOAD = "/album_dl.jpg";
// Free SPIFFS space made before each album-art download (coverArchiveMakeRoom)
const size_t ALBUM_ART_MIN_FREE = 200 * 1024;

// Keeps a copy of the album-art pixels that the pause icon covers, captured
// while the JPEG is decoded, so the icon can be removed instantly without
// decoding the whole image again.
#define PAUSE_ICON_MAX_SIZE 48

struct PauseOverlayBackup
{
  int x = 0;
  int y = 0;
  int w = 0;
  int h = 0;
  int captured = 0;
  uint16_t pixels[PAUSE_ICON_MAX_SIZE * PAUSE_ICON_MAX_SIZE];

  void begin(int rectX, int rectY, int rectW, int rectH)
  {
    x = rectX;
    y = rectY;
    w = constrain(rectW, 0, PAUSE_ICON_MAX_SIZE);
    h = constrain(rectH, 0, PAUSE_ICON_MAX_SIZE);
    captured = 0;
  }

  void invalidate()
  {
    captured = 0;
  }

  bool valid() const
  {
    return w > 0 && h > 0 && captured >= w * h;
  }

  // Called from the JPEG draw callback with each decoded block.
  void capture(int blockX, int blockY, int blockW, int blockH, const uint16_t *blockPixels)
  {
    if (w <= 0 || h <= 0)
    {
      return;
    }

    int left = max(x, blockX);
    int right = min(x + w, blockX + blockW);
    int top = max(y, blockY);
    int bottom = min(y + h, blockY + blockH);
    if (left >= right || top >= bottom)
    {
      return;
    }

    for (int row = top; row < bottom; row++)
    {
      memcpy(&pixels[(row - y) * w + (left - x)],
             &blockPixels[(row - blockY) * blockW + (left - blockX)],
             (right - left) * sizeof(uint16_t));
    }
    captured += (right - left) * (bottom - top);
  }
};

PauseOverlayBackup pauseOverlayBackup;

class SpotifyDisplay {
  public:
    virtual void displaySetup(SpotifyArduino *spotifyObj) = 0;

    virtual void showDefaultScreen() = 0;

    // Track related
    virtual void displayTrackProgress(long progress, long duration) = 0;
    virtual void printCurrentlyPlayingToScreen(CurrentlyPlaying currentlyPlaying) = 0;

    //Probably Touch screen related
    virtual void checkForInput() =0;

    //Image Related
    virtual void clearImage()= 0;
    virtual boolean processImageInfo (CurrentlyPlaying currentlyPlaying)=0;
    // Draws the already-downloaded ALBUM_ART file. Returns 1 on success.
    virtual int displayImage() = 0;
    virtual void setPlaybackPaused(bool paused) = 0;

    virtual void drawWifiManagerMessage(WiFiManager *myWiFiManager) = 0;
    virtual void drawRefreshTokenMessage() = 0;

    // Screensaver shown after a long pause (see updateScreensaver in
    // spotifyLogic.h). While it is active, drawing calls only update state;
    // stopScreensaver redraws the whole player screen. Optional.
    virtual void startScreensaver() {}
    virtual void stopScreensaver() {}
    virtual bool isScreensaverActive() { return false; }

    // Settings menu (CYD: BOOT button). Like the screensaver, drawing calls
    // only update state while it is open. Optional.
    virtual bool isMenuActive() { return false; }
    virtual void openSettingsMenu() {} // double reset at start (SpotifyDiyThing.ino)
    // Input while the WiFi setup or Spotify login screen is shown (settings menu)
    virtual void serviceSetupScreen() {}

    bool setAlbumArtUrl(const char* albumArtUrl){
      if (albumArtUrl == NULL)
      {
        return false;
      }

      size_t urlLength = strlen(albumArtUrl);
      if (urlLength == 0 || urlLength >= sizeof(_albumArtUrl))
      {
        return false;
      }

      memcpy(_albumArtUrl, albumArtUrl, urlLength + 1);
      return true;
    }

    const char* getAlbumArtUrl() const {
      return _albumArtUrl;
    }

    bool isSameAlbum(const char* albumArtUrl) const {
      return albumArtUrl != NULL && strcmp(_albumArtUrl, albumArtUrl) == 0;
    }

    bool clearAlbumArtInfo() {
      if (_albumArtUrl[0] == '\0' && !albumDisplayed)
      {
        return false;
      }

      _albumArtUrl[0] = '\0';
      albumDisplayed = false;
      return true;
    }

    void setWidth(int w) {
      screenWidth = w;
      screenCenterX = screenWidth / 2;
    }

    void setHeight(int h) {
      screenHeight = h;
    }

    void setImageHeight(int h) {
      imageHeight = h;
    }

    void setImageWidth(int w) {
      imageWidth = w;
    }

  protected:
    bool selectAlbumImage(CurrentlyPlaying currentlyPlaying, int preferredIndex, SpotifyImage &selectedImage) const {
      int imageCount = currentlyPlaying.numImages;
      if (imageCount > SPOTIFY_NUM_ALBUM_IMAGES)
      {
        imageCount = SPOTIFY_NUM_ALBUM_IMAGES;
      }
      if (imageCount <= 0)
      {
        return false;
      }

      if (preferredIndex < 0)
      {
        preferredIndex = 0;
      }
      else if (preferredIndex >= imageCount)
      {
        preferredIndex = imageCount - 1;
      }

      for (int i = preferredIndex; i >= 0; i--)
      {
        const char *url = currentlyPlaying.albumImages[i].url;
        if (url != NULL && url[0] != '\0' && strlen(url) < sizeof(_albumArtUrl))
        {
          selectedImage = currentlyPlaying.albumImages[i];
          return true;
        }
      }

      for (int i = preferredIndex + 1; i < imageCount; i++)
      {
        const char *url = currentlyPlaying.albumImages[i].url;
        if (url != NULL && url[0] != '\0' && strlen(url) < sizeof(_albumArtUrl))
        {
          selectedImage = currentlyPlaying.albumImages[i];
          return true;
        }
      }

      return false;
    }

    int screenWidth;
    int screenHeight;
    int screenCenterX;
    int imageWidth;
    int imageHeight;
    SpotifyArduino *spotify_display;
    char _albumArtUrl[200];
    boolean albumDisplayed = false;
    bool playbackPausedOverlayVisible = false;
};
#endif
