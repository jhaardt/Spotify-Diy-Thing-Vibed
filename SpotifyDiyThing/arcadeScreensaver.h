#ifndef ARCADE_SCREENSAVER_H
#define ARCADE_SCREENSAVER_H

#include <TFT_eSPI.h>
#include <math.h>

// ----------------------------------------------------------------------------
// "Arcade" pause screensaver (CYD), the alternative to the drifting shapes
// in screensaver.h; picked in the settings menu.
//
// A formation of your recent album covers marches from side to side and
// moves down a row each time it reaches an edge. A cannon at the bottom (a green
// play button, pointing up) steers itself under a cover, shoots it apart into
// pixels of its colours and dodges the shots the covers drop. A cleared
// formation comes back a little faster with other covers; one that reaches
// the cannon costs all lives. A line at the top shows the score, the wave and
// the lives (3 small play buttons); each hit by a falling shot costs one, and
// with none left it is game over and a new game starts. It plays itself: any
// touch still just wakes the player screen.
//
// The score line is drawn straight to the panel in Jost (the fonts of
// cheapYellowLCD.h) and only when a value changes; the play area below it is
// drawn in bands. Careful with fonts here: TFT_eSPI's loadFont doesn't check
// its mallocs, and the text font needs ~4 KB, which with the covers and a
// Spotify TLS handshake running crashed the board (StoreProhibited in
// loadMetrics). So the words ("Score", "Wave", "Game over") are only drawn
// while no covers are loaded (at the start and after a game over); the
// numbers use FONT_TIME (digits only, ~170 bytes), and every font load first
// checks that the heap has room.
//
// Drawing works like screensaver.h: one 320 x 20 band sprite (12.5 KB),
// pushed band by band, only the columns with content now or last frame.
// Covers are 32 x 32 thumbnails (2 KB each, all in one block), decoded at
// the start of each wave with decodeCoverThumb; every wave shows the next 10
// of the archive. With them loaded the heap measured 68-113 KB free, largest
// block 53 KB (the most the ESP32's heap regions allow anyway). All of it is allocated in begin() / per
// wave and freed in end(), because the Spotify TLS handshakes need the heap.
// ----------------------------------------------------------------------------

class ArcadeScreensaver
{
public:
  explicit ArcadeScreensaver(TFT_eSPI &display) : tft(display), band(&display) {}

  void begin(int width, int height)
  {
    screenW = width;
    screenH = height;
    tft.fillScreen(TFT_BLACK);

    for (int b = 0; b < MAX_BANDS; b++)
    {
      prevLeft[b] = 0;
      prevRight[b] = -1;
    }
    const int bandHeights[] = {20, 10};
    for (int bh : bandHeights)
    {
      if (band.createSprite(screenW, bh) != nullptr)
      {
        bandHeight = bh;
        break;
      }
    }
    if (!band.created())
    {
      Serial.println("Arcade screensaver: no memory for frame buffer");
      return;
    }

    // Formation size for this orientation
    columns = screenW >= 300 ? 5 : 4;
    rows = screenW >= 300 ? 3 : 4;

    // Dim stars, drawn once; bands redraw the ones they cover
    for (int i = 0; i < STAR_COUNT; i++)
    {
      stars[i].x = random(screenW);
      stars[i].y = PLAY_TOP + random(screenH - 30 - PLAY_TOP);
      static const uint8_t levels[] = {40, 60, 90};
      stars[i].color = grey(levels[random(sizeof(levels))]);
      tft.drawPixel(stars[i].x, stars[i].y, stars[i].color);
    }

    tft.drawFastHLine(0, HUD_H, screenW, UI_TRACK);
    nextCoverSlot = random(COVER_ARCHIVE_SLOTS);
    restartGame = true; // fresh score and lives
    cannonX = screenW / 2;
    cannonTargetX = cannonX;
    particleCount = 0;
    nextParticle = 0;
    particles = (Particle *)malloc(MAX_PARTICLES * sizeof(Particle));
    if (particles == nullptr)
    {
      Serial.println("Arcade screensaver: no memory for particles"); // plays on without them
    }
    startWave();
    lastFrameAt = millis();
  }

