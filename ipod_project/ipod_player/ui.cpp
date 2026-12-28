// ============================================================================
//  ui.cpp  -  the whole screen: Now Playing, PlayList, sidebar menu, themes,
//             brightness, Bluetooth pairing page.   Portrait 240x320.
//
//  Drawn in small strips into one 7.5 KB buffer, sent to the panel with TFT_eSPI (see display.cpp, gfx.cpp): there is NO GUI
//  library, no memory pool and no full-screen buffer. Every strip is composed
//  from the current state (screens, menu, overlays) and sent to the panel;
//  only the strips that changed are redrawn. This is what frees the RAM the
//  Bluetooth stack needs. The layout, colours, fonts (Montserrat) and animation
//  timings follow the previous LVGL version.
// ============================================================================
#include "ui.h"
#include "config.h"
#include "display.h"
#include "gfx.h"
#include "power.h"
#include "buttons.h"
#include "library.h"
#include "player.h"
#include "audio.h"
#include "settings.h"
#include "bt.h"
#include "sdcard.h"
#include "shot.h"
#include <SD.h>
#include "ui_fonts.h"
#if INTRO_ENABLED
#include "heart_alpha.h"
#endif

static inline int imin(int a, int b) { return a < b ? a : b; }
static inline int imax(int a, int b) { return a > b ? a : b; }
static inline int iclamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

// ------------------------------------------------------------------ themes --
struct Theme { const char* name; uint32_t accent, bg, surface, border; };
static const Theme THEMES[] = {
  { "Bubble",    0xFF8FC0, 0x1A1026, 0x2A1B3A, 0x6E4F8C },
  { "Peach",     0xFFB38A, 0x1F1218, 0x30202A, 0x7A5260 },
  { "Cotton",    0x9AD0FF, 0x141428, 0x201F3C, 0x58558F },
  { "Matcha",    0xA8E6B8, 0x101A1A, 0x1B2A2A, 0x4D7A6C },
  { "Green",  0x22C55E, 0x0B0F14, 0x151B23, 0x3B4656 },
  { "Ocean",  0x38BDF8, 0x0A0E17, 0x141B27, 0x38465C },
  { "Ruby",   0xF43F5E, 0x120B0E, 0x1F1519, 0x5A3A42 },
  { "Violet", 0xA78BFA, 0x0E0B16, 0x181424, 0x473C63 },
  { "Sunset", 0xFB923C, 0x120E0A, 0x201913, 0x5C4A38 },
  { "Mint",   0x2DD4BF, 0x0A1212, 0x132120, 0x35605C },
  { "Gold",   0xFACC15, 0x100F08, 0x1E1C10, 0x5E5628 },
  { "Mono",   0xE5E7EB, 0x0B0B0B, 0x181818, 0x4A4A4A },
  { "Navy",   0x60A5FA, 0x080B14, 0x121A2A, 0x33415F },
  { "Rose",   0xFB7185, 0x12090D, 0x211319, 0x5C3A47 },
  { "Amber",  0xFBBF24, 0x110D06, 0x20190E, 0x5D4B2B },
  { "Cyber",  0x22D3EE, 0x061014, 0x0E1C23, 0x2A5563 },
  { "Forest", 0x4ADE80, 0x08110B, 0x122017, 0x355942 },
  { "Lilac",  0xC084FC, 0x0F0A15, 0x1C1527, 0x4D3B66 },
};
#define THEME_N ((int)(sizeof(THEMES) / sizeof(THEMES[0])))

#define COL_TEXT   0xFFFFFF
#define COL_SUB    0xC4B5DB
#define COL_TRACK  0x5A4873

static const Theme* TH = &THEMES[0];
static void applyTheme(int idx) { if (idx < 0 || idx >= THEME_N) idx = 0; TH = &THEMES[idx]; }

// ============================================================ strip drawing ===
// Everything below draws in SCREEN coordinates into the current strip. B is the strip
// (RGB565 in panel byte order), BY the screen line of its first row.
static int  BY = 0;
static int  clL = 0, clT = 0, clR = SCREEN_W, clB = SCREEN_H;   // base clip (screen coords)
static bool clipEmpty = false;


static void baseClip(int l, int t, int r, int b) {
  clL = imax(l, 0); clT = imax(t, 0); clR = imin(r, SCREEN_W); clB = imin(b, SCREEN_H);
  int y0 = imax(clT, BY) - BY, y1 = imin(clB, BY + BAND_H) - BY;
  clipEmpty = (clR <= clL || y1 <= y0);
  if (!clipEmpty) gfxClip(clL, y0, clR - clL, y1 - y0);
}
static void clipReset() { baseClip(0, 0, SCREEN_W, SCREEN_H); }

static inline bool vis(int y, int h) { return !clipEmpty && y < imin(BY + BAND_H, clB) && y + h > imax(BY, clT); }

static void fill(int x, int y, int w, int h, uint32_t c) {
  if (w <= 0 || h <= 0 || !vis(y, h)) return;
  gfxFillRect(x, y - BY, w, h, c);
}
static void rr(int x, int y, int w, int h, int r, uint32_t c) {      // anti-aliased rounded rectangle
  if (w <= 0 || h <= 0 || !vis(y, h)) return;
  r = imin(r, imin(w, h) / 2);
  if (r <= 0) { gfxFillRect(x, y - BY, w, h, c); return; }
  gfxRoundRect(x, y - BY, w, h, r, c);
}
static void rrBorder(int x, int y, int w, int h, int r, int bw, uint32_t border, uint32_t fillc) {
  rr(x, y, w, h, r, border);
  rr(x + bw, y + bw, w - 2 * bw, h - 2 * bw, imax(r - bw, 0), fillc);
}
static void line(int x0, int y0, int x1, int y1, uint32_t c) {
  if (!vis(imin(y0, y1), abs(y1 - y0) + 1)) return;
  gfxLine(x0, y0 - BY, x1, y1 - BY, c);
}
static void tri(int x0, int y0, int x1, int y1, int x2, int y2, uint32_t c) {
  if (!vis(imin(y0, imin(y1, y2)), imax(y0, imax(y1, y2)) - imin(y0, imin(y1, y2)) + 1)) return;
  gfxTriangle(x0, y0 - BY, x1, y1 - BY, x2, y2 - BY, c);
}
static void disc(int cx, int cy, int r, uint32_t c) {
  if (!vis(cy - r, 2 * r + 1)) return;
  gfxCircle(cx, cy - BY, r, c);
}

// blend one colour over one pixel of the strip (a = 0..255); works on the raw strip memory
static inline void blendRaw(uint16_t* p, uint32_t col, int a) {
  uint16_t v = __builtin_bswap16(*p);
  int r = (v >> 8) & 0xF8, g = (v >> 3) & 0xFC, b = (v << 3) & 0xF8;
  int cr = (col >> 16) & 255, cg = (col >> 8) & 255, cb = col & 255;
  r += ((cr - r) * a) / 255; g += ((cg - g) * a) / 255; b += ((cb - b) * a) / 255;
  *p = __builtin_bswap16((uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)));
}
static void blendPx(int x, int y, uint32_t col, int a) {
  if (a <= 0 || x < clL || x >= clR || y < clT || y >= clB) return;
  int yy = y - BY; if (yy < 0 || yy >= BAND_H) return;
  blendRaw(gfxBuf() + yy * SCREEN_W + x, col, a > 255 ? 255 : a);
}
static uint32_t lerpCol(uint32_t a, uint32_t b, int t) {       // t = 0..255 : a -> b
  int r = ((a >> 16) & 255) + ((int)((b >> 16) & 255) - (int)((a >> 16) & 255)) * t / 255;
  int g = ((a >> 8) & 255)  + ((int)((b >> 8) & 255)  - (int)((a >> 8) & 255))  * t / 255;
  int bl = (a & 255)        + ((int)(b & 255)         - (int)(a & 255))         * t / 255;
  return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)bl;
}

// dark translucent rounded pill (volume / toast): row by row, no anti-aliasing needed at this size
static void pill(int x, int y, int w, int h, int r, int alpha) {
  if (!vis(y, h)) return;
  for (int i = 0; i < h; i++) {
    int yy = y + i;
    if (yy < BY || yy >= BY + BAND_H || yy < clT || yy >= clB) continue;
    int d = i < r ? r - i : (i >= h - r ? i - (h - r - 1) : 0);
    int inset = 0;
    if (d > 0) { int t = r * r - d * d; inset = r - (int)(sqrtf((float)(t > 0 ? t : 0)) + 0.5f); }
    gfxRectAlpha(x + inset, yy - BY, w - 2 * inset, 1, alpha, 0x000000);
  }
}

