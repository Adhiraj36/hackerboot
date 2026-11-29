// hand.cpp - the procedural ASCII middle finger.
//
// The hand is not stored as ASCII art. It is described with "signed distance
// functions" (SDFs): for any point, each shape (finger, knuckles, thumb, palm,
// wrist) reports how far the point is from its outline (negative = inside).
// Every frame we sample those distances at the corners and centre of each
// character cell and pick a character:
//   * outline crosses the cell  -> a line character chosen by the outline's
//                                  direction:  |  /  \  _  -
//   * cell fully inside          -> a shading character (. : - = + * # % @)
//                                  based on fake 3-D lighting
// Because it is maths, the same hand can be drawn at any size, which is what
// makes the rising and the "camera zoom" possible.
//
// Hand space: u to the right, v downwards, 1 unit ~ width of the palm.
// Origin is on the knuckle line, the finger tip is at v = -1.32.
#include "internal.h"

namespace hb {

namespace {

// Parts in front-to-back order (the thumb lies across the folded fingers).
enum { K_THUMB, K_MIDDLE, K_INDEX, K_RING, K_PINKY, K_FIST, K_WRIST, K_COUNT };

// Thickness of each part, used to normalise the shading depth.
const float kThick[K_COUNT] = {0.12f, 0.13f, 0.135f, 0.135f, 0.105f, 0.40f, 0.40f};

float sd_round_box(float px, float py, float cx, float cy, float hx, float hy, float r) {
  const float qx = fabsf(px - cx) - (hx - r), qy = fabsf(py - cy) - (hy - r);
  const float ox = qx > 0.f ? qx : 0.f, oy = qy > 0.f ? qy : 0.f;
  const float in = fminf(fmaxf(qx, qy), 0.f);
  return sqrtf(ox * ox + oy * oy) + in - r;
}

float sd_capsule(float px, float py, float ax, float ay, float bx, float by, float r) {
  const float pax = px - ax, pay = py - ay, bax = bx - ax, bay = by - ay;
  const float h = clampf((pax * bax + pay * bay) / (bax * bax + bay * bay), 0.f, 1.f);
  const float dx = pax - bax * h, dy = pay - bay * h;
  return sqrtf(dx * dx + dy * dy) - r;
}

// A fist seen from the front: the middle finger stands up from the centre,
// index (left), ring and pinky (right) are folded with their knuckles on
// top, and the thumb lies across them.
void eval_hand(float u, float v, float* d) {
  d[K_THUMB] = sd_capsule(u, v, -0.54f, 0.64f, 0.08f, 0.53f, 0.115f);
  d[K_MIDDLE] = sd_round_box(u, v, 0.f, -0.475f, 0.13f, 0.825f, 0.13f);  // tip at v = -1.30
  d[K_INDEX] = sd_round_box(u, v, -0.265f, 0.20f, 0.135f, 0.26f, 0.115f);
  d[K_RING] = sd_round_box(u, v, 0.265f, 0.22f, 0.135f, 0.25f, 0.115f);
  d[K_PINKY] = sd_round_box(u, v, 0.505f, 0.31f, 0.105f, 0.21f, 0.10f);
  d[K_FIST] = sd_round_box(u, v, 0.04f, 0.62f, 0.58f, 0.40f, 0.22f);
  d[K_WRIST] = sd_round_box(u, v, 0.04f, 1.60f, 0.40f, 0.80f, 0.10f);
}

inline float union_of(const float* d) {
  float m = d[0];
  for (int k = 1; k < K_COUNT; ++k) m = fminf(m, d[k]);
  return m;
}

// Per-point distances for every part, cached for the current frame.
float g_corner[(kMaxRows + 1) * (kMaxCols + 1)][K_COUNT];
float g_center[kMaxRows * kMaxCols][K_COUNT];

// Picks a line character for an outline with outward normal (nx, ny) (screen
// coordinates, y down). off_y: where the outline sits relative to the cell
// centre in pixels (positive = below the centre).
uint8_t edge_char(float nx, float ny, float off_y) {
  const float ax = fabsf(nx), ay = fabsf(ny);
  if (ay < 0.42f * ax) return '|';
  if (ax < 0.42f * ay) return off_y > 3.f ? '_' : '-';
  return (nx * ny < 0.f) ? '\\' : '/';
}

const char kRamp[] = ".:-=+*#%@";  // dark -> bright
const char kHex[] = "0123456789ABCDEF";

}  // namespace

void hand_draw(Grid* g, const HandParams* p, uint32_t seed) {
  const float s = p->scale;
  if (s <= 1.f) return;
  const float inv = 1.f / s;
  // Hand-space bounding box -> cell range (only evaluate where the hand can be).
  const float u_min = -0.80f, u_max = 0.78f, v_min = -1.40f, v_max = 2.50f;
  const int x0 = clampi((int)((p->anchor_x + u_min * s) / kCellW) - 1, 0, g->cols - 1);
  const int x1 = clampi((int)((p->anchor_x + u_max * s) / kCellW) + 1, 0, g->cols - 1);
  const int y0 = clampi((int)((p->anchor_y + (v_min + 0.5f) * s) / kCellH) - 1, 0, g->rows - 1);
  const int y1 = clampi((int)((p->anchor_y + (v_max + 0.5f) * s) / kCellH) + 1, 0, g->rows - 1);
  if (p->anchor_y + (v_min + 0.5f) * s > g->rows * kCellH) return;  // still below the screen

  const int stride = kMaxCols + 1;
  for (int y = y0; y <= y1 + 1; ++y)
    for (int x = x0; x <= x1 + 1; ++x) {
      const float u = ((float)(x * kCellW) - p->anchor_x) * inv;
      const float v = ((float)(y * kCellH) - p->anchor_y) * inv - 0.5f;
      eval_hand(u, v, g_corner[y * stride + x]);
    }
  for (int y = y0; y <= y1; ++y)
    for (int x = x0; x <= x1; ++x) {
      const float u = ((float)(x * kCellW + kCellW / 2) - p->anchor_x) * inv;
      const float v = ((float)(y * kCellH + kCellH / 2) - p->anchor_y) * inv - 0.5f;
      eval_hand(u, v, g_center[y * kMaxCols + x]);
    }

  const float moat = 14.f * inv;  // keep ~14 px of black around the outline
  const float hb = clampf(p->bright, 0.f, 1.f);

  for (int y = y0; y <= y1; ++y)
    for (int x = x0; x <= x1; ++x) {
      const float* dc = g_center[y * kMaxCols + x];
      const float* d00 = g_corner[y * stride + x];
      const float* d10 = g_corner[y * stride + x + 1];
      const float* d01 = g_corner[(y + 1) * stride + x];
      const float* d11 = g_corner[(y + 1) * stride + x + 1];
      const float* smp[5] = {dc, d00, d10, d01, d11};

      const float uc = ((float)(x * kCellW + kCellW / 2) - p->anchor_x) * inv;
      const float vc = ((float)(y * kCellH + kCellH / 2) - p->anchor_y) * inv - 0.5f;

      float un[5];
      int n_in = 0;
      for (int i = 0; i < 5; ++i) {
        un[i] = union_of(smp[i]);
        if (un[i] < 0.f) ++n_in;
      }
      if (n_in == 0 && un[0] > moat) continue;  // far from the hand

      // Progressive reveal: as the hand rises out of the bottom edge, the cells
      // just above the edge show random "decoding" glyphs before settling,
      // so the hand looks like it is being typed into existence.
      const float noise = hash01((uint32_t)x, (uint32_t)y, seed);
      const float cy_px = (float)(y * kCellH + kCellH / 2);
      const float above = (p->reveal_y - cy_px) / (p->band > 1.f ? p->band : 1.f) + 0.6f * noise - 0.3f;
      if (above < 0.f) continue;    // not drawn yet: the code underneath stays visible
      const bool fresh = above < 1.f;

      if (n_in == 0) {  // the black moat around the silhouette
        put(g, x, y, ' ', C_GREEN, 0);
        continue;
      }
      if (fresh) {
        const uint32_t h = (uint32_t)(hash01((uint32_t)x, (uint32_t)y, p->frame * 7919u) * 93.f);
        put(g, x, y, (uint8_t)(33 + h), C_WHITE, (int)(255 * hb));
        continue;
      }

      // Gradient of a part's distance field across the cell (direction only).
      auto grad = [&](int k, float* nx, float* ny) {
        const float gx = (d10[k] + d11[k]) - (d00[k] + d01[k]);
        const float gy = ((d01[k] + d11[k]) - (d00[k] + d10[k])) * ((float)kCellW / (float)kCellH);
        const float len = sqrtf(gx * gx + gy * gy) + 1e-6f;
        *nx = gx / len;
        *ny = gy / len;
      };

      // 1) The outer silhouette.
      if (n_in < 5) {
        float gx = (union_of(d10) + union_of(d11)) - (union_of(d00) + union_of(d01));
        float gy = ((union_of(d01) + union_of(d11)) - (union_of(d00) + union_of(d10))) *
                   ((float)kCellW / (float)kCellH);
        const float len = sqrtf(gx * gx + gy * gy) + 1e-6f;
        gx /= len;
        gy /= len;
        put(g, x, y, edge_char(gx, gy, -gy * un[0] * s), C_WHITE, (int)(255 * hb));
        continue;
      }

      // 2) Inner outlines between parts (e.g. the folded knuckles). A part's
      // outline is hidden where a part in front of it covers the whole cell.
      int edge_k = -1;
      for (int k = 0; k < K_COUNT && edge_k < 0; ++k) {
        int in_k = 0;
        for (int i = 0; i < 5; ++i) in_k += smp[i][k] < 0.f;
        if (in_k == 0 || in_k == 5) continue;
        if (k == K_MIDDLE && vc > 0.02f) continue;  // finger base blends into the fist
        if (k == K_WRIST) continue;                 // wrist joins the fist smoothly
        bool covered = false;
        for (int j = 0; j < k && !covered; ++j) {
          int in_j = 0;
          for (int i = 0; i < 5; ++i) in_j += smp[i][j] < 0.f;
          covered = (in_j == 5);
        }
        if (!covered) edge_k = k;
      }
      if (edge_k >= 0) {
        float nx, ny;
        grad(edge_k, &nx, &ny);
        put(g, x, y, edge_char(nx, ny, -ny * dc[edge_k] * s), C_BRIGHT, (int)(215 * hb));
        continue;
      }

      // 3) Details on the middle finger: the nail and two joint creases.
      int owner = 0;
      while (owner < K_COUNT - 1 && dc[owner] >= 0.f) ++owner;
      if (owner == K_MIDDLE) {
        // nail outline
        const float n0 = sd_round_box(uc, vc, 0.f, -1.12f, 0.075f, 0.13f, 0.065f);
        const float half_cell = 0.5f * (float)kCellH * inv;
        if (fabsf(n0) < 0.55f * (float)kCellW * inv && vc < -0.97f) {
          put(g, x, y, fabsf(uc) > 0.045f ? '|' : (vc < -1.12f ? '_' : '-'), C_BRIGHT, (int)(200 * hb));
          continue;
        }
        if ((fabsf(vc + 0.86f) < half_cell || fabsf(vc + 0.44f) < half_cell) && fabsf(uc) < 0.08f) {
          put(g, x, y, '-', C_GREEN, (int)(185 * hb));
          continue;
        }
      } else if (owner >= K_INDEX && owner <= K_PINKY) {
        // a knuckle wrinkle on each folded finger
        static const float kx[3] = {-0.265f, 0.265f, 0.505f};
        static const float ky[3] = {0.10f, 0.12f, 0.21f};
        const int i = owner - K_INDEX;
        if (fabsf(uc - kx[i]) < 0.06f && fabsf(vc - ky[i]) < 0.5f * (float)kCellH * inv) {
          put(g, x, y, '~', C_GREEN, (int)(185 * hb));
          continue;
        }
      }

      // 4) Fill with shading: depth inside the part + light from the top-left.
      float nx, ny;
      grad(owner, &nx, &ny);
      const float depth = clampf(-dc[owner] / kThick[owner], 0.f, 1.f);
      const float rim = 1.f - depth;
      // pseudo 3-D normal: tilted outward near the edge, facing the viewer in the middle
      float n3x = nx * rim, n3y = ny * rim, n3z = sqrtf(fmaxf(0.f, 1.f - rim * rim)) + 0.25f;
      const float nl = sqrtf(n3x * n3x + n3y * n3y + n3z * n3z);
      n3x /= nl;
      n3y /= nl;
      n3z /= nl;
      float shade = clampf(-0.42f * n3x - 0.52f * n3y + 0.74f * n3z, 0.f, 1.f);
      if (owner == K_FIST) shade *= 0.82f;   // fingers stand out against the fist
      if (owner == K_WRIST) shade *= 0.62f;  // forearm darker still

      // Some fill cells show live hex digits: the finger is "made of code".
      const float gl = hash01((uint32_t)x * 3u, (uint32_t)y, seed ^ (p->frame / 4u) * 2654435761u);
      if (gl < p->detail_glitter * 0.35f) {
        put(g, x, y, (uint8_t)kHex[(int)(gl * 997.f) & 15], C_LIME, (int)((90 + 140 * shade) * hb));
        continue;
      }
      const int ri = 2 + (int)(shade * 6.99f);
      put(g, x, y, (uint8_t)kRamp[clampi(ri, 0, 8)], C_GREEN, (int)((70 + 175 * shade) * hb));
    }
}

}  // namespace hb
