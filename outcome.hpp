#pragma once
#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <algorithm>
namespace aim {
using Ms = int64_t;
enum class Credit { None, Knock, Kill };
struct Proof {
  Credit kind = Credit::None;
  Ms onset = 0;
  bool personal = false, fresh = false, playing = false;
  std::string opponent;
  bool personalAnnouncement = false;
  bool valid() const {
    return kind != Credit::None && personal && fresh && playing && onset > 0 &&
           (personalAnnouncement || !opponent.empty());
  }
};
// Native NV12 samples, normalized to 1664 x 936. No graphics operations.
template <int X, int Y, int W, int H> struct Patch {
  unsigned char y[H][W]{}, uv[H / 2][W]{};
  void sample(const unsigned char *l, const unsigned char *c, int ls, int cs,
              int w, int h) {
    for (int j = 0; j < H; ++j) {
      auto a = l + size_t((Y + j) * h / 936) * ls;
      auto b = c + size_t((Y + j) * h / 936 / 2) * cs;
      if (w == 1664) {
        memcpy(y[j], a + X, W);
        if (!(j & 1))
          memcpy(uv[j / 2], b + X, W);
      } else
        for (int i = 0; i < W; i += 2) {
          int x = (X + i) * w / 1664;
          y[j][i] = a[x];
          y[j][i + 1] = a[(X + i + 1) * w / 1664];
          if (!(j & 1)) {
            uv[j / 2][i] = b[x & ~1];
            uv[j / 2][i + 1] = b[x | 1];
          }
        }
    }
  }
  int u(int x, int j) const { return uv[j / 2][x & ~1]; }
  int v(int x, int j) const { return uv[j / 2][x | 1]; }
};
struct OutcomePixels {
  Patch<560, 630, 544, 66> banner;
  Patch<1040, 160, 550, 56> feed;
  Patch<38, 832, 50, 70> self;
  Patch<1410, 830, 214, 80> weapon;
  Patch<615, 0, 434, 38> heading;
  void sample(const unsigned char *l, const unsigned char *c, int ls, int cs,
              int w, int h) {
    banner.sample(l, c, ls, cs, w, h);
    feed.sample(l, c, ls, cs, w, h);
    self.sample(l, c, ls, cs, w, h);
    weapon.sample(l, c, ls, cs, w, h);
    heading.sample(l, c, ls, cs, w, h);
  }
};
struct Visual {
  int colour = 0, same = 0, red = 0, ammo = 0, white = 0;
  bool playing() const { return colour && ammo >= 35; }
  bool candidate() const {
    return playing() && same >= 45 && red >= 20 && white >= 55;
  }
};
inline int teamColour(int u, int v) {
  if (u < 16 || v < 16 || u > 240 || v > 240)
    return 0;
  if (v < 105 && u > 129 && u < 162)
    return 1; // teal
  if (u < 109 && v < 132)
    return 2; // green
  if (u < 112 && v > 155)
    return 3; // orange
  return 0;
}
inline Visual inspect(const OutcomePixels &f) {
  Visual a;
  int votes[4]{}, background[4]{};
  // Follow the chevron around the local legend portrait, not a fixed player
  // name.
  for (int y = 10; y < 60; y += 2) {
    int cx = 10 + std::abs(y - 20) * 55 / 100;
    for (int x = cx; x < cx + 10; x += 2) {
      if (f.self.y[y][x] > 38)
        ++votes[teamColour(f.self.u(x, y), f.self.v(x, y))];
      ++background[teamColour(f.self.u(x + 10, y), f.self.v(x + 10, y))];
    }
  }
  for (int c = 1; c <= 3; ++c)
    if (votes[c] >= 38 && votes[c] > background[c] + 12)
      a.colour = c;
  for (int y = 5; y < 23; ++y)
    for (int x = 0; x < 405; ++x) {
      auto z = f.feed.y[y][x];
      if (z > 83 && z < 210 && a.colour &&
          teamColour(f.feed.u(x, y), f.feed.v(x, y)) == a.colour)
        ++a.same;
    }
  for (int y = 12; y < 34; ++y)
    for (int x = 60; x < 485; ++x) {
      a.red += f.banner.v(x, y) > 160;
      a.white += f.banner.y[y][x] > 182;
    }
  for (int y = 8; y < 46; ++y)
    for (int x = 64; x < 140; ++x)
      a.ammo += f.weapon.y[y][x] > 195 && std::abs(f.weapon.v(x, y) - 128) < 15;
  return a;
}
} // namespace aim