// --------------------------------------------------------------------- fonts ---
enum { F12, F14, F16, F20, F24, F28, FPAC, FN };
struct UiFont { GfxFont f; int lh, bl, asc; bool ok; };
static UiFont uf[FN];

static void fontLoad(int id, const uint8_t* data, size_t len, int lh, int bl, int asc) {
  uf[id].lh = lh; uf[id].bl = bl; uf[id].asc = asc;
  (void)len;
  uf[id].ok = gfxFontLoad(uf[id].f, data);
  if (!uf[id].ok) Serial.printf("[ui] font %d failed to load\n", id);
}
static void fontsInit() {
  // line height / baseline numbers are the ones of the LVGL Montserrat fonts, so text sits where it used to
  fontLoad(F12, f12_vlw, sizeof f12_vlw, 15, 3, F12_ASCENT);
  fontLoad(F14, f14_vlw, sizeof f14_vlw, 16, 3, F14_ASCENT);
  fontLoad(F16, f16_vlw, sizeof f16_vlw, 18, 3, F16_ASCENT);
  fontLoad(F20, f20_vlw, sizeof f20_vlw, 22, 4, F20_ASCENT);
  fontLoad(F24, f24_vlw, sizeof f24_vlw, 27, 5, F24_ASCENT);
  fontLoad(F28, f28_vlw, sizeof f28_vlw, 30, 5, F28_ASCENT);
}

static int textW(int id, const char* s) { return gfxTextWidth(uf[id].f, s); }

// draw one text run; (x, y) = top-left of the line box, clipped to [cx, cx+cw)
static void drawRun(int id, const char* s, int x, int y, uint32_t col, int cx, int cw) {
  if (!s[0] || clipEmpty || !vis(y, uf[id].lh)) return;
  int l = imax(cx, clL), r = imin(cx + cw, clR);
  if (r <= l) return;
  int y0 = imax(clT, BY) - BY, y1 = imin(clB, BY + BAND_H) - BY;
  gfxClip(l, y0, r - l, y1 - y0);
  gfxDrawText(uf[id].f, s, x, y + uf[id].lh - uf[id].bl - uf[id].asc - BY, col);
  gfxClip(clL, y0, clR - clL, y1 - y0);
}
enum { AL_L = 0, AL_C = 1, AL_R = 2 };
static void label(int id, const char* s, int x, int y, int w, uint32_t col, int al = AL_L, int scroll = 0) {
  if (!s[0]) return;
  int dx = 0;
  if (al != AL_L) { int tw = textW(id, s); dx = al == AL_C ? (w - tw) / 2 : w - tw; }
  drawRun(id, s, x + dx - scroll, y, col, x, w);
}
static void block(int id, const char* s, int x, int y, int w, uint32_t col, int al) {   // lines split by '\n'
  char ln[96]; int n = 0, yy = y;
  for (const char* p = s;; p++) {
    if (*p == '\n' || *p == 0) {
      ln[n] = 0; label(id, ln, x, yy, w, col, al); yy += uf[id].lh; n = 0;
      if (!*p) break;
    } else if (n < (int)sizeof ln - 1) ln[n++] = *p;
  }
}
// cut a text so it fits w pixels, ending in "..."
static void fitInto(int id, const char* src, int w, char* dst, size_t n) {
  strlcpy(dst, src, n);
  if (textW(id, dst) <= w) return;
  size_t len = strlen(dst);
  while (len > 0) {
    dst[--len] = 0;
    char t[96]; snprintf(t, sizeof t, "%s...", dst);
    if (textW(id, t) <= w) { strlcpy(dst, t, n); return; }
  }
  strlcpy(dst, "...", n);
}
// put '\n' where a long text has to wrap (word wrap, like a wrapping label)
static void wrapInto(int id, const char* src, int w, char* dst, size_t n) {
  size_t o = 0; char ln[96]; int l = 0;
  auto emit = [&](const char* s, int len, bool nl) {
    for (int i = 0; i < len && o + 1 < n; i++) dst[o++] = s[i];
    if (nl && o + 1 < n) dst[o++] = '\n';
  };
  for (const char* p = src;; p++) {
    char c = *p;
    if (c == '\n' || c == 0) { emit(ln, l, c == '\n'); l = 0; if (!c) break; continue; }
    if (l < (int)sizeof ln - 1) ln[l++] = c;
    ln[l] = 0;
    if (l > 1 && textW(id, ln) > w) {
      int sp = -1; for (int i = l - 2; i > 0; i--) if (ln[i] == ' ') { sp = i; break; }
      int brk = sp > 0 ? sp : l - 1;
      emit(ln, brk, true);
      int skip = (ln[brk] == ' ') ? brk + 1 : brk;
      memmove(ln, ln + skip, l - skip); l -= skip; ln[l] = 0;
    }
  }
  dst[o] = 0;
}

// -------------------------------------------------------------------- icons ---
// small vector icons (they replace the LVGL symbol font)
static void icoPlay(int x, int y, int s, uint32_t c)  { tri(x, y, x, y + s, x + s * 9 / 10, y + s / 2, c); }
static void icoPause(int x, int y, int s, uint32_t c) { int w = imax(s / 3, 2); fill(x, y, w, s, c); fill(x + s - w, y, w, s, c); }
static void icoStop(int x, int y, int s, uint32_t c)  { fill(x, y, s, s, c); }
static void icoCheck(int x, int y, int s, uint32_t c) {
  line(x, y + s / 2, x + s * 4 / 10, y + s - 1, c);  line(x, y + s / 2 + 1, x + s * 4 / 10, y + s, c);
  line(x + s * 4 / 10, y + s - 1, x + s, y, c);      line(x + s * 4 / 10, y + s, x + s, y + 1, c);
}
static void icoBluetooth(int x, int y, int h, uint32_t c) {
  int w = h * 6 / 10, cx = x + w / 2;
  line(cx, y, cx, y + h, c);
  line(cx, y, x + w, y + h / 4, c);  line(x + w, y + h / 4, x, y + h * 3 / 4, c);
  line(cx, y + h, x + w, y + h * 3 / 4, c);  line(x + w, y + h * 3 / 4, x, y + h / 4, c);
}
static void icoShuffle(int x, int y, int s, uint32_t c) {
  line(x, y + s - 2, x + s * 6 / 10, y + s - 2, c);  line(x + s * 6 / 10, y + s - 2, x + s - 3, y + 2, c);
  line(x, y + 2, x + s * 6 / 10, y + 2, c);          line(x + s * 6 / 10, y + 2, x + s - 3, y + s - 2, c);
  tri(x + s - 4, y - 1, x + s - 4, y + 5, x + s + 1, y + 2, c);
  tri(x + s - 4, y + s - 5, x + s - 4, y + s + 1, x + s + 1, y + s - 2, c);
}
static void icoNote(int cx, int cy, int s, uint32_t c) {         // beamed double note, centred on (cx, cy), about s px tall
  int r = imax(s / 6, 2), sw = imax(s / 12, 2);
  int lx = cx - s / 3, rx = cx + s / 5;                          // note-head centres
  int hy = cy + s / 3;
  disc(lx, hy, r, c);  disc(rx, hy, r, c);
  fill(lx + r - sw + 1, cy - s / 2, sw, hy - (cy - s / 2), c);   // stems
  fill(rx + r - sw + 1, cy - s / 2 - s / 8, sw, hy - (cy - s / 2 - s / 8), c);
  for (int i = 0; i < imax(s / 6, 3); i++) line(lx + r - sw + 1, cy - s / 2 + i, rx + r, cy - s / 2 - s / 8 + i, c);   // beam
}
static void icoSpeaker(int x, int y, int s, uint32_t c) {
  fill(x, y + s / 3, s / 3, s / 3 + 1, c);
  tri(x + s / 3, y + s / 3, x + s / 3, y + s * 2 / 3, x + s * 2 / 3, y + s - 1, c);
  tri(x + s / 3, y + s / 3, x + s * 2 / 3, y + 1, x + s * 2 / 3, y + s - 1, c);
  line(x + s * 3 / 4, y + s / 3, x + s * 3 / 4, y + s * 2 / 3, c);
  line(x + s - 1, y + s / 5, x + s - 1, y + s * 4 / 5, c);
}

