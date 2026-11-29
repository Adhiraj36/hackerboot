#!/bin/bash
# Renders the animation on the Mac to out/preview.mp4 (full 720x1520, 30 fps)
# and out/preview.gif (half size). "Android ready" is simulated at READY_AT
# seconds (default 11: the finger is held briefly, then ACCESS GRANTED).
set -euo pipefail
cd "$(dirname "$0")/.."
READY_AT="${1:-11}"
./out/bin/preview --raw --fps 30 --ready-at "$READY_AT" --seed 2026 |
  ffmpeg -loglevel error -y -f rawvideo -pix_fmt rgb24 -s 720x1520 -r 30 -i - \
    -c:v libx264 -pix_fmt yuv420p -crf 18 -movflags +faststart out/preview.mp4
ffmpeg -loglevel error -y -i out/preview.mp4 \
  -vf "fps=20,scale=360:-1:flags=lanczos,split[a][b];[a]palettegen=max_colors=64[p];[b][p]paletteuse=dither=none" \
  out/preview.gif
ls -la out/preview.mp4 out/preview.gif
