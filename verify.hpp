#pragma once
#include "engine.hpp"
#include "reader.hpp"
namespace aim {
// Owned by one low priority analysis thread. One OCR operation at a time.
// Drop excess samples, never queue a recognition backlog.
struct Verification {
  Reader reader;
  const char *reason = "IDLE";
  unsigned revision = 0;
  void note(const char *code) {
    reason = code;
    ++revision;
  }
  OutcomePixels prior;
  Ms previous = 0, onset = 0, nextRead = 0, submitted = 0;

  int attempts = 0, candidates = 0, scanned = 0, throttled = 0;
  Ms feedChange = 0;
  bool pending = false, playerWitness = false;
  static bool changed(const OutcomePixels &before, const OutcomePixels &now) {
    int edges = 0, different = 0;
    for (int j = 6; j < 23; ++j)
      for (int i = 425; i < 536; ++i) {
        int y = now.feed.y[j][i];
        if (y < 155 || y - now.feed.y[j][i - 2] < 36)
          continue;
        ++edges;
        different += std::abs(y - before.feed.y[j][i]) > 36;
      }
    return edges >= 12 && different * 3 >= edges;
  }

  Ms accepted = 0, clearSince = 0, lastActive = 0;
  bool armed = false, support = false, validScan = false;
  int count = 0;
  // Count text-like horizontal transitions across the entire normalized patch.
  static bool text(const OutcomePixels &p) {
    int rows = 0;
    for (auto &row : p.banner.y) {
      int strokes = 0;
      for (int i = 3; i < 541; ++i)
        strokes +=
            row[i] > 155 && row[i] - std::max(row[i - 3], row[i + 3]) > 36;
      rows += strokes >= 12;
    }
    return rows >= 6;
  }
  // Follow the last positively identified portrait through changes in lighting.
  // Never update the reference from a similarity match.
  decltype(OutcomePixels::self) reference{};
  Ms referenceTime = 0;
  bool matches(const OutcomePixels &p) const {
    double xy = 0, xx = 0, yy = 0;
    for (int y = 0; y < 70; ++y)
      for (int x = 2; x < 50; ++x) {
        int a = reference.y[y][x] - reference.y[y][x - 2];
        int b = p.self.y[y][x] - p.self.y[y][x - 2];
        xy += a * b;
        xx += a * a;
        yy += b * b;
      }
    return xx > 0 && yy > 0 && xy > 0.5 * std::sqrt(xx * yy);
  }
  Credit partial = Credit::None;
  Credit provisional = Credit::None;
#ifdef AIM_REPLAY_TEST
  Ms simulatedDelay = 0, notBefore = 0;
#endif
  void drain(Ms t, Fight &fight) {
#ifdef AIM_REPLAY_TEST
    if (t < notBefore)
      return;
#endif
    if (pending && reader.ready()) {
      pending = false;
      auto code = std::string_view(reader.finish(support));
      if (!validScan || !onset || submitted != onset || t - onset > 1400) {
        note("OCR_EXPIRED");
        return;
      }
      note(code.data());
      // Unrecognized clutter is not evidence of a personal event.
      if (code == "OCR_NO_CLEAR_VERB" && !support && attempts < 5)
        onset = 0;

      if (code == "VETO_CONTEXT") {
        armed = false;
        onset = 0;
        provisional = Credit::None;
        return;
      }
      if (code.starts_with("PARTIAL_")) {
        auto kind = code == "PARTIAL_KNOCK" ? Credit::Knock : Credit::Kill;
        if (partial == kind)
          provisional = kind;
        partial = kind;
      }
      if (code.starts_with("PERSONAL_"))
        provisional = code == "PERSONAL_KNOCK" ? Credit::Knock : Credit::Kill;
    }
    if (provisional == Credit::None)
      return;
    if (!playerWitness) {
      note("WAIT_PLAYER_HUD");
      return;
    }
    accepted = submitted;
    ++count;
    fight.confirm(t, Proof{provisional, accepted, true, true, true, {}, true});
    note(fight.decision);
    armed = false;
    onset = feedChange = 0;
    provisional = Credit::None;
  }
  // Only consider fresh local weapon rows after a rapid damaging burst.
  // Require a stable attacker accent, weapon separator and explicit knock
  // arrow or a concurrent squad elimination message. Never use a name list.
  Ms transition = 0, rowStart = 0, rowNext = 0, playingAt = 0;
  int accent = 0, rowAttempts = 0;
  bool readingRow = false, knockIcon = false, squad = false;
  std::string priorText;
  bool weaponRow(const OutcomePixels &p, bool &arrow) const {
    // OBS can shift subsampled chroma relative to the luma edge. Match
    // either side of a stroke, then check for a neutral weapon separator.
    if (!accent) return false;
    int strokes=0,right=0,others=0;
    for (int x=3;x<405;++x){

      int n=0;
      for(int y=6;y<23;++y){
        int l=p.feed.y[y][x];
        if(l<=85 || l-p.feed.y[y][x-2]<=24)continue;
        int c=teamColour(p.feed.u(x,y),p.feed.v(x,y));
        int adjacent=teamColour(p.feed.u(x+2,y),p.feed.v(x+2,y));
        if(c==accent || adjacent==accent)++n;
        else if(c)++others;
      }
      if(n>=2){strokes+=n;right=x;}
    }
    if(strokes<45 || others>=strokes || right>395)return false;
    int gun = 0, name = 0, red = 0;
    for (int x = right + 3; x < 540; x++) {
      int stem = 0;
      for (int y = 6; y < 23; ++y) {
        bool white = p.feed.y[y][x] > 165 && abs(p.feed.v(x, y) - 128) < 24;
        if (x < right + 53)
          gun += white;
        if (x > right + 68)
          name += white;
        if (x > right + 45 && x < right + 85)
          stem += p.feed.v(x, y) > 165 && p.feed.y[y][x] < 155;
      }
      red = std::max(red, stem);
    }
    arrow = red >= 7;
    return gun >= 25 && name >= 65;
  }
  void conversion(Ms t, const OutcomePixels &p, const Visual &v, Fight &fight,
                  bool slow, bool gap) {
    if (gap) {
      transition = rowStart = playingAt = 0;
      accent = 0;
    }
    if (v.playing()) {
      playingAt = t;
      accent = v.colour;
    }
    if (readingRow && reader.ready()) {
      readingRow = false;
      auto text = reader.rowResult(squad);
      if (rowStart && t - rowStart <= 900 && text.size() >= 10 &&
          text == priorText && (knockIcon || squad)) {

        if (fight.rapid(rowStart).converted(rowStart)) {
          fight.fastConversion(rowStart,
                               knockIcon ? Credit::Knock : Credit::Kill);
          accepted = rowStart;
          ++count;
          note(fight.decision);
        }
        rowStart = 0;
        return;
      }
      priorText = text;
    }
    if (rowStart && t - rowStart > 900)
      rowStart = 0;
    if (!gap && playingAt && t-playingAt<=1400 && changed(prior,p)) transition=t;
    if (slow || !reader.available || pending || readingRow || gap ||
        !playingAt || t - playingAt > 1400)
      return;
    bool icon = false;
    if (!rowStart) {
      auto b = fight.rapid(t);
      if (!b.converted(t))
        return;


      if (!transition || transition < b.start || t - transition > 650 || !weaponRow(p, icon))
        return;
      rowStart = t;
      transition = 0;
      rowAttempts = 0;
      squad = false;
      priorText.clear();
    }
    if (t < rowNext || rowAttempts >= 5 || !weaponRow(p, icon))
      return;
    knockIcon = icon;
    reader.readRow(p);
    readingRow = true;
    rowNext = t + 125;
    ++rowAttempts;
    ++scanned;
    note("BURST_CREDIT_READ");
  }
  void process(Ms t, const OutcomePixels &p, Fight &fight, bool slow) {
    auto v = inspect(p);
    bool gap = !previous || t <= previous || t - previous > 600;
    bool active = v.ammo >= 35;
    bool visible = text(p);
    if (gap || !active || (onset && t - onset > 1400)) {
      if (onset)
        note(provisional != Credit::None ? "PLAYER_UNCONFIRMED"
                                         : "WINDOW_CLOSED");
      armed = false;
      validScan = false;
      provisional = Credit::None;
      onset = clearSince = lastActive = feedChange = 0;
    }
    if (gap || !active)
      referenceTime = 0;
    if (v.playing()) {
      lastActive = referenceTime = t;
      reference = p.self;
    } else if (referenceTime && t - referenceTime <= 2200 && matches(p))
      lastActive = t;
    try {
      if (onset && visible && v.playing())
        playerWitness = true;
      drain(t, fight);
      conversion(t, p, v, fight, slow, gap);
      if (!gap && active && v.same >= 45 && changed(prior, p))
        feedChange = t;
      if (!active) {
        if (onset)
          note("HUD_INACTIVE");
        armed = false;
        onset = clearSince = feedChange = 0;
      } else if (!visible) {
        if (!clearSince)
          clearSince = t;
        if (t - clearSince >= 250 && !pending) {
          provisional = Credit::None;
          armed = true;
          onset = 0;
          attempts = 0;
        }
      } else {
        clearSince = 0;
        if (!armed && !onset && gap)
          note("NO_BASELINE");
        if (armed && !onset && !pending) {
          onset = t;
          partial = Credit::None;
          playerWitness = lastActive && t - lastActive <= 550;
          ++candidates;
          note("BANNER_ONSET");
        }
        if (onset && provisional == Credit::None &&
            (t - onset > 1400 || (attempts >= 5 && !pending))) {
          armed = false;
          onset = 0;
          note("WINDOW_CLOSED");
        }
        if (onset && provisional == Credit::None && !pending && !readingRow &&
            t >= nextRead && attempts < 5) {
          if (slow) {
            ++throttled;
            note("OCR_THROTTLED");
          } else if (!reader.available)
            note("OCR_UNAVAILABLE");
          else {
            reader.begin(p);
#ifdef AIM_REPLAY_TEST
            notBefore = t + simulatedDelay;
#endif
            pending = validScan = true;
            submitted = onset;
            support = feedChange && std::abs(feedChange - onset) <= 600 &&
                      v.same >= 45;
            ++scanned;
            ++attempts;
            nextRead = t + (attempts <= 2 ? 125 : 250);
          }
        }
      }
    } catch (...) {
      readingRow = false;
      pending = false;
      reader.available = false;
      note("OCR_ERROR");
    }
    previous = t;
    prior = p;
  }
};
} // namespace aim
