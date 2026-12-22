#ifndef SRC_LOCK_COMMON_LOCKVIDEOSERVICE_H_
#define SRC_LOCK_COMMON_LOCKVIDEOSERVICE_H_

#include <QHash>
#include <QObject>
#include <QString>
#include <QVideoFrame>

class QMediaPlayer;
class QVideoSink;

namespace gxde {
namespace lock {

// Process-wide decoder for the lock-screen video wallpaper. Every output's
// presentation item/widget is a viewer of this one player; frames are fanned
// out through QVideoSink, so N outputs do not decode N independent streams.
class LockVideoService : public QObject {
  Q_OBJECT

 public:
  static LockVideoService* Instance();

  QVideoSink* frameSink() const { return sink_; }
  QString currentSource() const { return currentSource_; }
  bool hasFrameForCurrentSource() const { return hasFrame_; }
  QVideoFrame lastFrame() const { return lastFrame_; }
  bool isPlaying() const { return playing_; }

  void registerViewer(QObject* viewer);
  void unregisterViewer(QObject* viewer);
  void setViewerSource(QObject* viewer, const QString& source);
  void setViewerActive(QObject* viewer, bool active);

 signals:
  void errorOccurred(const QString& message);
  void sourceChanged(const QString& source);

 private:
  struct Viewer {
    QString source;
    bool active = false;
  };

  explicit LockVideoService(QObject* parent = nullptr);
  void updatePlayback();
  void startPlayback();
  void stopPlayback();
  void chooseCurrentSource();
  int activeViewersForCurrentSource() const;
  int viewersForCurrentSource() const;

  QHash<QObject*, Viewer> viewers_;
  QMediaPlayer* player_ = nullptr;
  QVideoSink* sink_ = nullptr;
  QString currentSource_;
  QString failedSource_;
  QVideoFrame lastFrame_;
  bool hasFrame_ = false;
  bool playing_ = false;
  bool paused_ = false;
};

}  // namespace lock
}  // namespace gxde

#endif  // SRC_LOCK_COMMON_LOCKVIDEOSERVICE_H_
