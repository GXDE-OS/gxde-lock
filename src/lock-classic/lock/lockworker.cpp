/*
 * Copyright (C) 2026 CharOfString <markus_verify@126.com>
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
 * ----------------------------------------------------------------------------
 * Basically rewritten, for DDE Daemon is NO LONGER needed. Hence, its auth
 * paths (e.g. DeepinAuthFramework, DBusLockService, etc.) are NO LONGER
 * available, so we reuse SDDM::Auth in "auth-only" mode:
 * gxde-lock-auth-helper runs the gxde-lock PAM stack and exits on success
 * without starting a session. No hand-rolled PAM.
 */
// PATCHS
#include "lockworker.h"
#include "sessionbasemodel.h"
#include "userinfo.h"

#include "AuthRequest.h"
#include "AuthPrompt.h"
#include "LockState.h"
#include "LogindSession.h"

#include <pwd.h>
#include <unistd.h>

#include <QDebug>
#include <QProcess>

#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusPendingCallWatcher>

using namespace Auth;  // deepin Auth namespace (AuthInterface); SDDM::Auth stays qualified

LockWorker::LockWorker(SessionBaseModel* const model, QObject* parent)
        : AuthInterface(model, parent), m_authenticating(false),
          m_auth(new SDDM::Auth(this)),
          m_fingerprint(new gxde::lock::FingerprintUnlock(this)) {
    m_currentUserUid = getuid();

    // Reuse the SDDM authenticator. Forward the helper's password prompt(s) and
    // the final result.
    m_auth->setVerbose(true);
    connect(m_auth, &SDDM::Auth::requestChanged, this,
            &LockWorker::slotRequestChanged);
    connect(m_auth, &SDDM::Auth::authentication, this,
            &LockWorker::onAuthentication);
    connect(m_auth, &SDDM::Auth::finished, this,
            &LockWorker::onHelperFinished);
    connect(m_fingerprint, &gxde::lock::FingerprintUnlock::Matched, this,
            &LockWorker::onFingerprintMatched);
    connect(m_fingerprint, &gxde::lock::FingerprintUnlock::Rejected, this,
            &LockWorker::onFingerprintRejected);
    // Hold the reader only while locked: an idle locker daemon must leave it
    // to sudo, polkit and the like.
    connect(m_model, &SessionBaseModel::visibleChanged, this,
            [this](bool visible) {
        if (visible)
            startFingerprint();
        else
            m_fingerprint->Stop();
    });

    const QString &switchUserButtonValue{valueByQSettings<QString>("Lock",
        "showSwitchUserButton", "ondemand")};
    m_model->setAlwaysShowUserSwitchButton(switchUserButtonValue == "always");
    m_model->setAllowShowUserSwitchButton(switchUserButtonValue == "ondemand");

    if (valueByQSettings<bool>("", "loginPromptAvatar", true)) {
        initDBus();
        initData();
    }
    addSessionUserIfMissing();
}

void LockWorker::addSessionUserIfMissing() {
    const std::shared_ptr<User> current = m_model->currentUser();
    if (current && current->uid() == m_currentUserUid) {
        return;
    }

    const struct passwd *pw = getpwuid(m_currentUserUid);
    if (!pw || !pw->pw_name) {
        qCritical() << "(LockWorker) No passwd entry for UID"
                    << m_currentUserUid << "- cannot authenticate";
        return;
    }
    qInfo() << "(LockWorker) Session user is not in the user list; adding"
            << pw->pw_name;
    onUserAdded(QString::fromLocal8Bit(pw->pw_name));
}

void LockWorker::switchToUser(std::shared_ptr<User> user) {
    if (!user)
        return;

    // clear old password
    m_password.clear();

    // Switching to another user means handing control back to the display
    // manager greeter. dde-switchtogreeter is best-effort (absent on non-DDE);
    // full fast-user-switch needs a display manager.
    if (user->isLogin())
        QProcess::startDetached(QStringLiteral("dde-switchtogreeter"),
            {user->name()});
    else
        QProcess::startDetached(QStringLiteral("dde-switchtogreeter"), {});
}

