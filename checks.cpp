#include "engine.hpp"
#include <cstdlib>
#include <iostream>
using namespace aim;
void testCheck(bool b, int line) {
  if (!b) {
    std::cerr << "failure line " << line << std::endl;
    std::abort();
  }
}
#define check(b) testCheck((b), __LINE__)
int main() {
  Profile p;
  Fight f;
  Vision vision;
  Frame image;
  for (int i = 0; i < 20; i++) {
    image.t += 250;
    auto e = vision.read(image, p);
    check(!e.target && !e.hit && !e.damage);
  }
  // A fixed textured center surrounded by a moving background.
  for (int y = 0; y < 96; y++)
    for (int x = 0; x < 160; x++)
      image.y[y * 160 + x] = (x * x * 17 + y * 23 + x * y) % 195;
  Frame moved = image;
  moved.t += 250;
  for (int y = 0; y < 96; y++)
    for (int x = 0; x < 150; x++)
      if (abs(x - 80) > 15)
        moved.y[y * 160 + x] = image.y[y * 160 + x + 9];
  vision.read(image, p);
  auto tracking = vision.read(moved, p);
  check(tracking.target && tracking.motion == 9);
  moved.t += 900;
  check(!vision.read(moved, p).target);
  auto spray = [](Fight &fight, Ms start, int amount = 12, bool track = false) {
    for (int i = 0; i < (amount == 14 ? 4 : 5); i++) {
      Evidence e;
      e.span = 65;
      e.white = 58 - i * amount;
      e.leftEdge = 36 + (i % 2) * 11;
      e.glow = 80;
      e.centerChange = true;
      e.damage = true;
      e.target = track;
      e.motion = track ? 10 : 0;
      e.offset = i % 2 ? 10 : -10;
      fight.observe(start + i * 250, e);
    }
  };
  auto knock = [](Ms onset) {
    return Proof{Credit::Knock, onset, true, true, true, "Opponent"};
  };
  p.selectivity = 0;
  p.almost = true;
  for (int mode = 0; mode < 9; mode++) {
    Fight trial;
    if (mode != 6)
      spray(trial, 1000, mode == 7 ? 3 : 12);
    auto proof = knock(2200);
    if (mode == 0)
      proof.kind = Credit::None; // unconverted
    if (mode == 1)
      proof.personal = false; // teammate
    if (mode == 2)
      proof.playing = false; // spectator
    if (mode == 3)
      proof.fresh = false;
    if (mode == 4)
      proof.onset = 500; // previous engagement
    if (mode == 5)
      proof.opponent.clear();
    // 6 no damage, 7 ordinary chip damage, 8 stale notification
    if (mode == 8)
      proof.onset = 3400;
    trial.confirm(3600, proof);
    check(!trial.finish(8000, p).start);
  }
  // Low lateral travel, large and rapid depletion, independent feedback.
  for (int mode = 0; mode < 6; ++mode) {
    Fight trial;
    for (int i = 0; i < 4; ++i) {
      Evidence e;
      e.leftEdge = mode == 1 ? 28 : 47;
      e.span = 66;
      e.white = mode == 2 ? 36 - i * 9 : 60 - i * 17;
      e.damage = true;
      e.glow = mode == 3 ? 0 : 90;
      e.centerChange = mode != 4;
      trial.observe(1000 + i * 250, e);
    }
    if (mode != 5)
      trial.confirm(2300, knock(2000));
    auto out = trial.finish(6000, p);
    check(bool(out.start) == (mode == 0));
    if (out.start)
      check(out.reason == "Likely One-Clip" && out.quality >= 85);
  }
  // A fast conversion with three observations and no broad lateral sweep.
  for (int mode = 0; mode < 5; ++mode) {
    Fight trial;
    for (int i = 0; i < 3; i++) {
      Evidence e;
      e.span = 67;
      e.leftEdge = i == 0 ? 58 : 51;
      e.white = i == 0 ? 47 : i == 1 ? 36 : 15;
      e.centerChange = mode != 1;
      e.glow = mode == 2 ? 100 : 140 + 35 * i;
      e.damage = true;
      trial.observe(1000 + i * 250, e);
    }
    auto proof = knock(1750);
    if (mode == 3)
      proof.personal = false;
    if (mode == 4)
      proof.fresh = false;
    trial.confirm(2000, proof);
    auto out = trial.finish(5000, p);
    check((mode == 0) == bool(out.start));
    if (out.start)
      check(out.reason == "Likely One-Clip" && out.peak == 1500);
  }
  OutcomePixels missing{};
  check(inspect(missing).colour == 0);
  memset(missing.self.y, 140, sizeof(missing.self.y));
  memset(missing.self.uv, 90, sizeof(missing.self.uv));
  check(inspect(missing).colour == 0);
  Fight ordinary;
  for (int i = 0; i < 5; ++i) {
    Evidence e;
    e.leftEdge = 38;
    e.span = 65;
    e.white = 58 - 12 * i;
    e.glow = 90;
    e.centerChange = true;
    ordinary.observe(1000 + i * 250, e);
  }
  ordinary.confirm(2500, knock(2200));
  check(!ordinary.finish(8000, p).start);
  spray(f, 1000);
  f.confirm(2450, knock(2200));
  check(!f.finish(4800, p).start);
  spray(f, 4800, 12, true);
  auto kill = knock(6000);
  kill.kind = Credit::Kill;
  f.confirm(6250, kill);
  check(!f.finish(8700, p).start);
  auto saved = f.finish(8900, p);
  check(saved.start == 1000 && saved.end == 5800 &&
        saved.reason == "Clean Tracking");
  f.confirm(9000, kill);
  check(!f.finish(9500, p).start);
  spray(f, 10000);
  f.confirm(12400, knock(11200));
  check(f.finish(14500, p).reason == "Likely One-Clip");
  p.selectivity = 100;
  for (bool almost : {false, true}) {
    Fight trial;
    p.almost = almost;
    spray(trial, 1000, 14);
    trial.confirm(2450, knock(2200));
    auto out = trial.finish(5500, p);
    check(out.almost == almost && bool(out.start) == almost);
  }
  for (int mask = 0; mask < 8; ++mask) {
    RecordingTypes types{bool(mask & 1), bool(mask & 2), bool(mask & 4)};
    check(types.allows("Likely One-Clip") == bool(mask & 1));
    check(types.allows("Clean Tracking") == bool(mask & 2));
    check(types.allows("Sustained Burst") == bool(mask & 4));
  }
  Saves s;
  s.saving(false);
  check(!s.saved());
  s.saving(true);
  s.saving(false);
  check(!s.saved() && !s.saved());
  s.saving(true);
  check(s.saved() && !s.saved());
  check(filename("Clean Tracking", "2026-12-27_21-14-08", "mkv", 1) ==
        "Clean Tracking - 2026-12-27_21-14-08 (1).mkv");
  std::cout << "Engine checks passed\n";
}
