#include "gfx.h"
#include <math.h>
#include <stdlib.h>

static uint16_t* P = nullptr;
static int W = 0, H = 0;
static int cx0 = 0, cy0 = 0, cx1 = 0, cy1 = 0;     // clip, half-open

void gfxBegin(uint16_t* buf, int w, int h) { P = buf; W = w; H = h; cx0 = 0; cy0 = 0; cx1 = w; cy1 = h; }
uint16_t* gfxBuf() { return P; }
void gfxClip(int x, int y, int w, int h) {
  cx0 = x < 0 ? 0 : x; cy0 = y < 0 ? 0 : y;
  cx1 = x + w > W ? W : x + w; cy1 = y + h > H ? H : y + h;
}

void gfxBlend(uint16_t* p, uint32_t col, int a) {
  if (a <= 0) return;
  if (a >= 255) { *p = gfxRaw(col); return; }
  uint16_t v = __builtin_bswap16(*p);
  int r = (v >> 8) & 0xF8, g = (v >> 3) & 0xFC, b = (v << 3) & 0xF8;
  int cr = (col >> 16) & 255, cg = (col >> 8) & 255, cb = col & 255;
  r += ((cr - r) * a) / 255; g += ((cg - g) * a) / 255; b += ((cb - b) * a) / 255;
  *p = __builtin_bswap16((uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)));
}

static inline void span(int x, int y, int w, uint16_t raw) {          // clipped solid horizontal span
  if (y < cy0 || y >= cy1) return;
  int x1 = x + w; if (x < cx0) x = cx0; if (x1 > cx1) x1 = cx1;
  uint16_t* p = P + y * W + x;
  for (int i = x; i < x1; i++) *p++ = raw;
}
static inline void px(int x, int y, uint32_t rgb, int a) {
  if (x < cx0 || x >= cx1 || y < cy0 || y >= cy1) return;
  gfxBlend(P + y * W + x, rgb, a);
}

void gfxFillRect(int x, int y, int w, int h, uint32_t rgb) {
  uint16_t raw = gfxRaw(rgb);
  for (int j = 0; j < h; j++) span(x, y + j, w, raw);
}
void gfxRectAlpha(int x, int y, int w, int h, int a, uint32_t rgb) {
  int x1 = x + w, y1 = y + h;
  if (x < cx0) x = cx0; if (y < cy0) y = cy0; if (x1 > cx1) x1 = cx1; if (y1 > cy1) y1 = cy1;
  for (int j = y; j < y1; j++) for (int i = x; i < x1; i++) gfxBlend(P + j * W + i, rgb, a);
}

// coverage 0..255 of a pixel whose centre is (dx,dy) away from a circle centre, for radius r
static inline int cover(float dx, float dy, float r, float grow = 0.5f) {
  float d = sqrtf(dx * dx + dy * dy);
  float c = r - d + grow;
  return c <= 0 ? 0 : (c >= 1 ? 255 : (int)(c * 255.0f));
}

void gfxCircle(int cx, int cy, int r, uint32_t rgb) {
  uint16_t raw = gfxRaw(rgb);
  for (int dy = -r; dy <= r; dy++) {
    int y = cy + dy;
    if (y < cy0 || y >= cy1) continue;
    float t = (float)(r - 1) * (r - 1) - (float)dy * dy;
    int inner = (r >= 1 && t > 0) ? (int)sqrtf(t) : -1;   // half width of the fully covered part of this row
    if (inner >= 0) span(cx - inner, y, 2 * inner + 1, raw);
    int from = inner >= 0 ? inner + 1 : 0;
    for (int dx = from; dx <= r; dx++) {
      int a = cover((float)dx, (float)dy, (float)r, 1.0f);   // discs come out half a pixel larger, like the previous renderer
      if (!a) continue;
      px(cx + dx, y, rgb, a);
      if (dx) px(cx - dx, y, rgb, a);
    }
  }
}

void gfxRoundRect(int x, int y, int w, int h, int r, uint32_t rgb) {
  if (w <= 0 || h <= 0) return;
  if (r > w / 2) r = w / 2;
  if (r > h / 2) r = h / 2;
  uint16_t raw = gfxRaw(rgb);
  if (r <= 0) { gfxFillRect(x, y, w, h, rgb); return; }
  for (int j = 0; j < h; j++) {
    int yy = y + j;
    if (yy < cy0 || yy >= cy1) continue;
    int dyc = j < r ? r - j : (j >= h - r ? j - (h - r) + 1 : 0);   // rows inside a corner: distance index
    if (!dyc) { span(x, yy, w, raw); continue; }
    float fy = (float)dyc - 0.5f;                    // distance of this row centre from the corner centre line
    // solid middle part of the row
    float t = (float)(r - 1) * (r - 1) - fy * fy;
    int inner = t > 0 ? (int)sqrtf(t) : -1;          // number of fully covered pixels from the corner centre outward
    int solidL = x + r, solidR = x + w - r;          // pixels between the two corner centres are always solid
    span(solidL, yy, solidR - solidL, raw);
    for (int i = 0; i < r; i++) {                    // i = pixel distance from the inner edge of the corner
      float fx = (float)i + 0.5f;
      int a = (i < inner) ? 255 : cover(fx, fy, (float)r);
      if (!a) continue;
      px(solidL - 1 - i, yy, rgb, a);
      px(solidR + i, yy, rgb, a);
    }
  }
}

