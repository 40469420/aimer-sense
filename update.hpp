#pragma once
#include <winhttp.h>
namespace updates {
constexpr auto version = "1.0.2";
constexpr auto repo = "https://github.com/40469420/aimer-sense/releases";
constexpr auto api =
    "https://api.github.com/repos/40469420/aimer-sense/releases/latest";
struct Release {
  QString tag, url, hash;
  bool current = false;
};
inline Release parse(const QByteArray &bytes) {
  auto o = QJsonDocument::fromJson(bytes).object();
  QString tag = o["tag_name"].toString();
  static const QRegularExpression stable(
      "^v?([0-9]{1,6}\\.[0-9]{1,6}\\.[0-9]{1,6})$");
  auto match = stable.match(tag);
  if (!match.hasMatch() || o["draft"].toBool(true) ||
      o["prerelease"].toBool(true))
    return {};
  Release r;
  r.tag = tag;
  r.current = QVersionNumber::fromString(match.captured(1)) <=
              QVersionNumber::fromString(version);
  for (auto a : o["assets"].toArray()) {
    auto item = a.toObject();
    if (item["name"].toString() != "aimer-sense.dll")
      continue;
    QString expected = QString(repo) + "/download/" + tag + "/aimer-sense.dll";
    auto digest = item["digest"].toString();
    if (item["browser_download_url"].toString() == expected &&
        QRegularExpression("^sha256:[a-fA-F0-9]{64}$")
            .match(digest)
            .hasMatch()) {
      r.url = expected;
      r.hash = digest.mid(7).toLower();
    }
  }
  return r;
}
struct Handle {
  HINTERNET h;
  ~Handle() {
    if (h)
      WinHttpCloseHandle(h);
  }
  operator HINTERNET() const { return h; }
};
inline QByteArray fetch(QUrl url, bool asset) {
#ifdef AIMER_UPDATE_FIXTURE
  QFile f(asset ? "update-test.dll.bin" : "update-test.json");
  return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray{};
#else
  Handle session{WinHttpOpen(L"AimerSense/1.0.2",
                             WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, nullptr,
                             nullptr, 0)};
  if (!session || !WinHttpSetTimeouts(session, 4000, 5000, 5000, 7000))
    return {};
  const int limit = asset ? 16 * 1024 * 1024 : 1024 * 1024;
  QElapsedTimer elapsed;
  elapsed.start();
  for (int hops = 0; hops < 4; ++hops) {
    if (url.scheme() != "https" || url.port(443) != 443 ||
        !url.userInfo().isEmpty())
      return {};
    const auto host = url.host();
    if (asset ? (host != "github.com" &&
                 host != "release-assets.githubusercontent.com" &&
                 host != "objects.githubusercontent.com")
              : host != "api.github.com")
      return {};
    Handle server{
        WinHttpConnect(session, url.host().toStdWString().c_str(), 443, 0)};
    if (!server)
      return {};
    auto path = url.toString(QUrl::RemoveScheme | QUrl::RemoveAuthority |
                             QUrl::RemoveFragment | QUrl::FullyEncoded)
                    .toStdWString();
    Handle request{WinHttpOpenRequest(server, L"GET", path.c_str(), nullptr,
                                      nullptr, nullptr, WINHTTP_FLAG_SECURE)};
    DWORD off = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES;
    if (!request ||
        !WinHttpSetOption(request, WINHTTP_OPTION_DISABLE_FEATURE, &off,
                          sizeof(off)) ||
        !WinHttpSendRequest(request, nullptr, 0, nullptr, 0, 0, 0) ||
        !WinHttpReceiveResponse(request, nullptr))
      return {};
    DWORD status = 0, len = sizeof(status);
    if (!WinHttpQueryHeaders(
            request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            nullptr, &status, &len, nullptr))
      return {};
    if (asset && status >= 300 && status < 400) {
      wchar_t redirect[8192]{};
      len = sizeof(redirect);
      if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_LOCATION, nullptr,
                               redirect, &len, nullptr))
        return {};
      url = QUrl::fromEncoded(QString::fromWCharArray(redirect).toUtf8());
      continue;
    }
    if (status != 200)
      return {};
    QByteArray bytes;
    for (;;) {
      char buf[32768];
      DWORD got = 0;
      if (QThread::currentThread()->isInterruptionRequested() ||
          elapsed.elapsed() > 30000 ||
          !WinHttpReadData(request, buf, sizeof(buf), &got) ||
          bytes.size() + got > limit)
        return {};
      if (!got)
        return bytes;
      bytes.append(buf, int(got));
    }
  }
  return {};
#endif
}
inline QString install(Release r) {
  auto bytes = fetch(QUrl(r.url), true);
  if (bytes.isEmpty() ||
      QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex() !=
          r.hash.toLatin1())
    return "The download could not be verified. The installed plugin was not "
           "changed.";
  HMODULE module = nullptr;
  wchar_t path[32768]{};
  if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                              GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                          reinterpret_cast<LPCWSTR>(&install), &module) ||
      !GetModuleFileNameW(module, path, 32768))
    return "Could not locate the installed plugin.";
  QString target = QString::fromWCharArray(path);
  if (QFileInfo(target).fileName().compare("aimer-sense.dll",
                                           Qt::CaseInsensitive))
    return "Use the release page to update this renamed plugin.";
  QFile tmp(target + "." + QUuid::createUuid().toString(QUuid::Id128) + ".tmp");
  if (!tmp.open(QIODevice::WriteOnly | QIODevice::NewOnly))
    return "The plugin folder is not writable. Install manually from the "
           "release page.";
  auto cleanup = qScopeGuard([&] { tmp.remove(); });
  if (tmp.write(bytes) != bytes.size() || !tmp.flush())
    return "The plugin folder is not writable. Install manually from the "
           "release page.";
  tmp.close();
  auto name = QDir::toNativeSeparators(tmp.fileName()).toStdWString();
  DWORD dummy = 0;
  DWORD n = GetFileVersionInfoSizeW(name.c_str(), &dummy);
  QByteArray info(int(n), 0);
  void *ptr = nullptr;
  UINT size = 0;
  QString wanted = r.tag;
  if (wanted.startsWith('v'))
    wanted.remove(0, 1);
  if (!n || !GetFileVersionInfoW(name.c_str(), 0, n, info.data()) ||
      !VerQueryValueW(info.data(), L"\\StringFileInfo\\040904B0\\ProductName",
                      &ptr, &size) ||
      QString::fromWCharArray((wchar_t *)ptr) != "Aimer Sense" ||
      !VerQueryValueW(info.data(),
                      L"\\StringFileInfo\\040904B0\\ProductVersion", &ptr,
                      &size) ||
      QString::fromWCharArray((wchar_t *)ptr) != wanted)
    return "The downloaded plugin does not match this release.";
  auto backup = target + ".previous";
  if (QFile::exists(backup) && !QFile::remove(backup))
    return "The previous plugin backup is in use. Close other OBS instances "
           "and retry.";
  if (!ReplaceFileW(path, name.c_str(), backup.toStdWString().c_str(), 0,
                    nullptr, nullptr)) {
    if (!QFile::exists(target) && QFile::exists(backup))
      QFile::rename(backup, target);
    return "Windows could not replace the plugin. Close OBS and install "
           "manually from the release page.";
  }
  cleanup.dismiss();
  return {};
}
} // namespace updates
