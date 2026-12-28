// ============================================================================
//  bt.h  -  Bluetooth earphones (A2DP source).
//
//  Pair ONCE (Menu > Bluetooth > Pair device). The earphone name is saved in
//  flash. At every boot, if Bluetooth is switched on, the pod starts the stack
//  by itself, looks for the saved earphones and connects as soon as it finds
//  them (and reconnects if the link drops).
//
//  Idea and flow taken from https://github.com/AhmadTchnology/Ipod_DIY (MIT):
//    saved name + "pair next boot" flag -> restart into scan mode -> pick from a
//    list -> save -> restart -> connect by name with auto-reconnect.
// ============================================================================
#pragma once
#include <Arduino.h>

enum BtState : uint8_t {
  BT_OFF = 0,        // switched off in the menu
  BT_SKIPPED,        // switched on, but not started this boot (not enough memory / crash guard)
  BT_PAIRING,        // searching for earphones to show in the pairing list
  BT_SEARCHING,      // saved earphones, waiting to find / connect to them
  BT_CONNECTED       // streaming target is up
};

void        btBegin();                 // boot, once: starts the stack if Bluetooth is on
void        btLoop();                  // call every loop (radio tweak, crash guard timer)
BtState     btState();
bool        btConnected();             // earphones connected right now (cheap, any task)
bool        btActive();                // the Bluetooth stack was started this boot
bool        btPairingBoot();           // this boot is a pairing boot (settings only; true before the stack starts)
bool        btPairing();               // pairing mode: the device list is being filled
int         btScanCount();
const char* btScanName(int i);
const char* btSavedName();             // "" = no earphones paired yet
const char* btSkipText();              // why it did not start (multi-line, for the screen)
uint32_t    btFreeKbAtStart();         // heap (KB) seen right before the stack started

// Actions. All of them save and then restart the pod, because the stack is only
// ever started at boot (a clean heap is what makes it fit in RAM).
void        btSetEnabled(bool on);
void        btRequestPairing();        // next boot searches for earphones
void        btChoose(int i);           // use list entry i as THE earphones
void        btCancelPairing();         // leave pairing mode (back to the saved earphones)
void        btForget();                // delete the saved earphones

// Implemented in audio.cpp - called by the Bluetooth task to pull PCM (stereo 44.1 kHz).
int32_t     audioBtPull(int16_t* interleavedLR, int32_t frames);
