#include "settings.h"
#include "config.h"
#include <Preferences.h>

Settings gSettings;
static Preferences prefs;
static bool dirty = false;
static uint32_t dirtyAt = 0;

void settingsLoad() {
  prefs.begin("ipod", true);
  gSettings.theme      = prefs.getUChar("theme", 0);
  gSettings.brightness = prefs.getUChar("bright", 80);
  gSettings.volume     = prefs.getUChar("vol", AUDIO_DEFAULT_VOLUME);
  gSettings.shuffle    = prefs.getBool("shuf", false);
  gSettings.bluetooth  = prefs.getBool("bt", false);
  gSettings.btPairNext = prefs.getBool("btpair", false);
  { String n = prefs.getString("btname", ""); strlcpy(gSettings.btName, n.c_str(), sizeof gSettings.btName); }
  gSettings.lastSongId = prefs.getUInt("last", 0);
  gSettings.screenOpt  = prefs.getUChar("scr", 1);
  gSettings.powerOpt   = prefs.getUChar("pwr", 3);
  prefs.end();
  if (gSettings.brightness < BRIGHT_MIN_PCT) gSettings.brightness = BRIGHT_MIN_PCT;
  if (gSettings.brightness > 100) gSettings.brightness = 100;
  if (gSettings.volume > 100) gSettings.volume = 100;
}

void settingsSaveNow() {
  prefs.begin("ipod", false);
  prefs.putUChar("theme", gSettings.theme);
  prefs.putUChar("bright", gSettings.brightness);
  prefs.putUChar("vol", gSettings.volume);
  prefs.putBool("shuf", gSettings.shuffle);
  prefs.putBool("bt", gSettings.bluetooth);
  prefs.putBool("btpair", gSettings.btPairNext);
  prefs.putString("btname", gSettings.btName);
  prefs.putUInt("last", gSettings.lastSongId);
  prefs.putUChar("scr", gSettings.screenOpt);
  prefs.putUChar("pwr", gSettings.powerOpt);
  prefs.end();
  dirty = false;
}

void settingsDirty() { dirty = true; dirtyAt = millis(); }

void settingsLoop() {
  if (dirty && millis() - dirtyAt > 2000) settingsSaveNow();
}
