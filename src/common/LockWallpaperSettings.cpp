#include "LockWallpaperSettings.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QGSettings>

namespace gxde {
namespace lock {
namespace {

constexpr char kWallpaperSchema[] = "com.deepin.wrap.gnome.desktop.background";

int methodFromPictureOption(const QString& value) {
  if (value == QLatin1String("zoom"))
    return LockWallpaperSettings::Fill;
  if (value == QLatin1String("stretched"))
    return LockWallpaperSettings::Stretch;
  if (value == QLatin1String("scaled"))
    return LockWallpaperSettings::Fit;
  if (value == QLatin1String("centered"))
    return LockWallpaperSettings::Center;
  if (value == QLatin1String("spanned"))
    return LockWallpaperSettings::Span;
  return LockWallpaperSettings::Fill;
}

}  // namespace

LockWallpaperSettings* LockWallpaperSettings::Instance() {
  static LockWallpaperSettings instance;
  return &instance;
}

LockWallpaperSettings::LockWallpaperSettings(QObject* parent)
    : QObject(parent), watcher_(new QFileSystemWatcher(this)) {
  if (QGSettings::isSchemaInstalled(kWallpaperSchema)) {
    gsettings_ = new QGSettings(kWallpaperSchema, QByteArray(), this);
    connect(gsettings_, &QGSettings::changed, this,
            [this](const QString& key) {
              if (key == QLatin1String("picture-options")) refresh();
            });
  }

  connect(watcher_, &QFileSystemWatcher::fileChanged, this,
          [this] { refresh(); rewatch(); });
  connect(watcher_, &QFileSystemWatcher::directoryChanged, this,
          [this] { refresh(); rewatch(); });

  rewatch();
  method_ = readDisplayMethod();
}

QString LockWallpaperSettings::displayMethodFile() {
  return QDir::homePath()
      + QStringLiteral(
          "/.config/GXDE/dde-file-manager/wallpaperDisplayMethod");
}

int LockWallpaperSettings::readDisplayMethod() const {
  QFile file(displayMethodFile());
  if (file.open(QIODevice::ReadOnly)) {
    bool ok = false;
    const int value = QString::fromUtf8(file.readAll()).trimmed().toInt(&ok);
    if (ok && value >= Fill && value <= Span) return value;
  }
  if (gsettings_) {
    return methodFromPictureOption(
        gsettings_->get(QStringLiteral("picture-options")).toString());
  }
  return Fill;
}

int LockWallpaperSettings::DisplayMethodValue() const {
  return method_;
}

void LockWallpaperSettings::rewatch() {
  const QStringList paths = watcher_->files() + watcher_->directories();
  if (!paths.isEmpty()) watcher_->removePaths(paths);

  const QString configFile = displayMethodFile();
  if (QFileInfo::exists(configFile))
    watcher_->addPath(configFile);

  // Watch every existing ancestor up to the home directory. Qt's file watcher
  // does not create missing parent directories, whereas the chooser may create
  // ~/.config/GXDE/dde-file-manager on first use.
  QDir directory = QFileInfo(configFile).absoluteDir();
  const QString home = QDir::cleanPath(QDir::homePath());
  while (directory.exists()) {
    watcher_->addPath(directory.absolutePath());
    if (QDir::cleanPath(directory.absolutePath()) == home) break;
    if (!directory.cdUp()) break;
  }
}

void LockWallpaperSettings::refresh() {
  const int method = readDisplayMethod();
  if (method == method_) return;
  method_ = method;
  Q_EMIT DisplayMethodChanged();
}

}  // namespace lock
}  // namespace gxde
