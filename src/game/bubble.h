// Co-op's Bubbles option: the bubble drawn round a brother floating in one,
// into a finished picture (SMB1 / The Lost Levels and SMB3's co-op; Super
// Mario World's in its own branch draws the same): a pale ring edged darker
// (seen on pale skies too), a faint fill, a glint up and to the left.
#pragma once
#include <cmath>
#include <cstdint>
#include "core/ppu.h"

// (cx, cy: its middle on the 256 px picture, x from the 4:3 picture's left edge, into the margins; bright: the
// picture's own brightness, 0-15: the ring fades with it, it stayed lit on a black screen)
inline void drawCoopBubble(uint32_t* frame, int cx, int cy, int height = 224, int bright = 15) {
  if (bright <= 0) return;
  constexpr int kR = 16;
  const auto blend = [bright](uint32_t c, int r, int g, int b, int a) {
    r = r * bright / 15, g = g * bright / 15, b = b * bright / 15;
    const int cr = (c >> 16) & 255, cg = (c >> 8) & 255, cb = c & 255;
    return (uint32_t)(((cr + (r - cr) * a / 256) << 16) | ((cg + (g - cg) * a / 256) << 8) | (cb + (b - cb) * a / 256));
  };
  for (int y = cy - kR - 1; y <= cy + kR + 1; y++) {
    if (y < 0 || y >= height) continue;
    for (int x = cx - kR - 1; x <= cx + kR + 1; x++) {
      if (x < -kMaxExt || x >= 256 + kMaxExt) continue;
      const double d = std::sqrt((double)(x - cx) * (x - cx) + (double)(y - cy) * (y - cy));
      if (d > kR + 0.7) continue;
      uint32_t& px = frame[y * kLineW + kMaxExt + x];
      if (d > kR - 0.5) {
        px = blend(px, 50, 100, 185, 170);  // (the darker edge)
      } else if (d > kR - 2.0) {
        px = blend(px, 215, 240, 255, 230);  // (the ring)
      } else {
        px = blend(px, 170, 215, 255, 52);  // (the fill)
        const double ang = std::atan2((double)(y - cy), (double)(x - cx));
        if (d > kR - 6 && d < kR - 3 && ang < -1.9 && ang > -2.9) px = blend(px, 255, 255, 255, 230);  // (the glint)
      }
    }
  }
}
