#include "sdcard.h"
#include "config.h"
#include <SPI.h>

static SPIClass sdSpi(VSPI);
static SemaphoreHandle_t sdMutex = nullptr;
static bool sdOk = false;

void sdLock()   { if (sdMutex) xSemaphoreTakeRecursive(sdMutex, portMAX_DELAY); }
void sdUnlock() { if (sdMutex) xSemaphoreGiveRecursive(sdMutex); }
bool sdReady()  { return sdOk; }

bool sdBegin() {
  if (!sdMutex) sdMutex = xSemaphoreCreateRecursiveMutex();
  sdSpi.begin(PIN_SD_SCK, PIN_SD_MISO, PIN_SD_MOSI, PIN_SD_CS);
  SdGuard g;
  sdOk = SD.begin(PIN_SD_CS, sdSpi, 20000000);
  if (!sdOk) sdOk = SD.begin(PIN_SD_CS, sdSpi, 10000000);   // slower retry
  if (sdOk && SD.cardType() == CARD_NONE) sdOk = false;
  if (sdOk) {
    if (!SD.exists(DIR_MUSIC))  SD.mkdir(DIR_MUSIC);
    if (!SD.exists(DIR_DATA))   SD.mkdir(DIR_DATA);
    if (!SD.exists(DIR_COVERS)) SD.mkdir(DIR_COVERS);
    if (!SD.exists(DIR_THUMBS)) SD.mkdir(DIR_THUMBS);
  }
  return sdOk;
}

uint64_t sdFreeBytes() {
  if (!sdOk) return 0;
  SdGuard g;
  return SD.totalBytes() - SD.usedBytes();
}
uint64_t sdTotalBytes() {
  if (!sdOk) return 0;
  SdGuard g;
  return SD.totalBytes();
}
