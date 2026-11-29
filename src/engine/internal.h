// internal.h - helpers shared by the engine's .cpp files (not part of the API).
#pragma once
#include <math.h>
#include <stdint.h>

#include "engine.h"

namespace hb {

// ---------------------------------------------------------------- random numbers
// xorshift64*: tiny, fast, good enough for visuals. Seeded differently on
// every boot, so the "code" on screen is never the same twice.
struct Rng {
  uint64_t s;
  uint32_t next() {
    s ^= s >> 12;
    s ^= s << 25;
    s ^= s >> 27;
    return (uint32_t)((s * 2685821657736338717ULL) >> 32);
  }
  int range(int n) { return n <= 0 ? 0 : (int)(next() % (uint32_t)n); }
  float unit() { return (float)(next() >> 8) * (1.0f / 16777216.0f); }
  bool chance(float p) { return unit() < p; }
};

// Stateless hash -> 0..1, used for per-cell noise that must not flicker randomly.
inline float hash01(uint32_t a, uint32_t b, uint32_t c) {
  uint32_t h = a * 0x8da6b343u ^ b * 0xd8163841u ^ c * 0xcb1ab31fu;
  h ^= h >> 13;
  h *= 0x5bd1e995u;
  h ^= h >> 15;
  return (float)(h & 0xffffff) / 16777215.0f;
}

inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }
inline float smooth01(float t) {
  t = clampf(t, 0.f, 1.f);
  return t * t * (3.f - 2.f * t);
}
inline float ease_out_cubic(float t) {
  t = clampf(t, 0.f, 1.f);
  float u = 1.f - t;
  return 1.f - u * u * u;
}
inline float ease_in_out(float t) {
  t = clampf(t, 0.f, 1.f);
  return t < 0.5f ? 4.f * t * t * t : 1.f - powf(-2.f * t + 2.f, 3.f) / 2.f;
}

// Plain C string helpers (we avoid the C++ library on purpose).
int str_len(const char* s);
void str_copy(char* dst, const char* src, int cap);

// ---------------------------------------------------------------- colour markup
// Text given to the terminal may contain bytes 1..7 that switch colour:
// byte (1 + Color). Example: "\x02[ OK ]" prints "[ OK ]" in C_BRIGHT.
#define M_GREEN "\x01"
#define M_BRIGHT "\x02"
#define M_DIM "\x03"
#define M_TEAL "\x04"
#define M_LIME "\x05"
#define M_WHITE "\x06"
#define M_DEEP "\x07"

// ---------------------------------------------------------------- terminal
// A scrolling text window with a typewriter effect.
constexpr int kTermHistory = 96;  // lines remembered (>= tallest window)
constexpr int kTermQueue = 24;    // lines waiting to be typed

struct TermLine {
  char ch[kMaxCols];
  uint8_t color[kMaxCols];
  int len;
  int shown;  // characters typed so far
};

struct PendingLine {
  char text[kMaxCols * 2];  // may contain colour markup
  char suffix[24];          // optional, e.g. "[ OK ]": appears all at once after a delay
  uint8_t base_color;
  float cps;           // characters per second; 0 = appear instantly
  float suffix_delay;  // seconds between finishing the text and showing the suffix
  int suffix_col;      // column where the suffix is placed (if the text is shorter)
  float pause_after;   // seconds of stillness after the line is complete
};

struct Terminal {
  int x, y, w, h;  // window inside the grid
  TermLine lines[kTermHistory];
  int newest;  // index of the newest line in the ring
  int count;
  PendingLine queue[kTermQueue];
  int q_head, q_count;
  double budget;      // fractional characters accumulated by the typewriter
  double pause_left;  // seconds before the next line may start
  bool typing;        // a line is being typed right now
  float cps;          // speed of the line being typed
  float pause_after;
  char suffix[24];    // suffix of the line being typed ("" = none)
  float suffix_delay;
  int suffix_col;
  double suffix_wait;  // time already waited for the suffix
};

void term_init(Terminal* t, int x, int y, int w, int h);
void term_set_window(Terminal* t, int x, int y, int w, int h);
// Queues a line; returns false if the queue is full (caller can just skip it).
bool term_queue(Terminal* t, const char* text, uint8_t base_color, float cps, float pause_after);
// Same, with a suffix that pops in at column `col` after `delay` seconds.
bool term_queue_suffix(Terminal* t, const char* text, uint8_t base_color, float cps, const char* suffix,
                       float delay, int col, float pause_after);
int term_pending(const Terminal* t);
void term_update(Terminal* t, double dt);
// brightness scales the whole window (0..1). cursor: draw the blinking block cursor.
void term_draw(const Terminal* t, Grid* g, double now, float brightness, bool cursor);

// ---------------------------------------------------------------- generators
// Fills `out` (capacity cap) with one line of fake-but-plausible technical
// output no wider than `width` visible characters. Returns the visible length.
enum GenKind {
  GEN_LOG, GEN_CALL, GEN_HEX, GEN_BIN, GEN_CODE, GEN_CRYPTO, GEN_MAP,
  GEN_STATUS, GEN_TRACE, GEN_ASM, GEN_KIND_COUNT
};
struct CodeState {
  int depth;      // current brace depth of the generated C code
  int in_func;    // inside a function body
  int lines_left; // statements left in the current block
};
int gen_line(Rng* r, CodeState* cs, GenKind kind, int width, char* out, int cap);
// A short hex line for the narrow right-hand pane.
int gen_hex_pane(Rng* r, int width, char* out, int cap);
// Picks a kind with weights that change as the sequence intensifies (0..1).
GenKind gen_pick(Rng* r, float intensity);

// ---------------------------------------------------------------- the hand
struct HandParams {
  float anchor_x, anchor_y;  // grid pixel where hand point (0, -0.5) lands
  float scale;               // pixels per hand unit
  float reveal_y;            // grid pixel row: hand cells below this are not drawn yet
  float band;                // pixels above reveal_y where cells still "decode" (random glyphs)
  float detail_glitter;      // 0..1 how many fill cells show live hex digits
  float bright;              // 0..1 overall brightness of the hand
  uint32_t frame;            // changes every frame (for flicker)
};
// Draws the hand into the grid and clears the background around it.
void hand_draw(Grid* g, const HandParams* p, uint32_t seed);

}  // namespace hb
