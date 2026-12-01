#include "device.h"
#include "settings.h"
#include <QCursor>
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusMessage>
#include <QDBusVariant>
#include <QInputDevice>
#include <QLoggingCategory>
#include <QQuickWindow>

Q_LOGGING_CATEGORY(lcDevice, "slurpdrome.device")

namespace {
// systemd-hostnamed knows the form of the machine from /etc/machine-info, DMI, ACPI or the
// device tree. Empty when it cannot tell or is not there.
QString readChassis()
{
    QDBusConnection bus = QDBusConnection::systemBus();
    if (!bus.isConnected())
        return {};
    QDBusMessage ask = QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.hostname1"),
                                                      QStringLiteral("/org/freedesktop/hostname1"),
                                                      QStringLiteral("org.freedesktop.DBus.Properties"), QStringLiteral("Get"));
    ask << QStringLiteral("org.freedesktop.hostname1") << QStringLiteral("Chassis");
    const QDBusMessage reply = bus.call(ask, QDBus::Block, 700);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty())
        return {};
    return reply.arguments().constFirst().value<QDBusVariant>().variant().toString().toLower();
}

bool hasTouchScreen()
{
    const QList<const QInputDevice *> all = QInputDevice::devices();
    for (const QInputDevice *d : all)
        if (d->type() == QInputDevice::DeviceType::TouchScreen)
            return true;
    return false;
}
}

bool Device::isDesktop(const QString &chassis, bool touchScreen)
{
    if (chassis == QLatin1String("handset") || chassis == QLatin1String("tablet") || chassis == QLatin1String("watch"))
        return false;
    // "embedded" is what boards without a better description report: no more telling than nothing
    if (chassis.isEmpty() || chassis == QLatin1String("embedded"))
        return !touchScreen;
    return true;   // desktop, laptop, convertible, server, vm, container
}

Device::Device(Settings *settings, QObject *parent) : QObject(parent), m_settings(settings)
{
    m_chassis = readChassis();
    m_touch = hasTouchScreen();
    m_autoDesktop = isDesktop(m_chassis, m_touch);
    const QByteArray env = qgetenv("SLURPDROME_UI").toLower();
    if (env == "phone" || env == "mobile")
        m_autoDesktop = false;
    else if (env == "desktop")
        m_autoDesktop = true;
    qCInfo(lcDevice) << "chassis" << (m_chassis.isEmpty() ? QStringLiteral("unknown") : m_chassis) << "touch screen" << m_touch
                     << "->" << detected();
    update();
    connect(m_settings, &Settings::changed, this, &Device::update);
}

void Device::update()
{
    const int choice = m_settings->layout();   // 0 automatic, 1 phone, 2 desktop
    const bool desktop = choice == 2 || (choice == 0 && m_autoDesktop);
    if (desktop == m_desktop)
        return;
    m_desktop = desktop;
    Q_EMIT changed();
}

QPoint Device::pointer(QQuickWindow *window) const
{
    return window ? window->mapFromGlobal(QCursor::pos()) : QPoint();
}
