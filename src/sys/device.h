#pragma once
#include <QObject>
#include <QPoint>
#include <QString>

class QQuickWindow;
class Settings;

// What the app runs on, and so which of its two faces to show: the phone one (bottom bar,
// sheets sliding up, big targets) or the desktop one (side bar, menus at the pointer).
//
// Asked in this order: the user's choice in Settings; SLURPDROME_UI=phone|desktop; the
// chassis systemd-hostnamed reports (`hostnamectl chassis`: handset and tablet are phones,
// any other known kind is a desktop); and when that says nothing, whether there is a touch
// screen.
class Device : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool desktop READ desktop NOTIFY changed)
    Q_PROPERTY(bool touchScreen READ touchScreen CONSTANT)
    Q_PROPERTY(QString chassis READ chassis CONSTANT)
    Q_PROPERTY(QString detected READ detected CONSTANT)   // "phone" | "desktop": what "Automatic" means here
public:
    explicit Device(Settings *settings, QObject *parent = nullptr);
    bool desktop() const { return m_desktop; }
    bool touchScreen() const { return m_touch; }
    QString chassis() const { return m_chassis; }
    QString detected() const { return m_autoDesktop ? QStringLiteral("desktop") : QStringLiteral("phone"); }

    // Where the pointer is, in the window's coordinates: menus open there.
    Q_INVOKABLE QPoint pointer(QQuickWindow *window) const;

    // The decision itself, apart from the machine it is made on.
    static bool isDesktop(const QString &chassis, bool touchScreen);

Q_SIGNALS:
    void changed();

private:
    void update();
    Settings *m_settings;
    QString m_chassis;
    bool m_touch = false, m_autoDesktop = true, m_desktop = true;
};
