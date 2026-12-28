# RPOD

A DIY iPod-style MP3 player built on an ESP32 **"Cheap Yellow Display"** (ESP32-2432S028 / CYD),
with a touch UI, album-cover art, Bluetooth A2DP audio to earphones, and a Windows companion app
that downloads tagged MP3s onto the microSD card.

---

## Features

- **2.8" portrait touch UI** (240x320, TFT_eSPI): Now Playing, PlayList, Menu, Settings, and a
  side bar with eye-restful pastel themes (Bubble is the default)
- **Music from microSD** (FAT32, `/music/` folder); the player never writes to `/ipod`
- **Bluetooth A2DP audio** (`ESP32-A2DP` bundled in `src/`): pairs once from Menu > Bluetooth,
  then auto-connects to the saved earphones on every boot
- **Album covers**: 300x300 baseline JPEG embedded in ID3 `APIC:Cover`, decoded with
  `TJpg_Decoder`; red/blue colour swap enabled (`COVER_SWAP_RB 1`)
- **Fast title scrolling**: redraws only the title text box (no SD reads during scroll)
- **Physical buttons**: play/pause, home, 5-button resistor ladder (back, vol +/-, up, down);
  hold PLAY while powering on for the hardware test screen
- **Boot intro**: Pacifico-font "Hello Sly" greeting with a beating heart, skippable with any button
- **Windows companion app** (`ipod_song_downloader/`): searches songs, fetches album art
  automatically (with a "Use album cover" choice), writes ID3v2.3-tagged 44.1 kHz stereo
  192 kbps CBR MP3s to `<card>:\music\`, with mid-grey/midnight-blue UI and in-app yt-dlp updates

## Repository layout

```
ipod_project/ipod_player/   current V6 firmware (Arduino IDE sketch, multi-file C++)
  ipod_player.ino           setup/loop + memory trace + hardware test entry
  config.h                  pins, display, cover, audio, Bluetooth, intro knobs
  ui.cpp / ui_fonts.h       LVGL-style UI on TFT_eSPI, pastel themes, VLW fonts
  audio.cpp / player.cpp    MP3 decode (ESP8266Audio + libhelix) and playback state
  bt.cpp / bt.h             A2DP source, auto-reconnect, ring buffer diagnostics
  library.cpp / sdcard.cpp  SD music index and cover loading
  src/                      bundled TFT_eSPI and ESP32-A2DP libraries
ipod_song_downloader/       Windows desktop companion app source + installer script
  core/ ui/ main.py         source
  tests/                    unit tests
  build_installer.bat       builds a single-file Inno Setup installer
  installer.iss             per-user installer definition
IPodApp/                    early prototype (kept for reference)
Phase1_JackTest/            bring-up sketch: audio jack / DAC test
Phase2_Buttons/             bring-up sketch: button wiring test
SDBridge/                   bring-up sketch: microSD smoke test
ipod_project_prompt.md      original hardware/project brief
ui_spec.md                  UI design specification
tg_relay.example.ps1        optional sanitized Telegram relay template
tg_relay_start.bat          launcher stub for the local, uncommitted relay
```

Secrets, local notes, personal media, build outputs and local version snapshots are gitignored
and never published.

## Building & flashing the firmware (V6)

Toolchain: **ESP32 Arduino core 2.0.17**, `ESP8266Audio@1.9.7`, `TJpg_Decoder@1.1.0`.
`TFT_eSPI`, `ESP32-A2DP` and `libhelix` are bundled in the sketch's `src/` folder.

```powershell
arduino-cli core install esp32:esp32@2.0.17
arduino-cli lib install "ESP8266Audio@1.9.7" "TJpg_Decoder@1.1.0"
arduino-cli compile --fqbn "esp32:esp32:esp32:PartitionScheme=huge_app,FlashMode=dio,FlashFreq=40" `
  --build-path <build-dir> "<repo>/ipod_project/ipod_player"
arduino-cli upload -p COM4 --input-dir <build-dir> `
  -b "esp32:esp32:esp32:PartitionScheme=huge_app,FlashMode=dio,FlashFreq=40" `
  --upload-property "upload.speed=921600"
```

Serial monitor: **115200 baud**. Boot prints `[trace]` heap checkpoints (including
`BEFORE Bluetooth`), `[bt]` heap/connection status, `[audio]` ring diagnostics and `[cover]`
header info.

## Building the Windows companion app

Requirements to build (end users need none of these): Python 3.10+, Inno Setup 6,
`pip install -r ipod_song_downloader/requirements.txt`.

```bat
cd ipod_song_downloader
build_installer.bat
```

This produces `dist_installer\iPodSongDownloader_Setup.exe`, a per-user unsigned installer that
bundles `ffmpeg.exe` and the application logo, adds Start Menu and optional Desktop shortcuts
(with the logo), and registers an uninstaller. Because the installer is unsigned, Windows
SmartScreen may ask for "More info" -> "Run anyway" on first run.

## License

**Proprietary - all rights reserved.** See [LICENSE](LICENSE).
Viewing the code here is fine; using, copying, modifying or redistributing any part of it is
**not** permitted without written permission.
