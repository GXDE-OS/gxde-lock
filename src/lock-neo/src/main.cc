/*
 * Copyright (C) 2026 CharOfString <root@charofstring.cc>
 *
 * This program is free software: you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the Free
 * Software Foundation, version 3.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 * FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License for
 * more details.
 *
 * You should have received a copy of the GNU General Public License along with
 * this program. If not, see <https://www.gnu.org/licenses/>.
 */

#include <QCommandLineParser>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusInterface>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHash>
#include <QLocale>
#include <QLockFile>
#include <QMargins>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQuickWindow>
#include <QScreen>
#include <QStandardPaths>
#include <QTimer>
#include <QVariantMap>
#include <QWindow>

#include <LayerShellQt/Shell>
#include <LayerShellQt/Window>
#include <QtGui/qguiapplication_platform.h>
#include <wayland-client.h>

#include <algorithm>
#include <functional>
#include <memory>
#include <unistd.h>

#include "LockCursor.h"
#include "LockScale.h"
#include "LockTranslations.h"
#include "dbuslockagent.h"
#include "dbuslockfrontservice.h"
#include "freedesktopscreensaver.h"
#include "lockbackend.h"
#include "lockshortcutmanager.h"
#include "lockstyle.h"
#include "lockstylemanager.h"
#include "lockworker.h"
#include "sessionbasemodel.h"
#include "userinfo.h"
#include "waylandsessionlock.h"
#ifndef LOCK_QML_TYPE_AUTOREGISTER
#include <qqml.h>
#include "lockvideoitem.h"
#endif

// Keep Xlib last: its None/True macros collide with Qt headers.
#include <X11/Xlib.h>

namespace {

const QString kGxdeLockService =
    QStringLiteral("top.gxde.Lock");
const QString kGxdeLockPath =
    QStringLiteral("/top/gxde/Lock");
const QString kGxdeLockInterface =
    QStringLiteral("top.gxde.Lock");
const QString kDeepinLockService =
    QStringLiteral("com.deepin.dde.lockFront");
const QString kDeepinLockPath =
    QStringLiteral("/com/deepin/dde/lockFront");
const QString kDeepinLockInterface =
    QStringLiteral("com.deepin.dde.lockFront");

// EX_TEMPFAIL. A daemon locker that cannot take its instance lock must not
// exit with 0: the guard reads status 0 as "another instance owns the
// session" and stops supervising, which leaves Super+L unregistered.
constexpr int kTemporaryFailure = 75;

bool hasArgument(int argc, char* argv[], const char* value) {
  for (int i = 1; i < argc; ++i) {
    if (QByteArray(argv[i]) == value) return true;
  }
  return false;
}

bool runsOnX11(int argc, char* argv[]) {
  QByteArray platform = qgetenv("QT_QPA_PLATFORM");
  for (int i = 1; platform.isEmpty() && i + 1 < argc; ++i) {
    if (QByteArray(argv[i]) == "-platform") platform = argv[i + 1];
  }
  return platform.startsWith("xcb") ||
         (platform.isEmpty() && !qEnvironmentVariableIsSet("WAYLAND_DISPLAY"));
}

void roundtripWaylandDisplay() {
  auto* native =
      qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>();
  if (!native || !native->display()) return;
  wl_display_roundtrip(native->display());
}

void configureLayerShell(QQuickWindow* window) {
  if (!window) return;
  if (!window->handle()) window->create();

  LayerShellQt::Window* layerWindow = LayerShellQt::Window::get(window);
  if (!layerWindow) return;

  layerWindow->setScreenConfiguration(
      LayerShellQt::Window::ScreenFromQWindow);
  layerWindow->setScope(QStringLiteral("gxde-lock-neo"));
  layerWindow->setLayer(LayerShellQt::Window::LayerOverlay);
  LayerShellQt::Window::Anchors anchors;
  anchors.setFlag(LayerShellQt::Window::AnchorTop);
  anchors.setFlag(LayerShellQt::Window::AnchorBottom);
  anchors.setFlag(LayerShellQt::Window::AnchorLeft);
  anchors.setFlag(LayerShellQt::Window::AnchorRight);
  layerWindow->setAnchors(anchors);
  layerWindow->setExclusiveZone(-1);
  layerWindow->setMargins(QMargins());
  layerWindow->setKeyboardInteractivity(
      LayerShellQt::Window::KeyboardInteractivityExclusive);
  layerWindow->setCloseOnDismissed(false);
}

bool qmlModuleAvailable(const QQmlEngine& engine, const QString& module) {
  const QString relative =
      QString(module).replace(QLatin1Char('.'), QLatin1Char('/'));
  for (const QString& path : engine.importPathList()) {
    if (QFileInfo::exists(QDir(path).filePath(relative +
                                              QStringLiteral("/qmldir")))) {
      return true;
    }
  }
  return false;
}

// Preview worker used by --test-mode. It never touches PAM and accepts any
// password, so the QML frontend can be exercised without locking the session.
class DemoLockWorker : public LockWorker {
 public:
  explicit DemoLockWorker(SessionBaseModel* model) : LockWorker(model) {}

