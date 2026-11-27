#pragma once
#include <QDBusUnixFileDescriptor>
#include <QObject>

// Keeps the device from suspending while music plays (a logind "sleep" inhibitor lock).
// Where logind is missing or refuses, nothing happens.
class SleepInhibitor : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;
    void setActive(bool active);
    bool held() const { return m_fd.isValid(); }

private:
    bool m_want = false, m_asking = false;
    QDBusUnixFileDescriptor m_fd;
};
