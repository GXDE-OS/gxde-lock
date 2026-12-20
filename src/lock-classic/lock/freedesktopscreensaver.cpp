#include "freedesktopscreensaver.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCall>
#include <QDebug>

#include "dbus/dbuslockagent.h"
#include "sessionbasemodel.h"

FreedesktopScreenSaver::FreedesktopScreenSaver(QObject *parent, SessionBaseModel *model)
    : QDBusAbstractAdaptor(parent)
    , m_model(model)
{
    QDBusConnection::sessionBus().connect(
        QStringLiteral("org.freedesktop.DBus"),
        QStringLiteral("/org/freedesktop/DBus"),
        QStringLiteral("org.freedesktop.DBus"),
        QStringLiteral("NameOwnerChanged"),
        this, SLOT(onNameOwnerChanged(QString,QString,QString)));

    // A previous locker may have died while an inhibitor was held. Start from
    // a clean state; the new locker has no inhibitor cookies.
    sendPowerIdleInhibited(false);
}

void FreedesktopScreenSaver::Lock()
{
    m_model->setIsShow(true);
    emit m_model->visibleChanged(true);
}

bool FreedesktopScreenSaver::GetActive()
{
    return m_model->isShow();
}

bool FreedesktopScreenSaver::SetActive(bool state)
{
    m_model->setIsShow(state);
    emit m_model->visibleChanged(state);
    return true;
}

quint32 FreedesktopScreenSaver::GetActiveTime()
{
    return 0;
}

quint32 FreedesktopScreenSaver::GetSessionIdleTime()
{
    return 0;
}

void FreedesktopScreenSaver::SimulateUserActivity()
{
}

quint32 FreedesktopScreenSaver::Inhibit(const QString &application_name, const QString &reason)
{
    QString sender;
    if (auto *agent = qobject_cast<DBusLockAgent *>(parent())) {
        sender = agent->dbusService();
    }

    do {
        ++m_nextCookie;
    } while (m_nextCookie == 0 || m_inhibitors.contains(m_nextCookie));

    m_inhibitors.insert(m_nextCookie, sender);
    qInfo() << "ScreenSaver Inhibit:" << application_name << reason
            << "cookie" << m_nextCookie;
    updatePowerIdleInhibition();
    return m_nextCookie;
}

void FreedesktopScreenSaver::UnInhibit(quint32 cookie)
{
    if (!m_inhibitors.remove(cookie)) {
        qWarning() << "ScreenSaver UnInhibit: unknown cookie" << cookie;
        return;
    }
    qInfo() << "ScreenSaver UnInhibit: cookie" << cookie;
    updatePowerIdleInhibition();
}

void FreedesktopScreenSaver::onNameOwnerChanged(const QString &name,
                                                const QString &oldOwner,
                                                const QString &newOwner)
{
    Q_UNUSED(newOwner)

    QList<quint32> removed;
    for (auto it = m_inhibitors.constBegin(); it != m_inhibitors.constEnd(); ++it) {
        if (!it.value().isEmpty() && (it.value() == name || it.value() == oldOwner)) {
            removed.append(it.key());
        }
    }
    for (quint32 cookie : removed) {
        m_inhibitors.remove(cookie);
    }
    if (!removed.isEmpty()) {
        qInfo() << "ScreenSaver Inhibit client disconnected:" << oldOwner;
        updatePowerIdleInhibition();
    }
}

void FreedesktopScreenSaver::updatePowerIdleInhibition()
{
    const bool inhibited = !m_inhibitors.isEmpty();
    if (inhibited == m_idleInhibited) {
        return;
    }
    sendPowerIdleInhibited(inhibited);
}

void FreedesktopScreenSaver::sendPowerIdleInhibited(bool inhibited)
{
    m_idleInhibited = inhibited;

    QDBusMessage message = QDBusMessage::createMethodCall(
        QStringLiteral("com.deepin.daemon.Power"),
        QStringLiteral("/com/deepin/daemon/Power"),
        QStringLiteral("com.deepin.daemon.Power"),
        QStringLiteral("SetIdleInhibited"));
    message << inhibited;
    QDBusConnection::sessionBus().asyncCall(message);
}
