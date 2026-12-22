/*
 * Copyright (C) 2011 ~ 2018 Deepin Technology Co., Ltd.
 *
 * Author:     sbw <sbw@sbw.so>
 *             kirigaya <kirigaya@mkacg.com>
 *             Hualet <mr.asianwang@gmail.com>
 *
 * Maintainer: sbw <sbw@sbw.so>
 *             kirigaya <kirigaya@mkacg.com>
 *             Hualet <mr.asianwang@gmail.com>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "fullscreenbackground.h"
#include "lockvideowidget.h"
#include "lockvideoservice.h"
#include "LockAppearance.h"
#include "LockWallpaperSettings.h"

#include <QApplication>
#include <QScreen>
#include <QPainter>
#include <QDebug>
#include <QUrl>
#include <QFileInfo>
#include <QCryptographicHash>
#include <QGraphicsBlurEffect>
#include <QImageReader>
#include <QLabel>
#include <QWindow>
#include <QPropertyAnimation>
#include <QDBusConnection>
#include <QGuiApplication>

#include <X11/Xlib.h>
#include <X11/extensions/Xrandr.h>

#include <cmath>
#include <unistd.h>

namespace {

constexpr int kBackgroundFocusDuration = 400;
constexpr qreal kBackgroundFocusZoom = 0.06;
constexpr qreal kBackgroundFocusBlurRadius = 28.0;

int currentDisplayMethod()
{
    return gxde::lock::LockWallpaperSettings::Instance()->DisplayMethodValue();
}

QRect unionScreenRect()
{
    QRect united;
    for (QScreen* screen : QGuiApplication::screens()) {
        if (!screen) continue;
        const QRect geometry = screen->geometry();
        united = united.isNull() ? geometry : united.united(geometry);
    }
    return united;
}

QRectF wallpaperTargetRect(const QRectF& canvas, const QSizeF& source,
                           int displayMethod)
{
    if (source.isEmpty()) return canvas;
    if (displayMethod == 1)  // stretch
        return canvas;
    if (displayMethod == 3) {  // centered, native logical size
        return QRectF(canvas.center().x() - source.width() / 2.0,
                      canvas.center().y() - source.height() / 2.0,
                      source.width(), source.height());
    }
    if (displayMethod == 2) {  // fit
        const QSizeF scaled = source.scaled(canvas.size(),
                                             Qt::KeepAspectRatio);
        return QRectF(canvas.center().x() - scaled.width() / 2.0,
                      canvas.center().y() - scaled.height() / 2.0,
                      scaled.width(), scaled.height());
    }
    // Fill and span both fill their canvas preserving the aspect ratio and
    // crop the overflow. Span differs only in which canvas is used.
    const QSizeF scaled = source.scaled(canvas.size(),
                                        Qt::KeepAspectRatioByExpanding);
    return QRectF(canvas.center().x() - scaled.width() / 2.0,
                  canvas.center().y() - scaled.height() / 2.0,
                  scaled.width(), scaled.height());
}

bool isX11Platform()
{
    return QGuiApplication::platformName().contains(QLatin1String("xcb"));
}

QRect x11OutputGeometry(QScreen *screen) {
    Display *display = XOpenDisplay(nullptr);
    if (!display)
        return QRect();

    const Window root = DefaultRootWindow(display);
    XRRScreenResources *resources = XRRGetScreenResourcesCurrent(display, root);
    if (!resources)
        resources = XRRGetScreenResources(display, root);

    const QByteArray targetName = screen ? screen->name().toUtf8() : QByteArray();
    QRect matchedGeometry;
    QRect onlyGeometry;
    int activeOutputs = 0;

    if (resources) {
        for (int i = 0; i < resources->noutput; ++i) {
            XRROutputInfo *output = XRRGetOutputInfo(
                display, resources, resources->outputs[i]);
            if (!output)
                continue;

            if (output->connection == RR_Connected && output->crtc != None) {
                XRRCrtcInfo *crtc = XRRGetCrtcInfo(display, resources, output->crtc);
                if (crtc) {
                    const QRect geometry(crtc->x, crtc->y, crtc->width, crtc->height);
                    ++activeOutputs;
                    onlyGeometry = geometry;
                    if (QByteArray(output->name, output->nameLen) == targetName)
                        matchedGeometry = geometry;
                    XRRFreeCrtcInfo(crtc);
                }
            }
            XRRFreeOutputInfo(output);
        }
        XRRFreeScreenResources(resources);
    }
    XCloseDisplay(display);

    QRect geometry = matchedGeometry;
    if (geometry.isEmpty() && activeOutputs == 1
        && QGuiApplication::screens().size() == 1)
        geometry = onlyGeometry;
    if (geometry.isEmpty())
        return QRect();

    // RandR reports native pixels while Qt widget geometry is logical.
    const qreal pixelRatio = screen ? screen->devicePixelRatio() : 1.0;
    if (pixelRatio > 0.0) {
        geometry.setSize(QSize(qRound(geometry.width() / pixelRatio),
                               qRound(geometry.height() / pixelRatio)));
    }
    return geometry;
}

}

FullscreenBackground::FullscreenBackground(QWidget *parent)
    : QWidget(parent)
    , m_fadeOutAni(new QVariantAnimation(this))
    , m_focusBackground(new QLabel(this))
    , m_focusBlurEffect(new QGraphicsBlurEffect(m_focusBackground))
    , m_focusAnimation(new QVariantAnimation(this))
    , m_screenGeometryRefreshTimer(new QTimer(this))
    , m_x11GeometryPollTimer(new QTimer(this))
{
    Qt::WindowFlags flags = Qt::WindowStaysOnTopHint;
    if (isX11Platform())
        flags |= Qt::X11BypassWindowManagerHint;
    else
        flags |= Qt::FramelessWindowHint;
    setWindowFlags(flags);

    m_fadeOutAni->setEasingCurve(QEasingCurve::InOutCubic);
    m_fadeOutAni->setDuration(1000);
    m_fadeOutAni->setStartValue(1.0f);
    m_fadeOutAni->setEndValue(0.0f);

    connect(m_fadeOutAni, &QVariantAnimation::valueChanged, this, static_cast<void (FullscreenBackground::*)()>(&FullscreenBackground::update));

    m_focusBackground->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_focusBackground->setScaledContents(true);
    m_focusBackground->setGraphicsEffect(m_focusBlurEffect);
    m_focusBackground->hide();

    m_focusBlurEffect->setBlurHints(
        QGraphicsBlurEffect::PerformanceHint | QGraphicsBlurEffect::AnimationHint);
    m_focusBlurEffect->setBlurRadius(0.0);

    m_focusAnimation->setEasingCurve(QEasingCurve::InOutCubic);
    connect(m_focusAnimation, &QVariantAnimation::valueChanged, this,
        [this](const QVariant &value) {
            setBackgroundFocusProgress(value.toReal());
        });
    connect(m_focusAnimation, &QVariantAnimation::finished, this, [this] {
        if (qFuzzyIsNull(m_focusProgress))
            m_focusBackground->hide();
    });

    m_videoService = gxde::lock::LockVideoService::Instance();
    m_videoService->registerViewer(this);
    m_videoWidget = new LockVideoWidget(m_videoService, this);
    m_videoWidget->hide();
    m_videoWidget->lower();
    m_videoWidget->setGeometry(rect());
    connect(m_videoWidget, &LockVideoWidget::firstFrameReady,
            this, &FullscreenBackground::onVideoFirstFrame);
    connect(m_videoService, &gxde::lock::LockVideoService::errorOccurred, this,
            [this](const QString &message) {
                if (m_mediaIsVideo
                    && (m_mediaPath.isEmpty()
                        || m_videoService->currentSource() == m_mediaPath)) {
                    showVideoFallback(message);
                }
            });

    m_transitionOverlay = new QLabel(this);
    m_transitionOverlay->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_transitionOverlay->setScaledContents(true);
    m_transitionOverlay->setAlignment(Qt::AlignCenter);
    m_transitionOverlay->setGeometry(rect());
    m_transitionOverlay->hide();
    m_transitionOpacity = new QGraphicsOpacityEffect(m_transitionOverlay);
    m_transitionOpacity->setOpacity(0.0);
    m_transitionOverlay->setGraphicsEffect(m_transitionOpacity);
    m_transitionAnimation = new QPropertyAnimation(
        m_transitionOpacity, "opacity", this);
    m_transitionAnimation->setDuration(450);
    m_transitionAnimation->setStartValue(1.0);
    m_transitionAnimation->setEndValue(0.0);
    m_transitionAnimation->setEasingCurve(QEasingCurve::InOutCubic);
    connect(m_transitionAnimation, &QPropertyAnimation::finished, this,
            &FullscreenBackground::clearTransitionOverlay);

    QDBusConnection::systemBus().connect(
        QStringLiteral("org.freedesktop.login1"),
        QStringLiteral("/org/freedesktop/login1"),
        QStringLiteral("org.freedesktop.login1.Manager"),
        QStringLiteral("PrepareForSleep"), this,
        SLOT(onPrepareForSleep(bool)));

    // Refer to gxde-dock
    m_screenGeometryRefreshTimer->setSingleShot(true);
    connect(m_screenGeometryRefreshTimer, &QTimer::timeout, this, [this] {
        refreshForCurrentSize();
        repaint();
    });

    m_x11GeometryPollTimer->setInterval(250);
    connect(m_x11GeometryPollTimer, &QTimer::timeout,
            this, &FullscreenBackground::applyScreenGeometry);

    connect(gxde::lock::LockWallpaperSettings::Instance(),
            &gxde::lock::LockWallpaperSettings::DisplayMethodChanged,
            this, [this] {
        refreshForCurrentSize();
        updateVideoDisplayLayout();
        update();
    });

    // Span geometry depends on every output, not just the one this frame
    // covers. Recompute when any output is added, removed or rearranged.
    auto watchScreen = [this](QScreen* screen) {
        if (!screen) return;
        connect(screen, &QScreen::geometryChanged, this,
                &FullscreenBackground::refreshForCurrentSize,
                Qt::UniqueConnection);
    };
    for (QScreen* screen : QGuiApplication::screens())
        watchScreen(screen);
    connect(qApp, &QGuiApplication::screenAdded, this,
            [this, watchScreen](QScreen* screen) {
        watchScreen(screen);
        refreshForCurrentSize();
    });
    connect(qApp, &QGuiApplication::screenRemoved, this,
            [this](QScreen*) { refreshForCurrentSize(); });
}

FullscreenBackground::~FullscreenBackground()
{
    if (m_videoService)
        m_videoService->unregisterViewer(this);
}

void FullscreenBackground::onPrepareForSleep(bool enteringSleep)
{
    if (enteringSleep) {
        m_videoSuspended = true;
        if (m_mediaIsVideo) {
            const QImage frame = m_videoWidget->snapshot();
            if (!frame.isNull()) m_resumeVideoFrame = frame;
            stopVideoPlayback();
        }
        return;
    }
    m_videoSuspended = false;
    if (m_mediaIsVideo && isVisible() && !m_mediaPath.isEmpty()) {
        startVideoWithSnapshot(m_mediaPath,
            QPixmap::fromImage(m_resumeVideoFrame));
    }
}

bool FullscreenBackground::contentVisible() const
{
    return m_content && m_content->isVisible();
}

void FullscreenBackground::updateBackground(const QPixmap &background)
{
    QPixmap videoSnapshot;
    if (m_mediaIsVideo) {
        videoSnapshot = currentBackgroundSnapshot();
        stopVideoPlayback();
        if (m_videoService)
            m_videoService->setViewerSource(this, QString());
        m_mediaIsVideo = false;
        m_mediaPath.clear();
        m_waitingForVideo = false;
    }

    m_fadeOutAni->stop();
    m_fakeBackground = videoSnapshot.isNull() ? m_background : QPixmap();
    m_background = background;

    m_backgroundCache = pixmapHandle(m_background);
    m_fakeBackgroundCache = pixmapHandle(m_fakeBackground);
    updateFocusBackground();

    if (!videoSnapshot.isNull()) {
        showTransitionOverlay(videoSnapshot, true);
    } else {
        clearTransitionOverlay();
        m_fadeOutAni->start();
    }
}

void FullscreenBackground::updateBackground(const QString &file)
{
    const QUrl url(file);
    const QString local = url.isLocalFile() ? url.path() : file;
    if (LockAppearance::isVideoWallpaper(local))
        return updateVideoBackground(local);
    if (url.isLocalFile())
        return updateBackground(url.path());

    if (QFile::exists(file)) {
        m_bgPath = file;
    }
    else {
        m_bgPath = "/usr/share/wallpapers/deepin/desktop.jpg";
        if (!QFile::exists(m_bgPath)) {
            m_bgPath = "/usr/share/backgrounds/default_background.jpg";
        }
    }

    Q_ASSERT(QFileInfo(m_bgPath).isFile());

    QImageReader reader(m_bgPath);
    updateBackground(QPixmap::fromImageReader(&reader));
}

QPixmap FullscreenBackground::currentBackgroundSnapshot() const
{
    if (m_mediaIsVideo && m_videoWidget && m_videoWidget->isVisible()) {
        const QImage frame = m_videoWidget->snapshot();
        if (!frame.isNull()) return QPixmap::fromImage(frame);
    }
    if (!m_backgroundCache.isNull()) return m_backgroundCache;
    return m_background;
}

void FullscreenBackground::stopVideoPlayback()
{
    m_waitingForVideo = false;
    if (m_videoService)
        m_videoService->setViewerActive(this, false);
    if (m_videoWidget)
        m_videoWidget->hide();
}

void FullscreenBackground::updateVideoDisplayLayout()
{
    if (!m_videoWidget) return;
    const QRect screenRect = m_screen ? m_screen->geometry() : geometry();
    const QRect unionRect = unionScreenRect();
    m_videoWidget->setDisplayLayout(currentDisplayMethod(), screenRect,
                                    unionRect);
}

void FullscreenBackground::showTransitionOverlay(
    const QPixmap &pixmap, bool animate)
{
    if (pixmap.isNull() || !m_transitionOverlay) return;

    m_transitionAnimation->stop();
    m_transitionOpacity->setOpacity(1.0);
    m_transitionOverlay->setPixmap(pixmap);
    m_transitionOverlay->setGeometry(rect());
    m_transitionOverlay->show();
    m_transitionOverlay->raise();
    if (m_content) m_content->raise();
    if (animate) fadeTransitionOverlay();
}

void FullscreenBackground::fadeTransitionOverlay()
{
    if (!m_transitionOverlay || !m_transitionOverlay->isVisible()) return;
    m_transitionAnimation->stop();
    m_transitionOpacity->setOpacity(1.0);
    m_transitionAnimation->start();
}

void FullscreenBackground::clearTransitionOverlay()
{
    if (!m_transitionOverlay) return;
    m_transitionOverlay->hide();
    m_transitionOverlay->clear();
    m_transitionOpacity->setOpacity(0.0);
}

void FullscreenBackground::startVideoWithSnapshot(
    const QString &path, const QPixmap &snapshot)
{
    if (path.isEmpty()) return;

    if (!isVisible() || m_videoSuspended) {
        if (!snapshot.isNull()) m_resumeVideoFrame = snapshot.toImage();
        return;
    }

    if (!snapshot.isNull())
        showTransitionOverlay(snapshot, false);
    else
        clearTransitionOverlay();

    m_videoWidget->setGeometry(rect());
    m_videoWidget->hide();
    updateVideoDisplayLayout();
    m_waitingForVideo = true;
    m_videoWidget->setSource(path);
    m_videoService->setViewerSource(this, path);
    m_videoService->setViewerActive(this, true);
}

void FullscreenBackground::updateVideoBackground(const QString &file)
{
    if (m_mediaIsVideo && m_mediaPath == file) {
        if (isVisible() && !m_videoSuspended
            && (!m_videoWidget->isVisible()
                || m_videoService->currentSource() != file)) {
            startVideoWithSnapshot(file,
                QPixmap::fromImage(m_resumeVideoFrame));
        }
        return;
    }

    const QPixmap transition = currentBackgroundSnapshot();
    stopVideoPlayback();
    m_fadeOutAni->stop();
    m_fakeBackground = QPixmap();
    m_mediaIsVideo = true;
    m_mediaPath = file;
    m_bgPath = file;
    m_focusBackground->hide();
    startVideoWithSnapshot(file, transition);
}

void FullscreenBackground::onVideoFirstFrame()
{
    if (!m_mediaIsVideo || !m_waitingForVideo || !isVisible())
        return;
    m_waitingForVideo = false;
    m_videoWidget->setGeometry(rect());
    m_videoWidget->show();
    m_videoWidget->lower();
    if (m_transitionOverlay && m_transitionOverlay->isVisible()) {
        m_transitionOverlay->raise();
        fadeTransitionOverlay();
    }
    if (m_content) m_content->raise();
    update();
}

QPixmap FullscreenBackground::videoFallbackPixmap() const
{
    QString path = LockAppearance::lockWallpaperGreeterImage(getuid());
    if (LockAppearance::wallpaperKind(path)
            != LockAppearance::WallpaperKind::Image) {
        path = LockAppearance::wallpaper();
    }
    if (LockAppearance::wallpaperKind(path)
            != LockAppearance::WallpaperKind::Image) {
        path = LockAppearance::gxdeDefaultWallpaper();
    }
    QImageReader reader(path);
    reader.setAutoTransform(true);
    const QImage image = reader.read();
    if (!image.isNull()) return QPixmap::fromImage(image);
    return QPixmap();
}

void FullscreenBackground::showVideoFallback(const QString &reason)
{
    if (!m_mediaIsVideo) return;
    qWarning() << "(Lock) video wallpaper failed, using static fallback:"
               << reason;

    const QPixmap snapshot = currentBackgroundSnapshot();
    stopVideoPlayback();
    if (m_videoService)
        m_videoService->setViewerSource(this, QString());
    m_mediaIsVideo = false;
    m_mediaPath.clear();
    m_waitingForVideo = false;
    m_fadeOutAni->stop();
    m_fakeBackground = QPixmap();
    m_background = videoFallbackPixmap();
    m_backgroundCache = pixmapHandle(m_background);
    m_focusBackground->hide();
    updateFocusBackground();
    if (!snapshot.isNull())
        showTransitionOverlay(snapshot, true);
    else
        update();
}

void FullscreenBackground::setScreen(QScreen *screen)
{
    // Wayland compositors place fullscreen surfaces by their associated output,
    // not by the X11-style global position of the widget. Bind the native
    // window before laying it out so its initial DPR belongs to this output.
    if (screen && !isX11Platform()) {
        winId();
        if (QWindow *window = windowHandle()) {
            if (window->screen() != screen)
                window->setScreen(screen);
        }
    }

    updateScreen(screen);
}

void FullscreenBackground::setContentVisible(bool contentVisible)
{
    if (this->contentVisible() == contentVisible)
        return;

    if (!m_content)
        return;

    if (!isVisible() && !contentVisible)
        return;

    m_content->setVisible(contentVisible);

    emit contentVisibleChanged(contentVisible);
}

void FullscreenBackground::setBackgroundFocused(bool focused)
{
    if (m_backgroundFocused == focused
        && m_focusAnimation->state() == QAbstractAnimation::Running) {
        return;
    }

    m_backgroundFocused = focused;

#ifdef DISABLE_ANIMATIONS
    setBackgroundFocusedImmediately(focused);
#else
    const qreal target = focused ? 1.0 : 0.0;
    if (qFuzzyCompare(m_focusProgress + 1.0, target + 1.0)) {
        setBackgroundFocusProgress(target);
        return;
    }

    m_focusAnimation->stop();
    m_focusAnimation->setDuration(qMax(1, qRound(
        kBackgroundFocusDuration * std::abs(target - m_focusProgress))));
    m_focusAnimation->setStartValue(m_focusProgress);
    m_focusAnimation->setEndValue(target);
    m_focusBackground->show();
    m_focusBackground->lower();
    m_focusAnimation->start();
#endif
}

void FullscreenBackground::setBackgroundFocusedImmediately(bool focused)
{
    m_backgroundFocused = focused;
    m_focusAnimation->stop();
    setBackgroundFocusProgress(focused ? 1.0 : 0.0);
}

void FullscreenBackground::setContent(QWidget * const w)
{
    Q_ASSERT(m_content.isNull());

    m_content = w;
    m_content->setParent(this);
    m_content->raise();
    m_content->move(0, 0);
}

void FullscreenBackground::paintEvent(QPaintEvent *e)
{
    QWidget::paintEvent(e);

    QPainter painter(this);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    const float current_ani_value = m_fadeOutAni->currentValue().toFloat();

    // 绘制纯黑背景，避免出现壁纸设置错误导致控件与白色背景融为一体的问题
    painter.fillRect(rect(), QColor(0, 0, 0));

    if (!m_background.isNull())
        painter.drawPixmap(rect(), m_backgroundCache);

    if (!m_fakeBackground.isNull()) {
        // draw background
        painter.setOpacity(current_ani_value);
        painter.drawPixmap(rect(), m_fakeBackgroundCache);
        painter.setOpacity(1);
    }
}

void FullscreenBackground::enterEvent(QEnterEvent *event)
{
    m_content->show();
    emit contentVisibleChanged(true);

    return QWidget::enterEvent(event);
}

void FullscreenBackground::changeEvent(QEvent *event)
{
    // The password box follows the pointer. On Wayland the compositor also
    // decides which lock surface gets the keyboard, and after outputs come
    // and go that may be one the pointer never entered; typing there would
    // go nowhere. Bring the box to whichever frame holds the keyboard.
    if (event->type() == QEvent::ActivationChange && isActiveWindow()
            && !isX11Platform() && m_content && !m_content->isVisible()) {
        m_content->show();
        emit contentVisibleChanged(true);
    }

    QWidget::changeEvent(event);
}

void FullscreenBackground::leaveEvent(QEvent *event)
{
    return QWidget::leaveEvent(event);
}

void FullscreenBackground::resizeEvent(QResizeEvent *event)
{
    refreshForCurrentSize();
    m_screenGeometryRefreshTimer->start();

    return QWidget::resizeEvent(event);
}

void FullscreenBackground::showEvent(QShowEvent *event)
{
    if (QWindow *w = windowHandle()) {
        connect(w, &QWindow::screenChanged, this, &FullscreenBackground::updateScreen, Qt::UniqueConnection);

        if (m_screen) {
            if (w->screen() != m_screen) {
                w->setScreen(m_screen);
            }

            // 更新窗口位置和大小
            updateGeometry();
        } else {
            updateScreen(w->screen());
        }
    }

    if (isX11Platform())
        m_x11GeometryPollTimer->start();

    if (m_mediaIsVideo && !m_videoSuspended && !m_mediaPath.isEmpty()
            && (!m_videoWidget->isVisible()
                || m_videoService->currentSource() != m_mediaPath)) {
        startVideoWithSnapshot(m_mediaPath,
            QPixmap::fromImage(m_resumeVideoFrame));
    }

    return QWidget::showEvent(event);
}

void FullscreenBackground::hideEvent(QHideEvent *event)
{
    m_x11GeometryPollTimer->stop();
    if (m_mediaIsVideo && m_videoWidget) {
        const QImage frame = m_videoWidget->snapshot();
        if (!frame.isNull()) m_resumeVideoFrame = frame;
        stopVideoPlayback();
        clearTransitionOverlay();
    }
    return QWidget::hideEvent(event);
}

const QPixmap FullscreenBackground::pixmapHandle(const QPixmap &pixmap)
{
    const qreal pixelRatio = m_screen
        ? m_screen->devicePixelRatio()
        : devicePixelRatioF();
    const QSize trueSize = (QSizeF(size()) * pixelRatio).toSize();
    QPixmap rendered(trueSize);
    if (rendered.isNull()) return rendered;
    rendered.setDevicePixelRatio(pixelRatio);
    rendered.fill(Qt::black);

    if (pixmap.isNull()) return rendered;
    const int method = currentDisplayMethod();
    QRectF canvas(0, 0, width(), height());
    if (method == 4) {
        const QRect screenRect = m_screen ? m_screen->geometry() : geometry();
        const QRect unionRect = unionScreenRect();
        if (screenRect.isValid() && unionRect.isValid()
                && !unionRect.isEmpty()) {
            canvas = QRectF(QPointF(unionRect.topLeft() - screenRect.topLeft()),
                            unionRect.size());
        }
    }

    const qreal sourceDpr = pixmap.devicePixelRatio() > 0
        ? pixmap.devicePixelRatio() : 1.0;
    const QSizeF sourceSize(pixmap.width() / sourceDpr,
                            pixmap.height() / sourceDpr);
    const QRectF target = wallpaperTargetRect(canvas, sourceSize, method);

    QPainter painter(&rendered);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.setClipRect(rect());
    painter.drawPixmap(target, pixmap, QRectF(pixmap.rect()));

    // Preserve the target output's native pixel density while painting in logical coordinates.
    return rendered;
}

void FullscreenBackground::setBackgroundFocusProgress(qreal progress)
{
    m_focusProgress = qBound(0.0, progress, 1.0);
    m_focusBlurEffect->setBlurRadius(
        kBackgroundFocusBlurRadius * m_focusProgress);
    updateFocusBackground();
}

void FullscreenBackground::updateFocusBackground()
{
    if (m_mediaIsVideo || m_backgroundCache.isNull()
            || qFuzzyIsNull(m_focusProgress)) {
        m_focusBackground->hide();
        return;
    }

    m_focusBackground->setPixmap(m_backgroundCache);

    const qreal scale = 1.0 + kBackgroundFocusZoom * m_focusProgress;
    const QSize focusSize = (QSizeF(size()) * scale).toSize();
    m_focusBackground->setGeometry(
        (width() - focusSize.width()) / 2,
        (height() - focusSize.height()) / 2,
        focusSize.width(),
        focusSize.height());
    m_focusBackground->show();
    m_focusBackground->lower();
}

void FullscreenBackground::refreshForCurrentSize()
{
    if (m_content)
        m_content->resize(size());
    m_backgroundCache = pixmapHandle(m_background);
    m_fakeBackgroundCache = pixmapHandle(m_fakeBackground);
    if (m_videoWidget) {
        m_videoWidget->setGeometry(rect());
        updateVideoDisplayLayout();
        if (m_mediaIsVideo && m_videoWidget->isVisible())
            m_videoWidget->lower();
    }
    if (m_transitionOverlay)
        m_transitionOverlay->setGeometry(rect());
    updateFocusBackground();
    update();
}

void FullscreenBackground::updateScreen(QScreen *screen)
{
    if (screen == m_screen)
        return;

    if (m_screen) {
        disconnect(m_screen, &QScreen::geometryChanged, this, &FullscreenBackground::updateGeometry);
        disconnect(m_screen, &QScreen::logicalDotsPerInchChanged, this, &FullscreenBackground::updateGeometry);
        disconnect(m_screen, &QScreen::physicalDotsPerInchChanged, this, &FullscreenBackground::updateGeometry);
    }

    if (screen) {
        connect(screen, &QScreen::geometryChanged, this, &FullscreenBackground::updateGeometry);
        connect(screen, &QScreen::logicalDotsPerInchChanged, this, &FullscreenBackground::updateGeometry);
        connect(screen, &QScreen::physicalDotsPerInchChanged, this, &FullscreenBackground::updateGeometry);
    }

    m_screen = screen;

    if (m_screen)
        updateGeometry();
}

void FullscreenBackground::updateGeometry()
{
    if (!m_screen)
        return;

    applyScreenGeometry();
    refreshForCurrentSize();
}

void FullscreenBackground::applyScreenGeometry()
{
    if (!m_screen)
        return;

    if (isX11Platform()) {
        const QRect nativeGeometry = x11OutputGeometry(m_screen);
        const QRect targetGeometry = nativeGeometry.isEmpty()
            ? m_screen->geometry() : nativeGeometry;
        if (geometry() != targetGeometry)
            setGeometry(targetGeometry);
    } else if (!isVisible()) {
        // Once mapped, the Wayland compositor's configure/Resize size is
        // authoritative. QScreen may still contain the previous VM mode.
        resize(m_screen->geometry().size());
    }
}
