// terminal.cpp - a scrolling text window with a typewriter effect.
//
// Lines are queued, then "typed" a few characters per frame. Once the window
// is full, older lines scroll off the top, exactly like a real terminal.
#include "internal.h"

namespace hb {

void term_init(Terminal* t, int x, int y, int w, int h) {
  t->count = 0;
  t->newest = -1;
  t->q_head = t->q_count = 0;
  t->budget = 0;
  t->pause_left = 0;
  t->typing = false;
  t->cps = 0;
  t->pause_after = 0;
  t->suffix[0] = 0;
  t->suffix_delay = 0;
  t->suffix_col = 0;
  t->suffix_wait = 0;
  term_set_window(t, x, y, w, h);
}

void term_set_window(Terminal* t, int x, int y, int w, int h) {
  t->x = x;
  t->y = y;
  t->w = clampi(w, 1, kMaxCols);
  t->h = clampi(h, 1, kTermHistory);
}

bool term_queue_suffix(Terminal* t, const char* text, uint8_t base_color, float cps, const char* suffix,
                       float delay, int col, float pause_after) {
  if (t->q_count >= kTermQueue) return false;
  PendingLine* p = &t->queue[(t->q_head + t->q_count) % kTermQueue];
  str_copy(p->text, text, (int)sizeof(p->text));
  str_copy(p->suffix, suffix ? suffix : "", (int)sizeof(p->suffix));
  p->base_color = base_color;
  p->cps = cps;
  p->suffix_delay = delay;
  p->suffix_col = col;
  p->pause_after = pause_after;
  ++t->q_count;
  return true;
}

bool term_queue(Terminal* t, const char* text, uint8_t base_color, float cps, float pause_after) {
  return term_queue_suffix(t, text, base_color, cps, nullptr, 0.f, 0, pause_after);
}

int term_pending(const Terminal* t) { return t->q_count + (t->typing ? 1 : 0); }

// Appends text with colour markup to a line.
static void append(TermLine* l, const char* s, uint8_t color) {
  for (; *s && l->len < kMaxCols; ++s) {
    const uint8_t c = (uint8_t)*s;
    if (c >= 1 && c <= 7) {  // colour switch
      color = (uint8_t)(c - 1);
      continue;
    }
    l->ch[l->len] = (char)c;
    l->color[l->len] = color;
    ++l->len;
  }
}

// Moves the next queued line into the scroll-back and starts typing it.
static void start_next_line(Terminal* t) {
  PendingLine* p = &t->queue[t->q_head];
  t->q_head = (t->q_head + 1) % kTermQueue;
  --t->q_count;

  t->newest = (t->newest + 1) % kTermHistory;
  if (t->count < kTermHistory) ++t->count;
  TermLine* l = &t->lines[t->newest];
  l->len = 0;
  append(l, p->text, p->base_color);
  l->shown = 0;
  t->cps = p->cps;
  t->pause_after = p->pause_after;
  str_copy(t->suffix, p->suffix, (int)sizeof(t->suffix));
  t->suffix_delay = p->suffix_delay;
  t->suffix_col = p->suffix_col;
  t->suffix_wait = 0;
  t->typing = true;
  if (p->cps <= 0) l->shown = l->len;  // instant line
}

void term_update(Terminal* t, double dt) {
  t->budget += dt;
  for (int guard = 0; guard < 256; ++guard) {
    if (!t->typing) {
      if (t->pause_left > 0) {
        const double use = t->budget < t->pause_left ? t->budget : t->pause_left;
        t->pause_left -= use;
        t->budget -= use;
        if (t->pause_left > 0) return;
      }
      if (t->q_count == 0) {
        t->budget = 0;  // idle: don't hoard time
        return;
      }
      start_next_line(t);
    }
    TermLine* l = &t->lines[t->newest];
    if (l->shown < l->len) {
      const double per_char = 1.0 / (double)t->cps;
      while (l->shown < l->len && t->budget >= per_char) {
        t->budget -= per_char;
        ++l->shown;
      }
      if (l->shown < l->len) return;  // out of time this frame
    }
    if (t->suffix[0]) {  // wait, then pop the suffix in
      const double need = t->suffix_delay - t->suffix_wait;
      if (t->budget < need) {
        t->suffix_wait += t->budget;
        t->budget = 0;
        return;
      }
      t->budget -= need > 0 ? need : 0;
      while (l->len < t->suffix_col && l->len < kMaxCols) {
        l->ch[l->len] = ' ';
        l->color[l->len] = C_GREEN;
        ++l->len;
      }
      append(l, " ", C_GREEN);
      append(l, t->suffix, C_BRIGHT);
      l->shown = l->len;
      t->suffix[0] = 0;
    }
    t->typing = false;  // line complete
    t->pause_left = t->pause_after;
  }
}

void term_draw(const Terminal* t, Grid* g, double now, float brightness, bool cursor) {
  const bool blink_on = ((int)(now * 2.6) & 1) == 0;
  if (t->count == 0) {
    if (cursor && blink_on) put(g, t->x, t->y, G_FULL, C_GREEN, (int)(230 * brightness));
    return;
  }
  const int visible = t->count < t->h ? t->count : t->h;
  for (int i = 0; i < visible; ++i) {  // i = 0 is the oldest visible line
    const int age = visible - 1 - i;    // 0 = newest
    const int idx = ((t->newest - age) % kTermHistory + kTermHistory) % kTermHistory;
    const TermLine* l = &t->lines[idx];
    // newer lines are brighter; old ones fade like phosphor
    const float f = 1.0f - 0.45f * clampf((float)age / (float)(t->h > 1 ? t->h - 1 : 1), 0.f, 1.f);
    const int bright = (int)(255.f * f * brightness);
    const int row = t->y + i;
    const int n = l->shown < t->w ? l->shown : t->w;
    for (int c = 0; c < n; ++c) {
      if (l->ch[c] == ' ') continue;
      put(g, t->x + c, row, (uint8_t)l->ch[c], l->color[c], bright);
    }
    if (age == 0 && cursor) {
      const bool busy = t->typing || t->q_count > 0;
      if (busy || blink_on) {
        const int cx = t->x + (l->shown < t->w ? l->shown : t->w - 1);
        put(g, cx, row, G_FULL, C_GREEN, (int)(230 * brightness));
      }
    }
  }
}

}  // namespace hb
