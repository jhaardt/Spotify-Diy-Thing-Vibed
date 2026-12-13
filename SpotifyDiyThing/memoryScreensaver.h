#ifndef MEMORY_SCREENSAVER_H
#define MEMORY_SCREENSAVER_H

#include <TFT_eSPI.h>

// ----------------------------------------------------------------------------
// "Memory" pause screensaver (CYD); picked in the settings menu.
//
// 12 cards (4 x 3 in landscape, 3 x 4 in portrait) lie face down. Their back
// is one album cover, darkened so it stands apart from the faces; the faces
// are 6 other covers, each on two cards. The device plays the pairs game by
// itself: it turns two cards, keeps a found pair face up with a green frame
// and turns the others back. Like a person it remembers cards it has seen,
// but not all of them and not forever, so it makes mistakes. When all pairs
// are found, a new round starts with the next covers of the archive.
//
// Cards are 75 x 75: the archived 300 px covers decoded at 1/4 scale. A card
// turns like a real one: it narrows to its edge around its vertical middle,
// darkening as it turns away, and widens again showing the other side (14
// frames, ~0.3 s). For that both sides are needed as pixels: the back is kept
// (11 KB) and the face being turned is decoded into a second buffer (11 KB),
// 22 KB in all, less than the shapes' covers. Nothing moves between turns.
// ----------------------------------------------------------------------------

class MemoryScreensaver
{
public:
  explicit MemoryScreensaver(TFT_eSPI &display) : tft(display) {}

  void begin(int width, int height)
  {
    screenW = width;
    screenH = height;
    columns = screenW > screenH ? 4 : 3;
    rows = screenW > screenH ? 3 : 4;
    cardGapX = (screenW - columns * CARD) / (columns + 1);
    cardGapY = (screenH - rows * CARD) / (rows + 1);
    nextCoverSlot = random(COVER_ARCHIVE_SLOTS);
    tft.fillScreen(TFT_BLACK);
    startRound();
  }

  void end()
  {
    free(backPixels);
    backPixels = nullptr;
    free(facePixels);
    facePixels = nullptr;
  }

  void update()
  {
    unsigned long now = millis();
    if (flipCard >= 0)
    {
      advanceFlip(now);
      return;
    }
    if ((long)(now - nextActionAt) < 0)
      return;
    nextMove(now);
  }

private:
  static const int CARD = 75;     // 300 px covers at 1/4 scale
  static const int CARDS = 12;
  static const int PAIRS = CARDS / 2;
  static const int FLIP_FRAMES = 14;          // 7 closing, 7 opening
  static const unsigned long FLIP_FRAME_MS = 22;

  enum Step
  {
    STEP_FIRST,  // turn the first card of a move
    STEP_SECOND, // turn the second
    STEP_RESOLVE // keep the pair or turn both back
  };

  struct Card
  {
    int8_t face;     // 0..PAIRS-1
    bool up;         // face up
    bool matched;    // pair found
    bool remembered; // the player knows what is on it
  };

  // Decoding target for the JPEGDEC callback
  struct DecodeTarget
  {
    TFT_eSPI *tft;
    uint16_t *buffer; // decode into this (CARD x CARD) instead of the panel
    int x, y;         // card position on the panel
    int offsetX, offsetY; // crop: skip this much of the decoded image
    bool darken;
  };

  TFT_eSPI &tft;
  int screenW = 320;
  int screenH = 240;
  int columns = 4;
  int rows = 3;
  int cardGapX = 4;
  int cardGapY = 4;

  Card cards[CARDS];
  int faceSlot[PAIRS];  // archive slot per face, -1: coloured face
  int backSlot = -1;    // archive slot of the card back, -1: plain back
  uint16_t *backPixels = nullptr; // CARD x CARD, display byte order
  uint16_t *facePixels = nullptr; // the face of the card being turned
  int nextCoverSlot = 0;

  Step step = STEP_FIRST;
  int firstCard = -1;
  int secondCard = -1;
  unsigned long nextActionAt = 0;

