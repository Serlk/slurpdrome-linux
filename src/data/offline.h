#pragma once
#include "net/fetch.h"
#include "sources.h"
#include <QHash>
#include <QObject>
#include <QSqlDatabase>
#include <atomic>
#include <condition_variable>
#include <mutex>

class Settings;
class QThread;

// Whether the connection in use is one the user pays for by the megabyte (mobile data).
namespace Network {
void watch();        // call once from the main thread
bool metered();      // any thread
}

// Tracks that were streamed, kept as files so that playing them again costs no traffic.
// Least recently played files go first when the size limit is reached. Thread-safe.
class StreamCache
{
public:
    explicit StreamCache(const QString &dir);
    void setLimitMb(int mb) { m_limit.store(qint64(mb) * 1024 * 1024); }
    bool enabled() const { return m_limit.load() > 0; }

    static QString key(const QString &songId, int bitRate, const QString &format);
    // The complete file for this key (marked as just used), or an empty string.
    QString lookup(const QString &key) const;
    // The download of this key: the one already running, or a new one.
    std::shared_ptr<Fetch> open(const QString &key, const QUrl &url);
    qint64 usedBytes() const;
    void clear();
    void trim();

private:
    QString m_dir;
    std::atomic<qint64> m_limit{0};
    mutable std::mutex m_mutex;
    QHash<QString, std::weak_ptr<Fetch>> m_active;
};

// Music kept on the device on purpose: single tracks the user asked for, everything under a
// "keep offline" rule (an album, an artist, a playlist) and — if switched on — the favourites.
// One file at a time is fetched by a worker thread; mobile data is used only when allowed.
class Downloads : public QObject
{
    Q_OBJECT
    Q_PROPERTY(int pending READ pending NOTIFY changed)
    Q_PROPERTY(int finished READ finished NOTIFY changed)
    Q_PROPERTY(int failed READ failed NOTIFY changed)
    Q_PROPERTY(qint64 usedBytes READ usedBytes NOTIFY changed)
    Q_PROPERTY(bool waitingForNetwork READ waitingForNetwork NOTIFY changed)
public:
    enum State { None = -1, Queued = 0, Running = 1, Done = 2, Failed = 3 };

    Downloads(SourceStore *sources, Settings *settings, StreamCache *cache, const QString &dir, QObject *parent = nullptr);
    ~Downloads() override;

    int pending() const { return m_pending; }
    int finished() const { return m_finished; }
    int failed() const { return m_failed; }
    qint64 usedBytes() const { return m_bytes; }
    bool waitingForNetwork() const { return m_pending > 0 && !m_allowed.load(); }

    Q_INVOKABLE void download(const QStringList &songIds);
    Q_INVOKABLE void remove(const QStringList &songIds);
    // kind: album | artist | playlist
    Q_INVOKABLE void setPinned(const QString &kind, const QString &id, bool pinned);
    Q_INVOKABLE bool isPinned(const QString &kind, const QString &id) const;
    Q_INVOKABLE int state(const QString &songId) const;
    Q_INVOKABLE void retryFailed();
    Q_INVOKABLE void deleteAll();
    // Brings the list of downloads in line with the rules (after a sync, a star, a new rule).
    Q_INVOKABLE void reconcile();

    // The file of a finished download of one of these songs, or an empty string.
    static QString fileFor(QSqlDatabase &db, const QStringList &songIds);

Q_SIGNALS:
    void changed();
    void songChanged(const QString &songId, int state);

private:
    void work();
    void recount();
    void wake();
    void applySettings();
    QString target(const QString &songId, const QString &suffix) const;

    SourceStore *m_sources;
    Settings *m_settings;
    StreamCache *m_cache;
    QString m_dir;
    QThread *m_thread = nullptr;
    std::mutex m_mutex;
    std::condition_variable m_wake;
    bool m_kick = false;
    std::atomic<bool> m_quit{false}, m_allowed{true};
    std::atomic<int> m_bitRate{0};
    bool m_autoFav = false;
    int m_pending = 0, m_finished = 0, m_failed = 0;
    qint64 m_bytes = 0;
};