  void end()
  {
    if (band.created())
    {
      band.deleteSprite();
    }
    freeThumbs();
    free(particles);
    particles = nullptr;
    particleCount = 0;
  }

  void update()
  {
    unsigned long now = millis();
    unsigned long elapsed = now - lastFrameAt;
    if (elapsed < FRAME_INTERVAL_MS || !band.created())
    {
      return;
    }
    lastFrameAt = now;
    float dt = min(elapsed, MAX_FRAME_STEP_MS) / 1000.0f;
    advance(dt);
    render();
    drawHud();
  }

private:
  static const int CELL = 32;  // cover edge
  static const int GAP_X = 12;
  static const int GAP_Y = 10;
  static const int MAX_COLUMNS = 5;
  static const int MAX_ROWS = 4;
  static const int MAX_CELLS = MAX_COLUMNS * MAX_ROWS;
  static const int MAX_THUMBS = 10; // 20 KB: with the particles, about the shapes' 24 KB of covers
  static const int MAX_SHOTS = 3;
  static const int MAX_BOMBS = 4;
  static const int MAX_PARTICLES = 120;
  static const int STAR_COUNT = 40;
  static const int CANNON_R = 14; // play button radius
  static const int CANNON_W = 2 * CANNON_R;
  static const int CANNON_H = 2 * CANNON_R;
  static const unsigned long FRAME_INTERVAL_MS = 33;
  static const unsigned long MAX_FRAME_STEP_MS = 50;
  static const int MAX_BANDS = 320 / 10 + 1;
  static const int HUD_H = 20;    // score line
  static const int PLAY_TOP = 22; // first row of the play area, below the line
  static const int START_LIVES = 3;

  struct Shot
  {
    float x, y;
    bool active;
    bool seen; // falling shots: the cannon notices (and dodges) most, not all
  };

  struct Particle
  {
    float x, y, vx, vy;
    float age, life;
    uint16_t color;
  };

  struct Star
  {
    int16_t x, y;
    uint16_t color;
  };

  TFT_eSPI &tft;
  TFT_eSprite band;
  int bandHeight = 0;
  int screenW = 320;
  int screenH = 240;
  unsigned long lastFrameAt = 0;

  // Covers: thumbs[] are the decoded ones, cellThumb[] which one each
  // formation cell shows (-1: none in the archive, a plain coloured block)
  uint16_t *thumbs[MAX_THUMBS] = {}; // point into thumbBlock
  uint16_t *thumbBlock = nullptr;     // all thumbnails in one allocation: separate 2 KB
                                      // blocks split the heap, and the Spotify TLS
                                      // handshake needs large unbroken ones
  int thumbCount = 0;
  int nextCoverSlot = 0;
  int8_t cellThumb[MAX_CELLS];
  bool alive[MAX_CELLS];
  int aliveCount = 0;
  int columns = 5;
  int rows = 3;

  // Formation: top left corner, marching direction and speed
  float formationX = 0, formationY = 0;
  int direction = 1;
  float marchSpeed = 16;
  float bobPhase = 0;
  int wave = 0;
  float wavePause = 0; // seconds until the next wave starts (0: playing)
  bool restartGame = false;

  // Score line
  uint32_t score = 0;
  int lives = START_LIVES;
  bool gameOver = false; // cannon destroyed, new game after wavePause
  bool scoreDirty = true, livesDirty = true, centerDirty = true;

  // Cannon
  float cannonX = 160;
  float cannonTargetX = 160;
  int targetCell = -1;
  float fireCooldown = 0;
  float dodgeTime = 0;
  float hitBlink = 0; // seconds of blinking after a hit
  Shot shots[MAX_SHOTS] = {};
  Shot bombs[MAX_BOMBS] = {};
  float bombCooldown = 1.5f;

  Particle *particles = nullptr; // MAX_PARTICLES, only while running (heap is tight)
  int particleCount = 0; // used entries (grows to MAX_PARTICLES)
  int nextParticle = 0;  // when full, the oldest is replaced

  Star stars[STAR_COUNT];

  int16_t prevLeft[MAX_BANDS];
  int16_t prevRight[MAX_BANDS];
  uint16_t *bandPixels = nullptr;

