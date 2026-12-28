#pragma once
#include <Arduino.h>
#include "config.h"
#include "src/TFT_eSPI/TFT_eSPI.h"

extern TFT_eSPI tft;

#define BAND_H 16                // the screen is drawn in strips of this many lines (one strip = SCREEN_W x BAND_H x 2 bytes of RAM)
void displayInit();              // panel + strip buffer + backlight
uint16_t* displayBand();         // the one strip buffer (RGB565, panel byte order)
void displayPushBand(int y);
void displayPushRect(int x, int y, int w, int h, int bandRow);   // send part of the strip (rows from bandRow) to the screen     // send the strip to screen lines y .. y+BAND_H-1
void displaySetBrightness(uint8_t pct);   // 0..100 (clamped to BRIGHT_MIN_PCT)
void displayOff();               // backlight off (music keeps playing)
void displayOn();
bool displayIsOn();
