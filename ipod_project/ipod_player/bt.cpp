// ============================================================================
//  bt.cpp  -  Bluetooth earphones (A2DP source): pair once, reconnect forever.
//  See bt.h. The radio tweak + "kick the stream" logic in btLoop() comes from
//  src/btfix.cpp of https://github.com/AhmadTchnology/Ipod_DIY (MIT License).
// ============================================================================
#include "bt.h"
#include "config.h"
#include "settings.h"
#include "player.h"
#include "audio.h"
#include <Preferences.h>
#include <esp_system.h>
#include <esp_heap_caps.h>
#include <esp_bt.h>
#include <esp_a2dp_api.h>
#include "src/ESP32-A2DP/BluetoothA2DPSource.h"   // vendored + patched copy (see src/ESP32-A2DP/README_VENDORED.txt)

#ifndef BT_FORCE_START
#define BT_FORCE_START 0
#endif

static_assert(sizeof(Frame) == 4, "A2DP Frame must be 2 x int16");

static BluetoothA2DPSource* a2dp = nullptr;     // created only when Bluetooth is switched on (zero cost when off)
static bool      g_active   = false;            // the stack was started this boot
static bool      g_scan     = false;            // pairing mode
static bool      g_guardOn  = false;            // "starting" flag currently stored in flash
static uint32_t  g_startMs  = 0;
static uint32_t  g_freeKb   = 0;
static char      g_skip[112] = "";
static char      g_names[BT_SCAN_MAX][BT_NAME_MAX];
static volatile int g_n = 0;

// ------------------------------------------------------------ crash guard ---
// A flag in flash says "the Bluetooth stack is starting". It is cleared a few
// seconds after a healthy start. If the next boot finds it still set AND the reset
// reason was a crash/watchdog/brownout, Bluetooth is switched off so the pod can
// never boot-loop; ordinary power cycles and menu restarts are NOT treated as crashes.
static void setGuard(bool on) {
#if BT_CRASH_GUARD
  Preferences p;
  p.begin("btguard", false);
  p.putBool("starting", on);
  p.end();
  g_guardOn = on;
#endif
}

static bool guardWasSet() {
#if BT_CRASH_GUARD
  Preferences p;
  p.begin("btguard", false);
  bool v = p.getBool("starting", false);
  p.end();
  return v;
#else
  return false;
#endif
}

static bool resetWasCrash() {
  esp_reset_reason_t r = esp_reset_reason();
  return r == ESP_RST_PANIC || r == ESP_RST_INT_WDT || r == ESP_RST_TASK_WDT ||
         r == ESP_RST_WDT   || r == ESP_RST_BROWNOUT;
}

// --------------------------------------------------------------- callbacks ---
// Runs on the Bluetooth task. Pulls stereo 44.1 kHz PCM from the audio engine.
static int32_t dataCb(Frame* data, int32_t frames) {
  return audioBtPull((int16_t*)data, frames);
}

// Pairing mode: collect the names of the devices that answer. Never connect by itself.
static bool onFound(const char* ssid, esp_bd_addr_t, int) {
  Serial.printf("[bt] device seen: \"%s\"\n", ssid ? ssid : "(none)");
  if (!g_scan || !ssid || !ssid[0]) return false;
  if (strlen(ssid) >= BT_NAME_MAX) return false;            // a cut-off name could never be matched again
  int n = g_n;
  for (int i = 0; i < n; i++) if (!strcmp(g_names[i], ssid)) return false;
  if (n < BT_SCAN_MAX) {
    strlcpy(g_names[n], ssid, BT_NAME_MAX);
    g_n = n + 1;                                             // publish after the text is complete
  }
  return false;
}

bool btPairingBoot() { return gSettings.bluetooth && (gSettings.btPairNext || !gSettings.btName[0]); }

// ------------------------------------------------------------------ boot ----
void btBegin() {
  g_active = false; g_scan = false; g_skip[0] = 0; g_n = 0;

  // 1) did the last boot crash while starting Bluetooth?
  if (guardWasSet()) {
    bool crash = resetWasCrash();
    Serial.printf("[bt] guard flag found, reset reason=%d (%s)\n", (int)esp_reset_reason(), crash ? "crash" : "normal");
    setGuard(false);
    if (crash && gSettings.bluetooth) {
      gSettings.bluetooth = false; gSettings.btPairNext = false;
      settingsSaveNow();
      snprintf(g_skip, sizeof g_skip, "Bluetooth turned off:\nthe pod crashed while\nstarting it.");
      return;
    }
  }
  if (!gSettings.bluetooth) return;

  // 2) can the stack initialise at all? (it needs ~92 KB; the repo this follows always tries)
  uint32_t freeNow = ESP.getFreeHeap();
  uint32_t big = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL);
  g_freeKb = freeNow / 1024;
  Serial.printf("[bt] heap before start: free=%u largest=%u need=%u\n", (unsigned)freeNow, (unsigned)big, (unsigned)BT_START_MIN_FREE);
#if !BT_FORCE_START
  if (freeNow < BT_START_MIN_FREE) {
    snprintf(g_skip, sizeof g_skip, "Bluetooth not started:\nonly %u KB free,\n%u KB needed.",
             (unsigned)(freeNow / 1024), (unsigned)(BT_START_MIN_FREE / 1024));
    Serial.println("[bt] NOT started: not enough free heap (see BT_START_MIN_FREE in config.h)");
    return;
  }
