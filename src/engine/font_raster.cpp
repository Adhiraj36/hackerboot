// font_raster.cpp - font access, the glyph atlas, and the CPU reference renderer.
#include <string.h>

#include "internal.h"

namespace hb {

#include "font_data.inc"  // kFontRows[256][24], generated from Spleen 12x24

int font_pixel(uint8_t ch, int x, int y) {
  if (x < 0 || x >= kCellW || y < 0 || y >= kCellH) return 0;
  return (kFontRows[ch][y] >> (15 - x)) & 1;
}

// The atlas holds every glyph twice: sharp, and blurred ("glow"). Adding a
// little of the blurred copy around each letter imitates phosphor bloom on an
// old CRT, at zero per-frame cost.
void font_build_atlas(uint8_t* out) {
  static const float k[5] = {0.06f, 0.24f, 0.40f, 0.24f, 0.06f};  // 1-D blur kernel
  memset(out, 0, (size_t)kAtlasW * kAtlasH * 2);
  for (int code = 0; code < 256; ++code) {
    const int ox = (code % 16) * kCellW, oy = (code / 16) * kCellH;
    float tmp[kCellH][kCellW];
    for (int y = 0; y < kCellH; ++y)  // horizontal blur pass
      for (int x = 0; x < kCellW; ++x) {
        float s = 0.f;
        for (int i = -2; i <= 2; ++i) s += k[i + 2] * (float)font_pixel((uint8_t)code, x + i, y);
        tmp[y][x] = s;
      }
    for (int y = 0; y < kCellH; ++y)
      for (int x = 0; x < kCellW; ++x) {
        float s = 0.f;  // vertical blur pass
        for (int i = -2; i <= 2; ++i) {
          int yy = y + i;
          if (yy >= 0 && yy < kCellH) s += k[i + 2] * tmp[yy][x];
        }
        uint8_t* px = out + ((size_t)(oy + y) * kAtlasW + (ox + x)) * 2;
        px[0] = font_pixel((uint8_t)code, x, y) ? 255 : 0;
        px[1] = (uint8_t)(clampf(s * 1.6f, 0.f, 1.f) * 255.f + 0.5f);
      }
  }
}

// Must match the fragment shader in src/android/gl_renderer.cpp.
void raster_frame(const Grid* g, const uint8_t* atlas, int width, int height, int origin_x,
                  int origin_y, float fade, float flicker, uint8_t* rgb) {
  const float gain = fade * flicker;
  const float inv_w = 1.f / (float)width, inv_h = 1.f / (float)height;
  for (int py = 0; py < height; ++py) {
    const float scan = (py & 1) ? 0.86f : 1.0f;  // faint scanlines
    for (int px = 0; px < width; ++px) {
      uint8_t* o = rgb + ((size_t)py * width + px) * 3;
      const int gx = px - origin_x, gy = py - origin_y;
      if (gx < 0 || gy < 0) { o[0] = o[1] = o[2] = 0; continue; }
      const int cx = gx / kCellW, cy = gy / kCellH;
      if (cx >= g->cols || cy >= g->rows) { o[0] = o[1] = o[2] = 0; continue; }
      const Cell* c = cell_at(g, cx, cy);
      const int lx = gx - cx * kCellW, ly = gy - cy * kCellH;
      const uint8_t* a =
          atlas + ((size_t)((c->ch / 16) * kCellH + ly) * kAtlasW + (c->ch % 16) * kCellW + lx) * 2;
      const float sharp = a[0] / 255.f, glow = a[1] / 255.f;
      float v = sharp + 0.5f * glow * (1.f - sharp);
      const float qx = (px * inv_w - 0.5f) * 2.f, qy = (py * inv_h - 0.5f) * 2.f;
      const float vig = 1.f - 0.10f * (qx * qx + qy * qy);  // gentle vignette
      v *= scan * vig * gain;
      o[0] = (uint8_t)clampf(c->r * v + 0.5f, 0.f, 255.f);
      o[1] = (uint8_t)clampf(c->g * v + 0.5f, 0.f, 255.f);
      o[2] = (uint8_t)clampf(c->b * v + 0.5f, 0.f, 255.f);
    }
  }
}

// ---------------------------------------------------------------- grid basics
static const uint8_t kPalette[C_COUNT][3] = {
    {51, 255, 92},    // C_GREEN
    {150, 255, 170},  // C_BRIGHT
    {28, 160, 58},    // C_DIM
    {40, 245, 160},   // C_TEAL
    {150, 255, 60},   // C_LIME
    {225, 255, 230},  // C_WHITE
    {12, 105, 34},    // C_DEEP
};

void put(Grid* g, int x, int y, uint8_t ch, uint8_t color, int bright) {
  if (x < 0 || y < 0 || x >= g->cols || y >= g->rows) return;
  if (color >= C_COUNT) color = C_GREEN;
  bright = clampi(bright, 0, 255);
  Cell* c = cell_at(g, x, y);
  c->ch = ch;
  c->r = (uint8_t)((kPalette[color][0] * bright + 127) / 255);
  c->g = (uint8_t)((kPalette[color][1] * bright + 127) / 255);
  c->b = (uint8_t)((kPalette[color][2] * bright + 127) / 255);
}

void grid_clear(Grid* g) {
  for (int y = 0; y < g->rows; ++y)
    for (int x = 0; x < g->cols; ++x) {
      Cell* c = cell_at(g, x, y);
      c->ch = ' ';
      c->r = c->g = c->b = 0;
    }
}

int str_len(const char* s) {
  int n = 0;
  while (s[n]) ++n;
  return n;
}

void str_copy(char* dst, const char* src, int cap) {
  int i = 0;
  for (; i < cap - 1 && src[i]; ++i) dst[i] = src[i];
  dst[i] = 0;
}

}  // namespace hb