// ----------------------------------------------------------- SD image rows ---
// Covers / thumbnails are raw RGB565 files with a 4-byte header (the format the library
// has always written). Only the rows of the current strip are read from the card.
static File gImg;
static char gImgPath[48] = "";
static bool gImgFail = false;
static int  gImgW = 0, gImgH = 0;                    // size stored in the picture's own header
static void imgClose() {
  if (gImg) { SdGuard g; gImg.close(); }
  gImgPath[0] = 0; gImgFail = false;
}
static bool noSD = false;                   // marquee frames never touch the SD card
static bool imgOpen(const char* p) {
  if (!strcmp(p, gImgPath)) return !gImgFail;
  imgClose();
  strlcpy(gImgPath, p, sizeof gImgPath);
  SdGuard g;
  gImg = SD.open(p, FILE_READ);
  gImgFail = !gImg;
  if (!gImgFail) {                                   // 4-byte header: colour format 4 | width << 10 | height << 21
    uint32_t hd = 0;
    if (gImg.read((uint8_t*)&hd, 4) != 4 || (hd & 31) != 4) gImgFail = true;
    gImgW = (hd >> 10) & 0x7FF; gImgH = (hd >> 21) & 0x7FF;
    if (gImgW < 8 || gImgH < 8 || gImgW > 320 || gImgH > 320) gImgFail = true;
    static bool logged = false;
    if (!logged) { logged = true; Serial.printf("[cover] first picture %s: header %dx%d format %u%s\n", p, gImgW, gImgH, (unsigned)(hd & 31), gImgFail ? " (REJECTED)" : ""); }
  }
  return !gImgFail;
}
static bool drawRaw(const char* path, int iw, int ih, int x, int y) {
  if (noSD || !sdReady() || !vis(y, ih) || iw > COVER_PX) return false;
  if (!imgOpen(path)) return false;
  int r0 = imax(imax(BY, clT), y) - y, r1 = imin(imin(BY + BAND_H, clB), y + ih) - y;
  if (r1 <= r0) return true;
  uint8_t tmp[320 * 2];
  uint16_t* buf = gfxBuf();
  int sx0 = imax(x, clL), sx1 = imin(x + iw, clR);
  bool same = (gImgW == iw && gImgH == ih);
  int lastSr = -1;
  for (int r = r0; r < r1; r++) {
    int sr = same ? r : r * gImgH / ih;              // picture row (nearest neighbour if the file has another size)
    if (sr != lastSr) {
      SdGuard g;
      if (!gImg.seek(4 + (uint32_t)sr * gImgW * 2) || gImg.read(tmp, gImgW * 2) != gImgW * 2) { gImgFail = true; return false; }
      lastSr = sr;
    }
    uint16_t* dst = buf + (y + r - BY) * SCREEN_W;
    for (int px = sx0; px < sx1; px++) {
      int sx = same ? px - x : (px - x) * gImgW / iw;
      uint16_t v = (uint16_t)(tmp[sx * 2] | (tmp[sx * 2 + 1] << 8));     // memory order = panel order
#if COVER_SWAP_BYTES
      v = (uint16_t)((v >> 8) | (v << 8));
#endif
#if COVER_SWAP_RB
      { uint16_t p = (uint16_t)((v >> 8) | (v << 8));                   // to real RGB565, swap red/blue, back
        p = (uint16_t)(((p & 0x1F) << 11) | (p & 0x07E0) | (p >> 11)); v = (uint16_t)((p >> 8) | (p << 8)); }
#endif
      dst[px] = v;
    }
  }
  return true;
}
// round the corners of a square picture and draw its 1 px border ring
static void frameMask(int x, int y, int sz, int r, uint32_t bg, uint32_t border) {
  if (!vis(y, sz)) return;
  for (int c = 0; c < 4; c++) {
    int ox = (c & 1) ? x + sz - r : x, oy = (c & 2) ? y + sz - r : y;
    if (!vis(oy, r)) continue;
    float cx = (c & 1) ? ox : ox + r, cy = (c & 2) ? oy : oy + r;
    for (int py = oy; py < oy + r; py++) {
      if (py < BY || py >= BY + BAND_H) continue;
      for (int px = ox; px < ox + r; px++) {
        float dx = px + 0.5f - cx, dy = py + 0.5f - cy;
        float d = sqrtf(dx * dx + dy * dy);
        float co = (float)r - d + 0.5f, ci = (float)(r - 1) - d + 0.5f;
        co = co < 0 ? 0 : co > 1 ? 1 : co; ci = ci < 0 ? 0 : ci > 1 ? 1 : ci;
        if (co >= 1.0f && ci >= 1.0f) continue;
        blendPx(px, py, bg, (int)((1.0f - co) * 255));
        if (co > 0) blendPx(px, py, border, (int)((co - ci) / co * 255));
      }
    }
  }
  fill(x + r, y, sz - 2 * r, 1, border);  fill(x + r, y + sz - 1, sz - 2 * r, 1, border);
  fill(x, y + r, 1, sz - 2 * r, border);  fill(x + sz - 1, y + r, 1, sz - 2 * r, border);
}
// picture box: surface + border, the picture over it (or a note icon when there is none)
static void coverBox(int x, int y, int sz, int r, uint32_t bg, const char* path, int noteSz) {
  rrBorder(x, y, sz, sz, r, 1, TH->border, TH->surface);
  if (path && drawRaw(path, sz, sz, x, y)) frameMask(x, y, sz, r, bg, TH->border);
  else icoNote(x + sz / 2, y + sz / 2, noteSz, COL_TRACK);
}
static void barDraw(int x, int y, int w, int h, int permille) {
  rr(x, y, w, h, h / 2, COL_TRACK);
  int fw = w * iclamp(permille, 0, 1000) / 1000;
  if (fw >= 2) rr(x, y, fw, h, imin(h / 2, fw / 2), 0xFFFFFF);
}

// ---------------------------------------------------------------- tweens ---
// time-based animations (ease-out / ease-in like the old ones); each moves one int
struct Tw { bool on = false; uint32_t t0 = 0; uint16_t dur = 0; int from = 0, to = 0; uint8_t kind = 0; int* var = nullptr; };
enum { EZ_LIN, EZ_OUT, EZ_IN, EZ_INOUT };
static int ease(int kind, int t) {                  // t, result: 0..1024
  if (kind == EZ_OUT) { int u = 1024 - t; return 1024 - (u * u / 1024) * u / 1024; }
  if (kind == EZ_IN)  return t * t / 1024;
  if (kind == EZ_INOUT) return t * t / 1024 * (3 * 1024 - 2 * t) / 1024;
  return t;
}
static void twStart(Tw& a, int* var, int to, int ms, int kind) {
  ms = 1;                                            // animations are off: every move finishes on the very next frame
  a.var = var; a.from = *var; a.to = to; a.dur = ms; a.t0 = millis(); a.kind = kind;
  if (a.from == to) { *var = to; a.on = false; return; }
  a.on = true;
}
static bool twStep(Tw& a, uint32_t now) {            // true while it moved something
  if (!a.on) return false;
  uint32_t e = now - a.t0;
  if (e >= a.dur) { *a.var = a.to; a.on = false; return true; }
  *a.var = a.from + (int)((int64_t)(a.to - a.from) * ease(a.kind, (int)(e * 1024 / a.dur)) / 1024);
  return true;
}

// ------------------------------------------------------------- dirty strips ---
#define NB (SCREEN_H / BAND_H)
static uint32_t dirty = 0;
static void dirtyAll() { dirty = (NB >= 32) ? 0xFFFFFFFFu : ((1u << NB) - 1); }
static void dirtyRows(int y0, int y1) {
  y0 = iclamp(y0, 0, SCREEN_H - 1); y1 = iclamp(y1, 0, SCREEN_H - 1);
  for (int b = y0 / BAND_H; b <= y1 / BAND_H; b++) dirty |= (1u << b);
}

// -------------------------------------------------------------- UI state ----
enum Mode { MD_SPLASH, MD_INTRO, MD_MAIN };
static Mode      mode = MD_SPLASH;
static uint32_t  renderNow = 0;
static bool      onList = false;

// screens: scrP 0 = Now Playing, 240 = PlayList (in between = sliding)
static int       scrP = 0;
static Tw        twScr;

// Now Playing
static char      cTitle[48] = "", cArtist[40] = "", cArtistFit[44] = "", cElapsed[12] = "0:00", cTotal[12] = "0:00";
static bool      nowCover = false;
static char      nowCoverPath[40] = "";
static int       nowTitleW = 0;
static uint32_t  nowTitleT0 = 0;
static int       lastSec = -1, lastBarPx = -1;
#define NOW_CX   ((SCREEN_W - COVER_PX) / 2)
#define NOW_CY   36

