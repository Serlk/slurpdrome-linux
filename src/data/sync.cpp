#include "sync.h"
#include "core/gid.h"
#include "database.h"
#include "cue.h"
#include "deduper.h"
#include "localscan.h"
#include "store.h"
#include <QDateTime>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QSet>
#include <QLoggingCategory>
#include <QMutex>
#include <QScopeGuard>
#include <QThread>
#include <QThreadPool>

Q_LOGGING_CATEGORY(lcSync, "slurpdrome.sync")

namespace {
constexpr int kPage = 500;
constexpr int kMinPage = 25;

void checkCancel(const std::atomic<bool> &cancel)
{
    if (cancel.load())
        throw SubsonicError(SubsonicError::Cancelled, QStringLiteral("Cancelled"));
}

// Adaptive paging: a page that times out is retried at half the size (down to kMinPage); after
// a few good pages the size grows back. Slow servers (a Pi over VPN, a mobile uplink) stall on
// big responses, and one stall must not kill a 50k-track sync.
void paged(const std::atomic<bool> &cancel, const std::function<int(int offset, int size)> &fetch)
{
    int offset = 0, size = kPage, good = 0, failures = 0;
    for (;;) {
        checkCancel(cancel);
        int got;
        try {
            got = fetch(offset, size);
        } catch (const SubsonicError &e) {
            if (!e.transient() || ++failures >= 8)   // ~8 consecutive stalls: genuinely offline
                throw;
            size = qMax(size / 2, kMinPage);
            good = 0;
            qCDebug(lcSync) << "page stalled at" << offset << "retrying with size" << size;
            QThread::msleep(500 * failures);
            continue;
        }
        failures = 0;
        offset += got;
        if (got < size)
            return;
        if (++good >= 3 && size < kPage) {
            size = qMin(size * 2, kPage);
            good = 0;
        }
    }
}
}

void SyncJob::syncServer(const Source &s, const std::atomic<bool> &cancel, const Report &report)
{
    QSqlDatabase db = Database::get();
    SubsonicClient api(s.credentials(), &cancel);
    const QString sid = s.id;
    const qint64 gen = QDateTime::currentMSecsSinceEpoch();
    Progress p;
    p.sourceName = s.name;
    auto stage = [&](Stage st) {
        p.stage = st;
        p.done = p.total = 0;
        report(p);
    };
    auto progress = [&](int done, int total = 0) {
        p.done = done;
        p.total = total;
        report(p);
    };

    stage(Artists);
    Store::upsertArtists(db, api.getArtists(), gen, sid);

    stage(Albums);
    QStringList albumIds;
    paged(cancel, [&](int offset, int size) {
        const QList<ApiAlbum> page = api.getAlbumList(QStringLiteral("alphabeticalByName"), size, offset, false);
        Store::upsertAlbums(db, page, gen, sid);
        for (const ApiAlbum &a : page)
            albumIds << a.id;
        progress(offset + int(page.size()));
        return int(page.size());
    });

    stage(Tracks);
    int songsSeen = 0;
    paged(cancel, [&](int offset, int size) {
        const QList<ApiSong> page = api.search(QString(), 0, 0, size, offset, false).songs;
        Store::upsertSongs(db, page, gen, sid);
        songsSeen = offset + int(page.size());
        progress(songsSeen);
        return int(page.size());
    });
    if (songsSeen == 0 && !albumIds.isEmpty()) {
        // A server without empty-query search: walk the albums one by one.
        for (int i = 0; i < albumIds.size(); ++i) {
            checkCancel(cancel);
            Store::upsertSongs(db, api.getAlbumSongs(albumIds.at(i)), gen, sid);
            progress(i + 1, int(albumIds.size()));
        }
    }

    stage(Playlists);
    const QList<ApiPlaylist> playlists = api.getPlaylists();
    Store::upsertPlaylists(db, playlists, gen, sid);
    for (int i = 0; i < playlists.size(); ++i) {
        checkCancel(cancel);
        const ApiPlaylist full = api.getPlaylist(playlists.at(i).id);
        Store::upsertSongs(db, full.entries, gen, sid);
        QStringList ids;
        for (const ApiSong &e : full.entries)
            ids << Gid::of(sid, e.id);
        Store::replacePlaylistEntries(db, Gid::of(sid, full.id.isEmpty() ? playlists.at(i).id : full.id), ids);
        progress(i + 1, int(playlists.size()));
    }

    Store::deleteStale(db, sid, gen);
}