  static float randomRange(float lo, float hi)
  {
    return lo + (hi - lo) * (random(10000) / 10000.0f);
  }

  static uint16_t grey(int level)
  {
    level = constrain(level, 0, 255);
    return ((level & 0xF8) << 8) | ((level & 0xFC) << 3) | (level >> 3);
  }

  int cannonY() const
  {
    return screenH - 8; // bottom of the cannon
  }

  int formationWidth() const
  {
    return columns * CELL + (columns - 1) * GAP_X;
  }

  float cellX(int cell) const
  {
    return formationX + (cell % columns) * (CELL + GAP_X);
  }

  // Columns bob up and down in turn, so the formation looks like it walks
  float cellY(int cell) const
  {
    int column = cell % columns;
    return formationY + (cell / columns) * (CELL + GAP_Y) + 2.0f * sinf(bobPhase + column * 0.9f);
  }

  // ---- Waves ----

  // Decodes up to MAX_THUMBS archived covers, continuing where the last wave
  // stopped, so every wave shows other ones.
  void loadThumbs()
  {
    thumbCount = 0;
    uint32_t filled = coverArchiveFilled;
    if (filled == 0)
      return; // no covers yet: coloured blocks
    if (thumbBlock == nullptr)
    {
      thumbBlock = (uint16_t *)malloc(MAX_THUMBS * CELL * CELL * sizeof(uint16_t));
      if (thumbBlock == nullptr)
      {
        Serial.println("Arcade screensaver: no memory for album covers");
        return;
      }
      for (int i = 0; i < MAX_THUMBS; i++)
        thumbs[i] = thumbBlock + i * CELL * CELL;
    }
    for (int n = 0; n < COVER_ARCHIVE_SLOTS && thumbCount < MAX_THUMBS; n++)
    {
      int slot = (nextCoverSlot + n) % COVER_ARCHIVE_SLOTS;
      if (!(filled & (1UL << slot)))
        continue;
      if (decodeCoverThumb(slot, thumbs[thumbCount], CELL))
      {
        thumbCount++;
        nextCoverSlot = (slot + 1) % COVER_ARCHIVE_SLOTS;
      }
    }
  }

