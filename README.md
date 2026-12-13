<div align="center">

<img src="images/readme/hero.png" width="100%" alt="Spotify DIY Thing Vibed: what's playing on Spotify, on a cheap ESP32 touch screen">

Album art · title · artist · progress · touch controls · three screensavers while paused · landscape or portrait.

| Landscape | Portrait |
| :---: | :---: |
| <img src="images/player.png" height="300" alt="Player screen in landscape with album art, progress bar and track info"> | <img src="images/portrait.png" height="300" alt="Player screen in portrait: cover on top, then skip buttons, progress bar and track info"> |

| Settings menu |
| :---: |
| <img src="images/settings.png" width="420" alt="Settings menu with four tiles: Spotify (with the chosen device), WiFi, Screen, Screensaver, and the build time below"> |

| Screensaver: Shapes | Screensaver: Arcade | Screensaver: Memory |
| :---: | :---: | :---: |
| ![Shapes screensaver with drifting triangles and album covers](images/screensaver.png) | ![Arcade screensaver: album covers in formation, a play-button cannon, score, wave and lives](images/arcade.png) | ![Memory screensaver: 12 cards, album covers as faces and one darkened cover as the card back](images/memory.png) |

<a href="https://www.haardt.design/Spotify-Diy-Thing-Vibed/"><img src="images/readme/install.png" width="360" alt="Install from your browser"></a><br>
<sub>Chrome or Edge on desktop</sub><br>
<a href="https://github.com/jhaardt/Spotify-Diy-Thing-Vibed/actions/workflows/build-deploy-webflash.yml"><img src="https://img.shields.io/badge/dynamic/json?url=https%3A%2F%2Fwww.haardt.design%2FSpotify-Diy-Thing-Vibed%2Fbuild.json&query=%24.built&label=Latest%20build&labelColor=303030&color=f4be1e&style=flat-square&cacheSeconds=600&v=2" alt="Latest build"></a>

</div>