#endif

  // 3) start the stack
  g_scan = gSettings.btPairNext || !gSettings.btName[0];
  setGuard(true);
  a2dp = new BluetoothA2DPSource();
  a2dp->set_auto_reconnect(true);
  a2dp->set_data_callback_in_frames(dataCb);
  if (g_scan) {
    a2dp->set_ssid_callback(onFound);
    a2dp->start();                                           // scan mode, user picks from the list
  } else {
    a2dp->start(gSettings.btName);                           // finds the saved earphones and connects
  }
  g_active = true;
  g_startMs = millis();
  Serial.printf("[bt] started: %s \"%s\"\n", g_scan ? "PAIRING mode" : "connecting to", gSettings.btName);
  Serial.printf("[bt] heap after start: free=%u largest=%u\n", (unsigned)ESP.getFreeHeap(),
                (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL));
}

void btLoop() {
  if (!g_active || !a2dp) return;
  uint32_t now = millis();

  // healthy for 8 s -> clear the crash-guard flag
  if (g_guardOn && now - g_startMs > 8000) setGuard(false);

  // heap log (serial) so you can see the real numbers: 4 s after start and every 30 s
  static uint32_t lastLog = 0; static bool firstLog = false;
  if ((!firstLog && now - g_startMs > 4000) || (firstLog && now - lastLog > 30000)) {
    firstLog = true; lastLog = now;
    Serial.printf("[bt] heap: free=%u largest=%u min_ever=%u  connected=%d  audio stack free=%u\n",
                  (unsigned)ESP.getFreeHeap(),
                  (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL),
                  (unsigned)ESP.getMinFreeHeap(), (int)a2dp->is_connected(), (unsigned)audioStackFree());
  }
  // audio health while playing: how often the ring ran dry and how slow the SD card was (every 5 s)
  static uint32_t lastAud = 0;
  if (a2dp->is_connected() && audioState() == AS_PLAYING && now - lastAud > 5000) {
    lastAud = now;
    uint32_t under, sdms; audioDiag(&under, &sdms);
    Serial.printf("[audio] BT ring ran dry %u times so far; slowest SD read in the last 5 s: %u ms\n", (unsigned)under, (unsigned)sdms);
  }

  // 1) Radio: allow up to +9 dBm (default ceiling is +3). Needs the controller enabled.
  static bool powerDone = false;
  if (!powerDone && esp_bt_controller_get_status() == ESP_BT_CONTROLLER_STATUS_ENABLED) {
    esp_err_t r = esp_bredr_tx_power_set(ESP_PWR_LVL_N0, ESP_PWR_LVL_P9);
    powerDone = (r == ESP_OK);
    Serial.printf("[bt] BR/EDR tx power -> %s\n", r == ESP_OK ? "ok" : "FAILED");
  }

  // 2) While music plays the stream must be running. If the earphones have not started
  //    it for 2.5 s, ask again (the library alone only retries every 10 s).
  static uint32_t notStartedSince = 0, lastKick = 0;
  bool wantAudio = (playerState() == PS_PLAYING);
  bool started = a2dp->is_connected() && a2dp->get_audio_state() == ESP_A2D_AUDIO_STATE_STARTED;
  if (!a2dp->is_connected() || started || !wantAudio) { notStartedSince = 0; return; }
  if (!notStartedSince) notStartedSince = now;
  if (now - notStartedSince > 2500 && now - lastKick > 3000) {
    lastKick = now;
    Serial.println("[bt] media stream not running: asking the stack to start it");
    esp_a2d_media_ctrl(ESP_A2D_MEDIA_CTRL_CHECK_SRC_RDY);
  }
}

// ----------------------------------------------------------------- status ---
BtState btState() {
  if (!gSettings.bluetooth) return BT_OFF;
  if (!g_active || !a2dp)   return BT_SKIPPED;
  if (a2dp->is_connected()) return BT_CONNECTED;
  return g_scan ? BT_PAIRING : BT_SEARCHING;
}
bool        btConnected()  { return g_active && a2dp && a2dp->is_connected(); }
bool        btActive()     { return g_active; }
bool        btPairing()    { return g_active && g_scan; }
int         btScanCount()  { return g_n; }
const char* btScanName(int i) { return (i >= 0 && i < g_n) ? g_names[i] : ""; }
const char* btSavedName()  { return gSettings.btName; }
const char* btSkipText()   { return g_skip; }
uint32_t    btFreeKbAtStart() { return g_freeKb; }

// ---------------------------------------------------------------- actions ---
// Each action saves and restarts: the stack is only started at boot, on a clean heap.
static void restartNow(const char* why) {
  Serial.printf("[bt] restarting: %s\n", why);
  audioStop();
  settingsSaveNow();
  delay(400);
  ESP.restart();
}

void btSetEnabled(bool on) {
  gSettings.bluetooth = on;
  gSettings.btPairNext = false;
  restartNow(on ? "Bluetooth on" : "Bluetooth off");
}

void btRequestPairing() {
  gSettings.bluetooth = true;
  gSettings.btPairNext = true;
  restartNow("pairing mode");
}

void btChoose(int i) {
  if (i < 0 || i >= g_n) return;
  strlcpy(gSettings.btName, g_names[i], sizeof gSettings.btName);
  gSettings.btPairNext = false;
  gSettings.bluetooth = true;
  restartNow("earphones chosen");
}

void btCancelPairing() {
  gSettings.btPairNext = false;
  if (!gSettings.btName[0]) gSettings.bluetooth = false;   // nothing saved: otherwise it would search again forever
  restartNow("pairing cancelled");
}

void btForget() {
  gSettings.btName[0] = 0;
  gSettings.btPairNext = false;
  restartNow("earphones forgotten");
}
