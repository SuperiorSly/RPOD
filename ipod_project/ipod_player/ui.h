#pragma once
#include <Arduino.h>

void uiInit();                                   // styles + all screens (after displayInit)
void uiSplash(const char* line, int pct);        // boot / library loading screen
void uiIntro();                                  // short "Hello" boot animation (skippable)
void uiInvalidateAll();                          // mark the whole screen as changed
void uiRender();                                 // draw the strips that changed (called by uiLoop; also while a USB screenshot runs)
void uiStart();                                  // show Now Playing
void uiLoop();                                   // buttons, animations, status (call every loop)
void uiToast(const char* text);                  // short message at the bottom
void uiLibraryChanged();
void uiLogMemory();                              // serial: strip buffer size + free heap
void uiOpenBluetooth();                          // open Menu > Bluetooth (used when the pod boots into pairing mode)
