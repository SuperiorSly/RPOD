#pragma once
// Auto screen-off and auto power-off (deep sleep). Wake the pod by pressing HOME (IO27).
#include <Arduino.h>

uint32_t powerScreenOffMs();          // 0 = screen stays on
uint32_t powerAutoOffMin();           // 0 = never
const char* powerScreenText();        // "20 s", "Never" ...
const char* powerAutoOffText();       // "10 min", "Off" ...
void     powerCycleScreen();          // next option (saved)
void     powerCycleAutoOff();
void     powerSleepNow();             // saves, stops audio, backlight off, deep sleep (never returns)
void     powerHoldRelease();          // at boot: release the backlight pin held during sleep
