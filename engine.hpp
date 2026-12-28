#pragma once
#include "outcome.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
namespace aim {
using Ms = int64_t;
struct Profile {
  int selectivity = 75, pre = 4, post = 3, gap = 2;
  bool almost = false, controller = false;
  double radius = .045, damageX = .56, damageY = .39;
};
struct RecordingTypes {
  bool oneClip = true, tracking = true, burst = true;
  bool allows(const std::string &reason) const {
    if (reason == "Likely One-Clip")
      return oneClip;
    if (reason == "Clean Tracking")
      return tracking;
    return reason == "Sustained Burst" && burst;
  }
};
struct Event {
  Ms start = 0, peak = 0, end = 0;
  int quality = 0, confidence = 0;
  std::string reason;
  bool almost = false;
  Credit credit = Credit::None;
  Ms creditedAt = 0;
};
inline std::string filename(std::string reason, std::string stamp,
                            std::string ext, int n) {
  return reason + " - " + stamp + (n ? " (" + std::to_string(n) + ")" : "") +
         "." + ext;
}
struct Evidence {
  bool hit = false, damage = false, target = false, stick = false;
  int fill = -1, axis = 0, width = 0;
  int motion = 0, offset = 0;
  bool centerChange = false;
  int span = 0, leftEdge = 0, white = 0, bar = 0, glow = 0, ink = 0;
};
struct Frame {
  // Sample every other pixel at the reference resolution, staying on NV12
  // chroma pairs.
  template <class T>
  void readHud(T *luma, T *uv, int ys, int vs, int w, int h, int ox = 0,
               int oy = 0) {
    for (int j = 0; j < 76; ++j) {
      int y = (h / 2 + (2 * j - 152) * h / 936 - oy) & ~1;
      for (int i = 0; i < 128; ++i) {
        int x = (w / 2 + (2 * i - 160) * w / 1664 - ox) & ~1;
        int k = j * 128 + i;
        hy[k] = luma[y * ys + x];
        hv[k] = uv[(y / 2) * vs + x + 1];
      }
    }
  }
  std::array<unsigned char, 128 * 76> hy{}, hv{};
  static constexpr int W = 160, H = 96;
  // Central 50% x 53.3% of output. Luma and red chroma.
  std::array<unsigned char, W * H> y{}, v{};
  Ms t = 0;
};
struct Vision {
  Frame prev{}, anchor{};
  Ms nextFlow = 0, flowUntil = 0, flowCooldown = 0;
  int lastInk = 0, lastGlow = 0, lastMark = 0, lastDamage = 0;
  Evidence read(const Frame &f, const Profile &p, bool exporting = false) {
    Evidence e;
    int mark = 0, hud = 0, arms = 0, contrast = 0;
    int dx = int(80 + (p.damageX - .5) * 320),
        dy = int(48 + (p.damageY - .5) * 180);
    for (int y = 1; y < 95; y++)
      for (int x = 1; x < 159; x++) {
        int i = y * 160 + x, a = x - 80, b = y - 48;
        bool bright = f.y[i] > 203 || (f.v[i] > 166 && f.y[i] > 65);
        if (bright && abs(abs(a) - abs(b)) <= 2 && abs(b) >= 2 &&
            abs(b) <= p.radius * 180) {
          ++mark;
          arms |= 1 << ((a > 0) + 2 * (b > 0));
        }
        if (bright && abs(x - dx) < 16 && abs(y - dy) < 6 &&
            abs(f.y[i] - f.y[i - 1]) > 30)
          ++hud;
        if (abs(a) < 6 && abs(b) < 11 && abs(f.y[i] - f.y[i - 1]) > 30)
          ++contrast;
      }
    e.hit = arms == 15 && mark >= 6 && mark < 60 && abs(mark - lastMark) >= 3;
    e.damage = hud >= 6 && hud < 95 && abs(hud - lastDamage) >= 4;
    lastMark = mark;
    lastDamage = hud;
    // Match multiple background patches, allowing vertical recoil and
    // occlusion.
    if (prev.t && f.t > prev.t && f.t - prev.t < 600) {
      // Compare against a time-spaced center reference as well as the
      // adjacent frame. A smooth pan can be subpixel between HUD probes.
      if (!anchor.t || f.t - anchor.t > 250)
        anchor = prev;
      int spaced = 0;
      int changed = 0;
      for (int y = 36; y <= 60; ++y)
        for (int x = 74; x <= 86; ++x) {
          int i = y * 160 + x;
          spaced += abs(f.y[i] - anchor.y[i]) > 28;
          changed += abs(f.y[i] - prev.y[i]) > 28;
        }
      e.centerChange = (changed >= 14 || (spaced >= 14 && spaced < 240)) &&
                       changed < 240 && contrast >= 5;
      auto flow = [&](int cx, int cy, int limit, int vertical) {
        int cost[49], best = 99999, offset = 0;
        for (int d = -limit; d <= limit; ++d) {
          int low = 99999;
          for (int dy = -vertical; dy <= vertical; ++dy) {
            int err = 0;
            for (int j = -6; j <= 6; j += 2)
              for (int k = -4; k <= 4; ++k) {
                int i = (cy + j) * 160 + cx + k;
                err += std::min(60, abs(f.y[i] - prev.y[i + d + 160 * dy]));
              }
            low = std::min(low, err);
          }
          cost[d + limit] = low;
          if (low < best) {
            best = low;
            offset = d;
          }
        }
        int second = 99999;
        for (int d = -limit; d <= limit; ++d)
          if (abs(d - offset) > 1)
            second = std::min(second, cost[d + limit]);
        return best < 1500 && second > best * 1.08 + 45 ? offset : 100;
      };
      if (f.t >= flowCooldown && e.centerChange && (e.hit || e.damage)) {
        flowUntil = f.t + 1150;
        flowCooldown = f.t + 3200;
      }
      if (contrast >= 5 &&
          (f.t >= nextFlow || (!exporting && f.t < flowUntil))) {
        nextFlow = f.t + 195;
        int c = flow(80, 48, 8, 2);
        if (abs(c) <= 3) {
          int offsets[] = {flow(31, 48, 24, 4), flow(129, 48, 24, 4),
                           flow(44, 31, 24, 4), flow(116, 65, 24, 4)};
          int votes = 1;
          for (int d : offsets)
            if (abs(d) <= 24) {
              int sum = 0, n = 0;
              for (int other : offsets)
                if (abs(other - d) <= 3) {
                  sum += other;
                  ++n;
                }
              if (n > votes) {
                votes = n;
                e.offset = sum / n;
              }
            }
          if (votes >= 2) {
            e.motion = abs(e.offset - c);
            e.target = e.motion >= 3;
          }
        }
      }
    }
    int longest = 0, left = 0, row = 0;
    for (int j = 14; j < 64; ++j) {
      int run = 0, red = 0, gap = 0;
      for (int i = 0; i < 128; ++i) {
        int k = j * 128 + i;
        bool r = f.hv[k] > 164 && f.hy[k] > 38;
        if (r || f.hy[k] > 170) {
          run++;
          red += r;
          gap = 0;
        } else if (run && !gap) {
          gap = 1;
          run++;
          continue;
        } else {
          red = run = 0;
        }
        if (red >= 3 && run > longest) {
          longest = run;
          left = i - run + 1;
          row = j;
        }
      }
    }
    // Red-tinted scenes can join the damage trail to the entire background.
    // Isolate the brighter saturated damage strip and neutral health fill.
    int neutralFill = 0;
    for (int x = left; x < left + longest; ++x)
      neutralFill += f.hy[row * 128 + x] > 175 && f.hv[row * 128 + x] < 155;
    if (longest > 80 || longest < 28 || neutralFill < 3) {
      int best = 0;
      for (int j = 22; j < 60; ++j) {
        int n = 0, fill = 0, trail = 0, gaps = 0;
        for (int i = 0; i < 128; i++) {
          auto k = j * 128 + i;
          bool white = f.hy[k] >= 175 && f.hv[k] < 157;
          bool red = f.hv[k] >= 206 && f.hy[k] > 39;
          if (white || red) {
            n++;
            fill += white;
            trail += red;
            gaps = 0;
          } else if (n && ++gaps <= 2) {
            ++n;
            continue;
          } else {
            n = fill = trail = gaps = 0;
          }
          if (n >= 45 && n <= 76 && fill > 3 && (trail >= 4 || fill >= 50) &&
              n > best && i >= 65 && i - n >= 6 && i - n <= 84) {
            best = n;
            left = i - n + 1;
            row = j;
          }
        }
      }
      if (best)
        longest = best;
    }
    int glow = 0, ink = 0;
    if (longest >= 28) {
      for (int j = std::max(0, row - 22); j < row - 2; ++j)
        for (int i = std::max(0, left - 16); i < std::min(128, left + 30);
             ++i) {
          int k = j * 128 + i;
          glow += f.hv[k] > 160;
          ink += f.hy[k] > 163 || f.hv[k] > 200;
        }
    }
    if (longest >= 30 && longest <= 80)
      for (int x = left; x < left + longest; ++x) {
        int k = row * 128 + x;
        e.white += f.hy[k] > 175 && f.hv[k] < 155;
      }
    e.span = longest;
    e.leftEdge = left;
    e.bar = longest;
    e.glow = glow;
    e.ink = ink;
    if (glow >= 70 && ink >= 35 &&
        (abs(ink - lastInk) >= 10 || abs(glow - lastGlow) >= 24))
      e.damage = true;
    else
      e.bar = 0;
    lastInk = ink;
    lastGlow = glow;
    // Track a neutral fill followed by a red depletion trail, separately
    // from the legacy largest-bright-region estimator. Normalize by width.
    for (int y = 14; y < 76; ++y) {
      int base = y * 128;
      for (int x = 0; x < 128;) {
        int a = x;
        while (x < 128 && f.hy[base + x] >= 170 && f.hv[base + x] < 158)
          ++x;
        int mid = x;
        if (mid - a >= 3 && x < 127 && f.hv[base + x + 1] >= 176)
          ++x;
        while (x < 128 && f.hv[base + x] >= 176 && f.hy[base + x] > 35)
          ++x;
        if (x == a) {
          ++x;
          continue;
        }
        int w = x - a;
        if (w < 44 || w > 80 || mid - a < 3 || x - mid < 3 || w <= e.width)
          continue;
        int axis = (x + a) / 2 - 80;
        if (std::abs(axis) > w / 2)
          continue;
        e.width = w;
        e.fill = (mid - a) * 100 / w;
        e.axis = axis;
      }
    }
    prev = f;
    return e;
  }
};
// Never score a raw hit, a feed row, or a disappearing health bar by itself.
// Keep a short history so a delayed OCR result only evaluates samples that
// preceded the credited outcome, not a later fight.
struct Fight {
  struct Sample {
    Ms t = 0;
    Evidence e;
  };
  std::array<Sample, 48> history{};
  unsigned cursor = 0;
  int burst = 0, run = 0;
  int damagePassed = 0, aimPassed = 0;
  Ms lastSample = 0, lastCredit = 0, started = 0, lastDamage = 0;
  std::string previousOpponent;
  Ms previousOutcome = 0;
  Event ev{};
  static bool bar(const Evidence &e) {
    return e.span >= 48 && e.span <= 80 && e.white >= 3 && e.leftEdge >= 8 &&
           e.leftEdge <= 86;
  }
  void observe(Ms t, Evidence e) {
    if (lastSample && (t <= lastSample || t - lastSample > 750)) {
      history = {};
      cursor = 0;
      started = lastDamage = 0;
    }
    lastSample = t;
    history[cursor++ % history.size()] = {t, e};
    if (bar(e) || (e.bar && e.centerChange)) {
      if (!started || t - lastDamage > 750)
        started = t;
      lastDamage = t;
    }
    burst = run = 0;
    for (const auto &q : history)
      if (q.t && t - q.t <= 1550) {
        burst += bar(q.e) && (q.e.damage || q.e.glow >= 40);
        run += q.e.target && (q.e.hit || q.e.damage);
      }
  }
  const char *decision = "IDLE";
  int score = 0, depleted = 0, observations = 0;
  bool needsProof(Ms t) const {
    return lastDamage && t >= lastDamage && t - lastDamage <= 900 &&
           lastDamage > started && burst >= 1;
  }
  void confirm(Ms t, const Proof &proof) {
    decision = "CREDIT_INVALID_OR_STALE";
    score = depleted = observations = 0;
    if (!proof.valid() || proof.onset <= lastCredit || t < proof.onset ||
        t - proof.onset > 2100)
      return;
    const auto consumed = lastCredit;
    lastCredit = proof.onset;
    bool acquisition = false;
    int changing = 0, lowGlow = 10000, highGlow = 0, travel = 0, maxWhite = 0;
    int corroboration = 0;
    int drops = 0, readings = 0, feedback = 0, motion = 0, turns = 0, dir = 0;
    double precision = 0;
    Ms first = 0, last = 0, peak = 0, attackStart = 0;
    Evidence previous{};
    for (unsigned i = 0; i < history.size(); i++) {
      const auto &q = history[(cursor + i) % history.size()];
      if (q.t <= consumed || q.t > proof.onset || proof.onset - q.t > 2200)
        continue;
      auto e = q.e;
      if (last && previous.white <= 18 && e.white > previous.white + 7 &&
          e.glow < 60 && !e.damage)
        continue;
      if (!bar(e) &&
          !(last &&
            (previous.white <= 20 ||
             (previous.damage && previous.centerChange && e.centerChange &&
              std::abs(previous.leftEdge - e.leftEdge) <= previous.span / 2)) &&
            e.white <= 2 && e.span >= 50 && e.span <= 78 && e.glow >= 55))
        continue;
      // Do not let a background refill erase a recently depleted track.
      if (last && peak && maxWhite - previous.white >= 16 &&
          e.white > previous.white + 7 && proof.onset - peak <= 800)
        continue;
      if (last &&
          (q.t - last > 650 || std::abs(e.leftEdge - previous.leftEdge) > 32 ||
           e.white > previous.white + 7)) {
        acquisition = false;
        changing = highGlow = 0;
        precision = 0;
        lowGlow = 10000;
        travel = maxWhite = 0;
        first = last = peak = attackStart = 0;
        corroboration = 0;
        drops = readings = feedback = motion = turns = dir = 0;
      }
      if (last && e.centerChange)
        travel += std::abs(e.leftEdge - previous.leftEdge);
      if (!first)
        first = q.t;
      // A short observed correction into the central aim region can add
      // weight to a qualifying engagement. Do not infer sub-frame accuracy.
      if (last && q.t - first <= 350 && previous.white - e.white >= 7 &&
          std::abs(previous.leftEdge + previous.span / 2 - 80) >= 18 &&
          std::abs(e.leftEdge + e.span / 2 - 80) <= 7 && e.centerChange)
        acquisition = true;
      if (last && previous.white - e.white >= 3 &&
          (e.centerChange || e.glow >= 40)) {
        if (!drops)
          attackStart = last;
        drops++;

        peak = q.t;
      }
      // Distance expressed in bar widths. Accumulate even small corrections.
      double error = std::abs(e.leftEdge + e.span * .5 - 80) / e.span;
      precision += std::exp(-12 * error * error);
      maxWhite = std::max(maxWhite, e.white);
      changing += e.centerChange;
      lowGlow = std::min(lowGlow, e.glow);
      highGlow = std::max(highGlow, e.glow);
      ++readings;
      corroboration += e.hit || (e.damage && e.glow > 0);
      feedback += (e.damage && e.glow > 0) || e.hit ||
                  (e.target && e.centerChange) ||
                  (last && previous.white > e.white &&
                   previous.glow != e.glow && e.centerChange && e.glow > 0);
      if (e.target && e.centerChange) {
        ++motion;

        turns += dir * e.offset < 0;
        dir = e.offset;
      }
      previous = e;
      last = q.t;
    }
    // Stage one: use net depletion, never sum oscillations as damage.
    observations = readings;
    int loss = depleted = std::max(0, maxWhite - previous.white);
    decision = "DAMAGE_STALE";
    if (!last || proof.onset - last > 800 || !peak || proof.onset - peak > 900)
      return;
    decision = "DAMAGE_UNCORROBORATED";
    if (!corroboration || readings < 3 || feedback < 2 || loss < 16)
      return;
    ++damagePassed;

    // Stage two: bounded evidence, not a checklist of acceptable trajectories.
    auto unit = [](double x) { return std::clamp(x, 0., 1.); };
    double n = readings, duration = double(peak - attackStart);
    double lock = precision / n, movement = unit(travel / 32.);
    double trackingEvidence = unit(motion / n) * (.75 + .25 * unit(turns));
    double correction = acquisition ? 1. : 0.;
    bool switched = previousOutcome && !previousOpponent.empty() &&
                    !proof.opponent.empty() &&
                    proof.opponent != previousOpponent &&
                    first >= previousOutcome &&
                    first - previousOutcome <= 900 && acquisition;
    previousOpponent = proof.opponent;
    previousOutcome = proof.onset;
    double execution = std::max({movement, trackingEvidence, correction});
    double response = std::max(unit((highGlow - lowGlow) / 60.), execution);
    // Extra samples during boosts should not penalize continuity between hits.
    double opportunities = std::min(n, 1. + duration / 250.);
    double continuity = unit(std::max(feedback, drops) / opportunities) *
                        unit(drops / 2.) *
                        unit(1. - std::max(0., duration - 1000.) / 1500.);
    double conversion = unit(loss / 48.) * unit((36. - previous.white) / 20.);
    double tempo = unit(loss * 20. / std::max(250., duration));
    double control = unit(changing / n) * std::max(lock, trackingEvidence);
    double reliability = unit((n - 2.) / 3.);
    double strength = conversion * (.55 + .45 * tempo);
    double evidence = control * (.50 + .50 * std::max(response, reliability));
    score = std::clamp(
        int(std::lround(
            100 * std::sqrt(strength * evidence) * (.70 + .30 * continuity) +
            6 * execution + 5 * trackingEvidence + (switched ? 5 : 0))),
        0, 100);
    decision = "AIM_BELOW_FLOOR";
    if (score < 68)
      return;
    ++aimPassed;
    decision = "AIM_ACCEPTED";
    int quality = score;
    bool tracking = trackingEvidence > .6;
    bool beam = tempo >= .6;
    if (!ev.start)
      ev.start = first;
    ev.end = std::max(ev.end, last);
    if (quality > ev.quality ||
        (quality == ev.quality && tracking && ev.reason != "Clean Tracking")) {
      ev.credit = proof.kind;
      ev.creditedAt = proof.onset;
      ev.reason = tracking ? "Clean Tracking"
                  : beam   ? "Likely One-Clip"
                           : "Sustained Burst";
      ev.peak = peak;
      ev.quality = quality;
      ev.confidence = std::min(96, 72 + feedback * 2 + drops * 3);
    }
  }
  struct Burst {
    Ms start = 0, end = 0;
    int high = 0, low = 100, n = 0, hits = 0, drops = 0, width = 0;
    double control = 0;
    bool converted(Ms now) const {
      // Repeated depletion under steady aim is independent of camera movement.
      bool sustained=hits>=1 && drops>=3 && high-low>=60 && control>=0.8*n;
      return n >= 3 && (hits>=2 || sustained) && drops >= 2 && high - low >= 40 &&
             low <= 50 && end - start >= 150 && now - start <= 1800 &&
             now - end <= 650;
    }
  };
  Burst rapid(Ms t) const {
    Burst b;
    int priorInk=0;
    for (unsigned i = 0; i < history.size(); ++i) {
      auto q = history[(cursor + i) % history.size()];
      auto &e = q.e;
      if (q.t <= lastCredit || q.t > t || t - q.t > 1800)
        continue;
      if (e.fill < 0) {
        if (b.n && q.t - b.end <= 250 && e.hit)
          b.hits++;
        continue;
      }
      if (b.n && (q.t - b.end > 400 || abs(e.width - b.width) > b.width / 3 ||
                  e.fill > b.low + 12)) {
        if (b.converted(q.t))
          continue;
        b = {};
      }
      if (!b.n) {
        b.start = q.t;
        b.high = e.fill;
        b.width = e.width;
      } else
        b.drops += e.fill + 4 <= b.low;
      // A centered burst can change damage feedback without camera motion.
      bool damageStep=b.n && e.fill+4<=b.low && (e.damage || (e.ink>0 && std::abs(e.ink-priorInk)>=10));
      priorInk=e.ink;
      b.low = std::min(b.low, e.fill);
      b.n++;
      b.end = q.t;
      b.control += std::max(0., 1. - std::abs(e.axis) / double(e.width));
      b.hits +=
          damageStep || e.hit || (e.centerChange && (e.damage || e.glow >= 40)) ||
          (e.fill < b.high && e.width >= 44 && e.centerChange && e.ink > 0);
    }
    return b;
  }
  void fastConversion(Ms t, Credit kind) {
    auto b = rapid(t);
    if (!b.converted(t) || kind == Credit::None)
      return;
    lastCredit = t;
    observations = b.n;
    depleted = b.high - b.low;
    damagePassed++;
    double pace = std::min(1., 1000. / double(b.end - b.start));
    score = std::clamp(
        int(std::round(100 * (b.control / b.n) *
                       std::sqrt(pace * std::min(1., depleted / 55.)))),
        0, 100);
    decision = "AIM_BELOW_FLOOR";
    if (score < 68)
      return;
    decision = "FAST_CONVERSION";
    aimPassed++;
    if (!ev.start)
      ev.start = b.start;
    ev.end = std::max(ev.end, b.end);
    if (score > ev.quality) {
      ev.credit = kind;
      ev.creditedAt = t;
      ev.peak = b.end;
      ev.reason = "Likely One-Clip";
      ev.quality = score;
      ev.confidence = 90;
    }
  }
  Event finish(Ms t, const Profile &p) {
    if (!ev.start || t - ev.end <= 1000 * std::max(p.post, p.gap))
      return {};
    // At most one short grace interval for a new damage sequence already
    // in progress when the existing fight would otherwise close.
    if (started && started <= ev.end + 1000 * std::max(p.post, p.gap) &&
        started > ev.end && lastDamage >= started && t - lastDamage <= 750 &&
        t - ev.end <= 1000 * std::max(p.post, p.gap) + 1000)
      return {};
    Event result = ev;
    ev = {};
    previousOutcome = 0;
    previousOpponent.clear();
    int cut = 55 + p.selectivity * 40 / 100;
    decision = "SAVE_BELOW_CUTOFF";
    if (result.credit == Credit::None || result.confidence < 70 ||
        result.quality < cut - (p.almost ? 7 : 0))
      return {};
    decision = "SAVE_ELIGIBLE";
    result.almost = result.quality < cut;
    return result;
  }
};
struct Saves {
  int outstanding = 0;
  bool owned = false;
  void saving(bool ours) {
    owned = ours && !outstanding;
    ++outstanding;
  }
  bool saved() {
    bool ok = owned && outstanding == 1;
    owned = false;
    if (outstanding)
      --outstanding;
    return ok;
  }
};
} // namespace aim
