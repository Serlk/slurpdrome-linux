#pragma once
#include "sources.h"
#include <QObject>
#include <atomic>
#include <functional>

// The blocking part of a sync; runs on a worker thread with that thread's own DB connection.
// Mirrors every server into the library; sources are synced independently: a dead server keeps
// its last snapshot and doesn't block the others.
namespace SyncJob {
enum Stage { Pending, Artists, Albums, Tracks, Playlists, Merging, Device, Images };
struct Progress {
    QString sourceName;
    Stage stage = Pending;
    int done = 0, total = 0;
};
using Report = std::function<void(const Progress &)>;

// Returns one line per failed source (empty = everything succeeded).
QStringList run(const QList<Source> &sources, const QStringList &sourceOrder, const std::atomic<bool> &cancel,
                const Report &report);
void syncServer(const Source &s, const std::atomic<bool> &cancel, const Report &report);
// Sends stars, ratings and scrobbles made while a server was unreachable.
void flushPending(const SourceStore &sources, const std::atomic<bool> *cancel = nullptr);
}

// QML-facing: starts syncs and publishes their state.
class SyncManager : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool running READ running NOTIFY stateChanged)
    Q_PROPERTY(QString stage READ stage NOTIFY stateChanged)
    Q_PROPERTY(int done READ done NOTIFY stateChanged)
    Q_PROPERTY(int total READ total NOTIFY stateChanged)
    Q_PROPERTY(QString error READ error NOTIFY stateChanged)
    Q_PROPERTY(qint64 lastSync READ lastSync NOTIFY stateChanged)
public:
    explicit SyncManager(SourceStore *sources, QObject *parent = nullptr);
    ~SyncManager() override;

    bool running() const { return m_running; }
    QString stage() const { return m_stage; }
    int done() const { return m_done; }
    int total() const { return m_total; }
    QString error() const { return m_error; }
    qint64 lastSync() const { return m_lastSync; }

    Q_INVOKABLE void sync(const QString &onlySource = {});
    Q_INVOKABLE void syncIfStale(int hours = 12);
    Q_INVOKABLE void cancel();
    // Drops everything a source contributed (after the user removed it).
    void purge(const QString &sourceId);
    // Blocks until a running sync has ended (shutdown, tests).
    void wait();

Q_SIGNALS:
    void stateChanged();
    // The library tables changed: models should reload.
    void libraryChanged();

private:
    void onProgress(const SyncJob::Progress &p);
    void onFinished(const QStringList &errors, bool cancelled);
    SourceStore *m_sources;
    std::atomic<bool> m_cancel{false};
    bool m_running = false;
    QString m_stage, m_error;
    int m_done = 0, m_total = 0;
    qint64 m_lastSync = 0;
};
