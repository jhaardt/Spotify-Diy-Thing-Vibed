//#include <XPT2046_Touchscreen.h>
#include "CYD28_TouchscreenR.h"
#include <SPI.h>

//#define XPT2046_IRQ 36
//#define XPT2046_MOSI 32
//#define XPT2046_MISO 39
//#define XPT2046_CLK 25
//#define XPT2046_CS 33

#define CYD28_DISPLAY_HOR_RES_MAX 320
#define CYD28_DISPLAY_VER_RES_MAX 240

bool previousTrackStatus = false;
bool nextTrackStatus = false;
bool albumCoverStatus = false;
bool textAreaTouched = false;

// Touch zones, set by the display for the current orientation:
//   y < controlsMaxY             : album art (play/pause) + prev/next controls
//   controlsMaxY..textMinY       : progress bar (taps ignored)
//   y >= textMinY                : track info text (tap scrolls long lines)
// Landscape: previous left of the cover, next right of it.
// Portrait: the cover band (y < coverBottom) is play/pause; below it the
// left half is previous and the right half next.
struct TouchZones
{
  bool portrait = false;
  int controlsMaxY = 155;
  int textMinY = 175;
  int coverBottom = 150;
  int width = 320;
};

//SPIClass mySpi = SPIClass(HSPI);
//
//XPT2046_Touchscreen ts(XPT2046_CS, XPT2046_IRQ);  // Param 2 - Touch IRQ Pin - interrupt enabled polling
CYD28_TouchR ts(CYD28_DISPLAY_HOR_RES_MAX, CYD28_DISPLAY_VER_RES_MAX);

SpotifyArduino *spotify_touch;

void touchSetup(SpotifyArduino *spotifyObj) {
//  mySpi.begin(XPT2046_CLK, XPT2046_MISO, XPT2046_MOSI, XPT2046_CS);
//  ts.begin(mySpi);
  ts.begin();
  ts.setRotation(1);
  spotify_touch = spotifyObj;
}

bool handleTouched(const TouchZones &zones, int coverLeft, int coverTop, int coverWidth, int coverHeight, bool coverVisible) {
  previousTrackStatus = false;
  nextTrackStatus = false;
  albumCoverStatus = false;
  textAreaTouched = false;
  //if (ts.tirqTouched() && ts.touched()) {
  if (ts.touched()) {
    CYD28_TS_Point p = ts.getPointScaled();

    if (p.y >= zones.textMinY) {
      textAreaTouched = true;
      return true;
    }

    if (p.y >= zones.controlsMaxY) {
      return false;
    }

    if (zones.portrait) {
      if (p.y < zones.coverBottom) {
        albumCoverStatus = true;
      } else if (p.x < zones.width / 2) {
        previousTrackStatus = true;
      } else {
        nextTrackStatus = true;
      }
      return true;
    }

    if (coverVisible &&
        p.x >= coverLeft && p.x < coverLeft + coverWidth &&
        p.y >= coverTop && p.y < coverTop + coverHeight) {
      albumCoverStatus = true;
      return true;
    } else if (p.x < 120) {
      previousTrackStatus = true;
      //spotify_touch->previousTrack();
      return true;
    } else if (p.x > 200) {
      nextTrackStatus = true;
      //spotify_touch->nextTrack();
      return true;
    } else {
      albumCoverStatus = true;
      return true;
    }
  }

  return false;

}