> Fork of [witnessmenow/Spotify-Diy-Thing](https://github.com/witnessmenow/Spotify-Diy-Thing) by Brian Lough.
> If you like this project, [consider sponsoring him](https://github.com/sponsors/witnessmenow/).

---

<div align="center">

**[What's new](#whats-new)** · **[Hardware](#hardware)** · **[Setup](#setup)** · **[Using it](#using-it)** · **[Settings menu](#settings-menu)** · **[Build from source](#build)**

</div>

---

<a name="whats-new"></a>
<img src="images/readme/h-whats-new.png" width="100%" alt="What's new in this fork">

### Look

- **Flat, minimal interface.** Black background, warm white text, Spotify-style skip symbols that flash green when pressed. Setup screens use red and yellow accents.
- **[Jost](https://github.com/indestructible-type/Jost) font.** A geometric typeface in the Bauhaus/Futura tradition, drawn with smooth edges. Long lines end in "…". [SIL Open Font License 1.1](fonts/Jost/OFL.txt).
- **Setup web pages in the same style.** The WiFi setup portal and the Spotify login page use the same colours and the Jost font, served by the device itself (works without internet on the phone).
- **Smooth progress bar.** White pill on a grey track with `1:23 / 3:45` in the middle. The fill edge is anti-aliased at 1/16-pixel precision, so it glides instead of stepping.
- **Three screensavers made from your album covers.** The device keeps the last 24 different covers (every new album until it has 24, then every 5th replaces the oldest). By default a random one of the three starts each time (it may be the same as last time):
  - **Shapes:** 10 irregular triangles and 3 covers drift, spin, grow and change shape, joined by a faint web of lines. Anti-aliased, about 30 fps. ([screensaver.h](SpotifyDiyThing/screensaver.h))
  - **Arcade:** up to 15 covers march across the screen in formation while a green play-button cannon shoots them apart into pixels and dodges what they drop. Score, wave and 3 lives in a line at the top; each wave is a bit faster and shows other covers. It plays itself. ([arcadeScreensaver.h](SpotifyDiyThing/arcadeScreensaver.h))
  - **Memory:** 12 cards with your covers as faces and one more, darkened, as the card back. The device plays the pairs game with a turning animation, remembering most cards it has seen, but not all. ([memoryScreensaver.h](SpotifyDiyThing/memoryScreensaver.h))

  On/off, start delay and look (or Random) in the [settings menu](#settings-menu).
- **Portrait or landscape.** The screen can be turned in 90° steps from the [settings menu](#settings-menu); in portrait, cover, controls, progress bar and text are stacked.

### Feel

- **Touch controls** (see [Using it](#using-it)).
- **Settings menu on the BOOT button** (or press reset twice, or click *Open settings menu* on the [web flasher](https://www.haardt.design/Spotify-Diy-Thing-Vibed/)). Big touch tiles for the Spotify devices and login, WiFi, screen orientation and screensaver, and the firmware's build time below them (see [Settings menu](#settings-menu)).
- **Choose where the music plays.** Move playback to any of your Spotify devices from the menu, and lock one with a star so the play button always starts there (see [Choosing where the music plays](#devices)).
- **Instant feedback.** Taps update the screen right away; if Spotify rejects the command, the screen goes back.
- **Pause indicator** blended into the cover, removed without redrawing the whole image.

### Reliability

- **Network in the background.** All Spotify traffic runs on the ESP32's other core, so the screen never stutters while waiting.
- **No flicker from stale replies.** Answers older than your last tap are ignored.
- **Faster track changes.** Polls right after skipping and as soon as a song ends.
- **Robust album art.** The old cover stays until the new one has fully downloaded (checked against its size); failed downloads retry with back-off. The ~300 px cover is picked by size, and old screensaver covers make room when storage runs low.
- **Resume after a long pause.** If Spotify no longer has an active device, playback is transferred to your locked device, or else to one of your devices that is online.
- **WiFi recovery.** Reconnects after 30 seconds offline.

### Security

- **HTTPS login callback.** Spotify no longer accepts plain-HTTP redirect URIs, so the callback runs over HTTPS with a locally generated certificate.
- **No secrets in the serial log.** Tokens and config are never printed; a build script turns off the library's debug output.

### Build

- Arduino ESP32 core 3.x support (2.x still works).
- Helper scripts in [scripts/](scripts/):

  <!-- AUTO-GENERATED from scripts/: one row per script -->
  | Script | Does |
  | --- | --- |
  | `add_network_include.py` | makes `Network.h` resolve |
  | `suppress_spotify_sensitive_logs.py` | patches SpotifyArduino: no token logging, 5 s timeout, any 2xx counts as success, correct `transferPlayback` JSON, album art downloaded in full (the original cut covers off) |
  | `generate_tls_credentials.py` | creates the HTTPS certificate and key |
  | `generate_ui_assets.py` | renders fonts and icons into `uiAssets.h` and the web font into `webAssets.h` (only after changing them; needs `pip install pillow fonttools`) |
  | `render_readme_images.py` | draws the pictures in `images/` (screens, screensavers, the back of the board) from the firmware's layout, fonts and icons, with made-up covers and tracks, plus the README's headings and buttons |
  <!-- /AUTO-GENERATED -->

- Custom partition table ([partitions_cyd.csv](partitions_cyd.csv)) with a 2.5 MB app.
- The web flasher is rebuilt from `main` by GitHub Actions on every push.

### Removed

- NFC (PN532) support.
- The `cyd2usb` and `trinity` (LED matrix) builds. The matrix code is still in the repo but no longer built.

---

<a name="hardware"></a>
<img src="images/readme/h-hardware.png" width="100%" alt="Hardware">

**One board: the "Cheap Yellow Display" (CYD).**
ESP32-2432S028R · 320×240 touch LCD · the version with **one** USB port.

AliExpress is usually cheaper, Amazon delivers faster. Prices change, so compare.

| AliExpress* | |
| --- | --- |
| [CTMYJLX store](https://s.click.aliexpress.com/e/_c4UwKM8Z) | with or without case |
| [Guition factory store](https://s.click.aliexpress.com/e/_c41AAnFL) | the manufacturer |
| [IoT Hub store](https://s.click.aliexpress.com/e/_c3NKfNTL) | with acrylic case |

| Amazon.de* | |
| --- | --- |
| [Dealikee](https://www.amazon.de/dp/B0FF4DY7MN?tag=dmxfaders-21) | single board |
| [ESP32-2432S028R display](https://www.amazon.de/dp/B0FYLL3QY7?tag=dmxfaders-21) | single board |
| [Stemedu](https://www.amazon.de/dp/B0CXHPP7DM?tag=dmxfaders-21) | single board |
| [Fastsaw](https://www.amazon.de/dp/B0G1N16Q16?tag=dmxfaders-21) | **USB-C version** (one USB-C port, ILI9341) |
| [Lifegogo](https://www.amazon.de/dp/B0HF7H8G68?tag=dmxfaders-21) | **USB-C version** (one USB-C port, ILI9341) |

Check the listing before you buy: some shops also sell a version with two USB ports (USB-C and micro-USB) and an ST7789 screen, which this firmware doesn't support. The USB-C versions listed above have a single USB-C port and the ILI9341 screen, like the original.

<sub>* Affiliate links: if you buy through them I get a small commission, at no extra cost to you. As an Amazon Associate I earn from qualifying purchases.</sub>

### Enclosure

My build uses [Mechaela's CYD Snap Case](https://github.com/witnessmenow/ESP32-Cheap-Yellow-Display/tree/main/3dModels/Mechaelas_CYD_Snap_Case), a 3D-printable snap-fit case.
More CYD enclosures: [ESP32-Cheap-Yellow-Display › 3dModels](https://github.com/witnessmenow/ESP32-Cheap-Yellow-Display/tree/main/3dModels).

---

<a name="setup"></a>
<img src="images/readme/h-setup.png" width="100%" alt="Setup">

Four steps, done once.

<a name="step-1"></a>
<img src="images/readme/step-1.png" width="100%" alt="Step 1: Create a Spotify app">

1. Sign in to the [Spotify Developer Dashboard](https://developer.spotify.com/dashboard/login).
2. Create an app (any name).
3. Keep the **Client ID** and **Client secret** for step 4.

The Redirect URI depends on the address your router gives the device, so you add it in step 4. If the dashboard asks for one now, enter `http://127.0.0.1/callback/` as a placeholder.

<a name="step-2"></a>
<img src="images/readme/step-2.png" width="100%" alt="Step 2: Flash the firmware">

**Easiest: the web flasher.**

1. Plug in the CYD and open the **[web flasher](https://www.haardt.design/Spotify-Diy-Thing-Vibed/)** in Chrome or Edge on a desktop.
2. Close anything else using the port (e.g. a serial monitor).
3. Click **Connect**, pick the port, click **Install**. Choose *erase* if the board ran other firmware before.

> [!NOTE]
> The web build's HTTPS certificate is generated publicly, so its private key is effectively public. It is only used once, for the login on your own network. Want your own key? [Build from source](#build).

<a name="step-3"></a>
<img src="images/readme/step-3.png" width="100%" alt="Step 3: Connect to WiFi">

The device opens its own WiFi network. Join it with your phone:

| | |
| --- | --- |
| **Network** | `SpotifyDIY` |
| **Password** | `thing123` |

The setup page opens automatically. Tap **Configure WiFi**, choose your WiFi (2.4 GHz only), enter its password and save. The device restarts and connects.

> [!TIP]
> Need this page again later? Press **BOOT** (or the reset button **twice** within 10 seconds) and choose *WiFi → Open WiFi setup*. If the device can't connect to your WiFi, this page opens by itself. The page is only on the device's own network `SpotifyDIY`, at `192.168.4.1`; it isn't reachable through your home WiFi.
>
> The settings menu also opens while this screen or the Spotify login is shown: tap **Menu** at the top right or press **BOOT**.

<a name="step-4"></a>
<img src="images/readme/step-4.png" width="100%" alt="Step 4: Log in to Spotify">

1. On a phone or PC in the same network, open the address shown on the screen (e.g. `192.168.0.187`).
2. Enter the **Client ID** and **Client secret** from step 1.
3. Below them is the device's **Redirect URI** in yellow, e.g. `https://192.168.0.187/callback/`. Tap **Copy**, add exactly that to your app in the Spotify dashboard (*Settings*) and save.
4. Tap **Log in with Spotify** (this also saves the app details) and allow access.
5. Spotify redirects to the device. Your browser warns about the certificate (it is self-signed and made for a different address): check you're on your home network and continue.

> [!IMPORTANT]
> **Done.** The page says *All set*, and the screen shows what you're playing.

Already have a refresh token for the same Spotify app (e.g. from an earlier setup)? Paste it under *Already have a refresh token?* on the same page instead of logging in. The device checks it with Spotify before saving it.

The page only accepts its own form and logins started from it. A tab left open while the device restarted says *This form is out of date*: open the setup page again.

The address only matters for this one login. The device saves the login, so it keeps working if its address changes later or you take it to another network. Only if you log in again (*BOOT → Spotify → Log in again* at the bottom, or after an *erase*) does the Redirect URI have to match the current address; add the new one in the dashboard. The same page changes the Client ID and secret.

---

<a name="using-it"></a>
<img src="images/readme/h-using-it.png" width="100%" alt="Using it">

<p align="center"><img src="images/touch.png" width="640" alt="Touch zones in landscape: left third previous, cover play / pause, right third next, the progress bar does nothing, tapping the text scrolls long lines"></p>

Tap the **cover** to play / pause, the **left** or **right** side to skip. The progress bar doesn't react to taps; tapping the text scrolls lines that are too long.

**Portrait:** cover on top, previous / next below it, then the progress bar and the text. Tap the cover to play / pause, the left or right half below it to skip.

- **Paused?** A round play button sits on the cover.
- **Screensaver** after 6 minutes of pause without a touch: Shapes, Arcade or Memory, picked at random (choose one, change the delay or switch it off in the [settings menu](#settings-menu)). Any tap wakes it (without pressing anything), and so does starting music on another device.
- **Paused on your PC for a long time?** Tapping the cover still resumes it there (or on your [locked device](#devices)).

<a name="devices"></a>
### Choosing where the music plays

<p align="center"><img src="images/devices.png" width="420" alt="Spotify page of the settings menu: one row per device. Living room is locked (yellow name, filled star), Desktop PC is playing (green), Phone has an empty star. Log in again at the bottom"></p>

The CYD shows and controls Spotify; the music itself plays on one of your Spotify devices (PC, phone, speaker). To pick one:

1. Open the [settings menu](#settings-menu) and tap the **Spotify** tile.
2. **Tap a device** to move the music there. It keeps playing; the row shows *Switching…*, then *Playing*.
3. **Tap the ☆** at the end of a row to **lock** that device: the star fills in (★), the name turns yellow and appears on the Spotify tile. Tap the ★ again to unlock.

What the CYD's play button does:

| Locked device | Play on the CYD |
| --- | --- |
| none | continues where Spotify is playing (if nothing is active, on the first device that is online) |
| locked and online | always starts on the locked device, even if the music was on another one before |
| locked but offline | continues where Spotify is playing; the locked device stays in the list as *Offline*, so you can unlock it |

A device only shows up while Spotify runs on it: the app open on a phone or PC, a speaker awake. The list refreshes every 5 seconds. *Playing* / *Paused* marks the device Spotify is using right now; devices marked *No control* can't be controlled from outside and have no star. Skipping and pausing always act on the device that is playing. Controlling playback needs Spotify Premium.

### The two buttons on the board

Both are on the back, in the corner below the ESP32 module. With the USB port on the right, **RST** is the one nearer the edge and **BOOT** is next to it.

<p align="center"><img src="images/back.png" width="560" alt="Back of the board with the USB port on the right: RST (restart, press twice for the settings menu) and BOOT (settings menu) are the two small white buttons in the bottom-left corner below the ESP32 module, RST nearer the edge; the USB port is for power and flashing"></p>

| Button | How | What happens |
| --- | --- | --- |
| **BOOT** | press once while running | Opens the [settings menu](#settings-menu). Press again to close it. |
| **RST** | press once | Restarts the device. |
| **RST** | press **twice** within 10 seconds | Restarts and opens the [settings menu](#settings-menu), like BOOT. |

> [!WARNING]
> Don't hold BOOT *while* pressing RST: that puts the board into flashing mode and the screen stays dark. Press RST once more to get out of it.

<a name="settings-menu"></a>
<img src="images/readme/h-settings-menu.png" width="100%" alt="Settings menu">

Press **BOOT**, or press **RST** twice within 10 seconds.

**Or from the browser:** with the device plugged in over USB, open the [web flasher](https://www.haardt.design/Spotify-Diy-Thing-Vibed/) in Chrome or Edge, click **Open settings menu** (under *Settings menu*) and pick the port. The page asks the device over the USB connection to open the menu, and it opens right away. On some computers (Windows) connecting restarts the device once; then the menu opens as soon as it's back on WiFi. Close any serial monitor first. Handy when the device sits in a case and the buttons are hard to reach.

The menu has 4 big tiles (in portrait: 4 full-width rows); each opens its own page. Below them a small line shows when the firmware was built (e.g. *Built 2026-12-08 14:05*), so you can tell which version is installed. Tap the title bar (*Back* / *Close*) to go back or leave.

| Tile | Page |
| --- | --- |
| **Spotify** | Your Spotify devices that are online right now. Tap one to move the music there, tap its ☆ to lock it as the device the play button starts on (see [Choosing where the music plays](#devices)). The tile shows the locked device. At the bottom, *Log in again* restarts into the Spotify login (step 4), e.g. to switch accounts. |
| **WiFi** | *Open WiFi setup*: restarts into the WiFi setup page (step 3) to change network. (The Spotify app details are on the Spotify setup page: *Spotify → Log in again*.) Your current WiFi stays saved until you save a new one. |
| **Screen** | 4 previews of the player screen, one per orientation (Landscape, Portrait, Landscape 180°, Portrait 180°), each drawn as it would look on the screen as you hold it now. Tap one to use it. Setup screens (WiFi, login) always show in landscape. |
| **Screensaver** | The top row turns it **On** or **Off** (tap anywhere on it). Below that, `-` / `+` set how long playback must be paused without a touch before it starts: 30 sec, then 1, 2, 3, 4, 5, 6, 8, 10, 15, 20, 30, 45, 60 min (default 6 min). The bar at the bottom picks the look: **Shapes** (drifting triangles and covers), **Arcade** (your covers march in formation and a cannon shoots them apart), **Memory** (a pairs game with your covers as cards) or **Random** (the default: one of the three, picked anew each time it starts). In portrait the four looks are in two lines. |

The settings are kept across restarts; erasing the device resets them.

---

<a name="build"></a>
<img src="images/readme/h-build.png" width="100%" alt="Build from source">

Use [PlatformIO](https://platformio.org/) (VS Code extension or CLI). There is one environment, `cyd`.

```sh
git clone https://github.com/jhaardt/Spotify-Diy-Thing-Vibed.git
cd Spotify-Diy-Thing-Vibed

# once: self-signed certificate for the login callback (needs OpenSSL;
# Git for Windows' OpenSSL is found automatically). Pass your device's IP.
python scripts/generate_tls_credentials.py 192.168.0.187

pio run -e cyd -t upload      # build and flash
pio device monitor            # serial log, 115200 baud
```

> [!CAUTION]
> `SpotifyDiyThing/tlsCredentials.h` holds a **private key**. It is git-ignored. Don't share or commit it.

### IP address and certificate

Like the original project, the device builds its Redirect URI from its own IP when the login starts (`https://<ip>/callback/`, see [refreshToken.h](SpotifyDiyThing/refreshToken.h)) and shows it on its setup page; it is also logged on serial. Any address works, as long as the same URI is in the Spotify dashboard.

The device serves the setup page over HTTP (port 80) and the Spotify callback over HTTPS (port 443). The certificate's IP only affects the browser warning: if it matches the device's address, the browser only complains that the certificate is self-signed. The web build's certificate is made for `192.168.5.177`.

### Arduino IDE

Possible, but second-class: none of the PlatformIO build scripts run. You must:

- generate `tlsCredentials.h` as above
- turn off `SPOTIFY_DEBUG` in the SpotifyArduino library by hand, so it doesn't log tokens
- expect cut-off album covers now and then: the library's download fix is also applied by a build script
- replace TFT_eSPI's `User_Setup.h` with [DisplayConfig/User_Setup.h](DisplayConfig/User_Setup.h)

| Library | Purpose | Library manager |
| --- | --- | --- |
| [SpotifyArduino](https://github.com/witnessmenow/spotify-api-arduino) | Spotify API | no |
| [ArduinoJson](https://github.com/bblanchon/ArduinoJson) | needed by SpotifyArduino | "ArduinoJson" |
| [JPEGDEC](https://github.com/bitbank2/JPEGDEC) | album art decoding | "JPEGDEC" |
| [WiFiManager](https://github.com/tzapu/WiFiManager) | WiFi setup portal | "WiFiManager" |
| [ESP_DoubleResetDetector](https://github.com/khoih-prog/ESP_DoubleResetDetector) | double-reset detection | "ESP_DoubleResetDetector" |
| [TFT_eSPI](https://github.com/Bodmer/TFT_eSPI) | display driver | "TFT_eSPI" |

---

<div align="center">

<sub>Display code sits behind [spotifyDisplay.h](SpotifyDiyThing/spotifyDisplay.h): implement it to add another screen.</sub>

</div>
