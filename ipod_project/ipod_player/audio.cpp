// MP3 decoding (libhelix) on its own task. Two outputs:
//   * Bluetooth earphones (A2DP): stereo 44.1 kHz through a small PCM ring that the
//     Bluetooth task drains (see bt.cpp)  - used whenever the earphones are connected
//   * ESP32 built-in DAC2 (GPIO26) through I2S -> headphone jack  - used otherwise
//     (this path is unchanged from before)
//
// Memory design (what lets the Bluetooth stack fit next to the screen code):
//   * the MP3 decoder + its buffers (~34 KB) are allocated ONCE in audioInit() and never
//     freed - before, they were created and freed for every song, which fragments the heap
//   * the 6 KB Bluetooth ring is only allocated when Bluetooth is switched on
//   * the task never prints (printf costs ~1.5 KB of its stack)
#include "audio.h"
#include "bt.h"
#include "config.h"
#include "settings.h"
#include "sdcard.h"
#include <SD.h>
#include <driver/i2s.h>
#include <AudioGeneratorMP3a.h>   // pulls in the ESP8266Audio library (we only use its libhelix decoder)
#include <libhelix-mp3/mp3dec.h>

#define I2S_PORT      I2S_NUM_0
#define BUFSZ         2048
#define BLOCK_FRAMES  256
#define BT_OUT_FRAMES 128         // stereo frames collected before one push into the ring

enum CmdType : uint8_t { C_PLAY, C_PAUSE, C_RESUME, C_STOP, C_SEEK, C_VOL, C_TEST };
struct Cmd { CmdType t; uint32_t a; uint32_t b; char path[80]; };

static QueueHandle_t   cmdQ = nullptr;
static volatile uint8_t  gState = AS_IDLE;
static volatile uint32_t gPosMs = 0;
static volatile bool     gEnded = false;
static volatile uint32_t gStackFree = 0;

// ---- Bluetooth ring (stereo 16-bit frames) --------------------------------
struct BtRing {
  uint8_t* b = nullptr;
  size_t sz = 0, r = 0, w = 0, n = 0;
  SemaphoreHandle_t m = nullptr;
  bool init(size_t s) {
    b = (uint8_t*)malloc(s);
    sz = b ? s : 0;
    m = xSemaphoreCreateMutex();
    return b && m;
  }
  size_t write(const uint8_t* d, size_t len) {            // partial write, never blocks long
    if (!b) return 0;
    xSemaphoreTake(m, portMAX_DELAY);
    size_t k = min(len, sz - n);
    size_t first = min(k, sz - w);
    memcpy(b + w, d, first);
    memcpy(b, d + first, k - first);
    w = (w + k) % sz;
    n += k;
    xSemaphoreGive(m);
    return k;
  }
  size_t read(uint8_t* d, size_t len) {                    // called from the Bluetooth task
    if (!b) return 0;
    if (xSemaphoreTake(m, pdMS_TO_TICKS(3)) != pdTRUE) return 0;
    size_t k = min(len, n);
    size_t first = min(k, sz - r);
    memcpy(d, b + r, first);
    memcpy(d + first, b, k - first);
    r = (r + k) % sz;
    n -= k;
    xSemaphoreGive(m);
    return k;
  }
  void flush() {
    if (!b) return;
    xSemaphoreTake(m, portMAX_DELAY);
    r = w = n = 0;
    xSemaphoreGive(m);
  }
};
static BtRing            btRing;
static volatile bool     btRingOn = false;     // ring exists and may be used
static volatile bool     btSinkOn = false;     // the audio task currently routes sound to the ring
// Pre-buffer (same idea as the reference project): after a song starts, a seek or an output switch the
// Bluetooth side stays silent until the ring is 2/3 full, so the first moments never run dry and crackle.
static volatile bool     btPrebuf = false;
static volatile uint32_t btPbStart = 0;
static volatile uint32_t btUnder = 0;          // times the ring ran dry while playing (diagnostics)
static volatile uint32_t sdMaxUs = 0;          // slowest SD read of the decoder (diagnostics)
static inline void armPrebuf() { btPbStart = 0; btPrebuf = true; }

