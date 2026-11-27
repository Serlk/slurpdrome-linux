#pragma once
#include "api/subsonic.h"
#include <QMutex>
#include <QObject>
#include <QStringList>
#include <QVariantList>

// A place music comes from. All sources are active at once and merged into one library.
struct Source {
    QString id;                 // "s1", "s2", … for servers; "local" for files on the device
    bool server = true;
    QString name;
    QString baseUrl, username, token, salt;
    bool enabled = true;
    QStringList folders;        // local only

    Credentials credentials() const { return Credentials{baseUrl, username, token, salt}; }
};

// The list of sources, kept in <config>/sources.json (mode 0600: it holds login tokens).
// Lives in the main thread; all()/find() are safe to call from workers.
class SourceStore : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantList list READ list NOTIFY changed)
    Q_PROPERTY(int count READ count NOTIFY changed)
public:
    explicit SourceStore(const QString &file, QObject *parent = nullptr);

    QList<Source> all() const;
    QList<Source> enabled() const;
    bool find(const QString &id, Source *out) const;
    // Credentials of the server a global id belongs to; false for local or unknown sources.
    bool credentialsFor(const QString &globalId, Credentials *out) const;

    QVariantList list() const;
    int count() const;

    void upsert(const Source &s);
    QString nextServerId() const;
    Q_INVOKABLE void remove(const QString &id);
    Q_INVOKABLE void setEnabled(const QString &id, bool enabled);

Q_SIGNALS:
    void changed();
    void removed(const QString &id);

private:
    void load();
    void save() const;
    QString m_file;
    mutable QMutex m_mutex;
    QList<Source> m_sources;
};