void SyncJob::flushPending(const SourceStore &sources, const std::atomic<bool> *cancel)
{
    // one pass at a time: two overlapping ones would send every action twice
    static QMutex busy;
    if (!busy.tryLock())
        return;
    const auto unlock = qScopeGuard([] { busy.unlock(); });
    QSqlDatabase db = Database::get();
    struct Action { qint64 id; QString type, target, kind; qint64 value; };
    QList<Action> actions;
    QSqlQuery q = Database::exec(db, QStringLiteral("SELECT id, type, targetId, targetKind, value FROM pending_actions ORDER BY id"));
    while (q.next())
        actions.append({q.value(0).toLongLong(), q.value(1).toString(), q.value(2).toString(), q.value(3).toString(),
                        q.value(4).toLongLong()});
    q.finish();
    QSet<QString> down;   // a server that failed once is skipped for the rest of this pass
    for (const Action &a : actions) {
        const QString sid = Gid::source(a.target);
        Credentials creds;
        bool drop = !sources.credentialsFor(a.target, &creds);   // local file or removed server
        if (!drop && !down.contains(sid)) {
            try {
                SubsonicClient api(creds, cancel);
                const QString raw = Gid::serverRaw(a.target);
                if (a.type == PendingType::Star)
                    api.star(raw, a.kind, true);
                else if (a.type == PendingType::Unstar)
                    api.star(raw, a.kind, false);
                else if (a.type == PendingType::Rate)
                    api.setRating(raw, int(a.value));
                else if (a.type == PendingType::Scrobble)
                    api.scrobble(raw, a.value, true);
                drop = true;
            } catch (const SubsonicError &e) {
                if (e.code == SubsonicError::Cancelled)
                    return;
                if (e.transient())
                    down.insert(sid);
                else
                    drop = true;   // the server refused it for good (e.g. the song is gone)
            }
        }
        if (drop)
            Database::exec(db, QStringLiteral("DELETE FROM pending_actions WHERE id = ?"), {a.id});
    }
}

QStringList SyncJob::run(const QList<Source> &sources, const QStringList &sourceOrder, const std::atomic<bool> &cancel,
                         const Report &report)
{
    QStringList errors;
    QSqlDatabase db = Database::get();
    for (const Source &s : sources) {
        if (!s.enabled)
            continue;
        QElapsedTimer t;
        t.start();
        try {
            if (s.server)
                syncServer(s, cancel, report);
            else
                LocalScan::scan(s, cancel, report);
            qCInfo(lcSync) << "source" << s.id << "synced in" << t.elapsed() << "ms";
        } catch (const SubsonicError &e) {
            if (e.code == SubsonicError::Cancelled)
                throw;
            qCWarning(lcSync) << "source" << s.id << "failed:" << e.message;
            errors << QStringLiteral("%1: %2").arg(s.name, e.message);
        }
    }
    Store::deleteOrphanEntries(db);
    // the listening log older than a year no longer says anything about today's taste
    Database::exec(db, QStringLiteral("DELETE FROM play_events WHERE startedAt < ?"),
                   {QDateTime::currentMSecsSinceEpoch() - 365LL * 86400000LL});
    Progress p;
    // album images: look into the new long files, then (re)create the tracks of all of them
    CueSplitter::scan(db, sources, cancel, [&](int done, int total) {
        p.stage = Images;
        p.done = done;
        p.total = total;
        report(p);
    });
    CueSplitter::materialize(db);
    p = Progress();
    p.stage = Merging;
    report(p);
    const Deduper::Result r = Deduper::run(db, sourceOrder);
    qCInfo(lcSync) << r.songs << "songs →" << r.unique << "unique," << r.changed << "rows updated";
    return errors;
}

