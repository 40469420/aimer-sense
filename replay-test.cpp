#define AIM_REPLAY_TEST
#include "verify.hpp"
#include <cstdio>
#include <memory>
#include <thread>
#include <fcntl.h>
#include <io.h>
using namespace aim;
struct Replay {
  Frame f;
  Vision v;
  Fight fight;
  Profile p;
  Verification gate;
  OutcomePixels pixels;
  int saved = 0;
  std::string mode;
  OutcomePixels baseline{};
  void report(Event r) {
    if (r.start) {
      ++saved;
      printf(" %s peak %.2f score %d\n", r.reason.c_str(),
             (r.peak - 1000) / 1000., r.quality);
    }
  }
  void step(unsigned char *buf, int n) {
    f.t = 1000 + n * 1000 / 60;

    for (int y = 0; y < 96; y++)
      for (int x = 0; x < 160; x++) {
        int sy = (42 + y) * 936 / 180, sx = (80 + x) * 1664 / 320,
            k = y * 160 + x;
        f.y[k] = buf[sy * 1664 + sx];
        f.v[k] = buf[(936 + sy / 2) * 1664 + (sx | 1)];
      }
    f.readHud(buf, buf + 1664 * 936, 1664, 1664, 1664, 936);
    pixels.sample(buf, buf + 1664 * 936, 1664, 1664, 1664, 936);
    auto e = v.read(f, p);
    // Controlled omissions on decoded test samples. No file writes or screen
    // capture.
    if (mode == "no-damage")
      e = {};
    if (mode == "no-banner")
      pixels.banner = {};
    if (mode == "no-feed")
      pixels.feed = {};
    if (mode == "teammate")
      for (int j = 0; j < 14; j++)
        for (int x = 0; x < 550; x += 2) {
          pixels.feed.uv[j][x] = 145;
          pixels.feed.uv[j][x + 1] = 90;
        }
    if (mode == "no-player")
      pixels.self = {};
    if (mode == "other-row") {
      for (int j = 0; j < 28; ++j)
        memcpy(pixels.feed.y[j], buf + (210 + j) * 1664 + 1040, 550);
      for (int j = 0; j < 14; ++j)
        memcpy(pixels.feed.uv[j], buf + (936 + 105 + j) * 1664 + 1040, 550);
    }
    if (mode == "stale" || mode == "frozen")
      pixels.feed = baseline.feed;
    if (mode == "bars" && (e.span || e.hit))
      printf("%.2f %d/%d x%d glow%d hit%d dmg%d change%d\n", n / 60., e.white,
             e.span, e.leftEdge, e.glow, e.hit, e.damage, e.centerChange);
    fight.observe(f.t, e);
    if (mode == "fast" && e.fill >= 0) {
      auto b = fight.rapid(f.t);
      auto h = inspect(pixels);
      printf("%.2f fill%d w%d n%d hits%d drops%d ready%d\n", n / 60., e.fill,
             e.width, b.n, b.hits, b.drops, b.converted(f.t));
    }
    auto rev = gate.revision;
    gate.process(f.t, pixels, fight, false);

    while ((gate.pending || gate.readingRow) && !gate.reader.ready())
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    // consume on next sample as in OBS
    report(fight.finish(f.t, p));
    if (mode == "trace") {
      auto hud = inspect(pixels);
      printf("%.2f player=%d ammo=%d text=%d armed=%d\n", n / 60.,
             hud.playing(), hud.ammo, gate.text(pixels), gate.armed);
    }
    if (rev != gate.revision)
      printf("%.2f %s %d/%d/%d\n", n / 60., gate.reason, fight.score,
             fight.observations, fight.depleted);
  }
};
unsigned char buf[1664 * 1404];
int main(int argc, char **argv) {
  for (auto veto : {"ASSIST", "SPECTATING", "SUMMARY"})
    if (std::string_view(Reader::classify("KNOCKEDDOWN100DAMAGEINFLICTED", "",
                                          veto, true)) != "VETO_CONTEXT")
      return 2;
  if (std::string_view(Reader::classify("ELIMINATED", "", "", true)) !=
          "PERSONAL_KILL" ||
      std::string_view(Reader::classify("KNOCKEDDOWN", "", "", false)) !=
          "NO_SUPPORT" ||
      std::string_view(Reader::classify("", "", "", true)) !=
          "OCR_NO_CLEAR_VERB")
    return 3;
  _setmode(_fileno(stdin), _O_BINARY);

  int phases = argc > 1 ? atoi(argv[1]) : 1;
  if (phases < 1 || phases > 15)
    return 2;
  auto runs = std::make_unique<Replay[]>(15);
  for (int i = 0; i < phases; i++) {
    runs[i].p.selectivity = argc > 3 ? atoi(argv[3]) : 40;
    runs[i].p.almost = false;
    runs[i].gate.simulatedDelay = argc > 2 ? atoi(argv[2]) : 0;
    if (argc > 4) {
      runs[i].mode = argv[4];
      runs[i].p.almost = true;
    }
  }
  int n = 0;
  while (fread(buf, 1, sizeof(buf), stdin) == sizeof(buf)) {
    for (int i = n % 5; i < phases; i += 5)
      if (n >= i) {
        printf("p%d ", i);
        runs[i].step(buf, n);
        puts("");
      }
    ++n;
  }
  for (int i = 0; i < phases; i++) {
    auto &r = runs[i];
    r.gate.drain(r.f.t + std::max<Ms>(83, r.gate.simulatedDelay), r.fight);
    r.report(r.fight.finish(r.f.t + 5000, r.p));
    printf("phase %d outcomes %d saves %d\n", i, r.gate.count, r.saved);
  }
}