  // Turning in progress: curtains close over flipCard, then the new side is drawn
  int flipCard = -1;
  bool flipToFace = false;
  int flipStep = 0;
  unsigned long flipStepAt = 0;

  static float chance()
  {
    return random(10000) / 10000.0f;
  }

  void cardRect(int card, int &x, int &y) const
  {
    x = cardGapX + (card % columns) * (CARD + cardGapX);
    y = cardGapY + (card / columns) * (CARD + cardGapY);
  }

  // ---- Rounds ----

  void startRound()
  {
    pickCovers();

    for (int i = 0; i < CARDS; i++)
    {
      cards[i] = {(int8_t)(i / 2), false, false, false};
    }
    for (int i = CARDS - 1; i > 0; i--)
    {
      int j = random(i + 1);
      Card t = cards[i];
      cards[i] = cards[j];
      cards[j] = t;
    }

    tft.fillScreen(TFT_BLACK);
    for (int i = 0; i < CARDS; i++)
      drawBack(i);
    step = STEP_FIRST;
    firstCard = secondCard = -1;
    nextActionAt = millis() + 1200;
  }

  // Card back and the 6 faces from the archive, all different, continuing
  // where the last round stopped. Missing covers become coloured faces.
  void pickCovers()
  {
    uint32_t filled = coverArchiveFilled;
    int found[PAIRS + 1];
    int count = 0;
    for (int n = 0; n < COVER_ARCHIVE_SLOTS && count < PAIRS + 1; n++)
    {
      int slot = (nextCoverSlot + n) % COVER_ARCHIVE_SLOTS;
      if (filled & (1UL << slot))
        found[count++] = slot;
    }
    if (count > 0)
      nextCoverSlot = (found[count - 1] + 1) % COVER_ARCHIVE_SLOTS;

    // The back needs a cover of its own; with only one there are no faces
    backSlot = count > 0 ? found[0] : -1;
    for (int i = 0; i < PAIRS; i++)
      faceSlot[i] = (i + 1 < count) ? found[i + 1] : -1;

    if (backPixels == nullptr)
      backPixels = (uint16_t *)malloc(CARD * CARD * sizeof(uint16_t));
    if (backPixels == nullptr)
      return; // drawBack falls back to plain grey
    if (backSlot < 0 || !decodeCover(backSlot, 0, 0, backPixels, true))
    {
      backSlot = -1;
      for (int i = 0; i < CARD * CARD; i++)
        backPixels[i] = (uint16_t)((UI_TRACK >> 8) | (UI_TRACK << 8)); // display byte order
    }
  }

  // ---- The player ----

  int faceDownCount(bool unknownOnly, int except) const
  {
    int n = 0;
    for (int i = 0; i < CARDS; i++)
    {
      if (i != except && !cards[i].matched && !cards[i].up && (!unknownOnly || !cards[i].remembered))
        n++;
    }
    return n;
  }

  // A random face-down card, preferring ones it doesn't know yet
  int randomCard(int except) const
  {
    bool unknownOnly = faceDownCount(true, except) > 0;
    int n = faceDownCount(unknownOnly, except);
    if (n == 0)
      return -1;
    int pick = random(n);
    for (int i = 0; i < CARDS; i++)
    {
      if (i != except && !cards[i].matched && !cards[i].up && (!unknownOnly || !cards[i].remembered))
      {
        if (pick-- == 0)
          return i;
      }
    }
    return -1;
  }

  // A remembered, face-down card with this face (other than except), or -1
  int rememberedCard(int face, int except) const
  {
    for (int i = 0; i < CARDS; i++)
    {
      if (i != except && !cards[i].matched && !cards[i].up && cards[i].remembered && cards[i].face == face)
        return i;
    }
    return -1;
  }

  int knownPairCard() const
  {
    for (int i = 0; i < CARDS; i++)
    {
      if (!cards[i].matched && cards[i].remembered && rememberedCard(cards[i].face, i) >= 0)
        return i;
    }
    return -1;
  }

