#ifndef SRC_COMMON_LOCKWALLPAPERSETTINGS_H_
#define SRC_COMMON_LOCKWALLPAPERSETTINGS_H_

#include <QObject>
#include <QString>

class QFileSystemWatcher;
class QGSettings;

namespace gxde {
namespace lock {

// Reads the same wallpaper display mode as the desktop wallpaper chooser and
// panel: the GXDE file has priority, then the standard GSettings key.
class LockWallpaperSettings : public QObject {
  Q_OBJECT
  Q_PROPERTY(int displayMethod READ DisplayMethodValue NOTIFY
                 DisplayMethodChanged)

 public:
  enum DisplayMethod {
    Fill = 0,       // zoom / KeepAspectRatioByExpanding
    Stretch = 1,    // stretched / IgnoreAspectRatio
    Fit = 2,        // scaled / KeepAspectRatio
    Center = 3,     // centered / native size
    Span = 4,       // spanned / union of all screens
  };

  static LockWallpaperSettings* Instance();

  int DisplayMethodValue() const;

 signals:
  void DisplayMethodChanged();

 private:
  explicit LockWallpaperSettings(QObject* parent = nullptr);
  void refresh();
  void rewatch();
  int readDisplayMethod() const;
  static QString displayMethodFile();

  int method_ = Fill;
  QFileSystemWatcher* watcher_ = nullptr;
  QGSettings* gsettings_ = nullptr;
};

}  // namespace lock
}  // namespace gxde

#endif  // SRC_COMMON_LOCKWALLPAPERSETTINGS_H_
