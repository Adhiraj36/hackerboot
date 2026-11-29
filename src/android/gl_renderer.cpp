// gl_renderer.cpp - draws the engine's character grid with OpenGL ES 2.0.
//
// Per frame the CPU uploads the grid (60x63 cells, 4 bytes each, ~15 KB) as a
// small texture and draws ONE full-screen rectangle. A fragment shader looks
// up, for every pixel, which cell it is in, which character that cell holds,
// and the matching pixel of the font atlas. That is the whole renderer: very
// little CPU and GPU work, so it barely competes with Android while it boots.
//
// The shader is the GPU twin of hb::raster_frame() in engine/font_raster.cpp
// (the Mac preview). Keep the two in sync.
#include "gl_renderer.h"

#include <GLES2/gl2.h>
#include <stdio.h>

#include "../engine/engine.h"

static_assert(sizeof(hb::Cell) == 4, "Cell must be 4 tightly packed bytes (uploaded as RGBA)");

namespace {

const char* kVertex =
    "attribute vec2 aPos;\n"
    "void main() { gl_Position = vec4(aPos, 0.0, 1.0); }\n";

const char* kFragment =
    "#ifdef GL_FRAGMENT_PRECISION_HIGH\n"
    "precision highp float;\n"
    "#else\n"
    "precision mediump float;\n"
    "#endif\n"
    "uniform sampler2D uGrid;   // RGBA = (glyph, red, green, blue)\n"
    "uniform sampler2D uFont;   // LUMINANCE_ALPHA = (sharp, glow)\n"
    "uniform vec2 uGridTex;     // grid texture size in cells\n"
    "uniform vec2 uAtlas;       // atlas size in pixels\n"
    "uniform vec2 uOrigin;      // top-left of the grid, pixels\n"
    "uniform vec2 uDim;         // columns, rows in use\n"
    "uniform vec2 uView;        // surface size, pixels\n"
    "uniform float uGain;       // fade * flicker\n"
    "void main() {\n"
    "  vec2 pix = vec2(gl_FragCoord.x, uView.y - gl_FragCoord.y);  // top-left origin\n"
    "  vec2 p = pix - uOrigin;\n"
    "  vec2 cell = floor(p / vec2(12.0, 24.0));\n"
    "  if (p.x < 0.0 || p.y < 0.0 || cell.x >= uDim.x || cell.y >= uDim.y) {\n"
    "    gl_FragColor = vec4(0.0, 0.0, 0.0, 1.0);\n"
    "    return;\n"
    "  }\n"
    "  vec4 c = texture2D(uGrid, (cell + 0.5) / uGridTex);\n"
    "  float ch = floor(c.r * 255.0 + 0.5);\n"
    "  vec2 local = p - cell * vec2(12.0, 24.0);\n"
    "  vec2 glyph = vec2(mod(ch, 16.0), floor(ch / 16.0));\n"
    "  vec4 f = texture2D(uFont, (glyph * vec2(12.0, 24.0) + local) / uAtlas);\n"
    "  float v = f.r + 0.5 * f.a * (1.0 - f.r);\n"
    "  float row = floor(pix.y);\n"
    "  float scan = mod(row, 2.0) > 0.5 ? 0.86 : 1.0;\n"
    "  vec2 q = (vec2(floor(pix.x), row) / uView - 0.5) * 2.0;\n"
    "  float vig = 1.0 - 0.10 * dot(q, q);\n"
    "  gl_FragColor = vec4(vec3(c.g, c.b, c.a) * (v * scan * vig * uGain), 1.0);\n"
    "}\n";

GLuint compile(GLenum type, const char* src, char* err, int errcap) {
  GLuint s = glCreateShader(type);
  if (!s) {
    snprintf(err, errcap, "glCreateShader failed");
    return 0;
  }
  glShaderSource(s, 1, &src, nullptr);
  glCompileShader(s);
  GLint ok = 0;
  glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
  if (!ok) {
    char log[512] = {0};
    glGetShaderInfoLog(s, sizeof log, nullptr, log);
    snprintf(err, errcap, "shader compile failed: %s", log);
    glDeleteShader(s);
    return 0;
  }
  return s;
}

}  // namespace