// PlayList
#define ROW_H      80
#define ROW_PITCH  86
#define LIST_TOP   44
#define LIST_H     (SCREEN_H - LIST_TOP)
static int       sel = 0, listOff = 0;
static Tw        twList;
struct RowCache { int idx; char title[48], artist[40], dur[8]; int tw; bool cur, selected; };
static RowCache  rowc[6];

// Overlays
static uint32_t  volHideAt = 0, toastHideAt = 0;
static bool      volShown = false, toastShown = false;
static char      toastTxt[160] = "";

// Menu
enum { MI_SHUFFLE, MI_BRIGHT, MI_BT, MI_SETTINGS, MI_SCREEN, MI_POWER, MI_COUNT };
static const char* MI_NAMES[MI_COUNT] = { "Shuffle Playlist", "Brightness", "Bluetooth", "Settings", "Screen Off", "Auto Off" };
static int       menuLevel = 0;          // 0 closed, 1 main, 2 themes, 3 bluetooth
static int       menuFocus = 0, themeFocus = 0;
static bool      brightEdit = false;
static bool      panelVisible = false;
static int       panelX = SCREEN_W, dimA = 0;
static int       pgX[3] = { 0, 144, 144 };        // page offsets inside the panel (main, themes, bluetooth)
static Tw        twPanel, twDim, twPg[3];
static int       themeScr = 0, btScr = 0;         // scroll offsets of the two lists
static Tw        twTheme, twBt;
static int       lastBrightTxt = -1;

// Bluetooth page: a status text + a short scrollable list of actions
// (normal: on/off, pair, forget;  pairing mode: the devices found + Cancel).
enum { BA_TOGGLE, BA_PAIR, BA_FORGET, BA_PICK, BA_CANCEL };
static char      cbStatus[128] = "", bStatusWrap[160] = "";
static uint8_t   btAct[BT_SCAN_MAX + 1], btArg[BT_SCAN_MAX + 1];
static char      btTxt[BT_SCAN_MAX + 1][BT_NAME_MAX + 4];
static char      btFit[BT_SCAN_MAX + 1][BT_NAME_MAX + 4];
static int       btRowN = 0, btFocus = 0;
static uint32_t  btForgetArmAt = 0;     // "Forget device" needs a second press within 4 s

// splash
static char      splashLine[96] = "Starting...", splashWrap[120] = "Starting...";
static int       splashPct = 0;

// input
static uint32_t  lastInputMs = 0, lastSeekMs = 0;
static uint8_t   swallowMask = 0;
static uint8_t   tapCnt[2] = {0, 0};
static uint32_t  tapAt[2]  = {0, 0};

#define MENU_W 144
#define LIST_ITEM_H 30
#define LIST_ITEM_PITCH 33

// scrolling text: waits 1 s, then moves at ~35 px/s, loops with a gap
#define MARQ_GAP 36
static int marqOff(uint32_t t0, int tw, int w) {
  if (tw <= w) return 0;
  uint32_t e = renderNow - t0;
  if (e < 1000) return 0;
  int cyc = tw + MARQ_GAP;
  return (int)(((e - 1000) * 35 / 1000) % cyc);
}
static bool marqPending = false;
static int mqX = 0, mqY = 0, mqW = 0;      // last scrolling-text box drawn (screen coords)
static void marqLabel(int id, const char* s, int tw, uint32_t t0, int x, int y, int w, uint32_t col) {
  mqX = x; mqY = y; mqW = w;
  int off = marqOff(t0, tw, w);
  drawRun(id, s, x - off, y, col, x, w);
  if (off > 0) drawRun(id, s, x - off + tw + MARQ_GAP, y, col, x, w);
}

// ============================================================ NOW PLAYING ===
static void updateNow() {
  int c = playerCurrent();
  lastSec = -1; lastBarPx = -1;
  nowTitleT0 = millis();
  if (c < 0) {
    strlcpy(cTitle, "No songs yet", sizeof cTitle);
    strlcpy(cArtist, "Add MP3s to the SD card", sizeof cArtist);
    strlcpy(cTotal, "0:00", sizeof cTotal);
    nowCover = false;
  } else {
    const Song& s = librarySong(c);
    strlcpy(cTitle, s.title, sizeof cTitle);
    strlcpy(cArtist, s.artist, sizeof cArtist);
    fmtTime(s.durSec, cTotal, sizeof cTotal);
    nowCover = s.hasCover;
    if (nowCover) libraryCoverPath(s, nowCoverPath, sizeof nowCoverPath, false);
  }
  nowTitleW = textW(F20, cTitle);
  fitInto(F14, cArtist, COVER_PX, cArtistFit, sizeof cArtistFit);
  dirtyAll();
}

static void updateNowTime() {
  uint32_t ms = playerPosMs();
  int sec = ms / 1000;
  if (sec != lastSec) {
    lastSec = sec;
    fmtTime(sec, cElapsed, sizeof cElapsed);
    dirtyRows(289, 304);
  }
  uint32_t d = playerDurSec() * 1000UL;
  int v = d ? (int)((uint64_t)ms * 1000 / d) : 0;
  if (v > 1000) v = 1000;
  int px = COVER_PX * v / 1000;
  if (px != lastBarPx) { lastBarPx = px; dirtyRows(277, 283); }
}

static void updateIcons() {
  static int lastKey = -1;
  int key = (int)playerState() | (gSettings.shuffle ? 4 : 0) | (btConnected() ? 8 : 0);
  if (key != lastKey) { lastKey = key; dirtyRows(0, 36); }
}

static void drawNow(int ox) {
  fill(ox, 0, SCREEN_W, SCREEN_H, TH->bg);
  label(F16, "Now Playing", ox, 9, SCREEN_W, COL_TEXT, AL_C);
  PlayerState ps = playerState();
  if (ps == PS_PLAYING) icoPlay(ox + 12, 13, 10, TH->accent);
  else if (ps == PS_PAUSED) icoPause(ox + 12, 13, 10, TH->accent);
  else icoStop(ox + 12, 13, 10, TH->accent);
  int rx = ox + SCREEN_W - 12;
  if (btConnected()) { icoBluetooth(rx - 6, 12, 12, TH->accent); rx -= 12; }
  if (gSettings.shuffle) icoShuffle(rx - 12, 14, 10, TH->accent);

  coverBox(ox + NOW_CX, NOW_CY, COVER_PX, 14, TH->bg, nowCover ? nowCoverPath : nullptr, 40);

  marqLabel(F20, cTitle, nowTitleW, nowTitleT0, ox + NOW_CX, 222, COVER_PX, COL_TEXT);
  label(F14, cArtistFit, ox + NOW_CX, 248, COVER_PX, COL_SUB);
  barDraw(ox + NOW_CX, 277, COVER_PX, 6, lastBarPx < 0 ? 0 : lastBarPx * 1000 / COVER_PX);
  label(F12, cElapsed, ox + NOW_CX, 289, 70, COL_TEXT);
  label(F12, cTotal, ox + NOW_CX + COVER_PX - 70, 289, 70, COL_TEXT, AL_R);
}

// ================================================================ PLAYLIST ===
static int maxOff() { int m = libraryCount() * ROW_PITCH - LIST_H + 4; return m > 0 ? m : 0; }

static RowCache& rowFor(int idx) {
  RowCache& r = rowc[idx % 6];
  bool cur = (idx == playerCurrent()), isSel = (idx == sel);
  if (r.idx != idx || r.cur != cur || r.selected != isSel) {
    r.idx = idx; r.cur = cur; r.selected = isSel;
    const Song& g = librarySong(idx);
    int id = F16;
    r.tw = textW(id, g.title);
    if (isSel) strlcpy(r.title, g.title, sizeof r.title); else fitInto(id, g.title, 104, r.title, sizeof r.title);
    fitInto(F12, g.artist, 104, r.artist, sizeof r.artist);
    fmtTime(g.durSec, r.dur, sizeof r.dur);
  }
  return r;
}
static void rowCacheReset() { for (int i = 0; i < 6; i++) rowc[i].idx = -1; }