  void authUser(const QString& password) override {
    if (authenticating_) return;

    Q_UNUSED(password)
    authenticating_ = true;
    QTimer::singleShot(450, this, [this] {
      authenticating_ = false;
      emit m_model->authFinished(true);
    });
  }

  void switchToUser(std::shared_ptr<User> user) override {
    Q_UNUSED(user)
  }

  bool IsAuthenticating() const override { return authenticating_; }

 private:
  bool authenticating_ = false;
};

void requestShowFromExistingLocker() {
  QDBusInterface gxdeLock(kGxdeLockService, kGxdeLockPath,
                      kGxdeLockInterface,
                      QDBusConnection::sessionBus());
  if (gxdeLock.isValid()) {
    gxdeLock.asyncCall(QStringLiteral("Show"));
    return;
  }

  QDBusInterface deepin(kDeepinLockService, kDeepinLockPath,
                        kDeepinLockInterface, QDBusConnection::sessionBus());
  if (deepin.isValid()) deepin.asyncCall(QStringLiteral("Show"));
}

}  // namespace

int main(int argc, char* argv[]) {
  const bool testMode = hasArgument(argc, argv, "--test-mode");
  const bool useX11 = runsOnX11(argc, argv);

  if (!testMode && !useX11) {
    LayerShellQt::Shell::useLayerShell();
  }

  qputenv("QT_IM_MODULE", QByteArrayLiteral("qtvirtualkeyboard"));
  qputenv("QT_VIRTUALKEYBOARD_STYLE", QByteArrayLiteral("gxde"));
  // The keyboard is the InputPanel embedded in LockScreen.qml. Without this,
  // focusing the password field makes the plugin open its own top-level panel
  // window, which steals window activation from the lock window; the field
  // then loses focus, the panel closes, the field refocuses... and flickers.
  qputenv("QT_VIRTUALKEYBOARD_DESKTOP_DISABLE", QByteArrayLiteral("1"));
  
  if (!qEnvironmentVariableIsSet("QSG_USE_SIMPLE_ANIMATION_DRIVER")) {
    qputenv("QSG_USE_SIMPLE_ANIMATION_DRIVER", QByteArrayLiteral("1"));
  }

  LockCursor::applyConfiguredTheme();
  if (useX11) {
    LockScale::applyX11ScaleFactors();
  } else {
    LockCursor::enforceWaylandCursorConfig();
    LockScale::applyThemeScale();
  }

  QQuickWindow::setDefaultAlphaBuffer(true);
  QGuiApplication app(argc, argv);
  app.setQuitOnLastWindowClosed(false);
  app.setOrganizationName(QStringLiteral("deepin"));
  app.setApplicationName(QStringLiteral("gxde-lock-neo"));
  app.setApplicationVersion(QStringLiteral("1.0"));

  gxde::lock::InstallTranslations();

  QCommandLineParser parser;
  parser.addHelpOption();
  parser.addVersionOption();
  QCommandLineOption daemonOption(
      QStringList{QStringLiteral("d"), QStringLiteral("daemon")},
      QStringLiteral("start in daemon mode and wait for a lock request"));
  QCommandLineOption switchOption(
      QStringList{QStringLiteral("s"), QStringLiteral("switch")},
      QStringLiteral("show the user list after locking"));
  QCommandLineOption autoEnrollOption(
      QStringLiteral("auto-enroll"),
      QStringLiteral("enroll the lock shortcut (enabled by default)"));
  QCommandLineOption testOption(
      QStringLiteral("test-mode"),
      QStringLiteral("preview the lock screen without authenticating"));
  parser.addOption(daemonOption);
  parser.addOption(switchOption);
  parser.addOption(autoEnrollOption);
  parser.addOption(testOption);
  parser.process(app);

  const bool demo = parser.isSet(testOption);
  const bool runDaemon = parser.isSet(daemonOption) && !demo;
  const bool showUserList = parser.isSet(switchOption);

  // Keep one locker per session. A second invocation just asks the running
  // instance to show itself, matching the classic locker's single-instance
  // behaviour. The preview mode deliberately skips this.
  std::unique_ptr<QLockFile> instanceLock;
  if (!demo) {
    QString runtimeDir =
        QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (runtimeDir.isEmpty()) runtimeDir = QDir::tempPath();
    instanceLock = std::make_unique<QLockFile>(
        QDir(runtimeDir).filePath(QStringLiteral("gxde-lock-neo.lock")));
    if (!instanceLock->tryLock(0)) {
      // A locker that crashed can leave its instance lock behind. Drop the
      // stale file and retry once before assuming another instance is running.
      if (instanceLock->removeStaleLockFile() && instanceLock->tryLock(0)) {
        qInfo() << "Recovered from a stale locker instance lock.";
      } else {
        if (!runDaemon) requestShowFromExistingLocker();
        // A clean exit tells the guard that the session is already covered,
        // and it stops supervising for the rest of the session. Report a
        // temporary failure instead so it keeps trying.
        return runDaemon ? kTemporaryFailure : 0;
      }
    }
  }

  SessionBaseModel model(SessionBaseModel::LockType);
  std::unique_ptr<LockWorker> worker;
  if (demo) {
    worker = std::make_unique<DemoLockWorker>(&model);
  } else {
    worker = std::make_unique<LockWorker>(&model);
    worker->enableSessionIntegration();
  }
  gxde::lock::LockBackend backend(&model, worker.get());

  QObject::connect(&model, &SessionBaseModel::showUserList, &backend,
                   [&backend] { backend.ShowUserList(); });

  // Session D-Bus surface. The QML locker is a drop-in replacement for the
  // classic locker: the same service names and methods are exported so
  // desktop shortcuts, power menus and org.freedesktop.ScreenSaver callers
  // keep working.
  std::unique_ptr<DBusLockAgent> agent;
  std::unique_ptr<DBusLockFrontService> frontService;
  std::unique_ptr<FreedesktopScreenSaver> screenSaver;
  std::unique_ptr<LockShortcutManager> shortcutManager;
  std::unique_ptr<GxdeLockService> displayManagerService;

  if (!demo) {
    QDBusConnection sessionBus = QDBusConnection::sessionBus();

    agent = std::make_unique<DBusLockAgent>();
    agent->setModel(&model);
    frontService = std::make_unique<DBusLockFrontService>(agent.get());
    screenSaver =
        std::make_unique<FreedesktopScreenSaver>(agent.get(), &model);
    shortcutManager = std::make_unique<LockShortcutManager>(&model);
    displayManagerService =
        std::make_unique<GxdeLockService>(shortcutManager.get());

    if (!sessionBus.registerService(kGxdeLockService) ||
        !sessionBus.registerObject(kGxdeLockPath,
                                   shortcutManager.get(),
                                   QDBusConnection::ExportAdaptors)) {
      qWarning() << "Failed to register" << kGxdeLockService
                 << sessionBus.lastError();
      if (!runDaemon) requestShowFromExistingLocker();
      return 1;
    }

    if (sessionBus.registerService(kDeepinLockService)) {
      sessionBus.registerObject(kDeepinLockPath, agent.get(),
                                QDBusConnection::ExportAdaptors);
    } else {
      qInfo() << kDeepinLockService << "is already owned.";
    }

    if (sessionBus.registerService(QStringLiteral("org.freedesktop.ScreenSaver"))) {
      sessionBus.registerObject(QStringLiteral("/org/freedesktop/ScreenSaver"),
                                agent.get(), QDBusConnection::ExportAdaptors);
      sessionBus.registerObject(QStringLiteral("/ScreenSaver"), agent.get(),
                                QDBusConnection::ExportAdaptors);
    }

    QTimer::singleShot(0, shortcutManager.get(),
                       [manager = shortcutManager.get()] {
                         manager->tryEnroll(true);
                       });
  }

  // Runtime style switch: the daemon broadcasts LockScreenStyleChanged after
  // SetLockScreenStyle(). Once the screen is hidden, release the instance lock
  // and our D-Bus names, then exec the configured locker in daemon mode.
  std::unique_ptr<gxde::lock::LockStyleManager> styleManager;
  if (!demo) {
    gxde::lock::LockStylePaths stylePaths =
        gxde::lock::LockStyleResolver::DefaultPaths();
    stylePaths.configFile =
        qEnvironmentVariable("GXDE_LOCK_CONF", stylePaths.configFile);
    stylePaths.omgConfig =
        qEnvironmentVariable("GXDE_LOCK_OMG_CONF", stylePaths.omgConfig);
    styleManager = std::make_unique<gxde::lock::LockStyleManager>(
        &model, gxde::lock::LockStyle::kModern, stylePaths);
    QObject::connect(displayManagerService.get(),
                     &GxdeLockService::LockScreenStyleChanged,
                     styleManager.get(),
                     &gxde::lock::LockStyleManager::Refresh);
    QObject::connect(
        styleManager.get(), &gxde::lock::LockStyleManager::HandoffRequested,
        &app,
        [&instanceLock](const QString& executable) {
          qInfo() << "Lock screen style changed; handing off to" << executable;
          QDBusConnection sessionBus = QDBusConnection::sessionBus();
          const QStringList names{
              kGxdeLockService,
              kDeepinLockService,
              QStringLiteral("org.freedesktop.ScreenSaver"),
          };
          for (const QString& name : names) sessionBus.unregisterService(name);
          if (instanceLock) instanceLock->unlock();

          gxde::lock::ExecLockScreen(executable,
                                     {QByteArrayLiteral("--daemon")});

          // exec failed: take everything back and keep running.
          if (instanceLock) instanceLock->tryLock(0);
          for (const QString& name : names) sessionBus.registerService(name);
        },
        Qt::QueuedConnection);
  }

  // Wayland's ext-session-lock-v1 is preferred. If the compositor does not
  // advertise it, configureLayerShell() provides the same full-screen,
  // keyboard-exclusive fallback the classic locker uses.
  std::unique_ptr<WaylandSessionLockIntegration> sessionLockIntegration;
  if (!useX11 && !demo) {
    sessionLockIntegration =
        std::make_unique<WaylandSessionLockIntegration>(&app);
    sessionLockIntegration->initialize(nullptr);
    roundtripWaylandDisplay();

    if (sessionLockIntegration->isAvailable()) {
      qInfo() << "(Lock) Protocol: Using ext-session-lock-v1.";
      QObject::connect(sessionLockIntegration.get(),
                       &WaylandSessionLockIntegration::locked, &app, [] {
                         qInfo() << "(Lock) Status: Wayland session is locked.";
                       });
      QObject::connect(sessionLockIntegration.get(),
                       &WaylandSessionLockIntegration::finished, &model,
                       [&model] {
                         qWarning() << "(Lock) Status: Wayland session lock was"
                                       " finished by the compositor.";
                         model.setIsShow(false);
                       });
    } else {
      qWarning() << "(Lock) Warning: ext-session-lock-v1 is unavailable;"
                    " using the LayerShell fallback.";
    }
  }

  // CMake's qt_add_qml_module registers QML_ELEMENT types automatically.
  // The lightweight Bazel QML rule does not run qmltyperegistrar, so register
  // this C++ presentation type explicitly there.
#ifndef LOCK_QML_TYPE_AUTOREGISTER
  qmlRegisterType<LockVideoItem>("Lock", 1, 0, "LockVideoItem");
#endif
  QQmlApplicationEngine engine;
  QQmlComponent component(&engine);
  component.loadFromModule(QStringLiteral("Lock"),
                           QStringLiteral("LockWindow"));
  if (component.isError()) {
    qWarning() << "Failed to load the QML lock screen:"
               << component.errors();
    return 1;
  }

  const bool virtualKeyboardAvailable =
      backend.VirtualKeyboardAvailable() &&
      qmlModuleAvailable(engine, QStringLiteral("QtQuick.VirtualKeyboard"));

  QHash<QScreen*, QQuickWindow*> windows;
  QQuickWindow* primaryWindow = nullptr;
  std::function<void(QQuickWindow*)> grabKeyboard;

  constexpr int kUnlockFadeTimeoutMs = 1000;
  bool unlockPending = false;
  qsizetype pendingUnlockFades = 0;
  QTimer unlockFadeTimer;
  unlockFadeTimer.setSingleShot(true);
  unlockFadeTimer.setInterval(kUnlockFadeTimeoutMs);

  grabKeyboard = [&](QQuickWindow* window) {
    if (!window || demo || !useX11) return;

    auto* native =
        qGuiApp->nativeInterface<QNativeInterface::QX11Application>();
    if (!native || !native->display()) return;

    const int result = XGrabKeyboard(
        native->display(), static_cast<Window>(window->winId()), True,
        GrabModeAsync, GrabModeAsync, CurrentTime);
    static int failures = 0;
    if (result == 0) {
      failures = 0;
      return;
    }
    if (++failures >= 15) {
      qWarning() << "Failed to grab the keyboard for the lock screen.";
      failures = 0;
      return;
    }
    QTimer::singleShot(100, window, [&grabKeyboard, window] {
      grabKeyboard(window);
    });
  };

  auto releaseKeyboard = [&] {
    if (demo || !useX11) return;
    auto* native =
        qGuiApp->nativeInterface<QNativeInterface::QX11Application>();
    if (native && native->display()) {
      XUngrabKeyboard(native->display(), CurrentTime);
    }
  };

  // Exactly one window carries the password prompt. Screens come and go while
  // locked (monitors that drop off the bus in deep sleep, docks, KVMs), and
  // the primary output can change underneath us; a stale per-window flag
  // would leave every window without a prompt and the user locked out.
  // Re-derive the owner whenever the screen set, the primary or the focus
  // changes.
  auto ownsWindow = [&windows](QWindow* window) {
    for (QQuickWindow* candidate : std::as_const(windows)) {
      if (candidate == window) return true;
    }
    return false;
  };

  auto syncPrimaryWindow = [&] {
    QQuickWindow* next = nullptr;
    if (!useX11 && !demo) {
      // Wayland has no primary output and the compositor, not us, decides
      // which lock surface receives the keyboard; secondary windows ignore
      // keys. Put the prompt where typing goes, and keep it where it is
      // while no window has focus.
      QWindow* focused = QGuiApplication::focusWindow();
      if (ownsWindow(focused)) {
        next = static_cast<QQuickWindow*>(focused);
      } else if (ownsWindow(primaryWindow)) {
        next = primaryWindow;
      }
    }
    if (!next) next = windows.value(QGuiApplication::primaryScreen());
    if (!next && !windows.isEmpty()) {
      next = windows.value(QGuiApplication::screens().value(0));
      if (!next) next = windows.cbegin().value();
    }

    const bool changed = next != primaryWindow;
    primaryWindow = next;
    for (QQuickWindow* window : std::as_const(windows)) {
      window->setProperty("primaryScreen", window == primaryWindow);
    }

    if (!changed || !primaryWindow || demo || !model.isShow()) return;
    if (useX11) {
      releaseKeyboard();
      grabKeyboard(primaryWindow);
    }
    QTimer::singleShot(0, primaryWindow, [window = primaryWindow] {
      window->requestActivate();
    });
  };

  auto destroyWindow = [&](QScreen* screen) {
    QQuickWindow* window = windows.take(screen);
    if (!window) return;
    if (window == primaryWindow) primaryWindow = nullptr;
    delete window;
    syncPrimaryWindow();
  };

  auto screenUnionGeometry = [] {
    QRect united;
    for (QScreen* screen : QGuiApplication::screens()) {
      if (!screen) continue;
      const QRect geometry = screen->geometry();
      united = united.isNull() ? geometry : united.united(geometry);
    }
    return united;
  };
  auto syncScreenRects = [&windows, &screenUnionGeometry] {
    const QRect unionRect = screenUnionGeometry();
    for (auto it = windows.cbegin(); it != windows.cend(); ++it) {
      if (!it.key() || !it.value()) continue;
      it.value()->setProperty("screenGeometry",
                              QVariant::fromValue(it.key()->geometry()));
      it.value()->setProperty("unionGeometry",
                              QVariant::fromValue(unionRect));
    }
  };

  auto destroyAll = [&] {
    const QList<QQuickWindow*> oldWindows = windows.values();
    windows.clear();
    primaryWindow = nullptr;
    for (QQuickWindow* window : oldWindows) delete window;
  };

  auto createWindow = [&](QScreen* screen) -> QQuickWindow* {
    if (!screen) return nullptr;
    if (QQuickWindow* existing = windows.value(screen)) return existing;

    QVariantMap properties;
    properties.insert(QStringLiteral("backend"),
                      QVariant::fromValue(&backend));
    properties.insert(QStringLiteral("primaryScreen"),
                      screen == QGuiApplication::primaryScreen());
    properties.insert(QStringLiteral("virtualKeyboardAvailable"),
                      virtualKeyboardAvailable);
    properties.insert(QStringLiteral("testMode"), demo);
    properties.insert(QStringLiteral("x11Overlay"), !demo && useX11);
    properties.insert(QStringLiteral("screenGeometry"),
                      QVariant::fromValue(screen->geometry()));
    properties.insert(QStringLiteral("unionGeometry"),
                      QVariant::fromValue(screenUnionGeometry()));

    QObject* object = component.createWithInitialProperties(properties);
    auto* window = qobject_cast<QQuickWindow*>(object);
    if (!window) {
      qWarning() << "Failed to create a QML lock window:" << component.errors();
      delete object;
      return nullptr;
    }

    window->setScreen(screen);

    // Qt binds a top-level window to whichever screen contains its position,
    // overriding setScreen(), and LockWindow.qml starts every window at 0,0.
    // Pin each window to its own output: on X11 the other outputs would stay
    // uncovered, on Wayland their windows would collapse onto one output and
    // the rest would get no lock surface (black, and unusable once the
    // compositor hands them the keyboard). On Wayland only the position is
    // ours; the lock surface's configure owns the size.
    if (!demo) {
      auto pin = [window, screen, useX11] {
        if (useX11) {
          window->setGeometry(screen->geometry());
        } else {
          window->setPosition(screen->geometry().topLeft());
        }
      };
      pin();
      QObject::connect(screen, &QScreen::geometryChanged, window, pin);
    }

    if (!demo && !useX11) {
      const bool usingSessionLock =
          sessionLockIntegration &&
          sessionLockIntegration->isAvailable() &&
          sessionLockIntegration->installOnWindow(window, screen);
      if (!usingSessionLock) configureLayerShell(window);
    }

    if (!demo && useX11) {
      QObject::connect(
          window, &QWindow::visibleChanged, &app,
          [&grabKeyboard, &primaryWindow, window](bool visible) {
            if (visible && window == primaryWindow) grabKeyboard(window);
          });
    }

    QObject::connect(
        &backend, &gxde::lock::LockBackend::Authenticated, window,
        [window] { QMetaObject::invokeMethod(window, "handleAuthenticated"); });
    QObject::connect(
        &backend, &gxde::lock::LockBackend::AuthenticationFailed, window,
        [window](const QString& message) {
          QMetaObject::invokeMethod(
              window, "handleAuthenticationFailed",
              Q_ARG(QVariant, QVariant::fromValue(message)));
        });
    QObject::connect(
        &backend, &gxde::lock::LockBackend::PowerActionStarted, window,
        [window](const QString& action) {
          QMetaObject::invokeMethod(
              window, "handlePowerActionStarted",
              Q_ARG(QVariant, QVariant::fromValue(action)));
        });
    QObject::connect(
        &backend, &gxde::lock::LockBackend::ShowUserListRequested, window,
        [window] { QMetaObject::invokeMethod(window, "handleShowUserList"); });

    windows.insert(screen, window);
    QObject::connect(screen, &QScreen::geometryChanged, &app,
                     [&syncScreenRects] { syncScreenRects(); });
    window->setProperty("shown", model.isShow());
    syncScreenRects();
    syncPrimaryWindow();
    return window;
  };

  auto createAll = [&] {
    if (demo) {
      createWindow(QGuiApplication::primaryScreen());
      return;
    }
    QList<QScreen*> screens = QGuiApplication::screens();
    std::stable_sort(screens.begin(), screens.end(),
                     [](QScreen* left, QScreen* right) {
                       const bool leftPrimary =
                           left == QGuiApplication::primaryScreen();
                       const bool rightPrimary =
                           right == QGuiApplication::primaryScreen();
                       return leftPrimary && !rightPrimary;
                     });
    for (QScreen* screen : screens) createWindow(screen);
  };

  QObject::connect(&app, &QGuiApplication::screenAdded, &app,
                   [&createWindow, &syncScreenRects, demo](QScreen* screen) {
                     if (!demo) createWindow(screen);
                     syncScreenRects();
                   });
  QObject::connect(&app, &QGuiApplication::screenRemoved, &app,
                   [&destroyWindow, &syncScreenRects](QScreen* screen) {
                     destroyWindow(screen);
                     syncScreenRects();
                   });
  QObject::connect(&app, &QGuiApplication::primaryScreenChanged, &app,
                   [&syncPrimaryWindow](QScreen*) { syncPrimaryWindow(); });
  if (!useX11 && !demo) {
    QObject::connect(&app, &QGuiApplication::focusWindowChanged, &app,
                     [&syncPrimaryWindow](QWindow*) { syncPrimaryWindow(); });
  }

  QObject::connect(&model, &SessionBaseModel::visibleChanged, &app,
                   [&](bool visible) {
                     for (QQuickWindow* window : windows) {
                       window->setProperty("shown", visible);
                     }
                     if (!visible) releaseKeyboard();
                     if (!demo && visible && primaryWindow) {
                       QTimer::singleShot(0, primaryWindow, [primaryWindow] {
                         primaryWindow->requestActivate();
                       });
                     }
                   });

  auto finishUnlock = [&] {
    if (!unlockPending) return;
    unlockPending = false;
    pendingUnlockFades = 0;
    unlockFadeTimer.stop();
    if (sessionLockIntegration && sessionLockIntegration->isAvailable()) {
      sessionLockIntegration->unlock();
    } else {
      model.setIsShow(false);
    }
  };

  QObject::connect(&unlockFadeTimer, &QTimer::timeout, &app, [&] {
    qWarning() << "(Lock) Unlock fade-out timed out; unlocking now.";
    finishUnlock();
  });

  QObject::connect(&backend, &gxde::lock::LockBackend::UnlockFadeFinished,
                   &app, [&] {
                     if (unlockPending && --pendingUnlockFades <= 0) {
                       finishUnlock();
                     }
                   });

  QObject::connect(&backend, &gxde::lock::LockBackend::Authenticated, &app,
                   [&] {
                     if (demo || unlockPending) return;
                     unlockPending = true;
                     pendingUnlockFades = windows.size();
                     if (pendingUnlockFades == 0) {
                       finishUnlock();
                       return;
                     }
                     unlockFadeTimer.start();
                   });

  // ext-session-lock roles are tied to their wl_surface for life, so a daemon
  // cannot reasonably reuse the windows for the next lock. Rebuilding them in
  // the same process is not safe either: deleting a QQuickWindow that is still
  // being composited races Qt's render thread, which then commits a final
  // frame on the wl_surface Qt has just destroyed. The compositor answers with
  // a fatal "invalid object" / bad viewport error, the locker dies, and after
  // three such crashes gxde-lock-guard gives up and Super+L stops working.
  //
  // Restarting the daemon with exec() sidesteps both problems: the next lock
  // runs on a fresh Wayland connection and window tree, and the guard keeps
  // the same child process alive across the restart.
  auto restartDaemon = [&] {
    if (demo || !runDaemon) return;

    qInfo() << "Lock cycle finished; restarting the locker daemon.";
    if (worker) worker->markUnlocked();
    QDBusConnection sessionBus = QDBusConnection::sessionBus();
    const QStringList names{
        kGxdeLockService,
        kDeepinLockService,
        QStringLiteral("org.freedesktop.ScreenSaver"),
    };
    for (const QString& name : names) sessionBus.unregisterService(name);
    if (instanceLock) instanceLock->unlock();

    // Make sure the bus has released our names before the new process tries
    // to claim them again; otherwise it fails to register and exits.
    if (QDBusConnectionInterface* busInterface = sessionBus.interface()) {
      busInterface->isServiceRegistered(kGxdeLockService);
    }

    // The compositor must process unlock_and_destroy before the old Wayland
    // connection disappears with exec(); otherwise it may still consider the
    // session locked for this client.
    roundtripWaylandDisplay();

    const QStringList arguments = QCoreApplication::arguments();
    QList<QByteArray> rawArguments;
    rawArguments.reserve(arguments.size());
    for (qsizetype i = 1; i < arguments.size(); ++i) {
      rawArguments << arguments.at(i).toLocal8Bit();
    }
    gxde::lock::ExecLockScreen(QCoreApplication::applicationFilePath(),
                               rawArguments);

    // exec failed: take everything back and keep the current daemon running.
    for (const QString& name : names) sessionBus.registerService(name);
    if (instanceLock) instanceLock->tryLock(0);
  };

  if (sessionLockIntegration) {
    QObject::connect(sessionLockIntegration.get(),
                     &WaylandSessionLockIntegration::unlocked, &app,
                     [&] {
                       restartDaemon();
                       // Only reached when exec() failed: hide the dead lock
                       // surfaces and keep guarding with this process.
                       model.setIsShow(false);
                     },
                     Qt::QueuedConnection);
    QObject::connect(sessionLockIntegration.get(),
                     &WaylandSessionLockIntegration::finished, &app,
                     [&] {
                       restartDaemon();
                       model.setIsShow(false);
                     },
                     Qt::QueuedConnection);
  }

  createAll();

  if (!runDaemon) {
    model.setIsShow(true);
    if (showUserList) emit model.showUserList();
  }

  const int result = app.exec();

  destroyAll();
  return result;
}
