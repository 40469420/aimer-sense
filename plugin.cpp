#include <obs-module.h>
#include "verify.hpp"
#include <obs-frontend-api.h>
#include <windows.h>
#include <Xinput.h>
#include <shlobj.h>
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#include <QtWidgets>
#include "update.hpp"
#include "engine.hpp"
OBS_DECLARE_MODULE()
MODULE_EXPORT const char *obs_module_name() { return "Aimer Sense"; }
using namespace aim;
static Ms nowMs() { return QDateTime::currentMSecsSinceEpoch(); }
struct Job {
  Event ev;
  QString dir;
  Ms requested;
  int pre;
};
static QString exportClip(Job j, QString path) {
  // OBS announces the pre-rename path. Hadowplay may relocate it in another
  // SAVED callback. Resolve only exact, fresh names for this acknowledged job.
  const QFileInfo announced(path);
  const QString base = announced.fileName();
  const QString gameName = "Apex Legends-" + base;
  QStringList expected{
      path, announced.dir().filePath("Apex Legends/" + gameName),
      announced.dir().filePath(gameName), QDir(j.dir).filePath(gameName)};
  QStringList matches;
  QThread::msleep(250);
  for (int attempt = 0; attempt < 12; ++attempt) {
    for (const auto &candidate : expected) {
      QFileInfo file(candidate);
      if (!file.isFile() || file.size() <= 0 ||
          file.lastModified().toMSecsSinceEpoch() < j.requested - 2000)
        continue;
      auto resolved = file.canonicalFilePath();
      if (!resolved.isEmpty() &&
          !matches.contains(resolved, Qt::CaseInsensitive))
        matches.append(resolved);
    }
    if (!matches.isEmpty())
      break;
    QThread::msleep(100);
  }
  if (matches.size() != 1)
    return "Missing or ambiguous replay after rename. Check original in OBS: " +
           path;
  path = matches.front();
  QFileInfo src(path);
  QDir out(j.dir + (j.ev.almost ? "/Almost Clips" : ""));
  auto error = [&](QString msg) {
    return msg + " | Check original in OBS: " + path;
  };
  if (!src.isFile() || !src.size() || !out.mkpath("."))
    return error("Check output folder and replay path");
  QStorageInfo disk(out.absolutePath());
  if (!disk.isValid() || disk.bytesAvailable() < src.size() + 2147483648LL)
    return error("Free disk space");
  auto run = [](QString name, QStringList args, int timeout) {
    auto exe = QStandardPaths::findExecutable(name);
    if (exe.isEmpty())
      return QByteArray();
    QProcess proc;
    proc.start(exe, args);
    if (!proc.waitForFinished(timeout) ||
        proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0) {
      proc.kill();
      proc.waitForFinished(1000);
      return QByteArray();
    }
    return QByteArray(" ") + proc.readAllStandardOutput();
  };
  double duration = run("ffprobe",
                        {"-v", "error", "-show_entries", "format=duration",
                         "-of", "csv=p=0", path},
                        5000)
                        .toDouble();
  if (!(duration > 0))
    return error("Check ffprobe on PATH");
  double want = (j.requested - j.ev.start) / 1000. + j.pre;
  QString ext = src.suffix();
  QTemporaryDir temp(out.filePath(".aimer-XXXXXX"));
  if (!temp.isValid())
    return error("Check write access");
  QString staged = temp.filePath("clip." + ext);
  QStringList args = {"-nostdin",
                      "-loglevel",
                      "error",
                      "-y",
                      "-ss",
                      QString::number(std::max(0., duration - want), 'f', 3),
                      "-i",
                      path,
                      "-map",
                      "0",
                      "-c",
                      "copy",
                      "-avoid_negative_ts",
                      "make_zero",
                      staged};
  if (run("ffmpeg", args, 30000).isEmpty())
    return error("Check FFmpeg and container support");
  QString stamp =
      QDateTime::fromMSecsSinceEpoch(j.ev.peak).toString("yyyy-MM-dd_HH-mm-ss");
  for (int n = 0; n < 1000; n++) {
    QString dest = out.filePath(QString::fromStdString(
        filename(j.ev.reason, stamp.toStdString(), ext.toStdString(), n)));

    if (MoveFileW((LPCWSTR)staged.utf16(), (LPCWSTR)dest.utf16())) {

      return dest +
             (duration + .05 < want ? " | Limited by available replay" : "");
    }
    auto code = GetLastError();
    if (code != ERROR_ALREADY_EXISTS && code != ERROR_FILE_EXISTS)
      break;
  }
  return error("Cannot publish clip without overwrite");
}
struct App : QObject {
  QWidget *w =
      new QWidget((QWidget *)obs_frontend_get_main_window(), Qt::Window);
  QAction *action =
      (QAction *)obs_frontend_add_tools_menu_qaction("Aimer Sense");
  QCheckBox *armed = new QCheckBox("Enable Aimer Sense"),
            *almost = new QCheckBox("Almost Clips"),
            *pad = new QCheckBox("Read XInput");
  QComboBox *source = new QComboBox;
  QSlider *slider = new QSlider(Qt::Horizontal);
  QLineEdit *folder = new QLineEdit;
  QSpinBox *pre = new QSpinBox, *post = new QSpinBox, *gap = new QSpinBox;
  QLabel *status = new QLabel, *notice = new QLabel;
  QListWidget *history = new QListWidget;
  QCheckBox *oneClip = new QCheckBox("Likely One-Clip"),
            *tracking = new QCheckBox("Clean Tracking"),
            *burst = new QCheckBox("Sustained Burst");
  RecordingTypes enabledTypes() const {
    return {oneClip->isChecked(), tracking->isChecked(), burst->isChecked()};
  }
  void addClip(int row, const QString &msg) {
    const auto path = QDir::cleanPath(msg.section(" | ", 0, 0));
    auto item = new QListWidgetItem(QFileInfo(path).fileName());
    item->setData(Qt::UserRole, path);
    item->setToolTip(QDir::toNativeSeparators(msg));
    empty->hide();
    history->insertItem(row, item);
  }
  void openClip(QString path, bool reveal) {
    QMetaObject::invokeMethod(files, [this, path, reveal] {
      QFileInfo info(path);
      QString error;
      if (!info.isAbsolute() || !info.isFile())
        error = "Clip moved or missing: " + path;
      else if (reveal) {
        HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        auto native = QDir::toNativeSeparators(path).toStdWString();
        auto id = ILCreateFromPathW(native.c_str());
        if (!id || FAILED(SHOpenFolderAndSelectItems(id, 0, nullptr, 0)))
          error = "Could not select clip in Explorer: " + path;
        if (id)
          ILFree(id);
        if (SUCCEEDED(init))
          CoUninitialize();
      }
      QMetaObject::invokeMethod(this, [this, path, reveal, error] {
        if (!error.isEmpty()) {
          notice->setText(error);
          return;
        }
        if (!reveal && !QDesktopServices::openUrl(QUrl::fromLocalFile(path)))
          notice->setText("Choose a default video player for " + path);
      });
    });
  }
  QThread io, analysis;
  QObject *files = new QObject, *worker = nullptr;
  QTimer clock, debounce;
  QString config;
  Profile p;
  QJsonObject settings;
  QJsonArray index;
  bool active = false, requesting = false, ready = false, configured = false;
  int generation = 0, pendingJobs = 0, paused = 0;
  std::atomic<bool> busy = false, slow = false, exporting = false;
  std::atomic<int> samples = 0;
  std::atomic<int> marks{0}, numbers{0}, motions{0}, longest{0}, dense{0},
      best{0};
  Ms next = 0, lastEnd = 0;
  uint32_t width = 0, height = 0, lag = 0, skip = 0;
  Frame frame;
  OutcomePixels outcome;
  std::atomic<int> verified{0}, readerStatus{0}, candidates{0}, scans{0},
      damageOK{0}, aimOK{0}, throttled{0};
  Ms nextSummary = 0;
  int loggedChecks = 0;
  Vision vision;
  Fight fight;
  Saves saves;
  Job job{};
  QString previous;
  std::array<QLabel *, 16> counts{};
  QWidget *panel = new QWidget;
  QPointer<QDockWidget> dock;
  QPushButton *mode = new QPushButton("Dock");
  QLabel *state = new QLabel("Starting"), *hint = new QLabel,
         *empty = new QLabel("Your saved highlights will appear here.");
  static constexpr auto dockId = "aimer-sense-panel";
  void present() {
    refresh();
    QWidget *host = dock ? static_cast<QWidget *>(dock.data()) : w;
    host->show();
    host->raise();
    if (host->isWindow())
      host->activateWindow();
  }
  void changeHost(bool useDock, bool interactive) {
    if (useDock == bool(dock))
      return;
    if (useDock) {
      if (!obs_frontend_add_dock_by_id(dockId, "Aimer Sense", panel)) {
        notice->setText("Could not create the OBS dock.");
        return;
      }
      dock = qobject_cast<QDockWidget *>(panel->parentWidget());
      if (!dock) {
        panel->setParent(w);
        w->layout()->addWidget(panel);
        obs_frontend_remove_dock(dockId);
        panel->show();
        notice->setText("OBS could not attach the panel.");
        return;
      }
      w->hide();
      if (interactive || dock->isFloating()) {
        auto main = static_cast<QMainWindow *>(obs_frontend_get_main_window());
        main->addDockWidget(Qt::RightDockWidgetArea, dock);
        dock->setFloating(false);
      }
      panel->show();
      dock->show();
      dock->raise();
    } else {
      dock->hide();
      panel->setParent(w);
      w->layout()->addWidget(panel);
      dock = nullptr;
      obs_frontend_remove_dock(dockId);
      panel->show();
    }
    mode->setText(dock ? "Window" : "Dock");
    mode->setToolTip(dock ? "Move to a separate window"
                          : "Attach to the OBS workspace");
    if (interactive) {
      debounce.start(300);
      present();
    }
  }
  void buildPanel() {
    auto outer = new QVBoxLayout(w);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->addWidget(panel);
    w->setWindowTitle("Aimer Sense");
    w->resize(456, 710);
    panel->setObjectName("sensePanel");
    panel->setStyleSheet(R"(
      QWidget#sensePanel,QWidget#page,QScrollArea {background:#181c24;border:none}
      QLabel,QCheckBox {background:transparent;color:#edf1fa;font:13px "Segoe UI"}
      QLabel#game {background:#37282e;color:#ffaba6;border:1px solid #694048;border-radius:4px;padding:3px 6px;font:600 10px "Segoe UI";letter-spacing:0.7px}
      QLabel#title {font:600 20px "Segoe UI"}
      QLabel#muted {color:#abb7cb;font:12px "Segoe UI"}
      QLabel#section {color:#a9b9d5;font:600 11px "Segoe UI";letter-spacing:1px}
      QLabel#value {color:#95c6ff;font:600 14px "Segoe UI"}
      QPushButton,QComboBox,QSpinBox,QLineEdit,QListWidget {background:#242b37;color:#edf1fa;border:1px solid #394456;border-radius:5px;padding:5px 7px;font:13px "Segoe UI"}
      QPushButton:hover,QComboBox:hover,QSpinBox:focus,QLineEdit:focus {background:#303b4e;border-color:#669fe6}
      QTabWidget::pane {border:0;background:#181c24}
      QTabBar::tab {background:#181c24;border:0;border-bottom:2px solid #313b4a;color:#aab6c9;padding:8px 12px;font:600 13px "Segoe UI"}
      QTabBar::tab:selected {color:#98c7ff;border-bottom-color:#70afff}
      QListWidget::item {padding:9px 4px;border-bottom:1px solid #343e50}
      QListWidget::item:selected {background:#324d71;color:white}
      QSlider::groove:horizontal {height:5px;border-radius:2px;background:#384356}
      QSlider::sub-page:horizontal {background:#72adff;border-radius:2px}
      QSlider::handle:horizontal {width:15px;margin:-5px 0;border-radius:7px;background:#e3efff}
    )");
    auto root = new QVBoxLayout(panel);
    root->setContentsMargins(15, 13, 15, 12);
    root->setSpacing(8);
    auto label = [](QString text, const char *name = "muted") {
      auto l = new QLabel(text);
      l->setObjectName(name);
      return l;
    };
    auto top = new QHBoxLayout;
    root->addLayout(top);
    top->addWidget(label("Aimer Sense", "title"));
    auto game = label("EXPERIMENTAL", "game");
    game->setToolTip("Currently supports Apex Legends only (English HUD).");

    top->addStretch();
    mode->setObjectName("hostToggle");
    mode->setToolTip("Attach to the OBS workspace");
    top->addWidget(mode);
    connect(mode, &QPushButton::clicked, this,
            [this] { changeHost(!dock, true); });
    auto live = new QHBoxLayout;
    root->addLayout(live);
    armed->setText("Enable capture");
    live->addWidget(armed);
    live->addStretch();
    live->addWidget(state);
    hint->setObjectName("muted");
    hint->setWordWrap(true);
    root->addWidget(hint);
    auto tabs = new QTabWidget;
    tabs->setDocumentMode(true);
    tabs->setUsesScrollButtons(true);
    root->addWidget(tabs, 1);
    auto page = [tabs](QString name) {
      auto scroll = new QScrollArea;
      scroll->setWidgetResizable(true);
      scroll->setFrameShape(QFrame::NoFrame);
      auto body = new QWidget;
      body->setObjectName("page");
      scroll->setWidget(body);
      auto col = new QVBoxLayout(body);
      col->setContentsMargins(1, 12, 4, 4);
      col->setSpacing(7);
      tabs->addTab(scroll, name);
      return col;
    };
    auto capture = page("Capture");
    auto profile = new QHBoxLayout;
    profile->addWidget(label("Apex Legends", "value"));
    profile->addWidget(game, 0, Qt::AlignVCenter);
    profile->addStretch();
    capture->addLayout(profile);
    capture->addWidget(label("GAMEPLAY SOURCE", "section"));
    auto row = new QHBoxLayout;
    capture->addLayout(row);
    source->setSizeAdjustPolicy(
        QComboBox::AdjustToMinimumContentsLengthWithIcon);
    source->setMinimumContentsLength(6);
    source->setAccessibleName("Gameplay source");
    row->addWidget(source, 1);
    auto refreshButton = new QPushButton("Refresh");
    row->addWidget(refreshButton);
    connect(refreshButton, &QPushButton::clicked, this, [this] { refresh(); });
    auto info = label("Requires damage and a personal knock or kill.");
    info->setWordWrap(true);
    info->setToolTip("Keep gameplay centered in the OBS Program view.");
    capture->addWidget(info);
    auto select = new QHBoxLayout;
    capture->addLayout(select);
    select->addWidget(new QLabel("Selectivity"));
    select->addStretch();
    auto val = label("0 / 100", "value");
    select->addWidget(val);
    slider->setRange(0, 100);
    slider->setAccessibleName("Selectivity");
    slider->setMinimumHeight(18);
    capture->addWidget(slider);
    connect(slider, &QSlider::valueChanged, this,
            [val](int v) { val->setText(QString::number(v) + " / 100"); });
    auto ends = new QHBoxLayout;
    capture->addLayout(ends);
    ends->addWidget(label("More clips"));
    ends->addStretch();
    ends->addWidget(label("Stricter"));
    capture->addSpacing(3);
    capture->addWidget(label("CLIP TYPES", "section"));
    for (auto box : {oneClip, tracking, burst, almost})
      capture->addWidget(box);
    almost->setToolTip("Include near misses on aim score. Personal credit and "
                       "damage are still required.");
    capture->addSpacing(3);
    capture->addWidget(label("TIMING", "section"));
    auto timing = new QGridLayout;
    capture->addLayout(timing);
    int i = 0;
    for (auto spin : {pre, post, gap}) {
      auto name = QStringList{"Pre-roll", "Post-roll", "End delay"}[i];
      spin->setRange(1, 15);
      spin->setSuffix(" s");
      spin->setAccessibleName(name);
      timing->addWidget(label(name), 0, i);
      timing->addWidget(spin, 1, i);
      timing->setColumnStretch(i++, 1);
    }
    gap->setToolTip("Wait after the fight before closing the clip.");
    capture->addSpacing(3);
    capture->addWidget(label("OUTPUT FOLDER", "section"));
    auto out = new QHBoxLayout;
    capture->addLayout(out);
    folder->setAccessibleName("Output folder");
    folder->setMinimumWidth(50);
    folder->setPlaceholderText("Choose a folder");
    out->addWidget(folder, 1);
    auto browse = new QPushButton("Browse...");
    out->addWidget(browse);
    connect(browse, &QPushButton::clicked, this, [this] {
      auto d = QFileDialog::getExistingDirectory(panel, "Highlights",
                                                 folder->text());
      if (!d.isEmpty())
        folder->setText(d);
    });
    capture->addStretch();
    auto clips = page("Clips");
    auto heading = new QHBoxLayout;
    clips->addLayout(heading);
    heading->addWidget(label("RECENT CLIPS", "section"));
    heading->addStretch();
    auto open = new QPushButton("Open folder");
    heading->addWidget(open);
    connect(open, &QPushButton::clicked, this, [this] {
      auto path = folder->text();
      if (!QDir::isAbsolutePath(path) || !QDir(path).exists() ||
          !QDesktopServices::openUrl(QUrl::fromLocalFile(path)))
        notice->setText("Choose an existing output folder on Capture.");
    });
    empty->setObjectName("muted");
    empty->setWordWrap(true);
    clips->addWidget(empty);
    history->setMinimumHeight(96);
    history->setTextElideMode(Qt::ElideMiddle);
    clips->addWidget(history, 1);
    auto help =
        label("Double-click to play. Right-click to show in File Explorer.");
    help->setWordWrap(true);
    clips->addWidget(help);
    auto stats = page("Activity");
    stats->addWidget(label("CURRENT SESSION", "section"));
    status->setWordWrap(true);
    stats->addWidget(status);
    const QStringList labels = {
        "Personal outcomes", "Damage confirmed",  "Aim passed",
        "Best score",        "Score cutoff",      "Samples per second",
        "Skipped frames",    "Active exports",    "Candidates",
        "OCR reads",         "Throttled samples", "Motion cues",
        "Hit markers",       "HUD changes",       "Longest tracking run",
        "Bar samples"};
    for (int i = 0; i < labels.size(); ++i) {
      if (i == 5 || i == 8) {
        stats->addSpacing(5);
        stats->addWidget(
            label(i == 5 ? "PERFORMANCE" : "DETECTION DETAILS", "section"));
      }
      auto metric = new QHBoxLayout;
      stats->addLayout(metric);
      metric->addWidget(new QLabel(labels[i]));
      metric->addStretch();
      counts[i] = label("-", "value");
      metric->addWidget(counts[i]);
    }
    stats->addSpacing(8);
    stats->addWidget(label("INPUT", "section"));
    pad->setText("Read controller input (XInput)");
    stats->addWidget(pad);
    stats->addWidget(automatic);
    connect(automatic, &QCheckBox::toggled, this, [this] {
      if (ready)
        debounce.start(300);
    });
    stats->addStretch();
    notice->setWordWrap(true);
    notice->setTextFormat(Qt::PlainText);
    notice->setObjectName("muted");
    root->addWidget(notice);
    auto footer = new QHBoxLayout;
    footer->addWidget(check);
    connect(check, &QPushButton::clicked, this, [this] { runUpdate(true); });
    footer->addStretch();
    footer->addWidget(label("v1.0.2"));
    root->addLayout(footer);
  }

  QPushButton *check = new QPushButton("Check for updates");
  QCheckBox *automatic = new QCheckBox("Check for updates on startup");
  QPointer<QDialog> popup;
  QThread *network = nullptr;
  bool installed = false;
  QString skipped;
  void showUpdate(updates::Release r, QString message = {},
                  bool manual = false) {
    if (popup) {
      popup->raise();
      return;
    }
    if (!manual &&
        (obs_frontend_streaming_active() || obs_frontend_recording_active())) {
      QTimer::singleShot(60000, this, [this, r] {
        if (automatic->isChecked() && skipped != r.tag && !installed &&
            !network)
          showUpdate(r);
      });
      return;
    }
    auto dialog = new QDialog((QWidget *)obs_frontend_get_main_window());
    popup = dialog;
    dialog->setWindowTitle("Aimer Sense");
    dialog->setObjectName("senseUpdate");
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setAttribute(Qt::WA_ShowWithoutActivating, !manual);
    dialog->setStyleSheet(
        "QDialog{background:#181c24} QLabel{color:#dae3f2;font:14px 'Segoe "
        "UI';background:transparent} QPushButton{padding:7px "
        "12px;border-radius:5px;background:#303a4b;color:white} "
        "QPushButton:hover{background:#43536a} "
        "QPushButton#primary{background:#86bcff;color:#102239;font-weight:"
        "600}");
    auto box = new QVBoxLayout(dialog);
    box->setSpacing(14);
    box->setContentsMargins(22, 20, 22, 20);
    bool offer = message.isEmpty();
    auto title = new QLabel(offer       ? "Update available"
                            : installed ? "Update installed"
                                        : "Aimer Sense updates");
    title->setStyleSheet("font:600 21px 'Segoe UI';color:white");
    box->addWidget(title);
    if (offer) {
      auto versions =
          new QLabel(QString("Installed   v%1       →       Latest   %2")
                         .arg(updates::version, r.tag));
      versions->setStyleSheet("color:#96c5ff");
      box->addWidget(versions);
      message = r.url.isEmpty()
                    ? "This release requires a manual install. Download it "
                      "from GitHub and close OBS before replacing the plugin."
                    : "Install the latest Aimer Sense release from GitHub. It "
                      "will take effect the next time you start OBS.";
    }
    auto text = new QLabel(message);
    text->setWordWrap(true);
    text->setMinimumWidth(365);
    box->addWidget(text);
    auto buttons = new QHBoxLayout;
    box->addLayout(buttons);
    auto button = [=](QString name, auto fn) {
      auto b = new QPushButton(name);
      buttons->addWidget(b);
      b->setAutoDefault(false);
      connect(b, &QPushButton::clicked, dialog, [this, dialog, fn] {
        popup = nullptr;
        dialog->close();
        fn();
      });
      return b;
    };
    auto release = [r] {
      QDesktopServices::openUrl(
          QUrl(QString(updates::repo) +
               (r.tag.isEmpty() ? QString() : "/tag/" + r.tag)));
    };
    if (offer) {
      button("Skip this version", [this, r] {
        skipped = r.tag;
        persist();
      });
      buttons->addStretch();
      button("Later", [] {});
      if (r.url.isEmpty())
        button("View release", release)->setObjectName("primary");
      else {
        auto notes = new QPushButton("Release notes");
        notes->setFlat(true);
        box->insertWidget(box->count() - 1, notes, 0, Qt::AlignLeft);
        connect(notes, &QPushButton::clicked, dialog, release);
        button("Install update", [this, r] {
          runUpdate(true, r);
        })->setObjectName("primary");
      }
    } else {
      if (!installed && !r.current)
        button("View releases", release);
      buttons->addStretch();
      button("Close", [] {})->setObjectName("primary");
    }
    dialog->show();
  }
  void runUpdate(bool manual, updates::Release chosen = {}) {
    if (network || installed || !ready)
      return;
    if (popup) {
      popup->raise();
      return;
    }
    check->setEnabled(false);
    bool apply = !chosen.url.isEmpty();
    check->setText(apply ? "Installing..." : "Checking...");
    network = QThread::create([this, manual, chosen, apply] {
      auto r = apply
                   ? chosen
                   : updates::parse(updates::fetch(QUrl(updates::api), false));
      QString error = apply ? updates::install(r) : QString();
      QMetaObject::invokeMethod(this, [this, r, manual, apply, error] {
        network->wait();
        delete network;
        network = nullptr;
        installed = apply && error.isEmpty();
        check->setEnabled(!installed);
        check->setText(installed ? "Restart OBS to finish"
                                 : "Check for updates");
        if (apply)
          showUpdate(r,
                     installed ? "Restart OBS when convenient to use " + r.tag +
                                     ". Your current session is unchanged."
                               : error,
                     true);
        else if (r.tag.isEmpty()) {
          if (manual)
            showUpdate({},
                       "Could not find a stable GitHub release. Check your "
                       "connection or try again later.",
                       true);
        } else if (r.current) {
          if (manual)
            showUpdate(r, "You are up to date.", true);
        } else if (manual || skipped != r.tag)
          showUpdate(r, {}, manual);
      });
    });
    network->start(QThread::LowPriority);
  }
  App() {
    char *c = obs_module_config_path("settings.json");
    config =
        QDir::cleanPath(QDir::current().absoluteFilePath(QString::fromUtf8(c)));
    bfree(c);
    files->moveToThread(&io);
    connect(&io, &QThread::finished, files, &QObject::deleteLater);
    io.start(QThread::LowPriority);
    buildPanel();
    connect(action, &QAction::triggered, this, [this] { present(); });
    connect(history, &QListWidget::itemDoubleClicked, this,
            [this](QListWidgetItem *item) {
              openClip(item->data(Qt::UserRole).toString(), false);
            });
    history->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(history, &QWidget::customContextMenuRequested, this,
            [this](QPoint pos) {
              auto item = history->itemAt(pos);
              if (!item)
                return;
              history->setCurrentItem(item);
              auto path = item->data(Qt::UserRole).toString();
              auto menu = new QMenu(history);
              menu->setAttribute(Qt::WA_DeleteOnClose);
              menu->addAction("Show in File Explorer", this,
                              [this, path] { openClip(path, true); });
              menu->popup(history->viewport()->mapToGlobal(pos));
            });
    debounce.setSingleShot(true);
    connect(&debounce, &QTimer::timeout, this, [this] { persist(); });
    auto change = [this] {
      if (ready) {
        stop();
        configured = false;
        diskOK = false;
        debounce.start(300);
      }
    };
    for (auto box : {oneClip, tracking, burst})
      connect(box, &QCheckBox::toggled, this, [this] {
        if (!ready)
          return;
        if (!oneClip->isChecked() && !tracking->isChecked() &&
            !burst->isChecked())
          stop();
        debounce.start(300);
      });
    for (auto box : {armed, almost, pad})
      connect(box, &QCheckBox::toggled, this, change);
    for (auto spin : {pre, post, gap})
      connect(spin, &QSpinBox::valueChanged, this, change);
    connect(slider, &QSlider::valueChanged, this, change);
    connect(source, &QComboBox::currentIndexChanged, this, change);
    connect(folder, &QLineEdit::textChanged, this, change);
    connect(&clock, &QTimer::timeout, this, [this] { tick(); });
    w->setEnabled(false);
    QMetaObject::invokeMethod(files, [this] {
      QFile file(config);
      QJsonObject data;
      if (file.open(QIODevice::ReadOnly))
        data = QJsonDocument::fromJson(file.read(131072)).object();
      QMetaObject::invokeMethod(this, [this, data] {
        settings = data;
        automatic->setChecked(data["automaticUpdates"].toBool(true));
        skipped = data["skipVersion"].toString();
        index = data["index"].toArray();
        for (auto row : index)
          addClip(history->count(), row.toObject()["file"].toString());
        oneClip->setChecked(data["recordOneClip"].toBool(true));
        tracking->setChecked(data["recordTracking"].toBool(true));
        burst->setChecked(data["recordBurst"].toBool(true));
        slider->setValue(data["threshold"].toInt(75));
        pre->setValue(data["pre"].toInt(4));
        post->setValue(data["post"].toInt(3));
        gap->setValue(data["gap"].toInt(2));
        almost->setChecked(data["almost"].toBool());
        pad->setChecked(data["pad"].toBool());
        folder->setText(data["folder"].toString());
        armed->setChecked(data["armed"].toBool());
        refresh();
        ready = true;
        w->setEnabled(true);
        if (data["docked"].toBool())
          changeHost(true, false);
        persist();
        clock.start(1000);
        QTimer::singleShot(6000, this, [this] {
          if (automatic->isChecked())
            runUpdate(false);
        });
      });
    });
  }
  void refresh() {
    QSignalBlocker block(source);
    QString id = ready ? source->currentData().toString()
                       : settings["source"].toString();
    source->clear();
    source->addItem("Choose active game capture", "");
    obs_enum_sources(
        [](void *d, obs_source_t *s) {
          if (obs_source_get_output_flags(s) & OBS_SOURCE_VIDEO)
            ((QComboBox *)d)
                ->addItem(QString::fromUtf8(obs_source_get_name(s)),
                          QString::fromUtf8(obs_source_get_uuid(s)));
          return true;
        },
        source);
    if (!id.isEmpty() && source->findData(id) < 0)
      source->addItem("Source unavailable", id);
    source->setCurrentIndex(std::max(0, source->findData(id)));
  }
  void persist() {
    if (!ready)
      return;
    if (!active) {
      p = {slider->value(), pre->value(),        post->value(),
           gap->value(),    almost->isChecked(), pad->isChecked()};
      p.damageX = std::clamp(settings["damageX"].toDouble(.56), .35, .65);
      p.damageY = std::clamp(settings["damageY"].toDouble(.39), .3, .55);
      p.radius = std::clamp(settings["radius"].toDouble(.045), .025, .08);
    }
    settings = {{"automaticUpdates", automatic->isChecked()},
                {"skipVersion", skipped},
                {"docked", bool(dock)},
                {"source", source->currentData().toString()},
                {"threshold", p.selectivity},
                {"pre", p.pre},
                {"post", p.post},
                {"gap", p.gap},
                {"recordOneClip", oneClip->isChecked()},
                {"recordTracking", tracking->isChecked()},
                {"recordBurst", burst->isChecked()},
                {"almost", p.almost},
                {"pad", p.controller},
                {"armed", armed->isChecked()},
                {"folder", folder->text()},
                {"index", index},
                {"damageX", p.damageX},
                {"damageY", p.damageY},
                {"radius", p.radius}};
    configured = true;
    QMetaObject::invokeMethod(files, [this, data = settings] {
      QDir().mkpath(QFileInfo(config).absolutePath());
      QSaveFile file(config);
      auto bytes = QJsonDocument(data).toJson();
      if (!file.open(QIODevice::WriteOnly) ||
          file.write(bytes) != bytes.size() || !file.commit())
        QMetaObject::invokeMethod(this, [this] {
          notice->setText(
              "Cannot save settings. Check OBS config permissions.");
        });
    });
  }
  void stop() {
    if (!active)
      return;
    obs_remove_raw_video_callback(sample, this);
    active = false;
    analysis.quit();
    analysis.wait();
    ++generation;
    delete worker;
    worker = nullptr;
    busy = false;
    samples = 0;
    marks = numbers = motions = longest = dense = best = 0;
  }
  static void sample(void *ptr, video_data *v) {
    auto a = (App *)ptr;
    Ms t = nowMs();
    if (t < a->next || v->linesize[0] < a->width || v->linesize[1] < a->width ||
        !v->data[1] || a->busy.exchange(true))
      return;
    a->next = t + (a->slow ? 450 : 62);
    a->frame.t = t;
    a->outcome.sample(v->data[0], v->data[1], v->linesize[0], v->linesize[1],
                      a->width, a->height);
    a->frame.readHud(v->data[0], v->data[1], v->linesize[0], v->linesize[1],
                     a->width, a->height);
    for (int y = 0; y < 96; y++) {
      int sy = (42 + y) * a->height / 180;
      for (int x = 0; x < 160; x++) {
        int sx = (80 + x) * a->width / 320, i = y * 160 + x;
        a->frame.y[i] = v->data[0][sy * v->linesize[0] + sx];
        a->frame.v[i] = v->data[1][sy / 2 * v->linesize[1] + (sx | 1)];
      }
    }
    QMetaObject::invokeMethod(a->worker, [a, t] {
      auto e = a->vision.read(a->frame, a->p, a->exporting.load());
      XINPUT_STATE state{};
      if (a->p.controller && XInputGetState(0, &state) == ERROR_SUCCESS)
        e.stick = abs(int(state.Gamepad.sThumbRX)) > 8500;
      // Thread-local lifetime prevents OCR work from blocking the UI at
      // shutdown.
      thread_local Verification verification;
      a->fight.observe(t, e);
      auto previousCredit = verification.accepted;
      auto rev = verification.revision;
      verification.process(t, a->outcome, a->fight, a->slow.load());
      if (rev != verification.revision)
        blog(
            LOG_INFO,
            "[Aimer Sense] candidate=%d read=%d reason=%s samples=%d "
            "depletion=%d score=%d",
            verification.candidates, verification.attempts, verification.reason,
            previousCredit != verification.accepted ? a->fight.observations : 0,
            previousCredit != verification.accepted ? a->fight.depleted : 0,
            previousCredit != verification.accepted ? a->fight.score : 0);
      a->readerStatus = verification.reader.available ? 1 : -1;
      if (verification.accepted != previousCredit)
        ++a->verified;
      a->candidates = verification.candidates;
      a->scans = verification.scanned;
      a->throttled = verification.throttled;
      a->damageOK = a->fight.damagePassed;
      a->aimOK = a->fight.aimPassed;
      const int changes = verification.candidates + verification.scanned +
                          verification.throttled + a->verified.load();
      if (changes != a->loggedChecks && t >= a->nextSummary) {
        a->loggedChecks = changes;
        a->nextSummary = t + 4000;
        blog(LOG_INFO,
             "[Aimer Sense] checks: candidates=%d OCR=%d personal=%d damage=%d "
             "aim=%d throttled_samples=%d",
             verification.candidates, verification.scanned, a->verified.load(),
             a->fight.damagePassed, a->fight.aimPassed, verification.throttled);
      }
      int closing = a->fight.ev.quality;
      auto result = a->fight.finish(t, a->p);
      if (closing && !a->fight.ev.start)
        blog(LOG_INFO, "[Aimer Sense] reason=%s score=%d", a->fight.decision,
             closing);
      if (e.hit)
        ++a->marks;
      if (e.damage)
        ++a->numbers;
      if (e.target)
        ++a->motions;
      a->dense = std::max(a->dense.load(), a->fight.burst);
      a->longest = std::max(a->longest.load(), a->fight.run);
      a->best = std::max(a->best.load(), a->fight.ev.quality);
      if (result.start)
        QMetaObject::invokeMethod(a, [a, result, g = a->generation] {
          if (g == a->generation)
            a->save(result);
        });
      ++a->samples;
      a->busy = false;
    });
  }
  void save(Event ev) {
    if (!active || !obs_frontend_replay_buffer_active() || ev.start <= lastEnd)
      return;
    if (ev.credit == Credit::None || ev.creditedAt < ev.start ||
        ev.creditedAt > ev.end + 900)
      return;
    if (!enabledTypes().allows(ev.reason)) {
      blog(LOG_INFO, "[Aimer Sense] reason=SAVE_TYPE_DISABLED");
      return;
    }
    if (saves.outstanding || pendingJobs >= 2) {
      blog(LOG_INFO, "[Aimer Sense] reason=SAVE_BUSY");
      notice->setText("Skipped candidate while replay storage was busy.");
      return;
    }
    job = {ev, folder->text(), nowMs(), p.pre};
    blog(LOG_INFO,
         "[Aimer Sense] %s score=%d start=%lld peak=%lld end=%lld pre=%d "
         "request=%lld",
         ev.reason.c_str(), ev.quality, ev.start, ev.peak, ev.end, p.pre,
         job.requested);
    lastEnd = ev.end;
    requesting = true;
    obs_frontend_replay_buffer_save();
    requesting = false;
    if (!saves.owned)
      notice->setText(
          "Save not acknowledged synchronously. Check OBS replay folder.");
  }
  void completed() {
    if (!saves.saved())
      return;
    char *c = obs_frontend_get_last_replay();
    QString path = QString::fromUtf8(c);
    bfree(c);
    if (path.isEmpty() || path == previous) {
      notice->setText("Ambiguous replay path. Check OBS folder.");
      return;
    }
    previous = path;
    ++pendingJobs;
    QMetaObject::invokeMethod(files, [this, j = job, path] {
      auto msg = exportClip(j, path);
      QMetaObject::invokeMethod(this, [this, j, msg] {
        --pendingJobs;
        blog(LOG_INFO, "[Aimer Sense] export: %s", msg.toUtf8().constData());
        if (msg.contains("Check original")) {
          notice->setText(msg);
          return;
        }
        auto confirmation =
            "Saved " + QFileInfo(msg.section(" | ", 0, 0)).fileName();
        if (msg.contains(" | "))
          confirmation += " (short replay)";
        notice->setText(confirmation);
        QTimer::singleShot(6000, this, [this, confirmation] {
          if (notice->text() == confirmation)
            notice->clear();
        });
        addClip(0, msg);
        index.prepend(QJsonObject{
            {"file", msg},
            {"reason", QString::fromStdString(j.ev.reason)},
            {"start", qint64(j.ev.start)},
            {"peak", qint64(j.ev.peak)},
            {"end", qint64(j.ev.end)},
            {"confidence", j.ev.confidence},
            {"outcome", j.ev.credit == Credit::Knock ? "Knock" : "Kill"},
            {"score", j.ev.quality}});
        if (index.size() > 40) {
          index.removeLast();
          delete history->takeItem(40);
        }
        persist();
      });
    });
  }
  bool diskOK = false, checking = false;
  int counter = 0;
  void tick() {
    auto halt = [this](QString s) {
      stop();
      state->setText(armed->isChecked() ? "Paused" : "Off");
      state->setStyleSheet("color:#efbd79");
      hint->setText(armed->isChecked() ? s : "Capture is disabled.");
      status->setText(s);
      status->show();
      for (auto l : counts)
        l->setText("-");
    };
    if (!armed->isChecked())
      return halt("Disabled");
    if (!oneClip->isChecked() && !tracking->isChecked() && !burst->isChecked())
      return halt("Paused. Select a recording type.");
    if (!configured)
      return;
    if (!obs_frontend_replay_buffer_active())
      return halt(
          "Enable Replay Buffer in Settings > Output, then start it in OBS "
          "Controls. Allow enough time for the fight and both rolls.");
    if (!QDir::isAbsolutePath(folder->text()))
      return halt("Choose an existing output directory.");
    if (!checking && (!diskOK || ++counter >= 5)) {
      checking = true;
      counter = 0;
      QString replayDir;
      if (auto output = obs_frontend_get_replay_buffer_output()) {
        auto data = obs_output_get_settings(output);
        replayDir = QString::fromUtf8(obs_data_get_string(data, "directory"));
        obs_data_release(data);
        obs_output_release(output);
      }
      QMetaObject::invokeMethod(files, [this, replayDir,
                                        path = folder->text()] {
        QStorageInfo d(path);
        bool ok = QDir(path).exists() && d.isReady() &&
                  d.bytesAvailable() > 3221225472LL;
        if (!replayDir.isEmpty())
          ok = ok && QStorageInfo(replayDir).bytesAvailable() > 3221225472LL;
        QMetaObject::invokeMethod(this, [this, path, ok] {
          checking = false;
          if (path == folder->text())
            diskOK = ok;
        });
      });
    }
    if (!diskOK)
      return halt(
          "Checking folders. Keep 3 GiB free on replay and highlight drives.");
    auto s = obs_get_source_by_uuid(
        source->currentData().toString().toUtf8().constData());
    bool visible = s && obs_source_active(s);
    obs_source_release(s);
    if (!visible)
      return halt("Select an active gameplay source or click Refresh.");
    obs_video_info vi{};
    if (!obs_get_video_info(&vi) || vi.output_format != VIDEO_FORMAT_NV12)
      return halt("Requires NV12 program video.");
    auto l = obs_get_lagged_frames(),
         k = video_output_get_skipped_frames(obs_get_video());
    auto delta = (l >= lag ? l - lag : 0) + (k >= skip ? k - skip : 0);
    lag = l;
    skip = k;
    double load =
        obs_get_average_frame_time_ns() * 1e-9 * vi.fps_num / vi.fps_den;
    static ULARGE_INTEGER idle{}, kernel{}, user{};
    FILETIME fi, fk, fu;
    double cpu = 0;
    if (GetSystemTimes(&fi, &fk, &fu)) {
      ULARGE_INTEGER i{fi.dwLowDateTime, fi.dwHighDateTime},
          k2{fk.dwLowDateTime, fk.dwHighDateTime},
          u{fu.dwLowDateTime, fu.dwHighDateTime};
      auto total = k2.QuadPart - kernel.QuadPart + u.QuadPart - user.QuadPart;
      if (kernel.QuadPart && total)
        cpu = 1. - double(i.QuadPart - idle.QuadPart) / total;
      idle = i;
      kernel = k2;
      user = u;
    }
    if (cpu > .95 || delta > 2 || load > .8 || pendingJobs >= 2)
      paused = 4;
    if (paused > 0) {
      --paused;
      return halt("Paused for OBS load or storage backlog");
    }
    // A single stream-copy job suppresses motion bursts only. Real
    // resource pressure still throttles OCR and two queued jobs pause it.
    exporting = pendingJobs != 0;
    slow = cpu > .85 || delta > 0 || load > .55;
    if (width != vi.output_width || height != vi.output_height)
      stop();
    if (!active) {
      width = vi.output_width;
      height = vi.output_height;
      candidates = scans = damageOK = aimOK = throttled = 0;
      nextSummary = 0;
      loggedChecks = 0;
      verified = 0;
      readerStatus = 0;
      vision = {};
      fight = {};
      next = 0;
      worker = new QObject;
      worker->moveToThread(&analysis);
      analysis.start(QThread::LowPriority);
      obs_add_raw_video_callback2(
          nullptr, std::max(1u, vi.fps_num / (vi.fps_den * 12)), sample, this);
      active = true;
    }
    bool blocked = readerStatus < 0;
    state->setText(blocked ? "Blocked" : (pendingJobs ? "Exporting" : "Armed"));
    state->setStyleSheet(blocked ? "color:#ffae91" : "color:#77dfbc");
    hint->setText(blocked ? "Install Windows English OCR and restart OBS."
                          : QString("%1 verified   \u00b7   %2 passed aim   "
                                    "\u00b7   %3 exporting")
                                .arg(verified.load())
                                .arg(aimOK.load())
                                .arg(pendingJobs));
    status->hide();
    std::array<int, 16> data = {verified.load(),
                                damageOK.load(),
                                aimOK.load(),
                                best.load(),
                                55 + p.selectivity * 40 / 100,
                                samples.exchange(0),
                                int(delta),
                                pendingJobs,
                                candidates.load(),
                                scans.load(),
                                throttled.load(),
                                motions.load(),
                                marks.load(),
                                numbers.load(),
                                longest.load(),
                                dense.load()};
    for (size_t i = 0; i < data.size(); ++i)
      counts[i]->setText(QString::number(data[i]));
    if (saves.owned && nowMs() - job.requested > 30000) {
      saves.owned = false;
      notice->setText(
          "Replay timeout. Check storage and restart Replay Buffer.");
    }
  }
  ~App() {
    if (popup)
      delete popup.data();
    if (network) {
      network->requestInterruption();
      network->wait();
      delete network;
      network = nullptr;
    }
    clock.stop();
    stop();
    if (debounce.isActive())
      persist();
    QMetaObject::invokeMethod(files, [] {}, Qt::BlockingQueuedConnection);
    io.quit();
    io.wait();
    if (dock) {
      panel->setParent(w);
      obs_frontend_remove_dock(dockId);
    }
    delete w;
  }
};
static App *app;
static void frontend(obs_frontend_event e, void *) {
  if (!app)
    return;
  switch (e) {
  case OBS_FRONTEND_EVENT_FINISHED_LOADING:
    app->refresh();

    break;
  case OBS_FRONTEND_EVENT_REPLAY_BUFFER_SAVING:
    if (app->saves.owned)
      app->notice->setText(
          "Overlapping requests. Check the original OBS replays.");
    app->saves.saving(app->requesting);
    break;
  case OBS_FRONTEND_EVENT_REPLAY_BUFFER_SAVED:
    app->completed();
    break;
  case OBS_FRONTEND_EVENT_REPLAY_BUFFER_STOPPING:
  case OBS_FRONTEND_EVENT_REPLAY_BUFFER_STOPPED:
    app->saves = {};
    app->stop();
    break;
  case OBS_FRONTEND_EVENT_SCENE_CHANGED:
  case OBS_FRONTEND_EVENT_PROFILE_CHANGED:
    app->stop();
    break;
  case OBS_FRONTEND_EVENT_EXIT:
    delete app;
    app = nullptr;
    break;
  default:
    break;
  }
}
bool obs_module_load() {
  blog(LOG_INFO,
       "[Aimer Sense] v1.0.2 | Experimental profile: Apex Legends");
  app = new App;
  obs_frontend_add_event_callback(frontend, nullptr);
  return true;
}
void obs_module_unload() {
  obs_frontend_remove_event_callback(frontend, nullptr);
  delete app;
  app = nullptr;
}
