#include "display.h"
#include "config.h"
#include "settings.h"
#include "shot.h"
#include "power.h"

TFT_eSPI tft;

// --------------------------------------------------------------- strip buffer ---
// The whole screen is drawn into ONE small strip (240 x BAND_H pixels, ~7.5 KB) and
// pushed to the panel strip by strip. There is no full-screen frame buffer and no
// GUI library memory pool - that is what leaves the RAM free for Bluetooth.
static TFT_eSprite band(&tft);
static uint16_t*   bandBuf = nullptr;
static bool        screenOn = true;

#define BL_CH 7
uint16_t* displayBand() { return bandBuf; }

void displayPushBand(int y) {
  static_assert(SCREEN_H % BAND_H == 0, "BAND_H must divide SCREEN_H");
  shotFlushHook(0, y, SCREEN_W - 1, y + BAND_H - 1, bandBuf, (uint32_t)SCREEN_W * BAND_H * 2);
  band.pushSprite(0, y);         // TFT_eSPI sprites keep pixels in panel byte order, so this is a straight copy to the panel
}

void displayPushRect(int x, int y, int w, int h, int bandRow) {
  if (w <= 0 || h <= 0) return;
  if (x < 0) { w += x; x = 0; }
  if (x + w > SCREEN_W) w = SCREEN_W - x;
  if (w <= 0) return;
  tft.startWrite();
  for (int r = 0; r < h; r++) tft.pushImage(x, y + r, w, 1, bandBuf + (bandRow + r) * SCREEN_W + x);
  tft.endWrite();
}

void displaySetBrightness(uint8_t pct) {
  if (pct < BRIGHT_MIN_PCT) pct = BRIGHT_MIN_PCT;
  if (pct > 100) pct = 100;
  ledcWrite(BL_CH, (uint32_t)pct * 255 / 100);
}

void displayInit() {
  powerHoldRelease();            // after deep sleep the backlight pin is still held off
  ledcSetup(BL_CH, 12000, 8);
  ledcAttachPin(PIN_TFT_BL, BL_CH);
  ledcWrite(BL_CH, 0);
  tft.init();
  tft.setRotation(SCREEN_ROTATION);
  tft.fillScreen(TFT_BLACK);
  band.setColorDepth(16);
  bandBuf = (uint16_t*)band.createSprite(SCREEN_W, BAND_H);
  if (!bandBuf) Serial.println("[display] strip buffer allocation FAILED");
}

void displayOff() { screenOn = false; ledcWrite(BL_CH, 0); }
void displayOn()  { screenOn = true;  displaySetBrightness(gSettings.brightness); }
bool displayIsOn() { return screenOn; }
