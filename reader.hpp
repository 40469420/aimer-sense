#pragma once
#include "outcome.hpp"
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Globalization.h>
#include <winrt/Windows.Graphics.Imaging.h>
#include <winrt/Windows.Media.Ocr.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <vector>
#include <string_view>
#include <cctype>
#pragma comment(lib, "windowsapp.lib")
namespace aim {
namespace ocr = winrt::Windows::Media::Ocr;
namespace wf = winrt::Windows::Foundation;
using Task = wf::IAsyncOperation<ocr::OcrResult>;
inline std::string letters(std::string x) {
  std::string s;
  for (unsigned char c : x)
    if (c < 128 && std::isalnum(c))
      s += char(std::toupper(c));
  return s;
}
struct Reader {
  ocr::OcrEngine engine{nullptr};
  Task scan{nullptr};

  bool available = false, initialized = false;
  ~Reader() {
    scan = nullptr;
    engine = nullptr;
    if (initialized)
      winrt::uninit_apartment();
  }
  Reader() {
    try {
      winrt::init_apartment(winrt::apartment_type::multi_threaded);
      initialized = true;
      engine = ocr::OcrEngine::TryCreateFromLanguage(
          winrt::Windows::Globalization::Language(L"en-US"));
      available = bool(engine);
    } catch (...) {
    }
  }
  template <class Pixel> Task recognize(int w, int h, Pixel get) {
    using namespace winrt::Windows::Graphics::Imaging;
    std::vector<uint8_t> pixels(w * h * 9);
    for (int y = 0; y < h; ++y)
      for (int x = 0; x < w; ++x) {
        auto val = std::clamp(get(x, y), 0, 255);
        for (int j = 0; j < 3; ++j)
          memset(&pixels[((y * 3 + j) * w + x) * 3], val, 3);
      }
    winrt::Windows::Storage::Streams::DataWriter writer;
    writer.WriteBytes(pixels);
    auto b = SoftwareBitmap::CreateCopyFromBuffer(
        writer.DetachBuffer(), BitmapPixelFormat::Gray8, w * 3, h * 3);
    return engine.RecognizeAsync(b);
  }

  static bool verb(const std::string &s, const std::string &word) {
    auto pos = s.find(word);
    if (pos == std::string::npos)
      return false;
    return pos == 0 || (pos <= 3 && s.find_first_not_of("0123456789") == pos);
  }
  static const char *classify(std::string a, std::string b, std::string head,
                              bool localFeed) {
    for (const auto &s : {a, b, head})
      for (auto veto :
           {"ASSIST", "SPECTAT", "SUMMARY", "DEATHRECAP", "KILLEDBY"})
        if (s.find(veto) != std::string::npos)
          return "VETO_CONTEXT";
    bool knock = verb(a, "KNOCKEDDOWN") || verb(b, "KNOCKEDDOWN");
    bool kill = verb(a, "ELIMINATED") || verb(b, "ELIMINATED");
    if (knock == kill)
      return "OCR_NO_CLEAR_VERB";
    bool summary = false;
    for (const auto &s : {a, b}) {
      auto d = s.find("DAMAGE");
      if (s.find("DAMAGEINFLICTED") != s.npos ||
          (d != std::string::npos && d &&
           std::isdigit((unsigned char)s[d - 1]) &&
           s.find("INFLICTED", d) != std::string::npos))
        summary = true;
    }
    if (!summary && !localFeed &&
        (a.find("DAMAGE") != a.npos || b.find("DAMAGE") != b.npos ||
         a.find("INFLICTED") != a.npos || b.find("INFLICTED") != b.npos))
      return knock ? "PARTIAL_KNOCK" : "PARTIAL_KILL";
    if (!summary && !localFeed)
      return "NO_SUPPORT";
    return knock ? "PERSONAL_KNOCK" : "PERSONAL_KILL";
  }
  void begin(const OutcomePixels &p) {
    scan = recognize(544, 262, [&](int x, int y) {
      if (y < 66)
        return 255 - p.banner.y[y][x];
      if (y >= 80 && y < 146) {
        int j = y - 80;
        int l = p.banner.y[j][x];
        int bg = (p.banner.y[std::max(0, j - 3)][x] +
                  p.banner.y[std::min(65, j + 3)][x]) /
                 2;
        return 255 - std::clamp(3 * (l - bg) + l - 100, 0, 255);
      }
      if (y >= 212 && y < 245)
        return 255 -
               std::clamp((int(p.banner.y[y - 212 + 33][x]) - 128) * 3 + 128, 0,
                          255);
      if (y >= 160 && y < 198 && x < 434)
        return 255 - p.heading.y[y - 160][x];
      return 255;
    });
  }
  void readRow(const OutcomePixels &p) {
    scan = recognize(550, 156, [&](int x, int y) {
      if (y < 56)
        return 255 - p.feed.y[y][x];
      if (y >= 70 && y < 98)
        return 255 - std::clamp((p.feed.y[y - 70][x] - 90) * 3, 0, 255);
      if (y >= 112 && y < 150 && x < 434)
        return 255 - p.heading.y[y - 112][x];
      return 255;
    });
  }
  std::string rowResult(bool &squad) {
    auto result = scan.GetResults();
    scan = nullptr;
    std::string best;
    for (auto l : result.Lines()) {
      if (!l.Words().Size())
        continue;
      auto y = l.Words().GetAt(0).BoundingRect().Y / 3;
      auto text = letters(winrt::to_string(l.Text()));
      if (text.find("SPECTAT") != text.npos ||
          text.find("SUMMARY") != text.npos ||
          text.find("DEATHRECAP") != text.npos)
        return {};
      if (y > 23 && y < 56 && text.find("YOUELIMINATED") != text.npos &&
          text.find("SQUAD") != text.npos)
        squad = true;
      if ((y < 23 || (y >= 70 && y < 98)) && text.size() > best.size())
        best = text;
    }
    return best;
  }
  bool ready() { return scan && scan.Status() != wf::AsyncStatus::Started; }
  const char *finish(bool localFeed) {
    auto result = scan.GetResults();
    scan = nullptr;
    std::string lines[3];
    for (auto l : result.Lines()) {
      if (!l.Words().Size())
        continue;
      auto y = l.Words().GetAt(0).BoundingRect().Y / 3;
      lines[y < 73                ? 0
            : y < 153 || y >= 205 ? 1
                                  : 2] += letters(winrt::to_string(l.Text()));
    }
    return classify(lines[0], lines[1], lines[2], localFeed);
  }
};
} // namespace aim
