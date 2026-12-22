/*
 * Copyright (C) 2026 GXDE Project
 *
 * This program is free software: you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the Free
 * Software Foundation, version 3.
 */

#include "lockvideoservice.h"

#include <QDebug>
#include <QFileInfo>
#include <QMediaPlayer>
#include <QUrl>
#include <QVideoSink>

namespace gxde {
namespace lock {

LockVideoService* LockVideoService::Instance() {
  static LockVideoService instance;
  return &instance;
}

LockVideoService::LockVideoService(QObject* parent)
    : QObject(parent), sink_(new QVideoSink(this)) {
  connect(sink_, &QVideoSink::videoFrameChanged, this,
          [this](const QVideoFrame& frame) {
            if (!frame.isValid()) return;
            lastFrame_ = frame;
            hasFrame_ = true;
          });
}

void LockVideoService::registerViewer(QObject* viewer) {
  if (!viewer || viewers_.contains(viewer)) return;
  viewers_.insert(viewer, Viewer());
  connect(viewer, &QObject::destroyed, this, [this, viewer] {
    unregisterViewer(viewer);
  });
}

void LockVideoService::unregisterViewer(QObject* viewer) {
  if (!viewers_.remove(viewer)) return;
  if (viewersForCurrentSource() == 0) chooseCurrentSource();
  updatePlayback();
}

void LockVideoService::setViewerSource(
    QObject* viewer, const QString& source) {
  if (!viewer) return;
  auto it = viewers_.find(viewer);
  if (it == viewers_.end()) {
    registerViewer(viewer);
    it = viewers_.find(viewer);
  }

  const QString normalized = source.startsWith(QLatin1String("file:"))
      ? QUrl(source).toLocalFile() : source;
  if (it->source == normalized) {
    updatePlayback();
    return;
  }
  const bool wasCurrent = !currentSource_.isEmpty()
      && it->source == currentSource_;
  it->source = normalized;

  if (normalized.isEmpty()) {
    if (wasCurrent && viewersForCurrentSource() == 0)
      chooseCurrentSource();
    updatePlayback();
    return;
  }

  if (currentSource_ != normalized) {
    stopPlayback();
    currentSource_ = normalized;
    failedSource_.clear();
    Q_EMIT sourceChanged(currentSource_);
  }
  updatePlayback();
}

void LockVideoService::setViewerActive(QObject* viewer, bool active) {
  auto it = viewers_.find(viewer);
  if (it == viewers_.end()) return;
  if (it->active == active) return;
  it->active = active;
  updatePlayback();
}

int LockVideoService::activeViewersForCurrentSource() const {
  if (currentSource_.isEmpty()) return 0;
  int count = 0;
  for (const Viewer& viewer : viewers_) {
    if (viewer.active && viewer.source == currentSource_) ++count;
  }
  return count;
}

int LockVideoService::viewersForCurrentSource() const {
  if (currentSource_.isEmpty()) return 0;
  int count = 0;
  for (const Viewer& viewer : viewers_) {
    if (viewer.source == currentSource_) ++count;
  }
  return count;
}

void LockVideoService::chooseCurrentSource() {
  QString chosen;
  // Prefer a source someone is actively showing, otherwise any remaining
  // viewer (for example one waiting for its first frame).
  for (const Viewer& viewer : viewers_) {
    if (!viewer.source.isEmpty() && viewer.active) {
      chosen = viewer.source;
      break;
    }
  }
  if (chosen.isEmpty()) {
    for (const Viewer& viewer : viewers_) {
      if (!viewer.source.isEmpty()) {
        chosen = viewer.source;
        break;
      }
    }
  }

  if (chosen == currentSource_) return;
  stopPlayback();
  currentSource_ = chosen;
  failedSource_.clear();
  Q_EMIT sourceChanged(currentSource_);
}

void LockVideoService::updatePlayback() {
  if (currentSource_.isEmpty() || viewersForCurrentSource() == 0) {
    if (player_ || !currentSource_.isEmpty())
      stopPlayback();
    if (currentSource_.isEmpty() && !viewers_.isEmpty())
      chooseCurrentSource();
    return;
  }

  const int active = activeViewersForCurrentSource();
  if (active <= 0) {
    if (player_
        && player_->playbackState() == QMediaPlayer::PlayingState) {
      player_->pause();
      paused_ = true;
    }
    return;
  }

  if (player_ && paused_) {
    player_->play();
    paused_ = false;
    playing_ = true;
    return;
  }
  if (!player_ && failedSource_ != currentSource_)
    startPlayback();
}

void LockVideoService::startPlayback() {
  if (currentSource_.isEmpty() || failedSource_ == currentSource_) return;
  const QFileInfo info(currentSource_);
  if (!info.isFile() || !info.isReadable()) {
    failedSource_ = currentSource_;
    stopPlayback();
    Q_EMIT errorOccurred(
        QStringLiteral("video wallpaper is not readable: %1")
            .arg(currentSource_));
    return;
  }

  stopPlayback();
  hasFrame_ = false;
  lastFrame_ = QVideoFrame();
  paused_ = false;

  auto* player = new QMediaPlayer(this);
  player_ = player;
  player->setAudioOutput(nullptr);
  player->setVideoSink(sink_);
  player->setLoops(QMediaPlayer::Infinite);

  connect(player, &QMediaPlayer::playbackStateChanged, this,
          [this, player](QMediaPlayer::PlaybackState state) {
            if (player != player_) return;
            if (state == QMediaPlayer::PlayingState) {
              playing_ = true;
            } else if (state == QMediaPlayer::PausedState) {
              playing_ = false;
            } else if (state == QMediaPlayer::StoppedState) {
              playing_ = false;
            }
          });
  connect(player, &QMediaPlayer::errorOccurred, this,
          [this, player](QMediaPlayer::Error, const QString& message) {
            if (player != player_) return;
            failedSource_ = currentSource_;
            stopPlayback();
            Q_EMIT errorOccurred(message);
          });

  playing_ = true;
  player->setSource(QUrl::fromLocalFile(currentSource_));
  player->play();
}

void LockVideoService::stopPlayback() {
  if (player_) {
    player_->stop();
    player_->deleteLater();
    player_ = nullptr;
  }
  hasFrame_ = false;
  lastFrame_ = QVideoFrame();
  playing_ = false;
  paused_ = false;
}

}  // namespace lock
}  // namespace gxde