static void drawList(int ox) {
  fill(ox, 0, SCREEN_W, SCREEN_H, TH->bg);
  fill(ox, 0, SCREEN_W, 38, TH->surface);
  label(F16, "PlayList", ox, 11, SCREEN_W, COL_TEXT, AL_C);
  int n = libraryCount();
  if (n == 0) {
    baseClip(ox, LIST_TOP, ox + SCREEN_W, SCREEN_H);
    static char wr[160]; static bool made = false;
    if (!made) { wrapInto(F14, "No songs yet.\n\nPut MP3 files in the\n/music folder of the\nSD card, then restart.", SCREEN_W - 40, wr, sizeof wr); made = true; }
    block(F14, wr, ox + 20, LIST_TOP + 90, SCREEN_W - 40, COL_SUB, AL_C);
    clipReset();
    return;
  }
  baseClip(ox, LIST_TOP, ox + SCREEN_W, SCREEN_H);
  int base = listOff / ROW_PITCH;
  for (int idx = base; idx < n && idx <= base + 4; idx++) {
    int ry = LIST_TOP + 4 + idx * ROW_PITCH - listOff;
    if (!vis(ry, ROW_H)) continue;
    RowCache& r = rowFor(idx);
    bool isSel = r.selected;
    int bw = isSel ? 2 : 1;
    uint32_t rowBg = isSel ? TH->surface : TH->bg;
    int rx = ox + 8;
    rrBorder(rx, ry, SCREEN_W - 16, ROW_H, 20, bw, isSel ? TH->accent : TH->border, rowBg);
    const Song& g = librarySong(idx);
    char cp[40]; const char* path = nullptr;
    if (g.hasCover) { libraryCoverPath(g, cp, sizeof cp, true); path = cp; }
    coverBox(rx + bw + 12, ry + bw + 14, THUMB_PX, 6, rowBg, path, 18);
    uint32_t tcol = r.cur ? TH->accent : COL_TEXT;
    if (isSel) marqLabel(F16, r.title, r.tw, nowTitleT0, rx + bw + 72, ry + bw + 15, 104, tcol);
    else label(F16, r.title, rx + bw + 72, ry + bw + 15, 104, tcol);
    label(F12, r.artist, rx + bw + 72, ry + bw + 42, 104, COL_SUB);
    label(F14, r.dur, rx + bw + SCREEN_W - 16 - 10 - 40, ry + bw + 31, 40, COL_TEXT, AL_R);
    if (r.cur) {
      int ix = rx + bw + SCREEN_W - 16 - 10 - 12, iy = ry + bw + 11;
      if (playerState() == PS_PAUSED) icoPause(ix, iy, 9, TH->accent); else icoPlay(ix, iy, 9, TH->accent);
    }
  }
  clipReset();
  // scroll indicator
  int total = n * ROW_PITCH;
  if (total > LIST_H) {
    int bh = LIST_H * LIST_H / total; if (bh < 20) bh = 20;
    int by = (LIST_H - bh) * listOff / (total - LIST_H);
    rr(ox + SCREEN_W - 4, LIST_TOP + by, 3, bh, 1, TH->accent);
  }
}

static void refreshRows() { rowCacheReset(); dirtyAll(); }

static void scrollToSel(bool animate) {
  int n = libraryCount();
  if (n == 0) { listOff = 0; twList.on = false; dirtyAll(); return; }
  int top = sel * ROW_PITCH, bot = top + ROW_H + 8;
  int off = listOff;
  if (twList.on) off = twList.to;
  if (top < off) off = top;
  else if (bot > off + LIST_H) off = bot - LIST_H;
  off = iclamp(off, 0, maxOff());
  if (!animate) { twList.on = false; listOff = off; dirtyAll(); return; }
  if (off == listOff && !twList.on) return;
  twStart(twList, &listOff, off, 160, EZ_OUT);
}

static void rebuildList() {
  int n = libraryCount();
  if (sel >= n) sel = n ? n - 1 : 0;
  if (listOff > maxOff()) listOff = maxOff();
  rowCacheReset();
  dirtyAll();
}

// ================================================================== MENU ====
static void startPageTw(int i, int to) { twStart(twPg[i], &pgX[i], to, MENU_ANIM_MS, EZ_OUT); }

static void scrollIntoView(int rowTop, int viewH, int* var, Tw& tw) {
  int cur = tw.on ? tw.to : *var;
  int bot = rowTop + LIST_ITEM_H;
  int off = cur;
  if (rowTop < off) off = rowTop - 3;
  else if (bot > off + viewH) off = bot - viewH + 3;
  if (off < 0) off = 0;
  if (off != cur) twStart(tw, var, off, 200, EZ_OUT);
}

static void updateBtFocus() {
  if (menuLevel == 3 && btFocus < btRowN) scrollIntoView(btFocus * LIST_ITEM_PITCH, SCREEN_H - 104, &btScr, twBt);
  dirtyAll();
}

static void btPut(int& n, uint8_t act, uint8_t arg, const char* txt) {
  btAct[n] = act; btArg[n] = arg;
  if (strncmp(btTxt[n], txt, sizeof btTxt[n] - 1)) {
    strlcpy(btTxt[n], txt, sizeof btTxt[n]);
    fitInto(F14, txt, 108, btFit[n], sizeof btFit[n]);
    if (menuLevel == 3) dirtyAll();
  }
  n++;
}

static void updateBtPage() {
  BtState st = btState();
  const char* saved = btSavedName();
  char s[128];
  switch (st) {
    case BT_OFF:
      if (btSkipText()[0])  snprintf(s, sizeof s, "%s", btSkipText());
      else if (saved[0])    snprintf(s, sizeof s, "Bluetooth is off.\nSaved:\n%.24s", saved);
      else                  snprintf(s, sizeof s, "Bluetooth is off.\nNo earphones paired.");
      break;
    case BT_SKIPPED:
      snprintf(s, sizeof s, "%s", btSkipText()[0] ? btSkipText() : "Bluetooth did not start.");
      break;
    case BT_PAIRING:
      if (btScanCount()) snprintf(s, sizeof s, "Found %d. Choose your\nearphones:", btScanCount());
      else               snprintf(s, sizeof s, "Searching...\nPut your earphones\nin pairing mode.\n(%u KB free)", (unsigned)(ESP.getFreeHeap() / 1024));
      break;
    case BT_SEARCHING:
      snprintf(s, sizeof s, "Looking for:\n%.24s\nTurn them on.", saved);
      break;
    default:
      snprintf(s, sizeof s, "Connected:\n%.24s", saved);
      break;
  }
  if (strcmp(cbStatus, s)) {
    strlcpy(cbStatus, s, sizeof cbStatus);
    wrapInto(F12, s, 126, bStatusWrap, sizeof bStatusWrap);
    if (menuLevel == 3) dirtyAll();
  }

  if (btForgetArmAt && millis() - btForgetArmAt >= 4000) { btForgetArmAt = 0; if (menuLevel == 3) dirtyAll(); }
  int n = 0;
  if (btPairing()) {
    for (int i = 0; i < btScanCount() && n < BT_SCAN_MAX; i++) btPut(n, BA_PICK, (uint8_t)i, btScanName(i));
    btPut(n, BA_CANCEL, 0, "Cancel");
  } else {
    btPut(n, BA_TOGGLE, 0, gSettings.bluetooth ? "Bluetooth: On" : "Bluetooth: Off");
    btPut(n, BA_PAIR, 0, saved[0] ? "Pair new device" : "Pair device");
    if (saved[0]) btPut(n, BA_FORGET, 0, btForgetArmAt ? "Play = confirm" : "Forget device");
  }
  bool moved = (n != btRowN);
  btRowN = n;
  if (btFocus >= btRowN) { btFocus = btRowN ? btRowN - 1 : 0; moved = true; }
  if (moved) { updateBtFocus(); dirtyAll(); }
}

// The stack is only started at boot, so every Bluetooth action saves and restarts the pod.
// Show a message first (the restart itself freezes the screen for a moment).
static void btBusy(const char* t) { uiSplash(t, 100); }

static void btActivate() {
  if (btFocus < 0 || btFocus >= btRowN) return;
  switch (btAct[btFocus]) {
    case BA_TOGGLE:
      btBusy(gSettings.bluetooth ? "Turning Bluetooth off..." : "Turning Bluetooth on...");
      btSetEnabled(!gSettings.bluetooth);
      break;
    case BA_PAIR:
      btBusy("Restarting to pair...");
      btRequestPairing();
      break;
    case BA_FORGET:
      if (btForgetArmAt && millis() - btForgetArmAt < 4000) { btBusy("Forgetting device..."); btForget(); }
      else { btForgetArmAt = millis(); updateBtPage(); dirtyAll(); }
      break;
    case BA_PICK:
      btBusy("Saving your earphones...");
      btChoose(btArg[btFocus]);
      break;
    case BA_CANCEL:
      btBusy("Restarting...");
      btCancelPairing();
      break;
  }
}

