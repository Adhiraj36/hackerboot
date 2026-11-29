// show.cpp - the director: turns "time since start" into a frame.
//
// Storyboard (see timeline:: in engine.h):
//   0.00  black, then a blinking cursor
//   0.45  Scene 1: start-up messages typed character by character, each "[ OK ]"
//   2.55  Scene 2: hacker sequence; output gets faster and denser
//   3.60          the screen splits: status bar + hex pane
//   4.10          a "DECRYPTING" window pops up
//   5.00  Scene 3: the middle finger rises from the bottom, typed into existence
//   7.30  Scene 4: camera zoom until the finger fills the screen
//   9.20  hold. If Android is still booting, the finger stays (alive) and a
//         status line waits for the system. Once Android is ready:
//         Scene 5: ACCESS GRANTED, fade to black, finished.
#include <stdio.h>

#include "internal.h"

namespace hb {

namespace tl = timeline;

struct Show {
  Rng rng;
  uint32_t seed32;
  int cols, rows;
  Terminal main;  // the big scrolling terminal
  Terminal hexp;  // the narrow hex pane on the right
  CodeState code;
  double last_t;
  bool s1_queued;
  double ready_t;  // when Android said "ready" (-1 = not yet)
  double gen_acc, hex_acc;
  uint32_t frame;
  char key_hex[40];
};

static Show g_show;  // static storage, zero-initialised (no heap, no constructor)

// Layout of the split screen (60 columns on the Redmi 8).
static int pane_x(const Show* s) { return s->cols - 21; }  // first column of the hex pane

static void queue_scene1(Show* s) {
  Terminal* t = &s->main;
  term_queue(t, M_DIM "hackerboot 1.0 :: secure shell on /dev/tty0", C_DIM, 0.f, 0.16f);
  term_queue(t, "", C_GREEN, 0.f, 0.04f);
  static const char* const kLines[] = {
      "> Initializing kernel interface...", "> Loading system modules...",
      "> Establishing secure connection...", "> Checking memory...",
      "> Initializing services..."};
  for (int i = 0; i < 5; ++i) {
    char buf[96];
    if (i == 3)
      snprintf(buf, sizeof buf, "%s " M_TEAL "%u MB", kLines[i], 3584u);
    else
      snprintf(buf, sizeof buf, "%s", kLines[i]);
    term_queue_suffix(t, buf, C_GREEN, 118.f, "[ OK ]", 0.10f, 43, 0.05f);
  }
}

Show* show_create(uint64_t seed, int cols, int rows) {
  Show* s = &g_show;
  s->rng.s = seed ? seed : 0x9E3779B97F4A7C15ULL;
  for (int i = 0; i < 8; ++i) s->rng.next();
  s->seed32 = (uint32_t)(seed ^ (seed >> 32));
  s->cols = clampi(cols, 40, kMaxCols);
  s->rows = clampi(rows, 30, kMaxRows);
  term_init(&s->main, 0, 0, s->cols, s->rows);
  term_init(&s->hexp, pane_x(s) + 2, 2, 19, s->rows - 2);
  s->code.depth = s->code.in_func = s->code.lines_left = 0;
  s->last_t = 0;
  s->s1_queued = false;
  s->ready_t = -1;
  s->gen_acc = s->hex_acc = 0;
  s->frame = 0;
  for (int i = 0; i < 32; ++i) s->key_hex[i] = "0123456789ABCDEF"[s->rng.range(16)];
  s->key_hex[32] = 0;
  return s;
}

// ---------------------------------------------------------------- small drawing helpers
static void clear_rect(Grid* g, int x0, int y0, int w, int h) {
  for (int y = y0; y < y0 + h; ++y)
    for (int x = x0; x < x0 + w; ++x) put(g, x, y, ' ', C_GREEN, 0);
}

static void text_at(Grid* g, int x, int y, const char* s, uint8_t color, int bright) {
  for (; *s; ++s, ++x) {
    const uint8_t c = (uint8_t)*s;
    if (c >= 1 && c <= 7) {
      color = (uint8_t)(c - 1);
      --x;
      continue;
    }
    if (c != ' ') put(g, x, y, c, color, bright);
  }
}

static void box(Grid* g, int x0, int y0, int w, int h, bool dbl, uint8_t color, int bright) {
  const uint8_t hz = dbl ? G_DH : G_H, vt = dbl ? G_DV : G_V;
  for (int x = x0 + 1; x < x0 + w - 1; ++x) {
    put(g, x, y0, hz, color, bright);
    put(g, x, y0 + h - 1, hz, color, bright);
  }
  for (int y = y0 + 1; y < y0 + h - 1; ++y) {
    put(g, x0, y, vt, color, bright);
    put(g, x0 + w - 1, y, vt, color, bright);
  }
  put(g, x0, y0, dbl ? G_DTL : G_TL, color, bright);
  put(g, x0 + w - 1, y0, dbl ? G_DTR : G_TR, color, bright);
  put(g, x0, y0 + h - 1, dbl ? G_DBL : G_BL, color, bright);
  put(g, x0 + w - 1, y0 + h - 1, dbl ? G_DBR : G_BR, color, bright);
}

// Rotates a band of rows sideways: a cheap "signal glitch".
static void glitch_rows(Grid* g, int y0, int n, int shift) {
  Cell tmp[kMaxCols];
  for (int y = y0; y < y0 + n && y < g->rows; ++y) {
    if (y < 0) continue;
    for (int x = 0; x < g->cols; ++x) tmp[x] = *cell_at(g, x, y);
    for (int x = 0; x < g->cols; ++x) *cell_at(g, ((x + shift) % g->cols + g->cols) % g->cols, y) = tmp[x];
  }
}

// Big letters drawn with block characters, sampled from the 12x24 font
// (2x2 font pixels -> one cell, so each letter is 6 cells wide, 8 rows tall).
static void big_text(Grid* g, int x, int y, const char* s, int nshow, uint8_t color, int bright) {
  for (int i = 0; s[i] && i < nshow; ++i, x += 7) {
    const uint8_t ch = (uint8_t)s[i];
    for (int j = 0; j < 8; ++j)
      for (int k = 0; k < 6; ++k) {
        const int fx = 2 * k, fy = 4 + 2 * j;
        const int on = font_pixel(ch, fx, fy) | font_pixel(ch, fx + 1, fy) | font_pixel(ch, fx, fy + 1) |
                       font_pixel(ch, fx + 1, fy + 1);
        if (on) {
          put(g, x + k + 1, y + j + 1, G_MED, C_DEEP, bright * 3 / 4);  // drop shadow
        }
      }
    for (int j = 0; j < 8; ++j)
      for (int k = 0; k < 6; ++k) {
        const int fx = 2 * k, fy = 4 + 2 * j;
        const int on = font_pixel(ch, fx, fy) | font_pixel(ch, fx + 1, fy) | font_pixel(ch, fx, fy + 1) |
                       font_pixel(ch, fx + 1, fy + 1);
        if (on) put(g, x + k, y + j, G_FULL, color, bright);
      }
  }
}

// ---------------------------------------------------------------- scene pieces
static void feed_terminals(Show* s, double t, double dt, bool panes) {
  // Lines per second and typing speed for the main terminal.
  float rate = 0.f, cps = 0.f, k = 0.f;
  if (t >= tl::kScene2Start) {
    k = clampf((float)((t - tl::kScene2Start) / (tl::kScene3Start - tl::kScene2Start)), 0.f, 1.f);
    rate = lerpf(9.f, 42.f, k);
    cps = k < 0.75f ? lerpf(300.f, 1500.f, k / 0.75f) : 0.f;
    if (t >= tl::kScene3Start) rate = 30.f;
    if (t >= tl::kScene4Start) rate = 22.f;
    if (t >= tl::kHoldEnd) rate = 9.f;
  }
  s->gen_acc += dt * rate;
  for (int n = 0; s->gen_acc >= 1.0 && n < 6; ++n) {
    s->gen_acc -= 1.0;
    if (term_pending(&s->main) >= 2) continue;
    char line[kMaxCols * 2];
    const int width = panes ? pane_x(s) - 1 : s->cols - 1;
    gen_line(&s->rng, &s->code, gen_pick(&s->rng, k), width, line, (int)sizeof line);
    term_queue(&s->main, line, C_GREEN, cps, 0.f);
  }
  if (s->gen_acc > 3.0) s->gen_acc = 3.0;

  if (panes) {
    const float hrate = t >= tl::kHoldEnd ? 12.f : 26.f;
    s->hex_acc += dt * hrate;
    for (int n = 0; s->hex_acc >= 1.0 && n < 6; ++n) {
      s->hex_acc -= 1.0;
      char line[64];
      gen_hex_pane(&s->rng, s->hexp.w, line, (int)sizeof line);
      term_queue(&s->hexp, line, C_GREEN, 0.f, 0.f);
    }
    if (s->hex_acc > 3.0) s->hex_acc = 3.0;
  }
  term_update(&s->main, dt);
  term_update(&s->hexp, dt);
}

static void draw_panes(Show* s, Grid* g, double t, float bg) {
  const float open = clampf((float)((t - tl::kPanes) / 0.25), 0.f, 1.f);
  const int px = pane_x(s);
  const int pw = (int)((s->cols - px) * open + 0.5f);
  const int b = (int)(255 * bg);
  // status bar (rows 0-1)
  clear_rect(g, 0, 0, s->cols, 2);
  const float prog = clampf((float)((t - tl::kPanes) / (tl::kHoldEnd - tl::kPanes)), 0.f, 0.99f);
  char status[96];
  static const char kSpin[] = "|/-\\";
  const int stage = 1 + (int)(prog * 4.f);
  snprintf(status, sizeof status, M_BRIGHT " root@olive" M_GREEN ":~# ./breach --stage %d", stage);
  const int typed = (int)((t - tl::kPanes) * 90.0);
  char cut[96];
  str_copy(cut, status, typed + 3 < (int)sizeof cut ? typed + 3 : (int)sizeof cut);
  text_at(g, 0, 0, cut, C_GREEN, b);
  char right[32];
  snprintf(right, sizeof right, "[%3d%%] %c", (int)(prog * 100.f), kSpin[(int)(t * 12.0) & 3]);
  text_at(g, s->cols - 10, 0, right, C_LIME, b);
  for (int x = 0; x < (int)(s->cols * open); ++x) put(g, x, 1, G_DH, C_DIM, b * 3 / 4);
  // right pane: slides open, then shows the hex stream
  if (pw > 0) {
    clear_rect(g, s->cols - pw, 2, pw, s->rows - 2);
    for (int y = 2; y < s->rows; ++y) put(g, s->cols - pw, y, G_V, C_DIM, b * 3 / 4);
    if (open >= 1.f) term_draw(&s->hexp, g, t, bg * 0.9f, false);
  }
}

static void draw_overlay(Show* s, Grid* g, double t) {
  const double start = tl::kOverlay, end = tl::kScene3Start + 0.35;
  if (t < start || t >= end) return;
  const int w = 46, x0 = (s->cols - w) / 2 - 2, y0 = 9;
  int h = 7;
  if (t < start + 0.10) h = 2 + (int)((t - start) / 0.10 * 5.0);   // pops open
  if (t > end - 0.12) h = 2 + (int)((end - t) / 0.12 * 5.0);      // snaps shut
  clear_rect(g, x0, y0, w, h);
  box(g, x0, y0, w, h, false, C_BRIGHT, 240);
  const bool done = t >= tl::kScene3Start;
  text_at(g, x0 + 2, y0, done ? M_WHITE "[ VAULT DECRYPTED ]" : M_LIME "[ DECRYPTING VAULT ]", C_LIME, 255);
  if (h < 7) return;
  const float p = clampf((float)((t - start) / (tl::kScene3Start - start)), 0.f, 1.f);
  // the key "settles" left to right as progress grows
  char key[40];
  const int settled = (int)(p * 32.f);
  for (int i = 0; i < 32; ++i)
    key[i] = i < settled ? s->key_hex[i] : "0123456789ABCDEF"[s->rng.range(16)];
  key[32] = 0;
  char line[96];
  text_at(g, x0 + 2, y0 + 1, M_DIM "target : " M_GREEN "/data/system/vault.kdb", C_GREEN, 230);
  snprintf(line, sizeof line, M_DIM "key    : " M_TEAL "%s", key);
  text_at(g, x0 + 2, y0 + 2, line, C_GREEN, 240);
  const int bw = 32, fill = (int)(p * bw);
  for (int i = 0; i < bw; ++i) put(g, x0 + 2 + i, y0 + 4, i < fill ? G_FULL : G_LIGHT, i < fill ? C_GREEN : C_DIM, 230);
  snprintf(line, sizeof line, "%3d%%", (int)(p * 100.f));
  text_at(g, x0 + 2 + bw + 2, y0 + 4, line, C_BRIGHT, 255);
  snprintf(line, sizeof line, M_DIM "blocks : " M_GREEN "0x%04X / 0x2D00  " M_DIM "%d MB/s", (int)(p * 0x2D00),
           700 + s->rng.range(200));
  text_at(g, x0 + 2, y0 + 5, line, C_GREEN, 230);
}

static void draw_wait_line(Show* s, Grid* g, double t) {
  static const char kSpin[] = "|/-\\";
  char line[80];
  const int dots = (int)(t * 3.0) % 4;
  snprintf(line, sizeof line, "[ AWAITING SYSTEM HANDSHAKE %c%.*s%*s]", kSpin[(int)(t * 10.0) & 3], dots, "...",
           3 - dots, "");
  const int len = str_len(line);
  const int x0 = (s->cols - len) / 2, y = s->rows - 2;
  clear_rect(g, x0 - 1, y, len + 2, 1);
  text_at(g, x0, y, line, C_BRIGHT, 235);
}

static void draw_grant(Show* s, Grid* g, double gt) {
  const int bw = 54, bh = 23;
  const int x0 = (s->cols - bw) / 2, y0 = s->rows - bh - 4;
  const float open = clampf((float)(gt / 0.12), 0.f, 1.f);
  const int half = (int)(open * bw / 2.f + 0.5f);
  const int cx = x0 + bw / 2;
  clear_rect(g, cx - half, y0, half * 2, bh);
  if (open < 1.f) {  // border grows outward from the centre
    for (int x = cx - half; x < cx + half; ++x) {
      put(g, x, y0, G_DH, C_WHITE, 255);
      put(g, x, y0 + bh - 1, G_DH, C_WHITE, 255);
    }
    return;
  }
  box(g, x0, y0, bw, bh, true, C_BRIGHT, 255);
  const bool blink_off = (gt >= 0.52 && gt < 0.62) || (gt >= 0.72 && gt < 0.80);
  const int letters = (int)((gt - 0.12) / 0.022);  // letters appear one by one
  const uint8_t col = gt < 0.65 ? C_WHITE : C_BRIGHT;
  if (!blink_off) {
    big_text(g, x0 + (bw - 41) / 2, y0 + 2, "ACCESS", letters, col, 255);
    big_text(g, x0 + (bw - 48) / 2, y0 + 11, "GRANTED", letters - 6, col, 255);
  }
  if (gt >= 0.60) {
    const char* w = "WELCOME, OPERATOR.";
    char buf[32];
    const int n = clampi((int)((gt - 0.60) * 48.0), 0, str_len(w));
    str_copy(buf, w, n + 1);
    text_at(g, x0 + (bw - str_len(w)) / 2, y0 + bh - 3, buf, C_GREEN, 255);
    if (n < str_len(w)) put(g, x0 + (bw - str_len(w)) / 2 + n, y0 + bh - 3, G_FULL, C_GREEN, 230);
  }
}

// ---------------------------------------------------------------- the frame
FrameInfo show_render(Show* s, double t, bool android_ready, Grid* g) {
  double dt = t - s->last_t;
  if (dt < 0) dt = 0;
  if (dt > 0.25) dt = 0.25;
  s->last_t = t;
  ++s->frame;
  if (android_ready && s->ready_t < 0) s->ready_t = t;

  g->cols = s->cols;
  g->rows = s->rows;
  grid_clear(g);

  FrameInfo fi;
  fi.finished = false;
  fi.fade = 1.f;
  fi.flicker = 0.975f + 0.025f * sinf((float)t * 13.1f) * sinf((float)t * 7.3f);

  // When does the ending start? Never before the finger sequence is complete.
  const double grant_t = s->ready_t >= 0 ? fmax(tl::kHoldEnd, s->ready_t) : -1.0;
  const bool granting = grant_t >= 0 && t >= grant_t;
  const bool waiting = !granting && t >= tl::kHoldEnd;
  const double gt = granting ? t - grant_t : 0.0;

  // Scene 0: black, then a cursor.
  if (t < tl::kScene1Start) {
    if (t > 0.22 && ((int)(t * 5.0) & 1) == 0) put(g, 0, 0, G_FULL, C_GREEN, 220);
    return fi;
  }
  if (!s->s1_queued) {
    queue_scene1(s);
    s->s1_queued = true;
  }

  const bool panes = t >= tl::kPanes;
  if (panes && s->main.w != pane_x(s)) term_set_window(&s->main, 0, 0, pane_x(s), s->rows);
  feed_terminals(s, t, dt, panes);

  // Background brightness: full during the hacking, dimmer once the finger arrives.
  float bg = 1.f;
  const double s3 = tl::kScene3Start, s4 = tl::kScene4Start;
  if (t >= s3) bg = lerpf(1.f, 0.42f, smooth01((float)((t - s3) / (tl::kScene3Dur * 0.6))));
  if (t >= s4) bg = lerpf(0.42f, 0.22f, ease_in_out((float)((t - s4) / tl::kScene4Dur)));
  if (granting) bg = 0.16f;

  term_draw(&s->main, g, t, bg, !panes || t < s3);
  if (panes) draw_panes(s, g, t, bg);
  draw_overlay(s, g, t);

  // Small glitches while the output is at its most intense.
  if (t > 4.2 && t < s3 && hash01((uint32_t)(t * 20.0), 7u, s->seed32) < 0.10f)
    glitch_rows(g, (int)(hash01((uint32_t)(t * 20.0), 9u, s->seed32) * s->rows), 2, 3);

  // Scenes 3-5: the hand.
  if (t >= s3) {
    const float W = (float)(s->cols * kCellW), H = (float)(s->rows * kCellH);
    // Hand size (pixels per hand unit) and finger-tip height, as fractions of
    // the screen height: risen = whole fist visible, zoomed = finger fills it.
    const float s_small = 0.20f * H, s_big = 0.379f * H;
    const float tip_small = 0.33f * H, tip_big = 0.046f * H;
    HandParams hp;
    hp.frame = s->frame;
    hp.bright = 1.f;
    hp.detail_glitter = 0.08f;
    hp.band = 72.f;
    hp.reveal_y = H - 6.f;
    float scale, tip;
    const double rise_end = s3 + tl::kScene3Dur;
    if (t < rise_end) {
      const float e = ease_out_cubic((float)((t - s3) / tl::kScene3Dur));
      scale = s_small;
      tip = lerpf(H + 30.f, tip_small, e);
    } else {
      hp.reveal_y = H - 6.f + (float)(t - rise_end) * 1400.f;  // finish decoding the bottom rows
      const float e = ease_in_out((float)((t - s4) / tl::kScene4Dur));
      scale = s_small * powf(s_big / s_small, t >= s4 ? e : 0.f);
      tip = t >= s4 ? lerpf(tip_small, tip_big, e) : tip_small;
      hp.detail_glitter = t >= s4 ? lerpf(0.08f, 0.20f, e) : 0.08f;
    }
    if (waiting) scale *= 1.f + 0.012f * sinf((float)(t - tl::kHoldEnd) * 2.85f);  // "breathing"
    hp.scale = scale;
    hp.anchor_x = W * 0.5f;
    hp.anchor_y = tip + 0.82f * scale;
    // impact shake when the zoom lands
    const double impact = s4 + tl::kScene4Dur;
    if (t >= impact && t < impact + 0.22) {
      const float amp = 1.f - (float)((t - impact) / 0.22);
      hp.anchor_x += ((s->frame & 1) ? 1.f : -1.f) * 12.f * amp;
      hp.anchor_y += ((s->frame & 2) ? 1.f : -1.f) * 10.f * amp;
    }
    if (granting) hp.bright = lerpf(1.f, 0.33f, clampf((float)(gt / 0.15), 0.f, 1.f));
    hand_draw(g, &hp, s->seed32);
    if (t >= impact && t < impact + 0.12)
      glitch_rows(g, (int)(hash01(s->frame, 3u, s->seed32) * s->rows), 3, (s->frame & 1) ? 2 : -2);
  }

  if (waiting) {
    draw_wait_line(s, g, t);
    const double ph = fmod(t - tl::kHoldEnd, 2.4);
    if (ph > 2.25) glitch_rows(g, (int)(hash01((uint32_t)(t * 30.0), 5u, s->seed32) * s->rows), 2, 2);
  }
  if (granting) {
    draw_grant(s, g, gt);
    if (gt > tl::kGrantDur) {
      fi.fade = 1.f - (float)((gt - tl::kGrantDur) / tl::kFadeDur);
      if (fi.fade <= 0.f) {
        fi.fade = 0.f;
        fi.finished = true;
      }
    }
  }
  return fi;
}

}  // namespace hb