  void nextMove(unsigned long now)
  {
    switch (step)
    {
    case STEP_FIRST:
    {
      // Now and then something slips its mind
      for (int i = 0; i < CARDS; i++)
      {
        if (cards[i].remembered && chance() < 0.06f)
          cards[i].remembered = false;
      }
      int known = knownPairCard();
      firstCard = known >= 0 ? known : randomCard(-1);
      if (firstCard < 0)
      {
        startRound();
        return;
      }
      startFlip(firstCard, true);
      step = STEP_SECOND;
      nextActionAt = now + 900;
      break;
    }

    case STEP_SECOND:
    {
      secondCard = rememberedCard(cards[firstCard].face, firstCard);
      if (secondCard < 0)
        secondCard = randomCard(firstCard);
      if (secondCard < 0)
      {
        startRound();
        return;
      }
      startFlip(secondCard, true);
      step = STEP_RESOLVE;
      nextActionAt = now + 1400;
      break;
    }

    case STEP_RESOLVE:
    {
      Card &a = cards[firstCard];
      Card &b = cards[secondCard];
      if (a.face == b.face)
      {
        a.matched = b.matched = true;
        drawFrame(firstCard, UI_GREEN);
        drawFrame(secondCard, UI_GREEN);
        bool done = true;
        for (int i = 0; i < CARDS; i++)
          done = done && cards[i].matched;
        step = STEP_FIRST; // with no face-down card left it deals a new round
        nextActionAt = now + (done ? 4000 : 700);
        break;
      }
      // No pair: it sees both (and mostly remembers them), then turns them back
      a.remembered = chance() < 0.85f;
      b.remembered = chance() < 0.85f;
      startFlip(firstCard, false);
      pendingBackCard = secondCard;
      step = STEP_FIRST;
      nextActionAt = now + 700;
      break;
    }
    }
  }

  int pendingBackCard = -1; // second card to turn back after the first

  // ---- Turning a card ----

  const uint16_t *flipFrom = nullptr; // side shown while closing
  const uint16_t *flipTo = nullptr;   // side shown while opening

  void startFlip(int card, bool toFace)
  {
    flipCard = card;
    flipToFace = toFace;
    flipStep = 0;
    flipStepAt = millis();
    clearFrame(card);

    // Both sides as pixels; without the buffers the card just switches
    if (facePixels == nullptr)
      facePixels = (uint16_t *)malloc(CARD * CARD * sizeof(uint16_t));
    flipFrom = flipTo = nullptr;
    if (facePixels != nullptr && backPixels != nullptr)
    {
      renderFace(cards[card].face, facePixels);
      flipFrom = toFace ? backPixels : facePixels;
      flipTo = toFace ? facePixels : backPixels;
    }
  }

  void advanceFlip(unsigned long now)
  {
    if ((long)(now - flipStepAt) < 0)
      return;
    int x, y;
    cardRect(flipCard, x, y);
    if (flipFrom != nullptr && flipStep < FLIP_FRAMES)
    {
      flipStep++;
      // Turning around the vertical middle: width follows cos, and the card
      // darkens towards the edge-on position
      float angle = PI * flipStep / FLIP_FRAMES;
      float c = fabsf(cosf(angle));
      int w = (int)lroundf(CARD * c);
      int shade = 140 + (int)(116 * c); // of 256
      drawSquashed(x, y, flipStep <= FLIP_FRAMES / 2 ? flipFrom : flipTo, w, shade);
      flipStepAt = now + FLIP_FRAME_MS;
      if (flipStep < FLIP_FRAMES)
        return;
    }

    Card &c = cards[flipCard];
    c.up = flipToFace;
    if (flipFrom == nullptr)
    {
      if (flipToFace)
        drawFace(flipCard);
      else
        drawBack(flipCard);
    }
    if (flipToFace)
    {
      drawFrame(flipCard, UI_YELLOW);
      if (chance() < 0.85f)
        c.remembered = true;
    }
    flipCard = -1;

    if (pendingBackCard >= 0)
    {
      int card = pendingBackCard;
      pendingBackCard = -1;
      startFlip(card, false);
    }
  }