static void updateMenuTexts() {
  static BtState lastBs = (BtState)99; static bool lastSh = false, lastTh = false;
  BtState bs = btState();
  if (bs != lastBs || lastSh != gSettings.shuffle || lastBrightTxt != gSettings.brightness || lastTh != (bool)gSettings.theme) {
    lastBs = bs; lastSh = gSettings.shuffle; lastBrightTxt = gSettings.brightness; lastTh = gSettings.theme;
    if (menuLevel == 1) dirtyAll();
  }
  updateBtPage();
}

static void updateMenuFocus() { dirtyAll(); updateBtFocus(); }

static int pageIdx(int level) { return level == 2 ? 1 : level == 3 ? 2 : 0; }

static void gotoPage(int level) {
  if (level == menuLevel) return;
  bool fwd = level > menuLevel;
  int in = pageIdx(level), out = pageIdx(menuLevel);
  pgX[in] = fwd ? MENU_W : -MENU_W; startPageTw(in, 0);
  startPageTw(out, fwd ? -MENU_W : MENU_W);
  menuLevel = level;
  if (level == 2) {
    themeFocus = gSettings.theme;
    scrollIntoView(themeFocus * LIST_ITEM_PITCH, SCREEN_H - 40, &themeScr, twTheme);
  }
  if (level == 3) { btFocus = 0; btForgetArmAt = 0; btScr = 0; twBt.on = false; updateBtPage(); }
  updateMenuFocus(); updateMenuTexts();
}

static void openMenu() {
  if (menuLevel) return;
  menuLevel = 1; menuFocus = 0; brightEdit = false;
  pgX[0] = 0; pgX[1] = MENU_W; pgX[2] = MENU_W;
  for (int i = 0; i < 3; i++) twPg[i].on = false;
  panelVisible = true;
  updateMenuTexts(); updateMenuFocus();
  twStart(twPanel, &panelX, SCREEN_W - MENU_W, MENU_ANIM_MS, EZ_OUT);
  twStart(twDim, &dimA, 150, MENU_ANIM_MS, EZ_LIN);
  dirtyAll();
}

static void closeMenu() {
  if (!menuLevel) return;
  brightEdit = false; menuLevel = 0;
  twStart(twPanel, &panelX, SCREEN_W, MENU_ANIM_MS, EZ_IN);
  twStart(twDim, &dimA, 0, MENU_ANIM_MS, EZ_LIN);
  dirtyAll();
}

void uiOpenBluetooth() {                 // boot in pairing mode: show the device list right away
  openMenu();
  gotoPage(3);
}

// ---- drawing the sidebar
static void menuItem(int x, int y, int w, int h, bool selected) {
  rrBorder(x, y, w, h, 6, selected ? 2 : 1, selected ? TH->accent : TH->border, selected ? TH->surface : TH->bg);
}

static void drawPageMain(int px) {
  label(F24, "Menu", px + 14, 8, 120, COL_TEXT);
  for (int i = 0; i < MI_COUNT; i++) {
    int y = 40 + i * 44;
    bool selected = (i == menuFocus && menuLevel == 1) || (i == MI_BRIGHT && brightEdit);
    menuItem(px + 8, y, 128, 42, selected);
    int bw = selected ? 2 : 1;
    label(F14, MI_NAMES[i], px + 8 + bw + 10, y + bw + 5, 108, COL_TEXT);
    char sub[32]; uint32_t sc = COL_SUB; bool showSub = true;
    sub[0] = 0;
    if (i == MI_SHUFFLE) { strcpy(sub, gSettings.shuffle ? "On" : "Off"); if (gSettings.shuffle) sc = TH->accent; }
    else if (i == MI_BRIGHT) {
      if (brightEdit) {
        showSub = false;
        barDraw(px + 8 + bw + 10, y + bw + 30, 90, 8, gSettings.brightness * 10);
        snprintf(sub, sizeof sub, "%d%%", gSettings.brightness);
        label(F12, sub, px + 8 + bw + 76, y + bw + 5, 42, COL_TEXT, AL_R);
      } else snprintf(sub, sizeof sub, "%d%%", gSettings.brightness);
    } else if (i == MI_BT) {
      BtState bs = btState();
      strcpy(sub, bs == BT_CONNECTED ? "Connected" : bs == BT_SEARCHING ? "Searching" : bs == BT_PAIRING ? "Pairing"
                : bs == BT_SKIPPED ? "Not started" : "Off");
      if (bs != BT_OFF && bs != BT_SKIPPED) sc = TH->accent;
    } else if (i == MI_SCREEN) strlcpy(sub, powerScreenText(), sizeof sub);
    else if (i == MI_POWER) strlcpy(sub, powerAutoOffText(), sizeof sub);
    else strlcpy(sub, THEMES[gSettings.theme].name, sizeof sub);
    if (showSub) label(F12, sub, px + 8 + bw + 10, y + bw + 25, 108, sc);
  }
}

static void drawPageThemes(int px) {
  label(F24, "Themes", px + 14, 8, 120, COL_TEXT);
  baseClip(clL, 40, clR, SCREEN_H);
  for (int i = 0; i < THEME_N; i++) {
    int y = 40 + i * LIST_ITEM_PITCH - themeScr;
    if (!vis(y, LIST_ITEM_H)) continue;
    bool selected = (i == themeFocus && menuLevel == 2);
    menuItem(px + 8, y, 128, LIST_ITEM_H, selected);
    int bw = selected ? 2 : 1;
    disc(px + 8 + bw + 9 + 8, y + bw + 6 + 8, 8, THEMES[i].accent);
    label(F14, THEMES[i].name, px + 8 + bw + 34, y + bw + 6, 70, COL_TEXT);
    if (i == gSettings.theme) icoCheck(px + 8 + bw + 104, y + bw + 8, 10, TH->accent);
  }
  baseClip(clL, 0, clR, SCREEN_H);
}

static void drawPageBt(int px) {
  label(F24, "Bluetooth", px + 14, 8, 120, COL_TEXT);
  block(F12, bStatusWrap, px + 10, 40, 126, TH->accent, AL_L);
  baseClip(clL, 104, clR, SCREEN_H);
  for (int i = 0; i < btRowN; i++) {
    int y = 104 + i * LIST_ITEM_PITCH - btScr;
    if (!vis(y, LIST_ITEM_H)) continue;
    bool selected = (i == btFocus && menuLevel == 3);
    menuItem(px + 8, y, 128, LIST_ITEM_H, selected);
    int bw = selected ? 2 : 1;
    label(F14, btFit[i], px + 8 + bw + 10, y + bw + 6, 108, COL_TEXT);
  }
  baseClip(clL, 0, clR, SCREEN_H);
}

static void drawMenu() {
  if (!panelVisible) return;
  if (dimA > 0) gfxRectAlpha(0, 0, SCREEN_W, BAND_H, dimA, 0x000000);
  int px = panelX;
  baseClip(px, 0, SCREEN_W, SCREEN_H);
  fill(px, 0, MENU_W, SCREEN_H, TH->bg);
  fill(px, 0, 1, SCREEN_H, TH->border);
  if (pgX[0] > -MENU_W && pgX[0] < MENU_W) drawPageMain(px + pgX[0]);
  if (pgX[1] > -MENU_W && pgX[1] < MENU_W) drawPageThemes(px + pgX[1]);
  if (pgX[2] > -MENU_W && pgX[2] < MENU_W) drawPageBt(px + pgX[2]);
  clipReset();
}

// --------------------------------------------------------------- overlays ---
void uiToast(const char* text) {
  if (!gfxBuf()) return;
  wrapInto(F14, text, SCREEN_W - 52, toastTxt, sizeof toastTxt);
  toastShown = true;
  toastHideAt = millis() + 2200;
  dirtyRows(SCREEN_H - 78, SCREEN_H - 26);
}

static void showVolume() {
  volShown = true;
  volHideAt = millis() + 1300;
  dirtyRows(44, 72);
}

static void drawOverlays() {
  if (volShown) {
    int x = (SCREEN_W - 150) / 2, y = 44;
    pill(x, y, 150, 28, 14, 204);
    icoSpeaker(x + 12, y + 7, 14, COL_TEXT);
    char t[8]; snprintf(t, sizeof t, "%d%%", gSettings.volume);
    label(F14, t, x + 12 + 18, y + 6, 40, COL_TEXT);
    barDraw(x + 74, y + 10, 66, 8, gSettings.volume * 10);
  }
  if (toastShown) {
    int x = 16, y = SCREEN_H - 78, w = SCREEN_W - 32, h = 52;
    pill(x, y, w, h, 14, 230);
    int lines = 1; for (const char* p = toastTxt; *p; p++) if (*p == '\n') lines++;
    block(F14, toastTxt, x + 10, y + 8, w - 20, COL_TEXT, AL_C);
    (void)lines;
  }
}

