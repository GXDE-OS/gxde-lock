#ifndef SRC_COMMON_LOCKAPPEARANCE_H_
#define SRC_COMMON_LOCKAPPEARANCE_H_

#include <QString>

// Lock screen wallpaper and cursor settings, shared by gxde-lock-classic and
// gxde-lock-neo. The global values live in the root helper's state file.
namespace LockAppearance {

enum class WallpaperKind {
  None,
  Image,
  Video,
};

QString stateFilePath();
QString cursorTheme(const QString& statePath = QString());
QString wallpaper(const QString& statePath = QString());
// Static-only view of the global wallpaper for the pre-session greeter.
QString wallpaperImage(const QString& statePath = QString());
bool hasConfiguredWallpaper(const QString& statePath = QString());
QString lockWallpaperOverridePath(
  uint uid, const QString& dataDirectory = QString());
QString lockWallpaperOverride(
  uint uid, const QString& dataDirectory = QString());
// The static image copy kept for GXDM/the greeter. This is deliberately
// independent from the current session lock media: gxdm never plays video.
QString lockWallpaperGreeterImage(
  uint uid, const QString& dataDirectory = QString());
// Stores the current user's lock media. Images continue to be copied to the
// greeter-visible override file; videos are referenced in place and recorded
// only in the per-user media metadata. Returns false for unreadable,
// unsupported or oversized input.
bool setLockWallpaperOverride(
  uint uid, const QString& path,
  const QString& dataDirectory = QString());
bool clearLockWallpaperOverride(
  uint uid, const QString& dataDirectory = QString());
QString gxdeDefaultWallpaper();
QString ddeLockDefaultWallpaper();

// The local path of a readable image given as a path or a file:// URL, or an
// empty string.
QString readableImage(const QString& path);
// The local path of a readable image or video, or an empty string.
QString readableMedia(const QString& path);
WallpaperKind wallpaperKind(const QString& path);
bool isVideoWallpaper(const QString& path);

// The user's own lock wallpaper: the gxde-lock override, then Deepin
// Accounts, then freedesktop AccountsService. Empty when none has one.
QString userLockWallpaper(const QString& userName, uint uid);
// Static-only fallback for a video lock wallpaper (used by the greeter and as
// a decode-failure fallback inside the session locker).
QString userLockWallpaperImage(const QString& userName, uint uid);

}  // namespace LockAppearance

#endif  // SRC_COMMON_LOCKAPPEARANCE_H_
