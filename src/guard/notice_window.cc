/*
 * Copyright (C) 2026 CharOfString <root@charofstring.cc>
 *
 * This program is free software: you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the Free
 * Software Foundation, either version 3 of the License, or (at your option)
 * any later version.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 * FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License for
 * more details.
 *
 * You should have received a copy of the GNU General Public License along with
 * this program. If not, see <https://www.gnu.org/licenses/>.
 */

#include "notice_window.h"

#include <utility>

#include <QFont>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <QRect>

namespace gxde::lock {

namespace {

const QColor kBackground(0x14, 0x16, 0x1c);
const QColor kText(0xee, 0xee, 0xee);
const QColor kButtonFill(0x2b, 0x30, 0x40);
const QColor kButtonPressedFill(0x1f, 0x23, 0x2f);
const QColor kButtonBorder(0x6c, 0x76, 0x8c);
const QColor kButtonText(0xff, 0xff, 0xff);

QString RetryLabel() { return NoticeWindow::tr("Retry lock screen"); }

}  // namespace

NoticeWindow::NoticeWindow(QString text) : text_(std::move(text)) {
  setTitle(QStringLiteral("GXDE Lock Screen"));
}

NoticeWindow::Layout NoticeWindow::ComputeLayout() const {
  Layout layout;
  layout.text_font = QGuiApplication::font();
  layout.text_font.setPixelSize(qBound(16, height() / 36, 40));
  layout.button_font = QGuiApplication::font();
  layout.button_font.setPixelSize(qBound(14, height() / 48, 30));

  const int margin = width() / 10;
  const QRectF area(margin, margin, width() - 2.0 * margin,
                    height() - 2.0 * margin);
  const QString label = RetryLabel();
  const QFontMetricsF button_metrics(layout.button_font);
  const qreal horizontal_padding = layout.button_font.pixelSize() * 1.4;
  const qreal vertical_padding = layout.button_font.pixelSize() * 0.7;
  const qreal button_width = qMin(
      qMax(button_metrics.horizontalAdvance(label) + 2.0 * horizontal_padding,
           area.width() * 0.25),
      area.width());
  const qreal button_height =
      button_metrics.height() + 2.0 * vertical_padding;
  const qreal gap = layout.text_font.pixelSize() * 1.2;

  layout.button = QRectF(area.center().x() - button_width / 2.0,
                         area.bottom() - button_height, button_width,
                         button_height);
  layout.text = QRectF(area.left(), area.top(), area.width(),
                       qMax(0.0, area.height() - button_height - gap));
  return layout;
}

bool NoticeWindow::OnButton(const QPointF& position) const {
  return ComputeLayout().button.contains(position);
}

void NoticeWindow::paintEvent(QPaintEvent* event) {
  Q_UNUSED(event)
  const Layout layout = ComputeLayout();
  QPainter painter(this);
  painter.setLayoutDirection(QGuiApplication::layoutDirection());
  painter.setRenderHint(QPainter::Antialiasing);
  painter.fillRect(QRect(0, 0, width(), height()), kBackground);

  painter.setFont(layout.text_font);
  painter.setPen(kText);
  painter.drawText(layout.text, Qt::AlignCenter | Qt::TextWordWrap, text_);

  painter.setPen(Qt::NoPen);
  painter.setBrush(pressed_ ? kButtonPressedFill : kButtonFill);
  const qreal radius = layout.button.height() / 2.0;
  painter.drawRoundedRect(layout.button, radius, radius);
  painter.setPen(QPen(kButtonBorder, 1.5));
  painter.setBrush(Qt::NoBrush);
  painter.drawRoundedRect(layout.button, radius, radius);
  painter.setFont(layout.button_font);
  painter.setPen(kButtonText);
  painter.drawText(layout.button, Qt::AlignCenter, RetryLabel());
}

void NoticeWindow::mousePressEvent(QMouseEvent* event) {
  if (event->button() == Qt::LeftButton && OnButton(event->position())) {
    pressed_ = true;
    update();
    event->accept();
    return;
  }
  event->accept();
}

void NoticeWindow::mouseReleaseEvent(QMouseEvent* event) {
  if (event->button() != Qt::LeftButton) {
    event->accept();
    return;
  }
  const bool clicked = pressed_ && OnButton(event->position());
  pressed_ = false;
  update();
  event->accept();
  if (clicked) emit retryRequested();
}

}  // namespace gxde::lock