void LockWorker::authUser(const QString& password) {
    if (m_authenticating)
        return;

    std::shared_ptr<User> user = m_model->currentUser();
    if (!user)
        return;

    m_authenticating = true;
    m_password = password;

    qDebug() << "(LockWorker) authenticating user via gxde-lock-auth-helper:"
             << user->name();

    // Auth-only: set the user but NOT a session. gxde-lock-auth-helper authenticates
    // against the gxde-lock PAM stack and exits HELPER_SUCCESS without opening a
    // session (see HelperApp: the session block is skipped when no path is set).
    m_auth->setUser(user->name());
    m_auth->start();
}

void LockWorker::startFingerprint() {
    if (m_model->currentUser())
        m_fingerprint->Start(m_model->currentUser()->name());
}

bool LockWorker::IsAuthenticating() const {
    return m_authenticating;
}

void LockWorker::enableZoneDetected(bool disable) {
    // Hot-zone (com.deepin.daemon.Zone) removed; nothing to do.
    Q_UNUSED(disable)
}

void LockWorker::onUserAdded(const QString& user) {
    std::shared_ptr<User> user_ptr(new NativeUser(user));
    user_ptr->setisLogind(isLogined(user_ptr->uid()));

    // The locker only ever authenticates the session's own user.
    if (user_ptr->uid() == m_currentUserUid) {
        m_model->setCurrentUser(user_ptr);
        // Already locked: listen for a finger right away, also behind the
        // clock.
        if (m_model->isShow())
            m_fingerprint->Start(user_ptr->name());
    }

    if (user_ptr->uid() == m_lastLogoutUid)
        m_model->setLastLogoutUser(user_ptr);

    m_model->userAdd(user_ptr);
}

void LockWorker::slotRequestChanged() {
    // Feed the stored password into the helper's PAM prompt(s), mirroring the
    // daemon's Display::slotRequestChanged.
    SDDM::AuthRequest* req = m_auth->request();
    if (req->prompts().length() == 1) {
        req->prompts()[0]->setResponse(m_password.toUtf8());
        req->done();
    } else if (req->prompts().length() == 2) {
        req->prompts()[0]->setResponse(m_model->currentUser()->name().toUtf8());
        req->prompts()[1]->setResponse(m_password.toUtf8());
        req->done();
    }
}

void LockWorker::onAuthentication(const QString& user, bool ok) {
    Q_UNUSED(user)
    m_authenticating = false;

    if (!ok) {
        qDebug() << "(LockWorker) authentication failed";
        emit m_model->authFinished(false);
        emit m_model->authFaildTipsMessage(tr("Wrong Password"));
        if (m_model->currentUser() && m_model->currentUser()->isLockForNum())
            m_model->currentUser()->startLock();
        return;
    }

    finishUnlock();
}

void LockWorker::onHelperFinished(SDDM::Auth::HelperExitStatus status) {
    // Usually the helper reports AUTHENTICATED before exiting, and
    // onAuthentication() has already cleared the busy state. If it exits
    // without a result (connection error, crash, ...), release the busy state
    // so the user can retry instead of being stuck on the lock screen.
    if (!m_authenticating)
        return;

    m_authenticating = false;
    m_password.clear();
    qWarning() << "(LockWorker) authentication helper exited without a result:"
               << status;
    emit m_model->authFaildTipsMessage(tr("Authentication failed"));
    emit m_model->authFinished(false);
}

void LockWorker::onFingerprintMatched() {
    qDebug() << "(LockWorker) fingerprint matched";
    // A password check may be running at the same time; the finger won.
    if (m_authenticating) {
        m_authenticating = false;
        m_auth->stop();
    }
    m_password.clear();
    finishUnlock();
}

void LockWorker::onFingerprintRejected(const QString& message) {
    // A password check in flight reports its own result.
    if (m_authenticating)
        return;
    // pam_fprintd's message ("Failed to match fingerprint"), translated by
    // fprintd's own catalog. Shown like a wrong password. Fingerprint
    // mismatches do not count towards the password lockout.
    emit m_model->authFaildTipsMessage(message);
    emit m_model->authFinished(false);
}

