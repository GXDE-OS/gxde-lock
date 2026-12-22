/*
 * Copyright (C) 2026 GXDE Project
 *
 * This program is free software: you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the Free
 * Software Foundation, version 3.
 */

#ifndef LOCKVIDEOWIDGET_H
#define LOCKVIDEOWIDGET_H

#include <QImage>
#include <QRect>
#include <QString>
#include <QVideoFrame>
#include <QWidget>

namespace gxde {
namespace lock {
class LockVideoService;
}
}

// One output's raster view of the shared LockVideoService decoder. The video
// layers are painted, not native windows, so they cannot cover the DTK prompt
// widgets that share the same locker window.
class LockVideoWidget : public QWidget {
  Q_OBJECT
 public:
  explicit LockVideoWidget(gxde::lock::LockVideoService* service,
                           QWidget* parent = nullptr);
  ~LockVideoWidget() override;

  void setSource(const QString& source);
  void setDisplayLayout(int displayMethod, const QRect& screenRect,
                        const QRect& unionRect);
  QImage snapshot() const;

 signals:
  void firstFrameReady();

 protected:
  void paintEvent(QPaintEvent* event) override;

 private:
  void paintFrame(QPainter* painter) const;
  QRectF canvasRect() const;

  gxde::lock::LockVideoService* service_ = nullptr;
  QString source_;
  QVideoFrame frame_;
  int displayMethod_ = 0;
  QRect screenRect_;
  QRect unionRect_;
  bool firstFrameNotified_ = false;
};

#endif  // LOCKVIDEOWIDGET_H
