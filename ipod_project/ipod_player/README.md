# iPod player – ESP32-2432S028 (CYD)

Folders
- `ipod_player/`  the real firmware (open `ipod_player.ino`)

## 1. Arduino IDE setup (once)
1. **Boards Manager** → install **esp32 by Espressif Systems**, version **2.0.17** (not 3.x).
2. **Library Manager** → install these exact versions:
   - **ESP8266Audio 1.9.7**
   - **TJpg_Decoder 1.1.0**
3. **Nothing else to install for the screen.** The screen library (**TFT_eSPI**, MIT licence) is already included in `ipod_player/src/TFT_eSPI/` with its settings, driven by `config.h`. LVGL and LovyanGFX are no longer used - you can delete `lv_conf.h`, `lvgl` and `LovyanGFX` from your Arduino libraries folder, and a TFT_eSPI you installed yourself is not touched (and not needed).
   The Bluetooth library is already included in `ipod_player/src/ESP32-A2DP/` (patched copy) - nothing to install.
4. Tools menu: Board **ESP32 Dev Module**, Partition Scheme **Huge APP (3MB No OTA/1MB SPIFFS)**, Upload Speed 460800 (921600 if it works).

## 2. Screen check (only if the first start looks wrong)
The settings are at the top of `ipod_player/config.h`; change one, flash again, look:
- white / garbage screen -> `PANEL_ST7789` 0 <-> 1 (ILI9341 = 0, ST7789 = 1)
- colours inverted (black <-> white) -> `PANEL_INVERT` 0 <-> 1
- red and blue swapped -> `PANEL_BGR` 0 <-> 1
- upside down -> `SCREEN_ROTATION 2`

### Album covers look wrong?
Covers are read from the card as small pictures. If their colours are off, change one setting in `ipod_player/config.h`, flash again and look: `COVER_SWAP_BYTES` 1 (garbled / noisy colours) or `COVER_SWAP_RB` 1 (red and blue swapped). The serial monitor prints a `[cover]` line with the picture size it found.

## 3. SD card
FAT32 (not exFAT). Copy your MP3s into a folder named `music` with a card reader. New files are found automatically at the next boot. The player creates a folder `ipod` for covers and its index – don't delete it unless you want covers rebuilt.

## 4. Bluetooth earphones (pair once)
1. Put your earphones in pairing mode.
2. On the pod: Home -> **Bluetooth** -> switch it on, then **Pair device**. The pod restarts and searches.
3. Pick your earphones in the list. The pod saves the name and restarts.
4. From now on, whenever Bluetooth is on, the pod starts it at boot, finds the saved earphones and connects by itself (and reconnects if the link drops). Audio is stereo 44.1 kHz. With no earphones connected, sound comes out of the jack as before.
5. **Forget** in the same page deletes the saved earphones.

Memory: the Bluetooth stack needs about 92 KB of RAM while idle and about 9 KB more when the earphones connect, and it cannot connect below about 28 KB free. Like the reference project (AhmadTchnology/Ipod_DIY), the pod always starts Bluetooth when it is switched on (it only skips it if less than `BT_START_MIN_FREE` = 100 KB is free, because then the stack cannot even initialise). To leave enough room: the song list is kept on the SD card instead of in RAM (about 19 KB saved), the decoder is allocated before the stack starts, and there is no WiFi, no LVGL. The real numbers are printed on the serial monitor: `[trace] ...` lines after every boot step (`BEFORE Bluetooth` should show about 125 KB or more) and `[bt] heap ...`. If the pod ever crashes while starting Bluetooth, the next boot switches it off by itself (so it can never boot-loop); switch it on again in the menu.

### Screen off and auto power-off
Menu -> **Screen Off** (10 s, 20 s, 30 s, 1 min, 2 min, Never) and **Auto Off** (Off, 2, 5, 10, 30 min). Press Play on the row to change the value. Auto Off puts the pod into deep sleep when nothing has been played and no button pressed for that time; press **Home** to wake it (it starts again with the Hello Sly intro). Music that is playing is never interrupted.

## 5. Buttons
| Button | Now Playing | PlayList | Menu |
|---|---|---|---|
| Play | play / pause | play highlighted song (on the current song = pause/resume) | select |
| Back | go to PlayList | go to Now Playing | back / close |
| Home | open menu | open menu | close |
| Up / Down | hold = skip ±3 s, 3 quick presses = next / previous | move highlight | move highlight (Brightness: ± step) |
| Vol+ / Vol− | volume | volume | volume |

Screen turns off after 20 s with no button (music keeps playing). The first press only wakes it.

## 6. Hardware test
Hold **Play** while powering on. The screen shows the live IO35 ladder voltage, button names, SD status and a **tone generator**: Play cycles 440 Hz tone / 0 V / 1.65 V / 3.3 V on the DAC (measure these on the R4 pad), Vol± change volume. If a ladder button is not recognised, compare its mV with the limits in `config.h`.

## 7. Known limits (honest list)
- Written and compiled, **not yet tested on real hardware**. Expect to fix small things.
- Bluetooth audio has been compiled and checked in an emulator only (no radio there). Test it on the real pod. Earphone buttons (play/next from the earphones) are not supported.
- Covers: baseline JPEG only (PNG / progressive JPEG show a default icon). Text: built-in font supports English letters; accents are simplified (é→e); Arabic and other scripts show "?" or the file name.
- DAC audio is 8-bit, so some background hiss is normal; try `AUDIO_MAX_GAIN_PCT` lower or `AUDIO_DITHER 1`.
- Seeking in VBR MP3s is approximate.
