// ============================================================================
//  iPod player  -  ESP32-2432S028 (CYD)  -  see README.md
//  Board: ESP32 Dev Module   Core: esp32 by Espressif 2.0.17
//  Partition Scheme: "Huge APP (3MB No OTA/1MB SPIFFS)"
// ============================================================================
#include "config.h"
#include "settings.h"
#include "display.h"
#include "sdcard.h"
#include "buttons.h"
#include "library.h"
#include "audio.h"
#include "player.h"
#include "bt.h"
#include "ui.h"
#include "hwtest.h"
#include "shot.h"

// Memory trace on the serial monitor: the line "BEFORE Bluetooth" should show about 125 KB or more free.
static void trace(const char* what) {
  Serial.printf("[trace] %-22s free=%6u  largest=%6u\n", what, (unsigned)ESP.getFreeHeap(),
                (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL));
}

static void scanProgress(int done, int total, const char* name) {
  char b[64];
  if (total > 0) snprintf(b, sizeof b, "Loading music %d/%d\n%.28s", done + 1 > total ? total : done + 1, total, name);
  else snprintf(b, sizeof b, "Loading music...");
  uiSplash(b, total ? done * 100 / total : 100);
}

void setup() {
  Serial.begin(115200);
  Serial.printf("[boot] free heap at start: %u\n", (unsigned)ESP.getFreeHeap());
  settingsLoad();
  buttonsInit();
  delay(30);
  bool testMode = (digitalRead(PIN_BTN_PLAY) == LOW);

  displayInit();
  trace("after display");
  displaySetBrightness(gSettings.brightness);
  sdBegin();
  trace("after SD card");
  libraryInit();
  trace("after library buffers");
  audioInit();
  trace("after audio / decoder");

  if (testMode) hwtestRun();

  uiInit();
  trace("after screen (fonts)");
#if INTRO_ENABLED
  if (!testMode) { uiIntro(); trace("after intro"); }               // "Hello Sly" boot animation; any button skips it
#endif
  uiSplash(btPairingBoot() ? "Starting Bluetooth..." : sdReady() ? "Loading music..." : "No SD card!", 0);
  if (sdReady() && !btPairingBoot()) { libraryScan(scanProgress); libraryRelease(); }   // the list moves to the card (~19 KB more RAM); a pairing boot skips the scan
  playerInit();
  trace("after music scan + player");

  // Bluetooth starts LAST, once every big buffer exists and the music scan has freed its
  // temporary memory, so the stack gets the cleanest heap possible (see bt.cpp / config.h).
  if (gSettings.bluetooth) uiSplash("Starting Bluetooth...", 100);
  trace("BEFORE Bluetooth");
  btBegin();
  if (!btActive()) audioBtRelease();      // not running: give its 6 KB PCM ring back
  Serial.printf("[boot] free heap after Bluetooth: %u (largest block %u)\n", (unsigned)ESP.getFreeHeap(),
                (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL));

  uiStart();
  if (!sdReady()) uiToast("SD card not found.\nUse FAT32 and a /music folder.");
  else if (btSkipText()[0]) uiToast(btSkipText());
  if (btPairing()) uiOpenBluetooth();     // pairing boot: show the device list right away
  Serial.printf("Ready.songs=%d heap=%u\n", libraryCount(), (unsigned)ESP.getFreeHeap());
  uiLogMemory();
}

void loop() {
  shotPoll();
  if (gShotHold) { uiRender(); delay(2); return; }   // USB dump running: render only
  uiLoop();
  btLoop();
  settingsLoop();
  delay(2);
}