  // One frame of a turning card: the side squeezed to width w around the
  // card's middle (nearest column), shade/256 brightness, black beside it.
  void drawSquashed(int x, int y, const uint16_t *pixels, int w, int shade)
  {
    int left = x + (CARD - w) / 2;
    tft.startWrite();
    if (left > x)
      tft.fillRect(x, y, left - x, CARD, TFT_BLACK);
    if (left + w < x + CARD)
      tft.fillRect(left + w, y, x + CARD - left - w, CARD, TFT_BLACK);
    if (w > 0)
    {
      uint16_t line[CARD];
      tft.setAddrWindow(left, y, w, CARD);
      for (int row = 0; row < CARD; row++)
      {
        const uint16_t *src = &pixels[row * CARD];
        for (int i = 0; i < w; i++)
        {
          uint16_t p = src[(2 * i + 1) * CARD / (2 * w)];
          if (shade < 256)
          {
            p = (p >> 8) | (p << 8);
            uint16_t r = ((p >> 11) * shade) >> 8;
            uint16_t g = (((p >> 5) & 0x3F) * shade) >> 8;
            uint16_t b = ((p & 0x1F) * shade) >> 8;
            p = (r << 11) | (g << 5) | b;
            p = (p >> 8) | (p << 8);
          }
          line[i] = p;
        }
        tft.pushPixels(line, w);
      }
    }
    tft.endWrite();
  }

  // A face as pixels: its cover, or the coloured stand-in
  void renderFace(int face, uint16_t *buffer)
  {
    if (faceSlot[face] >= 0 && decodeCover(faceSlot[face], 0, 0, buffer, false))
      return;
    uint16_t color = FACE_COLORS[face];
    const int c = CARD / 2;
    for (int v = 0; v < CARD; v++)
    {
      for (int u = 0; u < CARD; u++)
      {
        int dx = u - c, dy = v - c;
        bool ink;
        switch (face % 3)
        {
        case 0:
          ink = dx * dx + dy * dy <= 20 * 20;
          break;
        case 1: // triangle pointing up, 44 wide, 40 high
          ink = dy >= -22 && dy <= 18 && abs(dx) * 40 <= (dy + 22) * 22;
          break;
        default:
          ink = abs(dx) <= 18 && abs(dy) <= 18;
          break;
        }
        uint16_t p = ink ? UI_INK : color;
        buffer[v * CARD + u] = (p >> 8) | (p << 8);
      }
    }
  }

  static constexpr uint16_t FACE_COLORS[PAIRS] = {UI_RED, UI_YELLOW, UI_GREEN, UI_PAPER, 0x3B39, UI_MUTED};

  // ---- Drawing ----

  void drawFrame(int card, uint16_t color)
  {
    int x, y;
    cardRect(card, x, y);
    tft.drawRect(x - 2, y - 2, CARD + 4, CARD + 4, color);
    tft.drawRect(x - 1, y - 1, CARD + 2, CARD + 2, color);
  }

  void clearFrame(int card)
  {
    drawFrame(card, TFT_BLACK);
  }

  void drawBack(int card)
  {
    int x, y;
    cardRect(card, x, y);
    if (backPixels != nullptr)
    {
      tft.pushImage(x, y, CARD, CARD, backPixels); // the back cover, darkened
      return;
    }
    tft.fillRect(x, y, CARD, CARD, UI_TRACK);
  }

