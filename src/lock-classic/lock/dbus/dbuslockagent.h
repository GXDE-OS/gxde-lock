#ifndef DBUSLOCKAGENT_H
#define DBUSLOCKAGENT_H

#include <QDBusContext>
#include <QObject>
#include <QString>

class SessionBaseModel;
class DBusLockAgent : public QObject, protected QDBusContext
{
    Q_OBJECT
public:
    explicit DBusLockAgent(QObject *parent = nullptr);
    void setModel(SessionBaseModel * const model);

    void Show();
    void ShowUserList();
    QString dbusService() const;

private:
    SessionBaseModel *m_model;
};

#endif // DBUSLOCKAGENT_H
