/*
 * Copyright (C) 2026 GXDE Project
 *
 * This program is free software: you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the Free
 * Software Foundation, version 3.
 */

#include "lockvideoitem.h"

#include "lockvideoservice.h"

#include <QPainter>
#include <QQuickWindow>
#include <QUrl>
#include <QVideoSink>

namespace {

constexpr int kStretch = 1;
constexpr int kFit = 2;
constexpr int kCenter = 3;
constexpr int kSpan = 4;

}

LockVideoItem::LockVideoItem(QQuickItem* parent)
    : QQuickPaintedItem(parent),
      service_(gxde::lock::LockVideoService::Instance()) {
  setAntialiasing(true);
  setOpaquePainting(true);
  setClip(true);
  if (!service_) return;

  service_->registerViewer(this);
  connect(service_->frameSink(), &QVideoSink::videoFrameChanged, this,
          [this](const QVideoFrame& frame) {
            if (!frame.isValid() || source_.isEmpty() || !service_) return;
            if (service_->currentSource() != source_) return;
            frame_ = frame;
            update();
            notifyReady();
          });
  connect(service_, &gxde::lock::LockVideoService::errorOccurred, this,
          [this](const QString& message) {
            if (!source_.isEmpty() && service_
                && service_->currentSource() == source_) {
              // A missing/corrupt file can fail synchronously from the source
              // binding that created this item. Delay the QML signal until
              // its handlers are connected.
              const QString source = source_;
              QMetaObject::invokeMethod(this, [this, source, message] {
                if (source_ == source && service_
                    && service_->currentSource() == source_) {
                  Q_EMIT failed(message);
                }
              }, Qt::QueuedConnection);
            }
          });
}

LockVideoItem::~LockVideoItem() {
  if (service_)
    service_->unregisterViewer(this);
}

void LockVideoItem::SetSource(const QString& source) {
  const QString normalized = source.startsWith(QLatin1String("file:"))
      ? QUrl(source).toLocalFile() : source;
  if (source_ == normalized) return;
  source_ = normalized;
  frame_ = QVideoFrame();
  readyNotified_ = false;
  if (service_)
    service_->setViewerSource(this, source_);
  if (!source_.isEmpty() && service_
      && service_->currentSource() == source_
      && service_->hasFrameForCurrentSource()) {
    frame_ = service_->lastFrame();
    notifyReady();
  }
  Q_EMIT SourceChanged();
  update();
}

void LockVideoItem::SetActive(bool active) {
  if (active_ == active) return;
  active_ = active;
  if (service_)
    service_->setViewerActive(this, active);
  Q_EMIT ActiveChanged();
}

void LockVideoItem::SetDisplayMethod(int method) {
  if (displayMethod_ == method) return;
  displayMethod_ = method;
  Q_EMIT DisplayMethodChanged();
  update();
}

void LockVideoItem::SetScreenRect(const QRectF& rect) {
  if (screenRect_ == rect) return;
  screenRect_ = rect;
  Q_EMIT ScreenRectChanged();
  update();
}

void LockVideoItem::SetUnionRect(const QRectF& rect) {
  if (unionRect_ == rect) return;
  unionRect_ = rect;
  Q_EMIT UnionRectChanged();
  update();
}

void LockVideoItem::notifyReady() {
  if (readyNotified_) return;
  readyNotified_ = true;
  QMetaObject::invokeMethod(this, [this] {
    if (readyNotified_) Q_EMIT firstFrameReady();
  }, Qt::QueuedConnection);
}

QRectF LockVideoItem::canvasRect() const {
  if (displayMethod_ != kSpan || !screenRect_.isValid()
      || !unionRect_.isValid()) {
    return QRectF(0, 0, width(), height());
  }
  return QRectF(unionRect_.topLeft() - screenRect_.topLeft(),
                unionRect_.size());
}

void LockVideoItem::paint(QPainter* painter) {
  painter->fillRect(QRectF(0, 0, width(), height()), Qt::black);
  if (!frame_.isValid()) return;

  painter->setRenderHint(QPainter::SmoothPixmapTransform);
  QRectF target(0, 0, width(), height());
  Qt::AspectRatioMode mode = Qt::KeepAspectRatioByExpanding;
  switch (displayMethod_) {
    case kStretch:
      mode = Qt::IgnoreAspectRatio;
      break;
    case kFit:
      mode = Qt::KeepAspectRatio;
      break;
    case kCenter: {
      const qreal dpr = window() && window()->devicePixelRatio() > 0
          ? window()->devicePixelRatio() : 1.0;
      const QSizeF native = frame_.size() / dpr;
      target = QRectF((width() - native.width()) / 2.0,
                      (height() - native.height()) / 2.0,
                      native.width(), native.height());
      mode = Qt::IgnoreAspectRatio;
      break;
    }
    case kSpan:
      target = canvasRect();
      mode = Qt::KeepAspectRatioByExpanding;
      break;
    case 0:
    default:
      break;
  }

  QVideoFrame frame = frame_;
  QVideoFrame::PaintOptions options;
  options.aspectRatioMode = mode;
  options.backgroundColor = Qt::black;
  frame.paint(painter, target, options);
}