// ---------------- SyncManager ----------------

SyncManager::SyncManager(SourceStore *sources, QObject *parent) : QObject(parent), m_sources(sources)
{
    QSqlDatabase db = Database::get();
    m_lastSync = Store::meta(db, QStringLiteral("lastSync")).toLongLong();
}

SyncManager::~SyncManager()
{
    cancel();
    wait();
}

void SyncManager::wait()
{
    while (m_running) {
        QThread::msleep(10);
        QCoreApplication::sendPostedEvents(this);
    }
}

void SyncManager::cancel() { m_cancel.store(true); }

void SyncManager::syncIfStale(int hours)
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (m_lastSync == 0 || (hours > 0 && now - m_lastSync > hours * 3600000LL))
        sync();
}

void SyncManager::sync(const QString &onlySource)
{
    if (m_running)
        return;
    QList<Source> list;
    QStringList order;
    for (const Source &s : m_sources->all()) {
        order << s.id;
        if (s.enabled && (onlySource.isEmpty() || s.id == onlySource))
            list << s;
    }
    m_running = true;
    m_cancel.store(false);
    m_error.clear();
    m_stage.clear();
    m_done = m_total = 0;
    Q_EMIT stateChanged();

    QThreadPool::globalInstance()->start([this, list, order] {
        QStringList errors;
        bool cancelled = false;
        try {
            SyncJob::flushPending(*m_sources, &m_cancel);   // push offline changes before a fresh snapshot
            errors = SyncJob::run(list, order, m_cancel, [this](const SyncJob::Progress &p) {
                QMetaObject::invokeMethod(this, [this, p] { onProgress(p); }, Qt::QueuedConnection);
            });
        } catch (const SubsonicError &) {
            cancelled = true;
        }
        QMetaObject::invokeMethod(this, [this, errors, cancelled] { onFinished(errors, cancelled); },
                                  Qt::QueuedConnection);
    });
}

void SyncManager::purge(const QString &sourceId)
{
    QSqlDatabase db = Database::get();
    Store::purgeSource(db, sourceId);
    QStringList order;
    for (const Source &s : m_sources->all())
        order << s.id;
    Deduper::run(db, order);
    Q_EMIT libraryChanged();
}

void SyncManager::onProgress(const SyncJob::Progress &p)
{
    if (!m_running)
        return;
    QString name;
    switch (p.stage) {
    case SyncJob::Artists: name = tr("Artists"); break;
    case SyncJob::Albums: name = tr("Albums"); break;
    case SyncJob::Tracks: name = tr("Tracks"); break;
    case SyncJob::Playlists: name = tr("Playlists"); break;
    case SyncJob::Merging: name = tr("Merging the library"); break;
    case SyncJob::Device: name = tr("Scanning the device"); break;
    case SyncJob::Images: name = tr("Looking for album images"); break;
    case SyncJob::Pending: break;
    }
    const bool prefix = m_sources->enabled().size() > 1 && !p.sourceName.isEmpty();
    m_stage = prefix ? QStringLiteral("%1: %2").arg(p.sourceName, name) : name;
    m_done = p.done;
    m_total = p.total;
    Q_EMIT stateChanged();
}

void SyncManager::onFinished(const QStringList &errors, bool cancelled)
{
    m_running = false;
    m_stage.clear();
    m_done = m_total = 0;
    m_error = errors.join(QLatin1Char('\n'));
    if (!cancelled && errors.isEmpty()) {
        m_lastSync = QDateTime::currentMSecsSinceEpoch();
        QSqlDatabase db = Database::get();
        Store::setMeta(db, QStringLiteral("lastSync"), QString::number(m_lastSync));
    }
    Q_EMIT stateChanged();
    Q_EMIT libraryChanged();
}
