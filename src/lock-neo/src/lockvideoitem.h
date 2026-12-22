/*
 * Copyright (C) 2026 GXDE Project
 *
 * This program is free software: you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the Free
 * Software Foundation, version 3.
 */

#ifndef SRC_LOCK_NEO_SRC_LOCKVIDEOITEM_H_
#define SRC_LOCK_NEO_SRC_LOCKVIDEOITEM_H_

#include <QQuickPaintedItem>
#include <QRectF>
#include <QString>
#include <QVideoFrame>
#include <QtQml/qqmlregistration.h>

namespace gxde {
namespace lock {
class LockVideoService;
}
}

// QML presentation of the process-wide LockVideoService decoder. It never
// owns a media player, so one video wallpaper is decoded once across all
// outputs and each item only paints its own crop.
class LockVideoItem : public QQuickPaintedItem {
  Q_OBJECT
  QML_ELEMENT
  Q_PROPERTY(QString source READ Source WRITE SetSource NOTIFY SourceChanged)
  Q_PROPERTY(bool active READ Active WRITE SetActive NOTIFY ActiveChanged)
  Q_PROPERTY(int displayMethod READ DisplayMethod WRITE SetDisplayMethod
                 NOTIFY DisplayMethodChanged)
  Q_PROPERTY(QRectF screenRect READ ScreenRect WRITE SetScreenRect
                 NOTIFY ScreenRectChanged)
  Q_PROPERTY(QRectF unionRect READ UnionRect WRITE SetUnionRect
                 NOTIFY UnionRectChanged)

 public:
  explicit LockVideoItem(QQuickItem* parent = nullptr);
  ~LockVideoItem() override;

  QString Source() const { return source_; }
  void SetSource(const QString& source);
  bool Active() const { return active_; }
  void SetActive(bool active);
  int DisplayMethod() const { return displayMethod_; }
  void SetDisplayMethod(int method);
  QRectF ScreenRect() const { return screenRect_; }
  void SetScreenRect(const QRectF& rect);
  QRectF UnionRect() const { return unionRect_; }
  void SetUnionRect(const QRectF& rect);

 signals:
  void SourceChanged();
  void ActiveChanged();
  void DisplayMethodChanged();
  void ScreenRectChanged();
  void UnionRectChanged();
  void firstFrameReady();
  void failed(const QString& message);

 protected:
  void paint(QPainter* painter) override;

 private:
  QRectF canvasRect() const;
  void notifyReady();

  gxde::lock::LockVideoService* service_ = nullptr;
  QString source_;
  QVideoFrame frame_;
  int displayMethod_ = 0;
  QRectF screenRect_;
  QRectF unionRect_;
  bool active_ = false;
  bool readyNotified_ = false;
};

#endif  // SRC_LOCK_NEO_SRC_LOCKVIDEOITEM_H_
