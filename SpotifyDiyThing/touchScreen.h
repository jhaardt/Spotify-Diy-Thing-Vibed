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

// Screen is split into vertical zones (320x240, rotation 1):
//   y < CONTROLS_AREA_MAX_Y            : album art + prev/next controls
//   CONTROLS_AREA_MAX_Y..TEXT_AREA_MIN_Y : progress bar (taps ignored)
//   y >= TEXT_AREA_MIN_Y               : track info text (tap scrolls long lines)
#define CONTROLS_AREA_MAX_Y 155
#define TEXT_AREA_MIN_Y 175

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

bool handleTouched(int coverLeft, int coverTop, int coverWidth, int coverHeight, bool coverVisible) {
  previousTrackStatus = false;
  nextTrackStatus = false;
  albumCoverStatus = false;
  textAreaTouched = false;
  //if (ts.tirqTouched() && ts.touched()) {
  if (ts.touched()) {
    CYD28_TS_Point p = ts.getPointScaled();

    if (p.y >= TEXT_AREA_MIN_Y) {
      textAreaTouched = true;
      return true;
    }

    if (p.y >= CONTROLS_AREA_MAX_Y) {
      return false;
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
