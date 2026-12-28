#include "power.h"
#include "config.h"
#include "settings.h"
#include "audio.h"
#include <driver/gpio.h>
#include <driver/rtc_io.h>
#include <esp_sleep.h>

static const uint16_t SCREEN_OPTS[] = { 10, 20, 30, 60, 120, 0 };       // seconds, 0 = never
static const uint8_t  OFF_OPTS[]    = { 0, 2, 5, 10, 30 };              // minutes, 0 = never
#define N_SCREEN (sizeof SCREEN_OPTS / sizeof SCREEN_OPTS[0])
#define N_OFF    (sizeof OFF_OPTS / sizeof OFF_OPTS[0])

uint32_t powerScreenOffMs() { return (uint32_t)SCREEN_OPTS[gSettings.screenOpt % N_SCREEN] * 1000UL; }
uint32_t powerAutoOffMin()  { return OFF_OPTS[gSettings.powerOpt % N_OFF]; }

const char* powerScreenText() {
  static char b[12];
  uint16_t s = SCREEN_OPTS[gSettings.screenOpt % N_SCREEN];
  if (!s) return "Never";
  if (s >= 60) snprintf(b, sizeof b, "%u min", s / 60); else snprintf(b, sizeof b, "%u s", s);
  return b;
}
const char* powerAutoOffText() {
  static char b[12];
  uint8_t m = OFF_OPTS[gSettings.powerOpt % N_OFF];
  if (!m) return "Off";
  snprintf(b, sizeof b, "%u min", m);
  return b;
}

void powerCycleScreen()  { gSettings.screenOpt = (gSettings.screenOpt + 1) % N_SCREEN; settingsDirty(); }
void powerCycleAutoOff() { gSettings.powerOpt  = (gSettings.powerOpt + 1) % N_OFF;   settingsDirty(); }

void powerHoldRelease() {
  gpio_deep_sleep_hold_dis();
  gpio_hold_dis((gpio_num_t)PIN_TFT_BL);
}

void powerSleepNow() {
  Serial.println("[power] idle: going to deep sleep (press HOME to wake)");
  audioStop();
  settingsSaveNow();
  ledcWrite(7, 0);                                   // backlight channel (see display.cpp)
  delay(100);
  gpio_set_direction((gpio_num_t)PIN_TFT_BL, GPIO_MODE_OUTPUT);
  gpio_set_level((gpio_num_t)PIN_TFT_BL, 0);
  gpio_hold_en((gpio_num_t)PIN_TFT_BL);
  gpio_deep_sleep_hold_en();
  rtc_gpio_pullup_en((gpio_num_t)PIN_BTN_HOME);
  rtc_gpio_pulldown_dis((gpio_num_t)PIN_BTN_HOME);
  esp_sleep_enable_ext0_wakeup((gpio_num_t)PIN_BTN_HOME, 0);
  esp_deep_sleep_start();
}