  void startWave()
  {
    if (restartGame)
    {
      wave = 0;
      score = 0;
      lives = START_LIVES;
      gameOver = false;
      cannonX = screenW / 2;
      cannonTargetX = cannonX;
      hitBlink = 0;
      restartGame = false;
      scoreDirty = livesDirty = true;
      drawHudWords(); // "Score" and "Wave", before the covers take the heap
    }
    centerDirty = true;
    loadThumbs();
    // What is left for Spotify's TLS handshake (needs large unbroken blocks)
    Serial.printf("Arcade wave %d: %d covers, free heap %u, largest block %u\n", wave + 1, thumbCount,
                  (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMaxAllocHeap());
    int cells = columns * rows;
    for (int i = 0; i < cells; i++)
    {
      alive[i] = true;
      cellThumb[i] = thumbCount > 0 ? i % thumbCount : -1;
    }
    // Shuffle, so repeated covers don't line up in columns
    for (int i = cells - 1; i > 0; i--)
    {
      int j = random(i + 1);
      int8_t t = cellThumb[i];
      cellThumb[i] = cellThumb[j];
      cellThumb[j] = t;
    }
    aliveCount = cells;
    formationX = (screenW - formationWidth()) / 2;
    formationY = PLAY_TOP + 6;
    direction = random(2) ? 1 : -1;
    marchSpeed = min(9.0f + 2.0f * wave, 26.0f); // slow, so a game lasts a while
    targetCell = -1;
    wavePause = 0;
    for (int i = 0; i < MAX_SHOTS; i++)
      shots[i].active = false;
    for (int i = 0; i < MAX_BOMBS; i++)
      bombs[i].active = false;
    bombCooldown = randomRange(1.0f, 2.0f) + (wave == 0 ? 1.5f : 0); // a calm start
  }

  // ---- Particles ----

  void addParticle(float x, float y, float vx, float vy, uint16_t color, float life)
  {
    if (particles == nullptr)
      return;
    Particle &p = particles[nextParticle];
    nextParticle = (nextParticle + 1) % MAX_PARTICLES;
    if (particleCount < MAX_PARTICLES)
      particleCount++;
    p = {x, y, vx, vy, 0, life, color};
  }

  // Bursts a cover into 3 x 3 px pieces in its own colours
  void explodeCell(int cell)
  {
    float x0 = cellX(cell);
    float y0 = cellY(cell);
    float cx = x0 + CELL / 2.0f;
    float cy = y0 + CELL / 2.0f;
    for (int i = 0; i < 14; i++)
    {
      int u = random(CELL);
      int v = random(CELL);
      uint16_t color = cellColor(cell, u, v);
      float angle = randomRange(0, 2 * PI);
      float speed = randomRange(30, 120);
      addParticle(x0 + u, y0 + v, cosf(angle) * speed + (x0 + u - cx), sinf(angle) * speed + (y0 + v - cy) - 30,
                  color, randomRange(0.5f, 1.1f));
    }
  }

  void burst(float x, float y, uint16_t color, int count)
  {
    for (int i = 0; i < count; i++)
    {
      float angle = randomRange(PI, 2 * PI); // upwards
      float speed = randomRange(30, 90);
      addParticle(x, y, cosf(angle) * speed, sinf(angle) * speed, color, randomRange(0.3f, 0.7f));
    }
  }

  // Colour of a cover pixel, in normal RGB565 (thumbnails are byte-swapped)
  uint16_t cellColor(int cell, int u, int v) const
  {
    if (cellThumb[cell] < 0)
      return blockColor(cell);
    uint16_t p = thumbs[cellThumb[cell]][v * CELL + u];
    return (p >> 8) | (p << 8);
  }

  uint16_t blockColor(int cell) const
  {
    const uint16_t colors[] = {UI_RED, UI_YELLOW, UI_PAPER, UI_MUTED};
    return colors[(cell / columns) % 4];
  }

  // ---- Simulation ----

  void advance(float dt)
  {
    bobPhase += dt * 5.0f;
    advanceParticles(dt);

    if (wavePause > 0)
    {
      wavePause -= dt;
      if (wavePause <= 0)
        startWave();
      advanceCannon(dt, false);
      advanceShots(dt);
      return;
    }

    advanceFormation(dt);
    advanceCannon(dt, true);
    advanceShots(dt);
    dropBombs(dt);
  }

  void advanceParticles(float dt)
  {
    for (int i = 0; i < particleCount; i++)
    {
      Particle &p = particles[i];
      if (p.age >= p.life)
        continue;
      p.age += dt;
      p.vy += 140 * dt; // gravity
      p.x += p.vx * dt;
      p.y += p.vy * dt;
    }
  }

  void advanceFormation(float dt)
  {
    // Fewer covers left: they march faster
    int cells = columns * rows;
    float speed = marchSpeed * (1.0f + 1.0f * (1.0f - (float)aliveCount / cells));
    formationX += direction * speed * dt;

    int leftColumn = columns, rightColumn = -1, lowestRow = -1;
    for (int i = 0; i < cells; i++)
    {
      if (!alive[i])
        continue;
      leftColumn = min(leftColumn, i % columns);
      rightColumn = max(rightColumn, i % columns);
      lowestRow = max(lowestRow, i / columns);
    }
    if (rightColumn < 0)
      return;

    float left = formationX + leftColumn * (CELL + GAP_X);
    float right = formationX + rightColumn * (CELL + GAP_X) + CELL;
    if ((direction > 0 && right > screenW - 6) || (direction < 0 && left < 6))
    {
      direction = -direction;
      formationY += 10;
    }

    // Reached the cannon: game over, whatever lives are left
    float bottom = formationY + lowestRow * (CELL + GAP_Y) + CELL;
    if (bottom > cannonY() - CANNON_H - 8)
    {
      endGame();
    }
  }

  // Everything explodes, the cannon too; a new game starts after a pause
  void endGame()
  {
    int cells = columns * rows;
    for (int i = 0; i < cells; i++)
    {
      if (alive[i])
      {
        explodeCell(i);
        alive[i] = false;
      }
    }
    aliveCount = 0;
    float cy = cannonY() - CANNON_R;
    burst(cannonX, cy, UI_GREEN, 14);
    burst(cannonX, cy, UI_YELLOW, 8);
    burst(cannonX, cy, UI_PAPER, 6);
    for (int i = 0; i < MAX_BOMBS; i++)
      bombs[i].active = false;
    lives = 0;
    gameOver = true;
    restartGame = true;
    wavePause = 3.5f;
    livesDirty = centerDirty = true;
    freeThumbs(); // reloaded by the next wave; makes room for the text font
    drawHudWords();
  }

  void freeThumbs()
  {
    free(thumbBlock);
    thumbBlock = nullptr;
    for (int i = 0; i < MAX_THUMBS; i++)
      thumbs[i] = nullptr;
    thumbCount = 0;
  }

  // The front cover of a column (lowest alive), or -1
  int frontCell(int column) const
  {
    for (int row = rows - 1; row >= 0; row--)
    {
      int cell = row * columns + column;
      if (alive[cell])
        return cell;
    }
    return -1;
  }

  // The front cover closest to the cannon (now and then another one, so it
  // doesn't just work along the row)
  void pickTarget()
  {
    targetCell = -1;
    float best = 1e9f;
    for (int column = 0; column < columns; column++)
    {
      int cell = frontCell(column);
      if (cell < 0)
        continue;
      float distance = fabsf(cellX(cell) + CELL / 2.0f - cannonX) + randomRange(0, 40);
      if (distance < best)
      {
        best = distance;
        targetCell = cell;
      }
    }
  }

  // Skill falls and pressure rises with the waves: in wave 1 the cannon sees
  // every falling shot and the covers drop few; from wave 6 on it misses 1 in 4.
  int dodgeChance() const
  {
    return max(75, 100 - 5 * wave);
  }

  float bombInterval() const
  {
    float easy = wave < 2 ? 1.6f - 0.3f * wave : 1.0f; // wave 1: 1.6x, wave 2: 1.3x
    return randomRange(0.8f, 2.2f) * max(0.5f, 1.0f - wave * 0.08f) * easy;
  }

  void advanceCannon(float dt, bool playing)
  {
    if (hitBlink > 0)
      hitBlink -= dt;
    if (fireCooldown > 0)
      fireCooldown -= dt;

    if (playing)
    {
      if (targetCell < 0 || !alive[targetCell])
        pickTarget();
      if (targetCell >= 0)
      {
        // Aim ahead of the moving formation
        float muzzleY = cannonY() - CANNON_H;
        float flight = (muzzleY - (cellY(targetCell) + CELL)) / SHOT_SPEED;
        int cells = columns * rows;
        float speed = marchSpeed * (1.0f + 1.0f * (1.0f - (float)aliveCount / cells));
        cannonTargetX = cellX(targetCell) + CELL / 2.0f + direction * speed * flight;
      }
    }

    // Dodge falling shots that would hit
    if (dodgeTime > 0)
    {
      dodgeTime -= dt;
    }
    else
    {
      for (int i = 0; i < MAX_BOMBS; i++)
      {
        const Shot &b = bombs[i];
        if (b.active && b.seen && b.y > cannonY() - 100 && fabsf(b.x - cannonX) < CANNON_W / 2 + 6)
        {
          float away = b.x < cannonX ? 1 : -1;
          if ((away > 0 && cannonX > screenW - 40) || (away < 0 && cannonX < 40))
            away = -away;
          cannonTargetX = cannonX + away * 44;
          dodgeTime = 0.5f;
          break;
        }
      }
    }

    cannonTargetX = constrain(cannonTargetX, CANNON_W / 2.0f + 2, screenW - CANNON_W / 2.0f - 2);
    float delta = cannonTargetX - cannonX;
    float step = CANNON_SPEED * dt;
    cannonX += constrain(delta, -step, step);

    if (playing && !gameOver && targetCell >= 0 && dodgeTime <= 0 && fabsf(delta) < 4 && fireCooldown <= 0)
    {
      fire();
    }
  }

  static const uint16_t CANNON_RIM = 0x1346; // dark green ring around the button
  float fireCooldownStart = 0;               // for the muzzle flash

  static constexpr float SHOT_SPEED = 170.0f;
  static constexpr float BOMB_SPEED = 70.0f;
  static constexpr float CANNON_SPEED = 80.0f;

  void fire()
  {
    for (int i = 0; i < MAX_SHOTS; i++)
    {
      if (!shots[i].active)
      {
        shots[i] = {cannonX, (float)(cannonY() - CANNON_H), true, true};
        fireCooldown = randomRange(0.9f, 1.5f); // unhurried: a wave takes ~30 s
        fireCooldownStart = fireCooldown;
        targetCell = -1; // next shot at another cover
        return;
      }
    }
  }

  void advanceShots(float dt)
  {
    int cells = columns * rows;
    for (int i = 0; i < MAX_SHOTS; i++)
    {
      Shot &s = shots[i];
      if (!s.active)
        continue;
      s.y -= SHOT_SPEED * dt;
      if (s.y < PLAY_TOP - 8)
      {
        s.active = false;
        continue;
      }
      for (int c = 0; c < cells; c++)
      {
        if (!alive[c])
          continue;
        float x = cellX(c);
        float y = cellY(c);
        if (s.x >= x - 1 && s.x <= x + CELL && s.y <= y + CELL && s.y + 8 >= y)
        {
          explodeCell(c);
          alive[c] = false;
          aliveCount--;
          s.active = false;
          score += 10 + 5 * wave;
          scoreDirty = true;
          if (aliveCount == 0)
          {
            score += 100; // wave bonus
            wave++;
            wavePause = 1.5f;
          }
          break;
        }
      }
    }

    for (int i = 0; i < MAX_BOMBS; i++)
    {
      Shot &b = bombs[i];
      if (!b.active)
        continue;
      b.y += BOMB_SPEED * dt;
      if (b.y > screenH + 4)
      {
        b.active = false;
        continue;
      }
      // Hit the cannon: a red burst, one life less and a short blink;
      // the last life ends the game
      if (!gameOver && b.y + 6 >= cannonY() - CANNON_H + 4 && b.y <= cannonY() && fabsf(b.x - cannonX) < CANNON_W / 2)
      {
        b.active = false;
        burst(b.x, cannonY() - CANNON_H / 2, UI_RED, 8);
        burst(b.x, cannonY() - CANNON_H / 2, UI_PAPER, 4);
        lives--;
        livesDirty = true;
        if (lives <= 0)
          endGame();
        else
          hitBlink = 1.0f;
      }
    }
  }

  void dropBombs(float dt)
  {
    bombCooldown -= dt;
    if (bombCooldown > 0)
      return;
    bombCooldown = bombInterval();
    int cell = frontCell(random(columns));
    if (cell < 0)
      return;
    for (int i = 0; i < MAX_BOMBS; i++)
    {
      if (!bombs[i].active)
      {
        bombs[i] = {cellX(cell) + CELL / 2.0f, cellY(cell) + CELL + 2, true, random(100) < dodgeChance()};
        return;
      }
    }
  }

  // ---- Drawing ----

  void drawBand(int top, int bottom)
  {
    band.fillSprite(TFT_BLACK);
    bandPixels = (uint16_t *)band.getPointer();

    for (int i = 0; i < STAR_COUNT; i++)
    {
      if (stars[i].y >= top && stars[i].y <= bottom)
        band.drawPixel(stars[i].x, stars[i].y - top, stars[i].color);
    }

    // Covers: copied row by row (thumbnails are in the sprite's byte order)
    int cells = columns * rows;
    for (int c = 0; c < cells; c++)
    {
      if (!alive[c])
        continue;
      int x = (int)lroundf(cellX(c));
      int y = (int)lroundf(cellY(c));
      if (y > bottom || y + CELL <= top)
        continue;
      int x0 = max(x, 0);
      int x1 = min(x + CELL, screenW);
      if (x1 <= x0)
        continue;
      for (int row = max(y, top); row <= min(y + CELL - 1, bottom); row++)
      {
        uint16_t *dst = &bandPixels[(row - top) * screenW + x0];
        if (cellThumb[c] >= 0)
          memcpy(dst, &thumbs[cellThumb[c]][(row - y) * CELL + (x0 - x)], (x1 - x0) * sizeof(uint16_t));
        else
          band.drawFastHLine(x0, row - top, x1 - x0, blockColor(c));
      }
    }

    for (int i = 0; i < MAX_SHOTS; i++)
    {
      if (shots[i].active)
        band.fillRect((int)shots[i].x - 1, (int)shots[i].y - top, 2, 8, UI_YELLOW);
    }
    for (int i = 0; i < MAX_BOMBS; i++)
    {
      if (bombs[i].active)
        band.fillRect((int)bombs[i].x - 1, (int)bombs[i].y - top, 3, 6, UI_RED);
    }

    for (int i = 0; i < particleCount; i++)
    {
      const Particle &p = particles[i];
      if (p.age >= p.life)
        continue;
      int size = p.age < p.life * 0.6f ? 3 : 2; // shrinks before it goes
      band.fillRect((int)p.x, (int)p.y - top, size, size, p.color);
    }

    // Cannon: a Spotify-style play button pointing up: green disc with a
    // yellow rim that lights up when it fires, black triangle
    bool visible = !gameOver && (hitBlink <= 0 || ((int)(hitBlink * 10) % 2 == 0));
    int cx = (int)lroundf(cannonX);
    int cy = cannonY() - CANNON_R;
    if (visible && cy + CANNON_R >= top && cy - CANNON_R <= bottom)
    {
      bool flash = fireCooldown > 0 && fireCooldownStart - fireCooldown < 0.1f; // just fired
      band.fillSmoothCircle(cx, cy - top, CANNON_R, flash ? UI_YELLOW : CANNON_RIM);
      band.fillSmoothCircle(cx, cy - top, CANNON_R - 2, UI_GREEN);
      // Optically centred: a bit above the middle, like the play icon is right of it
      band.fillTriangle(cx - 7, cy + 5 - top, cx + 7, cy + 5 - top, cx, cy - 8 - top, UI_INK);
    }
  }

  // Horizontal extent of what is drawn in rows top..bottom (stars aside:
  // they stay on screen from begin()). False if nothing.
  bool bandSpan(int top, int bottom, int &left, int &right)
  {
    int lo = INT16_MAX;
    int hi = INT16_MIN;
    auto add = [&](int x0, int y0, int x1, int y1)
    {
      if (y1 < top || y0 > bottom)
        return;
      lo = min(lo, x0);
      hi = max(hi, x1);
    };

    int cells = columns * rows;
    for (int c = 0; c < cells; c++)
    {
      if (!alive[c])
        continue;
      int x = (int)lroundf(cellX(c));
      int y = (int)lroundf(cellY(c));
      add(x, y, x + CELL, y + CELL);
    }
    for (int i = 0; i < MAX_SHOTS; i++)
    {
      if (shots[i].active)
        add((int)shots[i].x - 1, (int)shots[i].y, (int)shots[i].x + 1, (int)shots[i].y + 8);
    }
    for (int i = 0; i < MAX_BOMBS; i++)
    {
      if (bombs[i].active)
        add((int)bombs[i].x - 1, (int)bombs[i].y, (int)bombs[i].x + 2, (int)bombs[i].y + 6);
    }
    for (int i = 0; i < particleCount; i++)
    {
      const Particle &p = particles[i];
      if (p.age < p.life)
        add((int)p.x, (int)p.y, (int)p.x + 3, (int)p.y + 3);
    }
    if (!gameOver)
    {
      int cx = (int)lroundf(cannonX);
      add(cx - CANNON_W / 2, cannonY() - CANNON_H, cx + CANNON_W / 2, cannonY());
    }

    if (hi < lo)
      return false;
    left = max(0, lo - 1);
    right = min(screenW - 1, hi + 1);
    return left <= right;
  }

  void render()
  {
    tft.startWrite();
    int b = 0;
    for (int top = PLAY_TOP; top < screenH; top += bandHeight, b++)
    {
      int bottom = min(top + bandHeight, screenH) - 1;
      int left, right;
      bool hasContent = bandSpan(top, bottom, left, right);

      int pushLeft = hasContent ? left : INT16_MAX;
      int pushRight = hasContent ? right : -1;
      if (prevRight[b] >= 0)
      {
        pushLeft = min(pushLeft, (int)prevLeft[b]);
        pushRight = max(pushRight, (int)prevRight[b]);
      }
      prevLeft[b] = hasContent ? left : 0;
      prevRight[b] = hasContent ? right : -1;
      if (pushRight < pushLeft)
        continue;

      drawBand(top, bottom); // also redraws the stars under erased content
      band.pushSprite(pushLeft, top, pushLeft, 0, pushRight - pushLeft + 1, bottom - top + 1);
    }
    tft.endWrite();
  }

  // ---- Score line: "Score 1250"   "Wave 3"   three small play buttons ----

  int scoreNumberX = 56; // set when the words are drawn
  int waveNumberX = 180;

  int scoreFieldWidth() const
  {
    return screenW >= 300 ? 112 : 96; // portrait: room for "Game over" in the middle
  }

  int livesLeft() const
  {
    return screenW - 8 - START_LIVES * 18;
  }

  // loadFont writes through unchecked mallocs: only load one if there is
  // comfortably more room than it needs
  static bool roomForFont(size_t bytes)
  {
    return ESP.getMaxAllocHeap() > bytes + 4096;
  }

  void drawHudText(const char *text, int x, uint16_t color, uint8_t datum)
  {
    tft.setTextColor(color, UI_INK);
    tft.setTextDatum(datum);
    tft.drawString(text, x, HUD_H / 2);
  }

  // Words in the text font (~4 KB while loaded): only called while no covers
  // are in memory. During a game over "Game over" replaces the wave.
  void drawHudWords()
  {
    if (!roomForFont(6000))
      return; // numbers still work; the words come with the next game
    tft.loadFont(FONT_BODY);
    tft.fillRect(0, 0, livesLeft() - 4, HUD_H, UI_INK);
    drawHudText("Score", 8, UI_MUTED, ML_DATUM);
    scoreNumberX = 8 + tft.textWidth("Score") + 6;
    int left = scoreFieldWidth();
    int right = livesLeft() - 4;
    int center = (left + right) / 2;
    if (gameOver)
    {
      drawHudText("Game over", center, UI_YELLOW, MC_DATUM);
    }
    else
    {
      int labelW = tft.textWidth("Wave");
      int x = center - (labelW + 6 + 16) / 2; // label and a 2-digit number, centred
      drawHudText("Wave", x, UI_MUTED, ML_DATUM);
      waveNumberX = x + labelW + 6;
    }
    tft.setTextDatum(TL_DATUM);
    tft.unloadFont();
    scoreDirty = true;
    centerDirty = !gameOver;
  }

  void drawHud()
  {
    if ((scoreDirty || (centerDirty && !gameOver)) && roomForFont(512))
    {
      tft.loadFont(FONT_TIME); // digits only
      char value[12];
      if (scoreDirty)
      {
        tft.fillRect(scoreNumberX, 0, scoreFieldWidth() - scoreNumberX, HUD_H, UI_INK);
        snprintf(value, sizeof(value), "%lu", (unsigned long)score);
        drawHudText(value, scoreNumberX, UI_PAPER, ML_DATUM);
        scoreDirty = false;
      }
      if (centerDirty && !gameOver)
      {
        tft.fillRect(waveNumberX, 0, livesLeft() - 4 - waveNumberX, HUD_H, UI_INK);
        snprintf(value, sizeof(value), "%d", wave + 1);
        drawHudText(value, waveNumberX, UI_MUTED, ML_DATUM);
      }
      tft.setTextDatum(TL_DATUM);
      tft.unloadFont();
      centerDirty = false;
    }

    if (livesDirty)
    {
      // Lives left as small green play buttons, lost ones as grey discs
      int left = livesLeft();
      tft.fillRect(left - 2, 0, screenW - left + 2, HUD_H, UI_INK);
      for (int i = 0; i < START_LIVES; i++)
      {
        int cx = left + 9 + i * 18;
        int cy = HUD_H / 2;
        bool has = i < lives;
        tft.fillSmoothCircle(cx, cy, 7, has ? UI_GREEN : UI_TRACK, UI_INK);
        if (has)
          tft.fillTriangle(cx - 3, cy + 2, cx + 3, cy + 2, cx, cy - 4, UI_INK);
      }
      livesDirty = false;
    }
  }
};

#endif