// ---- everything below is touched only by the audio task -------------------
static HMP3Decoder dec = nullptr;
static uint8_t*    ibuf = nullptr;
static int16_t*    pcm = nullptr;
static File        file;
static bool        fileOpen = false;
static int         valid = 0;
static bool        srcEof = false;
static uint32_t    audioStart = 0, audioBytes = 0, durMs = 0, baseMs = 0;
static uint64_t    framesPlayed = 0;
static uint32_t    rate = 44100;               // what the I2S/DAC is set to
static uint32_t    srcRate = 44100;            // sample rate of the song being played
static bool        sinkBt = false;             // audio task output: true = Bluetooth ring, false = DAC
static uint8_t     volPct = AUDIO_DEFAULT_VOLUME;
static uint32_t    gainTgt = 0, gainCur = 0;       // Q16
static int32_t     lastOut = 0;
static uint32_t    out32[BLOCK_FRAMES];
static int         outN = 0;
static bool        pausing = false;
static uint8_t     testMode = 0;
static uint32_t    sinePhase = 0;
static uint32_t    rnd = 12345;

// Bluetooth output staging + linear resampler (to 44.1 kHz stereo)
static int16_t     btOut[BT_OUT_FRAMES * 2];
static int         btN = 0;                    // int16 samples currently in btOut
static float       rsPos = 0, rsPrevL = 0, rsPrevR = 0, rsStep = 1.0f;
static int32_t     lastBL = 0, lastBR = 0;     // last Bluetooth sample (for a soft landing)

static uint32_t volToGain(uint8_t v) {            // jack: linear (an 8-bit DAC needs the level)
  float g = (float)v / 100.0f;
  g = g * (AUDIO_MAX_GAIN_PCT / 100.0f);
  return (uint32_t)(g * 65536.0f);
}
static uint32_t volToGainBt(uint8_t v) {          // earphones: squared, so low volumes are gentle
  float g = (float)v / 100.0f;
  return (uint32_t)(g * g * 65536.0f);
}
static uint32_t currentGain() { return sinkBt ? volToGainBt(volPct) : volToGain(volPct); }

static void i2sWrite(const uint32_t* d, int frames) {
  size_t wr;
  i2s_write(I2S_PORT, d, frames * 4, &wr, portMAX_DELAY);
}
static inline uint32_t dacWord(int32_t s) {              // s16 -> unsigned, both words equal
  int32_t u = s + 32768;
  if (u < 0) u = 0; if (u > 65535) u = 65535;
  return ((uint32_t)u << 16) | (uint32_t)u;
}
static void flushOut() { if (outN) { i2sWrite(out32, outN); outN = 0; } }
static void pushWord(uint32_t w) { out32[outN++] = w; if (outN == BLOCK_FRAMES) flushOut(); }

static void setRate(uint32_t hz) {
  if (hz == rate || hz < 8000 || hz > 48000) return;
  flushOut();
  rate = hz;
  i2s_set_sample_rates(I2S_PORT, hz);
}

// a new sample rate was found in the stream
static void noteRate(uint32_t hz) {
  if (hz < 8000 || hz > 48000 || hz == srcRate) return;
  srcRate = hz;
  rsStep = (float)hz / 44100.0f;
  if (!sinkBt) setRate(hz);
}

static void closeFile() {
  if (fileOpen) { SdGuard g; file.close(); fileOpen = false; }
}

// The decoder is allocated once and kept (see the memory notes at the top).
static bool ensureDecoder() {
  if (dec && ibuf && pcm) return true;
  if (!dec)  dec  = MP3InitDecoder();
  if (!ibuf) ibuf = (uint8_t*)malloc(BUFSZ);
  if (!pcm)  pcm  = (int16_t*)malloc(1152 * 2 * sizeof(int16_t));
  return dec && ibuf && pcm;
}

// short ramp to the middle level so stopping never clicks (jack output)
static void softLanding() {
  flushOut();
  int32_t v = lastOut;
  for (int i = 0; i < BLOCK_FRAMES; i++) { out32[i] = dacWord(v * (BLOCK_FRAMES - 1 - i) / (BLOCK_FRAMES - 1)); }
  i2sWrite(out32, BLOCK_FRAMES);
  lastOut = 0; gainCur = 0;
}

