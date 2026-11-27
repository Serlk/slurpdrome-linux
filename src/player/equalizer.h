#pragma once
#include "eq.h"
#include <QHash>
#include <QObject>
#include <QVariantList>
#include <QVariantMap>

class Engine;
class QNetworkAccessManager;

// The equaliser as the app sees it: the profiles (built-in, the user's own, imported from
// AutoEq), which one is in effect — per output device if the user bound one to it — and the
// AutoEq catalogue of headphone corrections.
class Equalizer : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY changed)
    Q_PROPERTY(bool autoSwitch READ autoSwitch WRITE setAutoSwitch NOTIFY changed)
    Q_PROPERTY(QVariantList profiles READ profiles NOTIFY changed)
    Q_PROPERTY(QVariantMap active READ active NOTIFY changed)
    Q_PROPERTY(QString activeId READ activeId NOTIFY changed)
    Q_PROPERTY(QString activeName READ activeName NOTIFY changed)
    Q_PROPERTY(QString deviceLabel READ deviceLabel NOTIFY changed)
    Q_PROPERTY(bool deviceBound READ deviceBound NOTIFY changed)
    // "" (not asked for), loading, ready, error
    Q_PROPERTY(QString catalogState READ catalogState NOTIFY catalogChanged)
    Q_PROPERTY(int catalogSize READ catalogSize NOTIFY catalogChanged)
    Q_PROPERTY(QString catalogError READ catalogError NOTIFY catalogChanged)
    Q_PROPERTY(QString importing READ importing NOTIFY catalogChanged)
public:
    struct Entry {
        QString name, path, source;
    };
    Equalizer(Engine *engine, const QString &file, const QString &cacheDir, QObject *parent = nullptr);

    bool enabled() const { return m_enabled; }
    void setEnabled(bool on);
    bool autoSwitch() const { return m_autoSwitch; }
    void setAutoSwitch(bool on);
    QVariantList profiles() const;
    QVariantMap active() const;
    QString activeId() const { return activeProfile().id; }
    QString activeName() const { return displayName(activeProfile()); }
    QString deviceLabel() const { return m_deviceLabel; }
    bool deviceBound() const { return m_deviceProfiles.contains(m_deviceKey); }
    QString catalogState() const { return m_catalogState; }
    int catalogSize() const { return int(m_catalog.size()); }
    QString catalogError() const { return m_catalogError; }
    QString importing() const { return m_importing; }

    // Makes a profile the one in use (and switches the equaliser on). While the current
    // device has a profile bound to it, the binding moves along.
    Q_INVOKABLE void select(const QString &id);
    // Binds the profile in effect to the current output device, or lifts the binding.
    Q_INVOKABLE void bindDevice(bool bound);
    // What is heard follows a draft being edited; endPreview() goes back to the saved state.
    Q_INVOKABLE void preview(const QVariantMap &profile);
    Q_INVOKABLE void endPreview();
    // Saves an edited profile. Edits to a built-in or AutoEq profile become a personal copy.
    // Returns the id it was saved under.
    Q_INVOKABLE QString commit(const QVariantMap &profile);
    Q_INVOKABLE void remove(const QString &id);
    // The curve on screen: gain in dB at `points` frequencies from 20 Hz to 20 kHz (log scale).
    Q_INVOKABLE QVariantList response(const QVariantMap &profile, int points) const;

    Q_INVOKABLE void loadCatalog();
    Q_INVOKABLE QVariantList search(const QString &query) const;
    Q_INVOKABLE void importAutoEq(const QString &path);

    void setDevice(const QString &key, const QString &label, bool external);
    EqProfile activeProfile() const;
    static QList<Entry> parseIndex(const QString &markdown);
    void setCatalogUrl(const QString &base) { m_base = base; }   // tests

Q_SIGNALS:
    void changed();
    void catalogChanged();
    void imported(const QString &name);
    // Headphones (Bluetooth, USB…) went away while they were the output.
    void deviceLost();

private:
    QString displayName(const EqProfile &p) const;
    QList<EqProfile> all() const;
    void apply();
    void save() const;
    void setCatalog(const QString &markdown);

    Engine *m_engine;
    QString m_file, m_cacheDir, m_base;
    bool m_enabled = false, m_autoSwitch = true;
    QString m_profileId = QStringLiteral("flat");
    QHash<QString, QString> m_deviceProfiles;   // device key → profile id
    QList<EqProfile> m_custom;
    QString m_deviceKey, m_deviceLabel;
    bool m_deviceExternal = false;
    bool m_previewing = false;

    QNetworkAccessManager *m_net = nullptr;
    QList<Entry> m_catalog;
    QString m_catalogState, m_catalogError, m_importing;
};
