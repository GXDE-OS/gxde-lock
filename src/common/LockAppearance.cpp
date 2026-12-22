#include "LockAppearance.h"

#include "Constants.h"

#include <pwd.h>

#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusObjectPath>
#include <QDBusReply>
#include <QDebug>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMimeDatabase>
#include <QSaveFile>
#include <QSettings>
#include <QStringList>
#include <QUrl>
#include <QDir>

namespace {

QString resolvedStatePath(const QString& statePath) {
  return statePath.isEmpty() ? LockAppearance::stateFilePath()
                             : statePath;
}

bool isReadableFile(const QString& path) {
  QFile file(path);
  return file.open(QIODevice::ReadOnly);
}

constexpr qint64 kMaxLockWallpaperSize = 128 * 1024 * 1024;

QString localPath(const QString& path) {
  const QUrl url(path);
  return url.isLocalFile() ? url.toLocalFile() : path;
}

QString lockWallpaperMetadataPath(
    uint uid, const QString& dataDirectory = QString()) {
  if (dataDirectory.isEmpty()) {
    const passwd* user = getpwuid(uid);
    if (!user || !user->pw_dir) return QString();
    return QString::fromLocal8Bit(user->pw_dir)
      + QStringLiteral("/.local/share/gxde-lock/lock-wallpaper-media.json");
  }
  return dataDirectory
    + QStringLiteral("/lock-wallpaper-media.json");
}

QString readRecordedLockMedia(
    uint uid, const QString& dataDirectory = QString()) {
  const QString metadataPath =
    lockWallpaperMetadataPath(uid, dataDirectory);
  if (metadataPath.isEmpty()) return QString();

  QFile file(metadataPath);
  if (!file.open(QIODevice::ReadOnly)) return QString();
  const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
  if (root.value(QStringLiteral("version")).toInt() != 1) return QString();
  const QString path = root.value(QStringLiteral("path")).toString();
  return LockAppearance::readableMedia(path);
}

bool saveRecordedLockMedia(uint uid, const QString& path,
    const QString& dataDirectory, LockAppearance::WallpaperKind kind) {
  const QString metadataPath =
    lockWallpaperMetadataPath(uid, dataDirectory);
  if (metadataPath.isEmpty()
      || !QDir().mkpath(QFileInfo(metadataPath).absolutePath())) {
    return false;
  }

  QJsonObject root;
  root.insert(QStringLiteral("version"), 1);
  root.insert(QStringLiteral("path"), path);
  root.insert(QStringLiteral("kind"),
    kind == LockAppearance::WallpaperKind::Video
      ? QStringLiteral("video") : QStringLiteral("image"));

  QSaveFile file(metadataPath);
  if (!file.open(QIODevice::WriteOnly)
      || file.write(QJsonDocument(root).toJson(QJsonDocument::Indented)) < 0
      || !file.commit()) {
    return false;
  }
  return QFile::setPermissions(metadataPath,
    QFileDevice::ReadOwner | QFileDevice::WriteOwner);
}

bool copyLockImage(const QString& sourcePath, const QString& targetPath) {
  QFile source(sourcePath);
  if (!source.open(QIODevice::ReadOnly)) return false;
  if (targetPath.isEmpty()
      || !QDir().mkpath(QFileInfo(targetPath).absolutePath())) {
    return false;
  }

  QSaveFile target(targetPath);
  if (!target.open(QIODevice::WriteOnly)) return false;

  qint64 total = 0;
  while (!source.atEnd()) {
    const QByteArray chunk = source.read(1024 * 1024);
    if (chunk.isEmpty() && source.error() != QFileDevice::NoError) {
      target.cancelWriting();
      return false;
    }
    total += chunk.size();
    if (total > kMaxLockWallpaperSize
        || target.write(chunk) != chunk.size()) {
      target.cancelWriting();
      return false;
    }
  }
  if (total == 0 || !target.commit()) return false;
  return QFile::setPermissions(targetPath,
    QFileDevice::ReadOwner | QFileDevice::WriteOwner
    | QFileDevice::ReadGroup | QFileDevice::ReadOther);
}

// GreeterBackground, falling back to BackgroundFile, and finally to the
// user's desktop wallpaper list, of an Accounts user object. The Deepin
// daemon is the only one exposing DesktopBackgrounds, which mirrors the
// GSettings desktop wallpaper the in-session locker reads; keeping it here
// lets the classic locker resolve the very same image as the desktop.
QString accountsUserBackground(const QString& service, const QString& path,
    const QString& interface) {
  QDBusInterface user(service, path, interface,
    QDBusConnection::systemBus());
  if (!user.isValid()) return QString();

  const QStringList properties = {
    QStringLiteral("GreeterBackground"),
    QStringLiteral("BackgroundFile"),
  };
  for (const QString& property : properties) {
    const QByteArray name = property.toLatin1();
    const QString background =
      LockAppearance::readableImage(user.property(name.constData()).toString());
    if (!background.isEmpty()) return background;
  }

  const QStringList desktopBackgrounds =
    user.property("DesktopBackgrounds").toStringList();
  for (const QString& desktopBackground : desktopBackgrounds) {
    const QString background =
      LockAppearance::readableImage(desktopBackground);
    if (!background.isEmpty()) return background;
  }
  return QString();
}

QString deepinAccountsLockBackground(const QString& userName) {
  QDBusInterface accounts(QStringLiteral("com.deepin.daemon.Accounts"),
    QStringLiteral("/com/deepin/daemon/Accounts"),
    QStringLiteral("com.deepin.daemon.Accounts"),
    QDBusConnection::systemBus());
  if (!accounts.isValid()) return QString();

  const QDBusReply<QString> userPath = accounts.call(
    QStringLiteral("FindUserByName"), userName);
  if (!userPath.isValid() || userPath.value().isEmpty()) return QString();

  return accountsUserBackground(QStringLiteral("com.deepin.daemon.Accounts"),
    userPath.value(), QStringLiteral("com.deepin.daemon.Accounts.User"));
}

QString accountsServiceLockBackground(const QString& userName) {
  // org.freedesktop.Accounts is a system service, so it is reachable even
  // without com.deepin.daemon.Accounts.
  QDBusInterface accounts(QStringLiteral("org.freedesktop.Accounts"),
    QStringLiteral("/org/freedesktop/Accounts"),
    QStringLiteral("org.freedesktop.Accounts"),
    QDBusConnection::systemBus());
  if (!accounts.isValid()) return QString();

  const QDBusReply<QDBusObjectPath> userPath = accounts.call(
    QStringLiteral("FindUserByName"), userName);
  if (!userPath.isValid() || userPath.value().path().isEmpty()) {
    return QString();
  }

  return accountsUserBackground(QStringLiteral("org.freedesktop.Accounts"),
    userPath.value().path(), QStringLiteral("org.freedesktop.Accounts.User"));
}

}  // namespace