// ---- Bluetooth output path ----------------------------------------------------
static void resetResampler() { rsPos = 0; rsPrevL = rsPrevR = 0; }

// Push bytes into the ring. Waits while it is full (the Bluetooth task drains it in real
// time = this is what paces playback). Gives up when a command is waiting or the link is gone.
static bool btPush(const uint8_t* d, size_t len) {
  while (len) {
    size_t k = btRing.write(d, len);
    d += k; len -= k;
    if (!len) break;
    if (uxQueueMessagesWaiting(cmdQ)) return false;           // new command: drop the rest
    if (!btConnected()) return false;                          // earphones gone
    vTaskDelay(1);
  }
  return true;
}

static bool btFlushStage() {
  if (!btN) return true;
  size_t bytes = (size_t)btN * 2;
  btN = 0;
  return btPush((const uint8_t*)btOut, bytes);
}

static bool btEmitStereo(int32_t L, int32_t R) {
  lastBL = L; lastBR = R;
  if (srcRate == 44100) {
    btOut[btN++] = (int16_t)L; btOut[btN++] = (int16_t)R;
    if (btN >= BT_OUT_FRAMES * 2) return btFlushStage();
    return true;
  }
  while (rsPos < 1.0f) {                                       // linear interpolation to 44.1 kHz
    btOut[btN++] = (int16_t)(rsPrevL + ((float)L - rsPrevL) * rsPos);
    btOut[btN++] = (int16_t)(rsPrevR + ((float)R - rsPrevR) * rsPos);
    rsPos += rsStep;
    if (btN >= BT_OUT_FRAMES * 2) { if (!btFlushStage()) return false; }
  }
  rsPos -= 1.0f;
  rsPrevL = (float)L; rsPrevR = (float)R;
  return true;
}

// Bluetooth version of softLanding(): ~3 ms ramp from the last sample to silence.
static void btSoftLanding() {
  if (!btSinkOn) return;
  btFlushStage();
  const int N = 128;
  for (int i = 0; i < N; i++) {
    int32_t l = lastBL * (N - 1 - i) / (N - 1);
    int32_t r = lastBR * (N - 1 - i) / (N - 1);
    btOut[btN++] = (int16_t)l; btOut[btN++] = (int16_t)r;
    if (btN >= BT_OUT_FRAMES * 2) btFlushStage();
  }
  btFlushStage();
  lastBL = lastBR = 0; gainCur = 0;
}

static void landOutput() { if (sinkBt) btSoftLanding(); else softLanding(); }

// drop everything that is still queued (seek / stop / new song)
static void dropBtQueue() {
  btN = 0;
  btRing.flush();
  resetResampler();
}

static void switchSink(bool toBt) {
  flushOut();
  btN = 0;
  btRing.flush();
  resetResampler();
  btSinkOn = toBt;
  sinkBt = toBt;
  if (!toBt) { uint32_t r = srcRate; srcRate = 0; noteRate(r); }   // put the DAC back on the song's rate
  gainCur = 0;                                                   // fade in on the new output
  gainTgt = currentGain();
  lastOut = 0; lastBL = lastBR = 0;
  if (toBt) armPrebuf();
}

static bool wantBtSink() { return btRingOn && btConnected(); }

static void idleBlock() {
  uint32_t w = dacWord(0);
  for (int i = 0; i < BLOCK_FRAMES; i++) {
    if (testMode == 1) {
      sinePhase += (uint32_t)(440.0 * 4294967296.0 / rate);
      float s = sinf(sinePhase * (6.2831853f / 4294967296.0f));
      int32_t v = (int32_t)(s * 22000.0f * ((float)gainTgt / 65536.0f)) ;
      out32[i] = dacWord(v);
    } else if (testMode == 2) out32[i] = 0x00000000;
    else if (testMode == 3) out32[i] = 0x80008000;
    else if (testMode == 4) out32[i] = 0xFF00FF00;
    else out32[i] = w;
  }
  i2sWrite(out32, BLOCK_FRAMES);
}