// ================================================================= SPLASH ===
void uiSplash(const char* line, int pct) {
  if (!gfxBuf()) return;
  strlcpy(splashLine, line, sizeof splashLine);
  wrapInto(F14, splashLine, SCREEN_W - 40, splashWrap, sizeof splashWrap);
  splashPct = pct;
  if (mode == MD_SPLASH) dirtyRows(150, 200);      // only the text and the bar change while loading
  else { mode = MD_SPLASH; dirtyAll(); }
  uiRender();
}

static void drawSplash() {
  fill(0, 0, SCREEN_W, SCREEN_H, TH->bg);
  label(F28, "iPod", 0, 110, SCREEN_W, TH->accent, AL_C);
  block(F14, splashWrap, 20, 160, SCREEN_W - 40, COL_SUB, AL_C);
  barDraw(40, 190, SCREEN_W - 80, 6, splashPct * 10);
}

// ================================================================== INTRO ====
#if INTRO_ENABLED
static uint32_t introT = 0;
static int      introHelloY = 0, introNameY = 0;

static void drawHeart(int x0, int y0, uint32_t col, int opa) {
  if (opa <= 0 || !vis(y0, HEART_H)) return;
  int r0 = imax(imax(BY, clT), y0) - y0, r1 = imin(imin(BY + BAND_H, clB), y0 + HEART_H) - y0;
  uint16_t* buf = gfxBuf();
  const int stride = (HEART_W + 1) / 2;
  for (int r = r0; r < r1; r++) {
    uint16_t* dst = buf + (y0 + r - BY) * SCREEN_W + x0;
    const uint8_t* src = heart_alpha + r * stride;
    for (int x = 0; x < HEART_W; x++) {
      uint8_t byte = pgm_read_byte(src + (x >> 1));
      int a4 = (x & 1) ? (byte & 15) : (byte >> 4);
      if (!a4) continue;
      blendRaw(dst + x, col, a4 * 17 * opa / 255);
    }
  }
}

__attribute__((unused)) static int introPhase(int t, int delay, int dur, int kind) {      // 0..255 over [delay, delay+dur]
  if (t <= delay) return 0;
  if (t >= delay + dur) return 255;
  return ease(kind, (t - delay) * 1024 / dur) * 255 / 1024;
}
__attribute__((unused)) static int pingPong(int t, int delay, int half, int a, int b) {   // a <-> b forever, ease in-out
  if (t < delay) return a;
  int cyc = (t - delay) % (2 * half);
  int p = cyc < half ? cyc : 2 * half - cyc;
  return a + (b - a) * ease(EZ_INOUT, p * 1024 / half) / 1024;
}

static void drawIntro() {                           // plain: the heart and "Hello <name>", no fades or movement
  uint32_t bg = TH->bg, ac = TH->accent;
  fill(0, 0, SCREEN_W, SCREEN_H, bg);
  drawHeart(10, 60, ac, 229);
  label(FPAC, "Hello", 0, introHelloY, SCREEN_W, COL_TEXT, AL_C);
  label(FPAC, INTRO_NAME, 0, introNameY, SCREEN_W, ac, AL_C);
}

void uiIntro() {
  uint32_t heapBefore = ESP.getFreeHeap();
  fontLoad(FPAC, fpac_vlw, sizeof fpac_vlw, 30, 0, FPAC_ASCENT);
  int helloW = textW(FPAC, "Hello"), nameW = textW(FPAC, INTRO_NAME);
  Serial.printf("intro widths: Hello=%d px, %s=%d px\n", helloW, INTRO_NAME, nameW);
  int lift = (helloW > 150 || nameW > 135) ? 10 : 0;
  introHelloY = 118 - uf[FPAC].lh / 2 - lift;
  introNameY  = 166 - uf[FPAC].lh / 2 - lift;

  mode = MD_INTRO;
  uint32_t lastMs = millis();
  introT = 0;
  bool skip = false;
  while (introT < (uint32_t)INTRO_MS) {
    uint32_t nowMs = millis();
    if (!gShotHold) introT += nowMs - lastMs;   // a USB snapshot pauses the intro clock
    lastMs = nowMs;
    shotPoll();
    buttonsPoll();
    BtnEvent e;
    while (buttonsGet(e)) { if (e.type == BE_PRESS) skip = true; }
    if (skip) break;
    dirtyAll();
    uiRender();
    delay(1);
  }
  uiSplash("Loading music...", 0);          // hand over to the real boot screen
  gfxFontFree(uf[FPAC].f);                  // give the font tables back
  Serial.printf("intro heap %u -> %u\n", heapBefore, ESP.getFreeHeap());
}
#endif // INTRO_ENABLED

// ================================================================ RENDER =====
static void drawMain() {
  int p = scrP;
  if (p > 0) drawList(SCREEN_W - p);
  if (p < SCREEN_W) drawNow(-p);
  drawMenu();
  drawOverlays();
}

static void renderBand(int b) {
  BY = b * BAND_H;
  clipReset();
  switch (mode) {
    case MD_SPLASH: drawSplash(); break;
#if INTRO_ENABLED
    case MD_INTRO:  drawIntro(); break;
#endif
    default:        drawMain(); break;
  }
  clipReset();
  displayPushBand(BY);
}

void uiInvalidateAll() { dirtyAll(); }

void uiRender() {
  if (!gfxBuf()) return;
  if (!dirty && marqPending) {
    // scrolling title only: redraw just its text box, no SD access, so audio reads are never starved
    marqPending = false;
    renderNow = millis();
    int ry0 = imax(mqY - 1, 0), ry1 = imin(mqY + 25, SCREEN_H);
    noSD = true;
    for (int b = ry0 / BAND_H; b <= (ry1 - 1) / BAND_H; b++) {
      BY = b * BAND_H;
      clipReset();
      drawMain();
      clipReset();
      int a = imax(ry0, BY), z = imin(ry1, BY + BAND_H);
      displayPushRect(mqX, a, mqW, z - a, a - BY);
    }
    noSD = false;
    return;
  }
  if (!dirty) return;
  marqPending = false;
  renderNow = millis();
  uint32_t d = dirty; dirty = 0;
  for (int b = 0; b < NB; b++) if (d & (1u << b)) renderBand(b);
  imgClose();
}

void uiInit() {
  gfxBegin(displayBand(), SCREEN_W, BAND_H);
  fontsInit();
  applyTheme(gSettings.theme);
  rowCacheReset();
  btTxt[0][0] = 0;
  for (int i = 0; i <= BT_SCAN_MAX; i++) btTxt[i][0] = 0;
  mode = MD_SPLASH;
  updateMenuTexts(); updateMenuFocus();
  dirtyAll();
}

void uiLogMemory() {
  Serial.printf("[ui] TFT_eSPI strips: %d x %d px = %u B strip buffer, no GUI memory pool. heap free %u, largest block %u\n",
                SCREEN_W, BAND_H, (unsigned)(SCREEN_W * BAND_H * 2), (unsigned)ESP.getFreeHeap(),
                (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL));
}

void uiLibraryChanged() {
  rebuildList();
  updateNow();
}

void uiStart() {
  rebuildList();
  updateNow(); updateNowTime(); updateIcons();
  onList = false; scrP = 0; twScr.on = false;
  mode = MD_MAIN;
  lastInputMs = millis();
  displayOn();
  dirtyAll();
  uiRender();
}

// ================================================================= INPUT ====
static void showScreen(bool list) {
  if (list == onList) return;
  onList = list;
  if (list) {
    sel = playerCurrent() >= 0 ? playerCurrent() : 0;
    listOff = 0; twList.on = false; rebuildList(); scrollToSel(false);
    nowTitleT0 = millis();
  }
  if (SCREEN_ANIM_MS > 0) twStart(twScr, &scrP, list ? SCREEN_W : 0, SCREEN_ANIM_MS, EZ_OUT);
  else scrP = list ? SCREEN_W : 0;
  dirtyAll();
}

static bool playAllowed() {
  if (btPairing()) { uiToast("Choose your earphones\nfirst (Menu > Bluetooth)."); return false; }
  return true;
}

static void changeVolume(int d) {
  playerSetVolume((int)gSettings.volume + d);
  showVolume();
}

static void changeBrightness(int d) {
  int b = (int)gSettings.brightness + d;
  if (b < BRIGHT_MIN_PCT) b = BRIGHT_MIN_PCT;
  if (b > 100) b = 100;
  gSettings.brightness = b; settingsDirty();
  displaySetBrightness(b);
  updateMenuTexts(); dirtyAll();
}

