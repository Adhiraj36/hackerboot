// preview.cpp - runs the exact same engine on a Mac.
//
//   preview --raw   [opts] > frames.rgb   raw 720x1520 RGB frames (pipe into ffmpeg)
//   preview --png DIR --at 1.0,5.5,...     PNG stills at chosen times
//   preview --term  [opts]                 plays live in this Terminal window
// options: --fps N   --ready-at SECONDS (when "Android" becomes ready)   --seed N
//
// Nothing here is used on the phone; it exists so the animation can be
// developed and checked without touching the device.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <zlib.h>

#include "../engine/engine.h"

using namespace hb;

static const int kW = 720, kH = 1520;
static Grid g_grid;
static uint8_t g_atlas[kAtlasW * kAtlasH * 2];
static uint8_t g_rgb[kW * kH * 3];

// ---------------------------------------------------------------- tiny PNG writer
static void be32(uint8_t* p, uint32_t v) {
  p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}
static void chunk(FILE* f, const char* type, const uint8_t* data, uint32_t len) {
  uint8_t hdr[8];
  be32(hdr, len);
  memcpy(hdr + 4, type, 4);
  fwrite(hdr, 1, 8, f);
  if (len) fwrite(data, 1, len, f);
  uLong crc = crc32(0, (const Bytef*)type, 4);
  if (len) crc = crc32(crc, data, len);
  uint8_t c[4];
  be32(c, (uint32_t)crc);
  fwrite(c, 1, 4, f);
}
static bool write_png(const char* path, const uint8_t* rgb, int w, int h) {
  const size_t raw_len = (size_t)(w * 3 + 1) * h;
  uint8_t* raw = (uint8_t*)malloc(raw_len);
  for (int y = 0; y < h; ++y) {
    raw[(size_t)y * (w * 3 + 1)] = 0;
    memcpy(raw + (size_t)y * (w * 3 + 1) + 1, rgb + (size_t)y * w * 3, (size_t)w * 3);
  }
  uLongf zlen = compressBound(raw_len);
  uint8_t* z = (uint8_t*)malloc(zlen);
  compress2(z, &zlen, raw, raw_len, 6);
  FILE* f = fopen(path, "wb");
  if (!f) return false;
  static const uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
  fwrite(sig, 1, 8, f);
  uint8_t ihdr[13];
  be32(ihdr, (uint32_t)w);
  be32(ihdr + 4, (uint32_t)h);
  ihdr[8] = 8; ihdr[9] = 2; ihdr[10] = 0; ihdr[11] = 0; ihdr[12] = 0;
  chunk(f, "IHDR", ihdr, 13);
  chunk(f, "IDAT", z, (uint32_t)zlen);
  chunk(f, "IEND", nullptr, 0);
  fclose(f);
  free(raw);
  free(z);
  return true;
}

// ---------------------------------------------------------------- terminal playback
static void utf8_of(uint8_t ch, char* out) {
  static const char* const kMap[] = {"█", "▓", "▒", "░", "─", "│", "┌", "┐", "└", "┘", "├", "┤",
                                     "▀", "▄", "═", "║", "╔", "╗", "╚", "╝", "·", "»", "■"};
  if (ch >= 128 && ch <= 150) {
    strcpy(out, kMap[ch - 128]);
  } else {
    out[0] = (ch >= 32 && ch < 127) ? (char)ch : ' ';
    out[1] = 0;
  }
}

static void print_grid_ansi(const Grid* g, float fade) {
  static char buf[1 << 20];
  int n = 0;
  n += snprintf(buf + n, sizeof buf - n, "\x1b[H");
  for (int y = 0; y < g->rows; ++y) {
    for (int x = 0; x < g->cols; ++x) {
      const Cell* c = cell_at(g, x, y);
      char u[8];
      utf8_of(c->ch, u);
      n += snprintf(buf + n, sizeof buf - n, "\x1b[38;2;%d;%d;%dm%s", (int)(c->r * fade), (int)(c->g * fade),
                    (int)(c->b * fade), u);
    }
    n += snprintf(buf + n, sizeof buf - n, "\x1b[0m\n");
  }
  fwrite(buf, 1, n, stdout);
  fflush(stdout);
}

int main(int argc, char** argv) {
  enum { RAW, PNG, TERM } mode = RAW;
  double fps = 30.0, ready_at = 9.0;
  uint64_t seed = 1337;
  const char* png_dir = "out/frames";
  char at_list[512] = "";
  for (int i = 1; i < argc; ++i) {
    if (!strcmp(argv[i], "--raw")) mode = RAW;
    else if (!strcmp(argv[i], "--term")) mode = TERM;
    else if (!strcmp(argv[i], "--png") && i + 1 < argc) { mode = PNG; png_dir = argv[++i]; }
    else if (!strcmp(argv[i], "--at") && i + 1 < argc) snprintf(at_list, sizeof at_list, "%s", argv[++i]);
    else if (!strcmp(argv[i], "--fps") && i + 1 < argc) fps = atof(argv[++i]);
    else if (!strcmp(argv[i], "--ready-at") && i + 1 < argc) ready_at = atof(argv[++i]);
    else if (!strcmp(argv[i], "--seed") && i + 1 < argc) seed = strtoull(argv[++i], nullptr, 10);
    else { fprintf(stderr, "unknown option %s\n", argv[i]); return 2; }
  }
  font_build_atlas(g_atlas);
  const int cols = kW / kCellW, rows = kH / kCellH;
  const int ox = (kW - cols * kCellW) / 2, oy = (kH - rows * kCellH) / 2;
  Show* show = show_create(seed, cols, rows);

  if (mode == TERM) fputs("\x1b[2J\x1b[?25l", stdout);
  double stills[64];
  int n_stills = 0, next_still = 0;
  for (char* tok = strtok(at_list, ","); tok && n_stills < 64; tok = strtok(nullptr, ",")) stills[n_stills++] = atof(tok);

  int frames = 0;
  for (int f = 0;; ++f) {
    const double t = f / fps;
    const FrameInfo fi = show_render(show, t, t >= ready_at, &g_grid);
    if (mode == TERM) {
      print_grid_ansi(&g_grid, fi.fade);
      usleep((useconds_t)(1e6 / fps));
    } else if (mode == RAW) {
      raster_frame(&g_grid, g_atlas, kW, kH, ox, oy, fi.fade, fi.flicker, g_rgb);
      fwrite(g_rgb, 1, sizeof g_rgb, stdout);
    } else {
      while (next_still < n_stills && t + 0.5 / fps >= stills[next_still]) {
        raster_frame(&g_grid, g_atlas, kW, kH, ox, oy, fi.fade, fi.flicker, g_rgb);
        char path[512];
        snprintf(path, sizeof path, "%s/frame_%05.2fs.png", png_dir, stills[next_still]);
        write_png(path, g_rgb, kW, kH);
        fprintf(stderr, "wrote %s\n", path);
        ++next_still;
      }
    }
    ++frames;
    if (fi.finished || t > 120.0) {
      if (mode != TERM) fprintf(stderr, "finished after %.2f s (%d frames)\n", t, frames);
      break;
    }
  }
  if (mode == TERM) fputs("\x1b[0m\x1b[?25h\n", stdout);
  return 0;
}