static bool startTrack(const char* path, uint32_t startMs, uint32_t durSec) {
  if (gState == AS_PLAYING || gState == AS_PAUSED) landOutput();
  closeFile();
  gState = AS_IDLE; pausing = false;
  if (!ensureDecoder()) return false;                      // (normally already allocated at boot)
  { SdGuard g; file = SD.open(path, FILE_READ); fileOpen = (bool)file; }
  if (!fileOpen) return false;
  uint32_t size; { SdGuard g; size = file.size(); }
  // skip the ID3 tag
  uint8_t h[10]; audioStart = 0;
  { SdGuard g;
    if (file.read(h, 10) == 10 && !memcmp(h, "ID3", 3))
      audioStart = 10 + (((h[6] & 0x7F) << 21) | ((h[7] & 0x7F) << 14) | ((h[8] & 0x7F) << 7) | (h[9] & 0x7F)) + ((h[5] & 0x10) ? 10 : 0);
  }
  audioBytes = size > audioStart + 128 ? size - audioStart - 128 : 0;
  durMs = durSec * 1000UL;
  uint32_t pos = audioStart;
  if (startMs && durMs) {
    if (startMs >= durMs) startMs = durMs > 1000 ? durMs - 1000 : 0;
    pos += (uint32_t)((uint64_t)startMs * audioBytes / durMs);
  } else startMs = 0;
  { SdGuard g; file.seek(pos); }
  valid = 0; srcEof = false; baseMs = startMs; framesPlayed = 0; gPosMs = startMs;
  dropBtQueue();
  gainCur = 0; gainTgt = currentGain(); lastOut = 0; lastBL = lastBR = 0;
  gState = AS_PLAYING;
  armPrebuf();
  return true;
}

// 1 = frame decoded into pcm, 0 = end of file
static int decodeFrame(int& nFrames, int& nCh) {
  for (int tries = 0; tries < 200; tries++) {
    if (valid < 1700 && !srcEof) {
      int n; { uint32_t t0 = micros(); SdGuard g; n = file.read(ibuf + valid, BUFSZ - valid); uint32_t dt = micros() - t0; if (dt > sdMaxUs) sdMaxUs = dt; }
      if (n <= 0) srcEof = true; else valid += n;
    }
    if (valid < 4) return 0;
    int off = MP3FindSyncWord(ibuf, valid);
    if (off < 0) {
      int keep = valid < 3 ? valid : 3;
      memmove(ibuf, ibuf + valid - keep, keep); valid = keep;
      if (srcEof) return 0;
      continue;
    }
    if (off > 0) { memmove(ibuf, ibuf + off, valid - off); valid -= off; }
    unsigned char* p = ibuf; int left = valid;
    int err = MP3Decode(dec, &p, &left, pcm, 0);
    int used = valid - left;
    if (err == 0) {
      memmove(ibuf, ibuf + used, left); valid = left;
      MP3FrameInfo fi; MP3GetLastFrameInfo(dec, &fi);
      if (fi.samprate) noteRate(fi.samprate);
      nCh = fi.nChans < 1 ? 1 : fi.nChans;
      nFrames = fi.outputSamps / nCh;
      if (nFrames <= 0) continue;
      return 1;
    }
    if (err == ERR_MP3_INDATA_UNDERFLOW && valid < BUFSZ) { if (srcEof) return 0; continue; }
    if (used < 1) used = 1;
    if (used > valid) used = valid;
    memmove(ibuf, ibuf + used, valid - used); valid -= used;
  }
  return 0;
}

