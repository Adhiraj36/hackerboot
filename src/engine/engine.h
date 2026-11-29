// engine.h - the platform-independent heart of hackerboot.
//
// The engine knows nothing about Android or macOS. Every frame it fills a
// Grid: a 2-D array of character cells (like a terminal screen). Somebody
// else (the OpenGL renderer on the phone, the CPU renderer in the Mac
// preview) turns that grid into pixels.
//
// Design rules (they matter for the phone build):
//   * no C++ standard library, no exceptions, no RTTI, no global constructors
//     -> the Android binary links no C++ runtime of its own;
//   * no heap allocation; everything lives in fixed-size structs;
//   * no file or OS access; time and "is Android ready?" are passed in.
#pragma once
#include <stdint.h>

namespace hb {

// One character cell is 12x24 pixels (the Spleen 12x24 font).
// 720x1520 px -> 60 columns x 63 rows (4 px of black above and below).
constexpr int kCellW = 12;
constexpr int kCellH = 24;
constexpr int kMaxCols = 128;
constexpr int kMaxRows = 128;

// Non-ASCII glyph codes, matching tools/gen_font.py.
enum : uint8_t {
  G_FULL = 128, G_DARK = 129, G_MED = 130, G_LIGHT = 131,
  G_H = 132, G_V = 133, G_TL = 134, G_TR = 135, G_BL = 136, G_BR = 137,
  G_TEE_R = 138, G_TEE_L = 139, G_UPPER = 140, G_LOWER = 141,
  G_DH = 142, G_DV = 143, G_DTL = 144, G_DTR = 145, G_DBL = 146, G_DBR = 147,
  G_DOT = 148, G_RAQUO = 149, G_SQUARE = 150,
};

// The palette: only greens, as the storyboard asks.
enum Color : uint8_t {
  C_GREEN = 0,  // classic terminal green
  C_BRIGHT,     // hot highlight
  C_DIM,        // older / background text
  C_TEAL,       // addresses, numbers
  C_LIME,       // keywords, warnings
  C_WHITE,      // near-white green, for the brightest accents
  C_DEEP,       // very dark green
  C_COUNT
};

// A cell stores the glyph and its final colour (already multiplied by brightness).
struct Cell {
  uint8_t ch, r, g, b;
};

struct Grid {
  int cols, rows;
  Cell cells[kMaxRows * kMaxCols];
};

inline Cell* cell_at(Grid* g, int x, int y) { return &g->cells[y * kMaxCols + x]; }
inline const Cell* cell_at(const Grid* g, int x, int y) { return &g->cells[y * kMaxCols + x]; }

// Writes a glyph with a palette colour and brightness (0..255). Out-of-range is ignored.
void put(Grid* g, int x, int y, uint8_t ch, uint8_t color, int bright);
void grid_clear(Grid* g);

// ---------------------------------------------------------------- the show
// What the renderer needs besides the grid.
struct FrameInfo {
  bool finished;  // the last frame has been produced; the program may exit
  float fade;     // 0..1 global brightness (fade-out at the end)
  float flicker;  // ~0.96..1.0 subtle CRT flicker
};

// Timeline (seconds since the animation started). Keep in one place so the
// storyboard can be tuned without touching the logic.
namespace timeline {
constexpr double kScene1Start = 0.45;   // typed start-up messages
constexpr double kScene2Start = 2.55;   // hacker sequence begins
constexpr double kPanes = 3.60;         // screen splits into panes
constexpr double kOverlay = 4.10;       // "DECRYPTING" box appears
constexpr double kScene3Start = 5.00;   // middle finger rises from the bottom
constexpr double kScene3Dur = 2.30;
constexpr double kScene4Start = 7.30;   // camera zooms in
constexpr double kScene4Dur = 1.40;
constexpr double kHoldEnd = 9.20;       // giant finger held at least until here
constexpr double kGrantDur = 1.35;      // ACCESS GRANTED
constexpr double kFadeDur = 0.40;       // fade to black, then exit
}  // namespace timeline

struct Show;

// The engine keeps one Show in static storage (no heap). cols/rows <= kMax*.
Show* show_create(uint64_t seed, int cols, int rows);

// Produces the frame for time t. android_ready becomes true when Android
// asks the boot animation to finish; the show then completes its ending
// (it never cuts the middle-finger sequence short).
FrameInfo show_render(Show* s, double t, bool android_ready, Grid* out);

// ---------------------------------------------------------------- font
// Returns 1 if pixel (x,y) of glyph `ch` is lit (x<12, y<24).
int font_pixel(uint8_t ch, int x, int y);

// Builds the 16x16-glyph texture atlas (192x384 px, 2 bytes per pixel:
// [0] = sharp glyph, [1] = soft glow). Used by both renderers.
constexpr int kAtlasW = kCellW * 16;
constexpr int kAtlasH = kCellH * 16;
void font_build_atlas(uint8_t* out /* kAtlasW*kAtlasH*2 bytes */);

// ---------------------------------------------------------------- CPU renderer
// Reference pixel renderer (the Mac preview uses it; the phone's GPU shader
// performs the same maths). Writes width*height RGB bytes.
void raster_frame(const Grid* g, const uint8_t* atlas, int width, int height, int origin_x,
                  int origin_y, float fade, float flicker, uint8_t* rgb_out);

}  // namespace hb
