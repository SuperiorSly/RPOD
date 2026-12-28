#pragma once
// Tiny drawing layer for the strip renderer: it draws straight into the RGB565 strip buffer
// (panel byte order, i.e. byte-swapped, exactly what TFT_eSPI's 16-bit sprite stores).
// Only what the UI needs: rectangles, anti-aliased rounded rectangles / circles, lines,
// triangles, translucent fills and smooth (anti-aliased) text from the VLW font tables in flash.
// It uses no RAM besides a few bytes per font.
#include <Arduino.h>

void gfxBegin(uint16_t* buf, int w, int h);                 // the strip buffer (w x h pixels)
void gfxClip(int x, int y, int w, int h);                   // clip rectangle in strip coordinates
uint16_t* gfxBuf();

static inline uint16_t gfxRaw(uint32_t rgb) {               // 0xRRGGBB -> RGB565 in panel byte order
  uint16_t c = (uint16_t)(((rgb >> 8) & 0xF800) | ((rgb >> 5) & 0x07E0) | ((rgb >> 3) & 0x001F));
  return (uint16_t)((c >> 8) | (c << 8));
}
void gfxBlend(uint16_t* p, uint32_t rgb, int a);            // a = 0..255
void gfxFillRect(int x, int y, int w, int h, uint32_t rgb);
void gfxRectAlpha(int x, int y, int w, int h, int a, uint32_t rgb);
void gfxRoundRect(int x, int y, int w, int h, int r, uint32_t rgb);   // anti-aliased
void gfxCircle(int cx, int cy, int r, uint32_t rgb);                  // anti-aliased
void gfxLine(int x0, int y0, int x1, int y1, uint32_t rgb);
void gfxTriangle(int x0, int y0, int x1, int y1, int x2, int y2, uint32_t rgb);

// smooth font = VLW data kept in flash
struct GfxFont {
  const uint8_t* d = nullptr;
  uint16_t  count = 0;
  int       maxAscent = 0, spaceW = 0;
  uint32_t* bmp = nullptr;      // offset of every glyph bitmap
  bool      ok = false;
};
bool gfxFontLoad(GfxFont& f, const uint8_t* data);
void gfxFontFree(GfxFont& f);                                // give the offset table back
int  gfxTextWidth(const GfxFont& f, const char* s);
// draws with the same origin the previous library used: y = top of the line, baseline = y + maxAscent
void gfxDrawText(const GfxFont& f, const char* s, int x, int y, uint32_t rgb);