static void handleCmd(const Cmd& c) {
  switch (c.t) {
    case C_PLAY:
      if (!startTrack(c.path, c.a, c.b)) { gEnded = true; gState = AS_IDLE; }
      break;
    case C_PAUSE:
      if (gState == AS_PLAYING) { pausing = true; gainTgt = 0; }
      break;
    case C_RESUME:
      if (gState == AS_PAUSED || pausing) { pausing = false; gainTgt = currentGain(); gState = AS_PLAYING; }
      break;
    case C_STOP:
      if (gState != AS_IDLE) landOutput();
      closeFile(); gState = AS_IDLE; pausing = false;
      dropBtQueue();
      break;
    case C_SEEK:
      if ((gState == AS_PLAYING || gState == AS_PAUSED) && durMs) {
        uint32_t ms = c.a; if (ms >= durMs) ms = durMs > 800 ? durMs - 800 : 0;
        uint32_t pos = audioStart + (uint32_t)((uint64_t)ms * audioBytes / durMs);
        { SdGuard g; file.seek(pos); }
        valid = 0; srcEof = false;                          // the decoder itself is kept (no realloc)
        dropBtQueue();
        baseMs = ms; framesPlayed = 0; gPosMs = ms;
        gainCur = 0;                                         // quick fade-in
        armPrebuf();
      }
      break;
    case C_VOL:
      volPct = c.a > 100 ? 100 : c.a;
      if (!pausing && gState != AS_PAUSED) gainTgt = currentGain();
      break;
    case C_TEST:
      testMode = c.a;
      if (testMode) { gainTgt = volToGain(volPct < 60 ? 60 : volPct); }
      break;
  }
}

static void audioTask(void*) {
  Cmd c;
  uint32_t lastStackMs = 0;
  for (;;) {
    while (xQueueReceive(cmdQ, &c, 0) == pdTRUE) handleCmd(c);

    uint32_t nowMs = millis();
    if (nowMs - lastStackMs > 1000) {                         // stack margin, read by audioStackFree()
      lastStackMs = nowMs;
      gStackFree = (uint32_t)uxTaskGetStackHighWaterMark(nullptr) * sizeof(StackType_t);
    }

    if (gState == AS_PLAYING && dec) {
      int nF = 0, nCh = 1;
      if (!decodeFrame(nF, nCh)) {               // end of song
        landOutput(); closeFile(); gState = AS_IDLE; gEnded = true;
        continue;
      }
      bool wantBt = wantBtSink();                // earphones connected? -> Bluetooth, else the jack
      if (wantBt != sinkBt) switchSink(wantBt);

      uint32_t step = (uint32_t)(65536000UL / (srcRate * 12UL)) + 1;    // ~12 ms full-scale slew
      bool aborted = false;
      for (int i = 0; i < nF; i++) {
        int32_t l = (nCh == 1) ? pcm[i] : pcm[2 * i];
        int32_t r = (nCh == 1) ? pcm[i] : pcm[2 * i + 1];
        if (gainCur < gainTgt) { gainCur += step; if (gainCur > gainTgt) gainCur = gainTgt; }
        else if (gainCur > gainTgt) { gainCur = (gainCur > step + gainTgt) ? gainCur - step : gainTgt; }
        if (sinkBt) {
          int32_t gl = (int32_t)(((int64_t)l * gainCur) >> 16);
          int32_t gr = (int32_t)(((int64_t)r * gainCur) >> 16);
          if (!btEmitStereo(gl, gr)) { aborted = true; break; }
        } else {
          int32_t s = (nCh == 1) ? l : (l + r) >> 1;
          int32_t v = (int32_t)(((int64_t)s * gainCur) >> 16);
#if AUDIO_DITHER
          rnd = rnd * 1664525u + 1013904223u; v += (int32_t)((rnd >> 24) & 0xFF) - 128;
#endif
          lastOut = v;
          pushWord(dacWord(v));
        }
        framesPlayed++;
        if (pausing && gainCur == 0) {           // fully faded out -> really pause
          if (sinkBt) btFlushStage(); else flushOut();
          pausing = false; gState = AS_PAUSED; break;
        }
      }
      (void)aborted;                             // a waiting command / lost link is handled at the top of the loop
      gPosMs = baseMs + (uint32_t)(framesPlayed * 1000ULL / srcRate);
    } else {
      flushOut();
      idleBlock();                               // keeps the DAC parked at the middle level
      if (gState == AS_IDLE && !testMode) { /* nothing */ }
    }
  }
}

// ----------------------------------------------------------------- API -----
static void post(CmdType t, uint32_t a = 0, uint32_t b = 0, const char* p = nullptr) {
  if (!cmdQ) return;
  Cmd c; memset(&c, 0, sizeof c);
  c.t = t; c.a = a; c.b = b;
  if (p) strncpy(c.path, p, sizeof(c.path) - 1);
  xQueueSend(cmdQ, &c, pdMS_TO_TICKS(50));
}

