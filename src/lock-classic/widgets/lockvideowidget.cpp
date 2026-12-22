/*
 * Copyright (C) 2026 GXDE Project
 *
 * This program is free software: you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the Free
 * Software Foundation, version 3.
 */

#include "lockvideowidget.h"

#include "lockvideoservice.h"

#include <QPainter>
#include <QUrl>
#include <QVideoSink>

namespace {

constexpr int kSpan = 4;

}

LockVideoWidget::LockVideoWidget(gxde::lock::LockVideoService* service,
                                 QWidget* parent)
    : QWidget(parent), service_(service) {
  setAttribute(Qt::WA_TransparentForMouseEvents);
  setAttribute(Qt::WA_OpaquePaintEvent);
  if (!service_) return;

  connect(service_->frameSink(), &QVideoSink::videoFrameChanged, this,
          [this](const QVideoFrame& frame) {
            if (!frame.isValid() || source_.isEmpty() || !service_) return;
            if (service_->currentSource() != source_) return;
            frame_ = frame;
            update();
            if (!firstFrameNotified_) {
              firstFrameNotified_ = true;
              QMetaObject::invokeMethod(this, [this] {
                if (firstFrameNotified_) Q_EMIT firstFrameReady();
              }, Qt::QueuedConnection);
            }
          });
}

LockVideoWidget::~LockVideoWidget() = default;

void LockVideoWidget::setSource(const QString& source) {
  source_ = source.startsWith(QLatin1String("file:"))
      ? QUrl(source).toLocalFile() : source;
  frame_ = QVideoFrame();
  firstFrameNotified_ = false;
  if (!source_.isEmpty() && service_
      && service_->currentSource() == source_
      && service_->hasFrameForCurrentSource()) {
    frame_ = service_->lastFrame();
    firstFrameNotified_ = true;
    QMetaObject::invokeMethod(this, [this] {
      Q_EMIT firstFrameReady();
    }, Qt::QueuedConnection);
  }
  update();
}

void LockVideoWidget::setDisplayLayout(
    int displayMethod, const QRect& screenRect, const QRect& unionRect) {
  if (displayMethod_ == displayMethod && screenRect_ == screenRect
      && unionRect_ == unionRect) {
    return;
  }
  displayMethod_ = displayMethod;
  screenRect_ = screenRect;
  unionRect_ = unionRect;
  update();
}

QRectF LockVideoWidget::canvasRect() const {
  if (displayMethod_ != kSpan || !screenRect_.isValid()
      || !unionRect_.isValid()) {
    return QRectF(QPointF(0, 0), size());
  }
  return QRectF(QPointF(unionRect_.topLeft() - screenRect_.topLeft()),
                unionRect_.size());
}

void LockVideoWidget::paintFrame(QPainter* painter) const {
  painter->setRenderHint(QPainter::SmoothPixmapTransform);
  painter->fillRect(rect(), Qt::black);
  if (!frame_.isValid()) return;

  QRectF target(0, 0, width(), height());
  Qt::AspectRatioMode mode = Qt::KeepAspectRatioByExpanding;
  switch (displayMethod_) {
    case 1:  // stretched
      mode = Qt::IgnoreAspectRatio;
      break;
    case 2:  // fit
      mode = Qt::KeepAspectRatio;
      break;
    case 3: {  // centered at native logical size
      const qreal dpr = devicePixelRatioF() > 0 ? devicePixelRatioF() : 1.0;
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
      mode = Qt::KeepAspectRatioByExpanding;
      break;
  }

  QVideoFrame frame = frame_;
  QVideoFrame::PaintOptions options;
  options.aspectRatioMode = mode;
  options.backgroundColor = Qt::black;
  frame.paint(painter, target, options);
}

void LockVideoWidget::paintEvent(QPaintEvent* event) {
  Q_UNUSED(event)
  QPainter painter(this);
  paintFrame(&painter);
}

QImage LockVideoWidget::snapshot() const {
  if (!frame_.isValid() || size().isEmpty()) return QImage();
  const qreal dpr = devicePixelRatioF() > 0 ? devicePixelRatioF() : 1.0;
  QImage image((QSizeF(size()) * dpr).toSize(), QImage::Format_ARGB32_Premultiplied);
  if (image.isNull()) return image;
  image.setDevicePixelRatio(dpr);
  image.fill(Qt::black);
  QPainter painter(&image);
  paintFrame(&painter);
  return image;
}