static void activateItem() {
  switch (menuFocus) {
    case MI_SHUFFLE:
      playerSetShuffle(!gSettings.shuffle); updateMenuTexts(); updateIcons(); dirtyAll();
      break;
    case MI_BRIGHT:
      brightEdit = true; updateMenuFocus();
      break;
    case MI_BT:
      gotoPage(3);
      break;
    case MI_SETTINGS:
      gotoPage(2);
      break;
    case MI_SCREEN: powerCycleScreen(); lastInputMs = millis(); dirtyAll(); break;
    case MI_POWER:  powerCycleAutoOff(); dirtyAll(); break;
  }
}

static void menuEvent(const BtnEvent& e) {
  bool press = (e.type == BE_PRESS), rep = (e.type == BE_REPEAT);
  if (!press && !rep) return;
  if (e.id == BTN_VOLUP) { changeVolume(VOLUME_STEP); return; }
  if (e.id == BTN_VOLDN) { changeVolume(-VOLUME_STEP); return; }
  if (brightEdit) {
    if (e.id == BTN_UP)   changeBrightness(BRIGHT_STEP_PCT);
    else if (e.id == BTN_DOWN) changeBrightness(-BRIGHT_STEP_PCT);
    else if (press && (e.id == BTN_BACK || e.id == BTN_PLAY || e.id == BTN_HOME)) { brightEdit = false; updateMenuFocus(); }
    return;
  }
  if (menuLevel == 1) {
    if (e.id == BTN_UP)   { menuFocus = (menuFocus + MI_COUNT - 1) % MI_COUNT; updateMenuFocus(); }
    else if (e.id == BTN_DOWN) { menuFocus = (menuFocus + 1) % MI_COUNT; updateMenuFocus(); }
    else if (press && e.id == BTN_PLAY) activateItem();
    else if (press && (e.id == BTN_BACK || e.id == BTN_HOME)) closeMenu();
  } else if (menuLevel == 2) {
    if (e.id == BTN_UP || e.id == BTN_DOWN) {
      themeFocus = (themeFocus + (e.id == BTN_UP ? THEME_N - 1 : 1)) % THEME_N;
      scrollIntoView(themeFocus * LIST_ITEM_PITCH, SCREEN_H - 40, &themeScr, twTheme);
      updateMenuFocus();
    }
    else if (press && e.id == BTN_PLAY) { gSettings.theme = themeFocus; settingsDirty(); applyTheme(themeFocus); updateMenuFocus(); updateMenuTexts(); }
    else if (press && e.id == BTN_BACK) gotoPage(1);
    else if (press && e.id == BTN_HOME) closeMenu();
  } else if (menuLevel == 3) {                              // ---- Bluetooth page
    if (e.id == BTN_UP && btRowN)        { btFocus = (btFocus + btRowN - 1) % btRowN; btForgetArmAt = 0; updateBtFocus(); updateBtPage(); }
    else if (e.id == BTN_DOWN && btRowN) { btFocus = (btFocus + 1) % btRowN; btForgetArmAt = 0; updateBtFocus(); updateBtPage(); }
    else if (press && e.id == BTN_PLAY) btActivate();
    else if (press && e.id == BTN_BACK) { if (btPairing()) { btBusy("Restarting..."); btCancelPairing(); } else gotoPage(1); }
    else if (press && e.id == BTN_HOME) closeMenu();
  }
}

static void screenEvent(const BtnEvent& e) {
  bool press = (e.type == BE_PRESS), rep = (e.type == BE_REPEAT);
  uint32_t now = millis();
  if (press && e.id == BTN_HOME) { openMenu(); return; }
  if (press && e.id == BTN_BACK) { showScreen(!onList); return; }
  if ((press || rep) && e.id == BTN_VOLUP) { changeVolume(VOLUME_STEP); return; }
  if ((press || rep) && e.id == BTN_VOLDN) { changeVolume(-VOLUME_STEP); return; }

  if (!onList) {                                           // ---- Now Playing
    if (press && e.id == BTN_PLAY) { if (playAllowed()) playerToggle(); return; }
    if (e.id == BTN_UP || e.id == BTN_DOWN) {
      int k = (e.id == BTN_UP) ? 0 : 1;
      if (rep && now - lastSeekMs >= SEEK_REPEAT_MS) { lastSeekMs = now; playerSeekRel(k == 0 ? SEEK_STEP_MS : -SEEK_STEP_MS); }
      if (e.type == BE_RELEASE) {
        if (e.heldMs < BTN_REPEAT_DELAY_MS) {
          if (tapCnt[k] > 0 && now - tapAt[k] <= TAP_GAP_MS) tapCnt[k]++; else tapCnt[k] = 1;
          tapAt[k] = now;
          if (tapCnt[k] >= 3) { tapCnt[k] = 0; if (playAllowed()) { if (k == 0) playerNext(); else playerPrev(); } }
        } else tapCnt[k] = 0;
      }
    }
  } else {                                                  // ---- PlayList
    int n = libraryCount();
    if ((press || rep) && e.id == BTN_UP   && n) { if (sel > 0)     { sel--; nowTitleT0 = now; refreshRows(); scrollToSel(true); } }
    if ((press || rep) && e.id == BTN_DOWN && n) { if (sel < n - 1) { sel++; nowTitleT0 = now; refreshRows(); scrollToSel(true); } }
    if (press && e.id == BTN_PLAY && n) {
      if (!playAllowed()) return;
      if (sel == playerCurrent() && playerState() != PS_STOPPED) playerToggle(); else playerPlayIndex(sel);
      refreshRows(); updateIcons();
    }
  }
}

// ================================================================== LOOP ====
void uiLoop() {
  uint32_t now = millis();
  buttonsPoll();

  BtnEvent e;
  while (buttonsGet(e)) {
    uint8_t bit = 1 << e.id;
    if (!displayIsOn()) {
      if (e.type == BE_PRESS) { displayOn(); swallowMask |= bit; lastInputMs = now; dirtyAll(); }
      continue;
    }
    if (swallowMask & bit) { if (e.type == BE_RELEASE) swallowMask &= ~bit; continue; }
    lastInputMs = now;
    if (menuLevel) menuEvent(e); else screenEvent(e);
  }
  { uint32_t so = powerScreenOffMs();
    if (displayIsOn() && so && now - lastInputMs > so) displayOff(); }
  { uint32_t am = powerAutoOffMin();                 // idle (not playing) for N minutes -> deep sleep
    if (am && playerState() != PS_PLAYING && now - lastInputMs > am * 60000UL) powerSleepNow(); }

  playerLoop();

  static uint32_t lastTick = 0;
  static PlayerState lastPs = PS_STOPPED;
  if (now - lastTick >= 120) {
    lastTick = now;
    if (playerTakeChanged()) { updateNow(); refreshRows(); }
    if (playerState() != lastPs) { lastPs = playerState(); refreshRows(); }
    updateNowTime(); updateIcons();
    if (volHideAt && now > volHideAt) { volHideAt = 0; volShown = false; dirtyRows(44, 72); }
    if (toastHideAt && now > toastHideAt) { toastHideAt = 0; toastShown = false; dirtyRows(SCREEN_H - 78, SCREEN_H - 26); }
    if (menuLevel) updateMenuTexts();
  }

  // animations
  bool moved = false;
  moved |= twStep(twScr, now);
  moved |= twStep(twPanel, now);
  moved |= twStep(twDim, now);
  for (int i = 0; i < 3; i++) moved |= twStep(twPg[i], now);
  moved |= twStep(twTheme, now);
  moved |= twStep(twBt, now);
  bool listMoved = twStep(twList, now);
  if (moved) dirtyAll();
  else if (listMoved) dirtyRows(LIST_TOP, SCREEN_H - 1);
  if (panelVisible && menuLevel == 0 && !twPanel.on && panelX >= SCREEN_W) { panelVisible = false; dirtyAll(); }

  // scrolling titles need a redraw every frame while they move
  static uint32_t lastMarq = 0;
  if (now - lastMarq >= 50) {
    lastMarq = now;
    if (mode == MD_MAIN && scrP == 0 && !menuLevel && nowTitleW > COVER_PX) marqPending = true;
    if (mode == MD_MAIN && onList && scrP == SCREEN_W && !menuLevel && libraryCount()) {
      if (rowFor(sel).tw > 104) marqPending = true;
    }
  }

  if (displayIsOn()) uiRender();
}