bool GlRenderer::init(int view_w, int view_h, int cols, int rows, const uint8_t* atlas, char* err,
                      int errcap) {
  view_w_ = view_w;
  view_h_ = view_h;
  cols_ = cols;
  rows_ = rows;
  origin_x_ = (view_w - cols * hb::kCellW) / 2;
  origin_y_ = (view_h - rows * hb::kCellH) / 2;

  GLuint vs = compile(GL_VERTEX_SHADER, kVertex, err, errcap);
  if (!vs) return false;
  GLuint fs = compile(GL_FRAGMENT_SHADER, kFragment, err, errcap);
  if (!fs) return false;
  prog_ = glCreateProgram();
  glAttachShader(prog_, vs);
  glAttachShader(prog_, fs);
  glBindAttribLocation(prog_, 0, "aPos");
  glLinkProgram(prog_);
  GLint ok = 0;
  glGetProgramiv(prog_, GL_LINK_STATUS, &ok);
  if (!ok) {
    char log[512] = {0};
    glGetProgramInfoLog(prog_, sizeof log, nullptr, log);
    snprintf(err, errcap, "program link failed: %s", log);
    return false;
  }
  glUseProgram(prog_);

  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  GLuint tex[2];
  glGenTextures(2, tex);
  grid_tex_ = tex[0];
  font_tex_ = tex[1];

  // Font atlas: 192x384, sharp + glow.
  glActiveTexture(GL_TEXTURE1);
  glBindTexture(GL_TEXTURE_2D, font_tex_);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE_ALPHA, hb::kAtlasW, hb::kAtlasH, 0, GL_LUMINANCE_ALPHA,
               GL_UNSIGNED_BYTE, atlas);

  // Grid: kMaxCols x kMaxRows cells (the Grid struct's own memory layout).
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D, grid_tex_);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, hb::kMaxCols, hb::kMaxRows, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);

  glUniform1i(glGetUniformLocation(prog_, "uGrid"), 0);
  glUniform1i(glGetUniformLocation(prog_, "uFont"), 1);
  glUniform2f(glGetUniformLocation(prog_, "uGridTex"), (float)hb::kMaxCols, (float)hb::kMaxRows);
  glUniform2f(glGetUniformLocation(prog_, "uAtlas"), (float)hb::kAtlasW, (float)hb::kAtlasH);
  glUniform2f(glGetUniformLocation(prog_, "uOrigin"), (float)origin_x_, (float)origin_y_);
  glUniform2f(glGetUniformLocation(prog_, "uDim"), (float)cols, (float)rows);
  glUniform2f(glGetUniformLocation(prog_, "uView"), (float)view_w, (float)view_h);
  gain_loc_ = glGetUniformLocation(prog_, "uGain");

  static const GLfloat quad[8] = {-1.f, -1.f, 1.f, -1.f, -1.f, 1.f, 1.f, 1.f};
  glEnableVertexAttribArray(0);
  glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, quad);
  glViewport(0, 0, view_w, view_h);
  glDisable(GL_DEPTH_TEST);
  glDisable(GL_BLEND);

  const GLenum e = glGetError();
  if (e != GL_NO_ERROR) {
    snprintf(err, errcap, "GL error 0x%x during setup", e);
    return false;
  }
  return true;
}

bool GlRenderer::draw(const hb::Grid* grid, float gain) {
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D, grid_tex_);
  glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, hb::kMaxCols, rows_, GL_RGBA, GL_UNSIGNED_BYTE, grid->cells);
  glUniform1f(gain_loc_, gain);
  glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  return glGetError() == GL_NO_ERROR;
}
