// gl_renderer.h - OpenGL ES 2.0 renderer for the engine's character grid.
#pragma once
#include <stdint.h>

namespace hb {
struct Grid;
}

class GlRenderer {
 public:
  // Needs a current EGL context. On failure returns false and writes a reason to err.
  bool init(int view_w, int view_h, int cols, int rows, const uint8_t* atlas, char* err, int errcap);
  // gain = fade * flicker. Returns false if OpenGL reported an error.
  bool draw(const hb::Grid* grid, float gain);

 private:
  unsigned prog_ = 0, grid_tex_ = 0, font_tex_ = 0;
  int gain_loc_ = -1;
  int view_w_ = 0, view_h_ = 0, cols_ = 0, rows_ = 0, origin_x_ = 0, origin_y_ = 0;
};
