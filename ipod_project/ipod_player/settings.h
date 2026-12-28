#pragma once
#include <Arduino.h>

struct Settings {
  uint8_t  theme      = 0;     // index into the theme table
  uint8_t  brightness = 80;    // percent (BRIGHT_MIN_PCT..100)
  uint8_t  volume     = 30;    // percent
  bool     shuffle    = false;
  bool     bluetooth  = false; // Bluetooth on: starts by itself at every boot
  bool     btPairNext = false; // next boot searches for earphones (pairing mode)
  char     btName[40] = "";    // saved earphones (empty = none paired yet)
  uint8_t  screenOpt  = 1;     // screen-off time option (see power.cpp), default 20 s
  uint8_t  powerOpt   = 3;     // auto power-off option, default 10 min
  uint32_t lastSongId = 0;
};
extern Settings gSettings;

void settingsLoad();
void settingsDirty();        // call after changing gSettings; saved a bit later
void settingsLoop();         // call from loop()
void settingsSaveNow();