namespace LockAppearance {

QString stateFilePath() {
  return QStringLiteral(STATE_DIR "/state.conf");
}

QString cursorTheme(const QString& statePath) {
  const QSettings settings(resolvedStatePath(statePath), QSettings::IniFormat);
  return settings.value(QStringLiteral("Lock/CursorTheme"))
    .toString()
    .trimmed();
}

QString wallpaper(const QString& statePath) {
  const QSettings settings(resolvedStatePath(statePath), QSettings::IniFormat);
  const QString configured =
    settings.value(QStringLiteral("Lock/Wallpaper"), gxdeDefaultWallpaper())
      .toString();

  if (LockAppearance::wallpaperKind(configured)
        != WallpaperKind::None) {
    return localPath(configured);
  }
  if (isReadableFile(gxdeDefaultWallpaper())) return gxdeDefaultWallpaper();
  return ddeLockDefaultWallpaper();
}

QString wallpaperImage(const QString& statePath) {
  const QString configured = LockAppearance::wallpaper(statePath);
  if (LockAppearance::wallpaperKind(configured)
      == WallpaperKind::Image) {
    return configured;
  }
  if (LockAppearance::wallpaperKind(gxdeDefaultWallpaper())
      == WallpaperKind::Image) {
    return gxdeDefaultWallpaper();
  }
  return ddeLockDefaultWallpaper();
}

bool hasConfiguredWallpaper(const QString& statePath) {
  // state.conf 中是否显式写入过 [Lock] Wallpaper。
  // 值为空（ClearWallpaper 写入 "Wallpaper="）视为未配置，
  // 未写入时调用方应回退到用户自己的壁纸，而不是全局默认图。
  const QSettings settings(resolvedStatePath(statePath), QSettings::IniFormat);
  const QString configured = settings.value(
    QStringLiteral("Lock/Wallpaper"), QString()).toString().trimmed();
  return !configured.isEmpty();
}

QString lockWallpaperOverridePath(uint uid, const QString& dataDirectory) {
  QString directory = dataDirectory;
  if (directory.isEmpty()) {
    const passwd* user = getpwuid(uid);
    if (!user || !user->pw_dir) return QString();
    directory = QString::fromLocal8Bit(user->pw_dir)
      + QStringLiteral("/.local/share/gxde-lock");
  }
  return directory + QStringLiteral("/lock-wallpaper-override");
}

QString lockWallpaperOverride(uint uid, const QString& dataDirectory) {
  const QString recorded = readRecordedLockMedia(uid, dataDirectory);
  if (!recorded.isEmpty()) return recorded;

  // Backward compatibility: before video support, the greeter copy itself
  // was the session's lock wallpaper.
  return readableImage(lockWallpaperOverridePath(uid, dataDirectory));
}

QString lockWallpaperGreeterImage(
    uint uid, const QString& dataDirectory) {
  return readableImage(lockWallpaperOverridePath(uid, dataDirectory));
}

bool setLockWallpaperOverride(uint uid, const QString& path,
    const QString& dataDirectory) {
  const QString source = QFileInfo(localPath(path)).canonicalFilePath();
  const WallpaperKind kind = wallpaperKind(source);
  if (kind == WallpaperKind::None) return false;

  if (kind == WallpaperKind::Video) {
    // Playing from the original file avoids copying large videos on every
    // slideshow step. The greeter copy is intentionally left untouched.
    return saveRecordedLockMedia(uid, source, dataDirectory, kind);
  }

  const QString targetPath =
    lockWallpaperOverridePath(uid, dataDirectory);
  if (!copyLockImage(source, targetPath)) return false;
  return saveRecordedLockMedia(uid, targetPath, dataDirectory, kind);
}

bool clearLockWallpaperOverride(
    uint uid, const QString& dataDirectory) {
  bool ok = true;
  const QString recorded = lockWallpaperMetadataPath(uid, dataDirectory);
  if (!recorded.isEmpty() && QFileInfo::exists(recorded)
      && !QFile::remove(recorded)) {
    ok = false;
  }
  const QString image = lockWallpaperOverridePath(uid, dataDirectory);
  if (!image.isEmpty() && QFileInfo::exists(image) && !QFile::remove(image)) {
    ok = false;
  }
  return ok;
}

QString gxdeDefaultWallpaper() {
  return QStringLiteral("/usr/share/backgrounds/default_background.jpg");
}

QString ddeLockDefaultWallpaper() {
  return QStringLiteral(":/theme/background/default_background.jpg");
}

QString readableImage(const QString& path) {
  const QString local = localPath(path);
  const QFileInfo file(local);
  if (!file.isFile() || !file.isReadable()) return QString();

  QImageReader reader(local);
  return reader.canRead() ? local : QString();
}

WallpaperKind wallpaperKind(const QString& path) {
  const QString local = localPath(path);
  const QFileInfo file(local);
  if (!file.isFile() || !file.isReadable()) return WallpaperKind::None;

  const QMimeType mime = QMimeDatabase().mimeTypeForFile(
    local, QMimeDatabase::MatchContent);
  if (mime.name().startsWith(QLatin1String("video/"))) {
    return WallpaperKind::Video;
  }
  if (mime.name().startsWith(QLatin1String("image/"))) {
    QImageReader reader(local);
    if (reader.canRead()) return WallpaperKind::Image;
  }
  // Some image formats have a generic MIME sniff and still decode through
  // Qt's image plugins (for example raw camera formats).
  QImageReader reader(local);
  return reader.canRead() ? WallpaperKind::Image : WallpaperKind::None;
}

QString readableMedia(const QString& path) {
  return wallpaperKind(path) == WallpaperKind::None
    ? QString() : localPath(path);
}

bool isVideoWallpaper(const QString& path) {
  return wallpaperKind(path) == WallpaperKind::Video;
}

QString userLockWallpaper(const QString& userName, uint uid) {
  // 1. The gxde-lock override (~/.local/share/gxde-lock) belongs to one user
  //    and never affects the global wallpaper.
  const QString override = readableMedia(lockWallpaperOverride(uid));
  if (!override.isEmpty()) {
    qInfo() << "(Frontend) Lock background: Using user override for"
      << userName << override;
    return override;
  }

  // 2. Deepin Accounts, the interface the classic lightdm greeter used for
  //    the login wallpaper.
  const QString accountsBackground = deepinAccountsLockBackground(userName);
  if (!accountsBackground.isEmpty()) {
    qInfo() << "(Frontend) Lock background: Using Deepin Accounts for"
      << userName << accountsBackground;
    return accountsBackground;
  }

  // 3. Freedesktop AccountsService for systems without the Deepin daemon.
  const QString freedesktopBackground =
    accountsServiceLockBackground(userName);
  if (!freedesktopBackground.isEmpty()) {
    qInfo() << "(Frontend) Lock background: Using AccountsService for"
      << userName << freedesktopBackground;
  }
  return freedesktopBackground;
}

QString userLockWallpaperImage(const QString& userName, uint uid) {
  const QString override = LockAppearance::lockWallpaperGreeterImage(uid);
  if (!override.isEmpty()) return override;

  const QString accountsBackground = deepinAccountsLockBackground(userName);
  if (!accountsBackground.isEmpty()) return accountsBackground;
  return accountsServiceLockBackground(userName);
}

}  // namespace LockAppearance
