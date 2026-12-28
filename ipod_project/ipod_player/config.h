// ============================================================================
//  config.h  -  every setting you might want to change lives here
// ============================================================================
#pragma once
#include <Arduino.h>

// ---------------------------------------------------------------- DISPLAY ---
// If the screen stays white / shows garbage -> change PANEL_ST7789 (0 <-> 1)
// If colours look inverted (black<->white)  -> change PANEL_INVERT (0 <-> 1)
// If red and blue are swapped               -> change PANEL_BGR    (0 <-> 1)
#define PANEL_ST7789   1        // 0 = ILI9341, 1 = ST7789  <-- set to 1: this 2-USB CYD unit has the ST7789 panel
#define PANEL_INVERT   0
#define PANEL_BGR      0

#define SCREEN_W       240      // portrait
#define SCREEN_H       320

#define PIN_TFT_SCLK   14
#define PIN_TFT_MOSI   13
#define PIN_TFT_MISO   12
#define PIN_TFT_CS     15
#define PIN_TFT_DC      2
#define PIN_TFT_BL     21       // backlight (PWM)

// ------------------------------------------------------------------- SD -----
#define PIN_SD_SCK     18
#define PIN_SD_MISO    19
#define PIN_SD_MOSI    23
#define PIN_SD_CS       5

#define DIR_MUSIC      "/music"
#define DIR_DATA       "/ipod"
#define DIR_COVERS     "/ipod/covers"
#define DIR_THUMBS     "/ipod/thumbs"
#define FILE_INDEX     "/ipod/index.bin"
#define FILE_TMPJPG    "/ipod/tmp.jpg"

#define MAX_SONGS      120
// Cover colour fixes (only if album covers look wrong on the screen; change one at a time):
#define COVER_SWAP_BYTES        0     // 1 = covers show garbled / noisy colours
#define COVER_SWAP_RB           1     // 1 = covers look blue/orange tinted (red and blue swapped)
#define COVER_PX       176      // big cover on the Now Playing screen
#define THUMB_PX        48      // little cover in the playlist rows

// ------------------------------------------------------------- BUTTONS ------
#define PIN_BTN_PLAY   22       // Play / Pause / Select   (direct, to GND)
#define PIN_BTN_HOME   27       // Home / menu             (direct, to GND)
#define PIN_LADDER     35       // 5 buttons on a resistor ladder (ADC1)

// Ladder voltages (millivolts) seen on IO35.  Upper limit of each button.
// Ideal values: Back 0, Vol+ 1100, Vol- 1650, Up 1980, Down 2200, idle 3300
// Use the hardware test (hold PLAY while powering on) to see your real values.
#define LADDER_MV_BACK_MAX    550
#define LADDER_MV_VOLUP_MAX  1375
#define LADDER_MV_VOLDN_MAX  1815
#define LADDER_MV_UP_MAX     2090
#define LADDER_MV_DOWN_MAX   2750     // anything above this = nothing pressed

#define BTN_DEBOUNCE_MS       18
#define BTN_REPEAT_DELAY_MS  450      // hold this long before auto-repeat starts
#define BTN_REPEAT_MS        120      // auto-repeat period
#define SEEK_STEP_MS        3000      // hold Up/Down on Now Playing = +-3 s
#define SEEK_REPEAT_MS       300      // how often a 3 s jump is done while held
#define TAP_GAP_MS           550      // max gap between the 3 taps for next/prev
#define VOLUME_STEP            5      // percent per press

// -------------------------------------------------------------- SCREEN ------
#define SCREEN_OFF_MS       20000     // backlight off after this idle time
#define SCREEN_ANIM_MS          0     // animations are switched off (everything changes instantly)
#define MENU_ANIM_MS            0     // sidebar: instant
#define BRIGHT_MIN_PCT         10     // brightness never goes below this
#define BRIGHT_STEP_PCT        10

// --------------------------------------------------------------- AUDIO ------
#define PIN_DAC_AUDIO         26      // ESP32 DAC2 -> earphone jack (R4 tap)
#define AUDIO_DEFAULT_VOLUME  60      // percent, first boot
#define AUDIO_MAX_GAIN_PCT   100      // 100 = full scale. Lower it if too loud.
#define AUDIO_DITHER           0      // 1 = add a little noise (can mask 8-bit grain)
#define AUDIO_TASK_STACK   10240      // decoder task stack (bytes); unchanged from the original firmware

// ----------------------------------------------------------- BLUETOOTH ------
// Earphones are paired ONCE from Menu > Bluetooth > Pair device. The name is saved
// in flash and every boot the pod searches for it and connects by itself.
#define BT_NAME_MAX            40      // longest earphone name we store
#define BT_SCAN_MAX             8      // devices shown in the pairing list
#define BT_RING_BYTES   (6 * 1024)     // PCM ring between the decoder and the A2DP callback

// Memory (measured by the reference project on this same chip): the Bluetooth stack takes ~92 KB
// of heap while idle and ~9 KB more when the earphones connect; it cannot connect below ~28 KB free.
// Like the reference project, Bluetooth is ALWAYS started when it is switched on. The only exception
// is a heap so small that the stack cannot even initialise (BT_START_MIN_FREE) - then the pod skips
// Bluetooth with a message instead of crashing. To leave room, the song list is kept on the SD card
// (not in RAM) and the decoder is allocated before the stack starts.
#define BT_START_MIN_FREE     (100UL * 1024UL)  // below this the stack cannot initialise at all
// If the pod resets while the Bluetooth stack is starting, the next boot turns
// Bluetooth OFF by itself (so a bad memory situation can never boot-loop the pod).
#define BT_CRASH_GUARD         1
// 1 = skip even that minimum check (experiments only; the crash guard still switches
// Bluetooth off if the pod resets while it starts).
#define BT_FORCE_START         0

// ------------------------------------------------------- MORE DISPLAY ------
// Screen upside-down?  Change SCREEN_ROTATION (0, 1, 2 or 3).  0/2 = portrait.
#define SCREEN_ROTATION        0

// ------------------------------------------------------------ BOOT INTRO ----
// Tiny "Hello <NAME>" animation at power-up (~INTRO_MS, skipped by any
// button button-press). Labels + 6 dots only - no images, no RAM cost.
// 0 = disabled (boot exactly like before).
#define INTRO_ENABLED  1
#define INTRO_NAME     "Sly"
#define INTRO_MS       3000     // total length, skipped by any button