void gfxLine(int x0, int y0, int x1, int y1, uint32_t rgb) {
  uint16_t raw = gfxRaw(rgb);
  int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
  int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
  int err = dx + dy;
  for (;;) {
    if (x0 >= cx0 && x0 < cx1 && y0 >= cy0 && y0 < cy1) P[y0 * W + x0] = raw;
    if (x0 == x1 && y0 == y1) break;
    int e2 = 2 * err;
    if (e2 >= dy) { err += dy; x0 += sx; }
    if (e2 <= dx) { err += dx; y0 += sy; }
  }
}

void gfxTriangle(int x0, int y0, int x1, int y1, int x2, int y2, uint32_t rgb) {
  uint16_t raw = gfxRaw(rgb);
  int ymin = min(y0, min(y1, y2)), ymax = max(y0, max(y1, y2));
  int X[3] = {x0, x1, x2}, Y[3] = {y0, y1, y2};
  for (int y = ymin; y <= ymax; y++) {
    int lo = 100000, hi = -100000;
    for (int e = 0; e < 3; e++) {
      int ax = X[e], ay = Y[e], bx = X[(e + 1) % 3], by = Y[(e + 1) % 3];
      if (ay == by) { if (y == ay) { lo = min(lo, min(ax, bx)); hi = max(hi, max(ax, bx)); } continue; }
      if (y < min(ay, by) || y > max(ay, by)) continue;
      int xi = ax + (int)((((long)(y - ay) * (bx - ax)) * 2 + (by - ay)) / (2L * (by - ay)));
      lo = min(lo, xi); hi = max(hi, xi);
    }
    if (hi >= lo) span(lo, y, hi - lo + 1, raw);
  }
}

// ----------------------------------------------------------------- VLW text ---
static inline uint32_t be32(const uint8_t* p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }
#define REC(f, i) ((f).d + 24 + (size_t)(i) * 28)

bool gfxFontLoad(GfxFont& f, const uint8_t* d) {
  f.d = d; f.count = (uint16_t)be32(d);
  int size = (int)be32(d + 8), ascent = (int)be32(d + 16), descent = (int)be32(d + 20);
  if (!f.count) return false;
  int maxA = ascent, maxD = descent;
  free(f.bmp);
  f.bmp = (uint32_t*)malloc(sizeof(uint32_t) * f.count);
  if (!f.bmp) return false;
  uint32_t off = 24 + (uint32_t)f.count * 28;
  for (int i = 0; i < f.count; i++) {
    const uint8_t* r = REC(f, i);
    uint32_t u = be32(r), h = be32(r + 4), w = be32(r + 8);
    int dY = (int16_t)be32(r + 16);
    if (u > 0xFF || (u > 0x20 && u < 0xA0 && u != 0x7F)) {       // same rule as before, so the text sits where it did
      if (maxA < dY) maxA = dY;
      if (maxD < (int)h - dY) maxD = (int)h - dY;
    }
    f.bmp[i] = off;
    off += (w & 255) * h;
  }
  int yAdv = size > ascent + descent ? size : ascent + descent;
  f.spaceW = yAdv * 2 / 7;
  f.maxAscent = maxA;
  f.ok = true;
  return true;
}

static int glyphIndex(const GfxFont& f, uint32_t u) {            // binary search, -1 if missing
  int lo = 0, hi = (int)f.count - 1;
  while (lo <= hi) {
    int m = (lo + hi) >> 1;
    uint32_t v = be32(REC(f, m));
    if (v == u) return m;
    if (v < u) lo = m + 1; else hi = m - 1;
  }
  return -1;
}

int gfxTextWidth(const GfxFont& f, const char* s) {
  int w = 0;
  for (; *s; s++) {
    int g = glyphIndex(f, (uint8_t)*s);
    w += g >= 0 ? (int)(be32(REC(f, g) + 12) & 255) : f.spaceW;
  }
  return w;
}

void gfxDrawText(const GfxFont& f, const char* s, int x, int y, uint32_t rgb) {
  for (; *s; s++) {
    uint8_t c = (uint8_t)*s;
    if (c == 0x20) { x += f.spaceW; continue; }
    int g = glyphIndex(f, c);
    if (g < 0) { x += f.spaceW; continue; }
    const uint8_t* r = REC(f, g);
    int h = (int)be32(r + 4), w = (int)be32(r + 8), adv = (int)be32(r + 12);
    int dY = (int16_t)be32(r + 16), dX = (int8_t)be32(r + 20);
    int gx = x + dX, gy = y + f.maxAscent - dY;
    if (gx < cx1 && gx + w > cx0 && gy < cy1 && gy + h > cy0) {
      const uint8_t* bm = f.d + f.bmp[g];
      for (int j = 0; j < h; j++) {
        int yy = gy + j;
        if (yy < cy0 || yy >= cy1) continue;
        int i0 = gx < cx0 ? cx0 - gx : 0, i1 = gx + w > cx1 ? cx1 - gx : w;
        const uint8_t* row = bm + j * w;
        uint16_t* dst = P + yy * W + gx;
        for (int i = i0; i < i1; i++) { uint8_t a = row[i]; if (a) gfxBlend(dst + i, rgb, a); }
      }
    }
    x += adv;
  }
}

void gfxFontFree(GfxFont& f) { free(f.bmp); f.bmp = nullptr; f.ok = false; f.count = 0; }