  void drawFace(int card)
  {
    int x, y;
    cardRect(card, x, y);
    int face = cards[card].face;
    if (faceSlot[face] >= 0 && decodeCover(faceSlot[face], x, y, nullptr, false))
      return;

    // No cover for this face: a colour and a shape of its own
    const uint16_t *colors = FACE_COLORS;
    tft.fillRect(x, y, CARD, CARD, colors[face]);
    int cx = x + CARD / 2;
    int cy = y + CARD / 2;
    switch (face % 3)
    {
    case 0:
      tft.fillSmoothCircle(cx, cy, 20, UI_INK, colors[face]);
      break;
    case 1:
      tft.fillTriangle(cx, cy - 22, cx - 22, cy + 18, cx + 22, cy + 18, UI_INK);
      break;
    default:
      tft.fillRect(cx - 18, cy - 18, 36, 36, UI_INK);
      break;
    }
  }

  // JPEGDEC callback: copies the cropped CARD x CARD part of each block to
  // the panel or into the back buffer, darkened for the back.
  static int decodeDraw(JPEGDRAW *pDraw)
  {
    DecodeTarget *t = (DecodeTarget *)pDraw->pUser;
    for (int row = 0; row < pDraw->iHeight; row++)
    {
      int v = pDraw->y + row - t->offsetY;
      if (v < 0 || v >= CARD)
        continue;
      int uStart = max(0, t->offsetX - pDraw->x);
      int uEnd = min(pDraw->iWidth, CARD + t->offsetX - pDraw->x);
      if (uEnd <= uStart)
        continue;
      uint16_t *src = &pDraw->pPixels[row * pDraw->iWidth + uStart];
      int u = pDraw->x + uStart - t->offsetX;
      int n = uEnd - uStart;
      if (t->darken)
      {
        for (int i = 0; i < n; i++)
        {
          uint16_t p = (src[i] >> 8) | (src[i] << 8);
          // 45 % brightness, per channel
          uint16_t r = ((p >> 11) * 115) >> 8;
          uint16_t g = (((p >> 5) & 0x3F) * 115) >> 8;
          uint16_t b = ((p & 0x1F) * 115) >> 8;
          p = (r << 11) | (g << 5) | b;
          src[i] = (p >> 8) | (p << 8);
        }
      }
      if (t->buffer != nullptr)
        memcpy(&t->buffer[v * CARD + u], src, n * sizeof(uint16_t));
      else
        t->tft->pushImage(t->x + u, t->y + v, n, 1, src);
    }
    return 1;
  }

  // Draws archived cover `slot` at x, y (or into buffer), cropped to the
  // centre CARD x CARD. False if it can't be read right now.
  bool decodeCover(int slot, int x, int y, uint16_t *buffer, bool darken)
  {
    char path[16];
    coverArchiveSlotPath(slot, path, sizeof(path));
    if (!coverArchiveLock(pdMS_TO_TICKS(50)))
      return false;

    bool ok = false;
    if (jpeg.open(path, myOpen, myClose, myRead, mySeek, decodeDraw))
    {
      int imageW = jpeg.getWidth();
      int imageH = jpeg.getHeight();
      int divisor = 8;
      while (divisor > 1 && (imageW / divisor < CARD || imageH / divisor < CARD))
        divisor /= 2;
      const int scales[] = {0, 0, JPEG_SCALE_HALF, 0, JPEG_SCALE_QUARTER, 0, 0, 0, JPEG_SCALE_EIGHTH};
      int scaledW = imageW / divisor;
      int scaledH = imageH / divisor;
      if (scaledW >= CARD && scaledH >= CARD)
      {
        DecodeTarget target = {&tft, buffer, x, y, (scaledW - CARD) / 2, (scaledH - CARD) / 2, darken};
        jpeg.setUserPointer(&target);
        jpeg.setPixelType(RGB565_BIG_ENDIAN); // as JPEGDraw in cheapYellowLCD.h
        if (buffer == nullptr)
          tft.startWrite();
        ok = jpeg.decode(0, 0, scales[divisor]) == 1;
        if (buffer == nullptr)
          tft.endWrite();
      }
      jpeg.close();
    }
    coverArchiveUnlock();
    return ok;
  }
};

#endif