void audioInit() {
  cmdQ = xQueueCreate(10, sizeof(Cmd));
  dacWrite(PIN_DAC_AUDIO, 128);                 // park the output at 1.65 V first
  i2s_config_t cfg = {};
  cfg.mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_TX | I2S_MODE_DAC_BUILT_IN);
  cfg.sample_rate = 44100;
  cfg.bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT;
  cfg.channel_format = I2S_CHANNEL_FMT_RIGHT_LEFT;
  cfg.communication_format = (i2s_comm_format_t)I2S_COMM_FORMAT_STAND_MSB;
  cfg.intr_alloc_flags = ESP_INTR_FLAG_LEVEL1;
  cfg.dma_buf_count = 6;
  cfg.dma_buf_len = 256;
  cfg.use_apll = false;
  cfg.tx_desc_auto_clear = true;
  i2s_driver_install(I2S_PORT, &cfg, 0, NULL);
  i2s_set_pin(I2S_PORT, NULL);
  i2s_set_dac_mode(I2S_DAC_CHANNEL_BOTH_EN);
  i2s_set_sample_rates(I2S_PORT, 44100);
  gainTgt = volToGain(volPct);

  // Allocate the permanent buffers NOW, before the Bluetooth stack starts (see top of file).
  // A pairing boot plays no music, so it skips these ~36 KB: the device search gets all the RAM.
  if (!btPairingBoot()) {
    if (!ensureDecoder()) Serial.println("[audio] decoder allocation FAILED (low RAM)");
    if (gSettings.bluetooth) btRingOn = btRing.init(BT_RING_BYTES);
  }

  // With Bluetooth on, the decoder runs on core 1: the Bluetooth controller and SBC encoder
  // live on core 0 and steal its time (audible cuts). Without Bluetooth nothing changes.
  xTaskCreatePinnedToCore(audioTask, "audio", AUDIO_TASK_STACK, nullptr, 4, nullptr, gSettings.bluetooth ? 1 : 0);
}

// Bluetooth did not start this boot: hand the ring's memory back.
void audioBtRelease() {
  if (!btRing.b) return;
  btRingOn = false; btSinkOn = false;
  delay(30);                                    // let the audio task see the flag
  free(btRing.b); btRing.b = nullptr; btRing.sz = 0;
}

// Called by the Bluetooth task: stereo 44.1 kHz frames. Silence when there is nothing to play.
int32_t audioBtPull(int16_t* out, int32_t frames) {
  size_t need = (size_t)frames * 4;
  if (btSinkOn && btPrebuf) {                    // let the decoder get ahead before the first sample
    if (!btPbStart) btPbStart = millis();
    if (btRing.n >= btRing.sz * 2 / 3 || gState != AS_PLAYING || millis() - btPbStart > 400) { btPrebuf = false; btPbStart = 0; }
    else { memset(out, 0, need); return frames; }
  }
  size_t got = btSinkOn ? btRing.read((uint8_t*)out, need) : 0;
  if (got < need && btSinkOn && gState == AS_PLAYING && !srcEof) btUnder++;
  if (got < need) memset((uint8_t*)out + got, 0, need - got);
  return frames;
}

void audioDiag(uint32_t* underruns, uint32_t* sdMaxMs) {
  if (underruns) *underruns = btUnder;
  if (sdMaxMs) { *sdMaxMs = sdMaxUs / 1000; sdMaxUs = 0; }
}

uint32_t audioStackFree() { return gStackFree; }

void audioPlay(const char* path, uint32_t startMs, uint32_t durSec) { gEnded = false; post(C_PLAY, startMs, durSec, path); }
void audioPause()  { post(C_PAUSE); }
void audioResume() { post(C_RESUME); }
void audioStop()   { post(C_STOP); }
void audioSeekMs(uint32_t ms) { post(C_SEEK, ms); }
void audioSetVolume(uint8_t pct) { post(C_VOL, pct); }
void audioTestMode(uint8_t m) { post(C_TEST, m); }
AudioState audioState() { return (AudioState)gState; }
uint32_t audioPosMs() { return gPosMs; }
bool audioTakeEnded() { bool e = gEnded; gEnded = false; return e; }