void LockWorker::finishUnlock() {
    m_fingerprint->Stop();

    if (m_model->currentUser())
        m_model->currentUser()->resetLock();

    // 将电源操作交由 gxde-lock-system 处理，而不是仅执行解锁。
    switch (m_model->powerAction()) {
    case SessionBaseModel::RequireShutdown:
        emit powerActionRequested(QStringLiteral("shutdown"));
        requestSystemPowerAction(QStringLiteral("PowerOff"));
        return;
    case SessionBaseModel::RequireRestart:
        emit powerActionRequested(QStringLiteral("reboot"));
        requestSystemPowerAction(QStringLiteral("Reboot"));
        return;
    case SessionBaseModel::RequireSuspend:
        emit powerActionRequested(QStringLiteral("suspend"));
        requestSystemPowerAction(QStringLiteral("Suspend"));
        return;
    case SessionBaseModel::RequireHibernate:
        emit powerActionRequested(QStringLiteral("hibernate"));
        requestSystemPowerAction(QStringLiteral("Hibernate"));
        return;
    case SessionBaseModel::RequireNormal:
    default:
        break;
    }

    emit m_model->authFinished(true);
}

void LockWorker::enableSessionIntegration() {
    if (m_logind)
        return;

    m_logind = new gxde::lock::LogindSession(this);
    connect(m_logind, &gxde::lock::LogindSession::LockRequested, this,
            [this] {
        qInfo() << "(LockWorker) Lock requested through logind";
        m_model->setIsShow(true);
    });
    connect(m_logind, &gxde::lock::LogindSession::UnlockRequested, this,
            &LockWorker::onLogindUnlock);

    auto record = [this](bool locked) {
        gxde::lock::MarkSessionLocked(locked);
        m_logind->SetLockedHint(locked);
    };
    connect(m_model, &SessionBaseModel::visibleChanged, this, record);
    // Never clear the flag here: a replacement started by gxde-lock-guard
    // after a crash is about to lock again, and dying before it does must
    // still count as dying while locked.
    if (m_model->isShow())
        record(true);
    else
        m_logind->SetLockedHint(false);
}

void LockWorker::markUnlocked() {
    m_fingerprint->Stop();
    gxde::lock::MarkSessionLocked(false);
    if (m_logind)
        m_logind->SetLockedHint(false);
}

void LockWorker::onLogindUnlock() {
    if (!m_model->isShow())
        return;

    // logind only accepts Unlock from the session's owner or an
    // administrator, which is how a user gets back in from a text console
    // when the lock screen itself is unusable.
    qInfo() << "(LockWorker) Unlock requested through logind";
    if (m_authenticating) {
        m_authenticating = false;
        m_auth->stop();
    }
    m_password.clear();
    m_fingerprint->Stop();
    if (m_model->currentUser())
        m_model->currentUser()->resetLock();
    // A shutdown or reboot picked on the lock screen still needs the
    // password; an unlock from logind never runs it.
    m_model->setPowerAction(SessionBaseModel::RequireNormal);
    emit m_model->authFinished(true);
}

void LockWorker::requestSystemPowerAction(const QString& method)
{
    QDBusInterface lockSystem(QStringLiteral("top.gxde.Lock"),
                        QStringLiteral("/top/gxde/Lock"),
                        QStringLiteral("top.gxde.Lock.System"),
                        QDBusConnection::systemBus());
    if (!lockSystem.isValid()) {
        qWarning() << "(LockWorker) gxde-lock-system unreachable, falling back to logind for"
                   << method;
        requestLogin1PowerAction(method);
        return;
    }

    QDBusPendingCallWatcher* watcher =
        new QDBusPendingCallWatcher(lockSystem.asyncCall(method), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
            [this, method, watcher] {
        if (watcher->isError()) {
            qWarning() << "(LockWorker) gxde-lock-system power action" << method
                       << "failed:" << watcher->error().message()
                       << "-- falling back to logind";
            requestLogin1PowerAction(method);
        }
        watcher->deleteLater();
    });
}

void LockWorker::requestLogin1PowerAction(const QString& method)
{
    QDBusInterface login1(QStringLiteral("org.freedesktop.login1"),
                          QStringLiteral("/org/freedesktop/login1"),
                          QStringLiteral("org.freedesktop.login1.Manager"),
                          QDBusConnection::systemBus());
    if (!login1.isValid()) {
        qWarning() << "(LockWorker) logind unreachable, cannot perform" << method;
        return;
    }
    login1.call(method, true);
}
// PATCHE
