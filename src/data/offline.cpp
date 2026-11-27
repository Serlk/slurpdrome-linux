#include "offline.h"
#include "core/gid.h"
#include "database.h"
#include "settings.h"
#include "smart.h"
#include "store.h"
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QNetworkInformation>
#include <QSet>
#include <QThread>
#include <algorithm>
#include <chrono>

Q_LOGGING_CATEGORY(lcOffline, "slurpdrome.offline")

// ---------------- Network ----------------

namespace {
std::atomic<bool> g_metered{false};

void readNetwork()
{
    const QNetworkInformation *net = QNetworkInformation::instance();
    if (!net)
        return;
    g_metered.store(net->isMetered() || net->transportMedium() == QNetworkInformation::TransportMedium::Cellular);
}

QString sha(const QString &s)
{
    return QString::fromLatin1(QCryptographicHash::hash(s.toUtf8(), QCryptographicHash::Sha1).toHex().left(32));
}
}

void Network::watch()
{
    if (!QNetworkInformation::loadDefaultBackend())
        return;   // no way to tell: every network counts as unmetered
    QNetworkInformation *net = QNetworkInformation::instance();
    QObject::connect(net, &QNetworkInformation::isMeteredChanged, net, [] { readNetwork(); });
    QObject::connect(net, &QNetworkInformation::transportMediumChanged, net, [] { readNetwork(); });
    readNetwork();
}

bool Network::metered() { return g_metered.load(); }

// ---------------- StreamCache ----------------

StreamCache::StreamCache(const QString &dir) : m_dir(dir)
{
    QDir d(dir);
    d.mkpath(QStringLiteral("."));
    // what an earlier run left unfinished
    for (const QString &part : d.entryList({QStringLiteral("*.part")}, QDir::Files))
        d.remove(part);
}

QString StreamCache::key(const QString &songId, int bitRate, const QString &format)
{
    return sha(QStringLiteral("song:%1:%2:%3").arg(songId).arg(bitRate).arg(format));
}

QString StreamCache::lookup(const QString &key) const
{
    const QString file = m_dir + QLatin1Char('/') + key;
    QFile f(file);
    if (!f.exists())
        return {};
    if (f.open(QIODevice::ReadWrite | QIODevice::ExistingOnly)) {
        f.setFileTime(QDateTime::currentDateTime(), QFileDevice::FileModificationTime);   // just used
        f.close();
    }
    return file;
}

std::shared_ptr<Fetch> StreamCache::open(const QString &key, const QUrl &url)
{
    trim();
    std::lock_guard lk(m_mutex);
    if (auto running = m_active.value(key).lock()) {
        if (!running->failed())
            return running;
    }
    auto fetch = Fetch::start(url, m_dir + QLatin1Char('/') + key);
    m_active.insert(key, fetch);
    return fetch;
}

qint64 StreamCache::usedBytes() const
{
    qint64 sum = 0;
    for (const QFileInfo &f : QDir(m_dir).entryInfoList(QDir::Files))
        sum += f.size();
    return sum;
}

void StreamCache::clear()
{
    std::lock_guard lk(m_mutex);
    QDir d(m_dir);
    for (const QString &name : d.entryList(QDir::Files)) {
        const QString key = name.endsWith(QLatin1String(".part")) ? name.chopped(5) : name;
        if (m_active.value(key).lock())
            continue;   // being played right now
        d.remove(name);
    }
}

void StreamCache::trim()
{
    std::lock_guard lk(m_mutex);
    for (auto it = m_active.begin(); it != m_active.end();)
        it = it->expired() ? m_active.erase(it) : std::next(it);
    QFileInfoList files = QDir(m_dir).entryInfoList(QDir::Files, QDir::Time | QDir::Reversed);   // oldest first
    qint64 sum = 0;
    for (const QFileInfo &f : std::as_const(files))
        sum += f.size();
    const qint64 limit = m_limit.load();
    for (const QFileInfo &f : std::as_const(files)) {
        if (sum <= limit)
            break;
        if (f.suffix() == QLatin1String("part") || m_active.contains(f.fileName()))
            continue;
        if (QFile::remove(f.absoluteFilePath()))
            sum -= f.size();
    }
}

// ---------------- Downloads ----------------

Downloads::Downloads(SourceStore *sources, Settings *settings, StreamCache *cache, const QString &dir, QObject *parent)
    : QObject(parent), m_sources(sources), m_settings(settings), m_cache(cache), m_dir(dir)
{
    QDir().mkpath(dir);
    QSqlDatabase db = Database::get();
    // a download that was running when the app went away starts over
    Database::exec(db, QStringLiteral("UPDATE downloads SET state = 0 WHERE state = 1"));
    connect(settings, &Settings::changed, this, &Downloads::applySettings);
    if (QNetworkInformation *net = QNetworkInformation::instance()) {
        connect(net, &QNetworkInformation::isMeteredChanged, this, &Downloads::applySettings);
        connect(net, &QNetworkInformation::transportMediumChanged, this, &Downloads::applySettings);
    }
    m_autoFav = settings->autoDownloadFavorites();
    applySettings();
    recount();
    m_thread = QThread::create([this] { work(); });
    m_thread->start();
}

Downloads::~Downloads()
{
    m_quit.store(true);
    wake();
    m_thread->wait();
    delete m_thread;
}

void Downloads::wake()
{
    {
        std::lock_guard lk(m_mutex);
        m_kick = true;
    }
    m_wake.notify_all();
}

void Downloads::applySettings()
{
    const bool wasAllowed = m_allowed.load();
    const bool autoFav = m_settings->autoDownloadFavorites();
    m_bitRate.store(m_settings->downloadBitRate());
    m_allowed.store(!m_settings->offlineMode() && (m_settings->downloadNetwork() == 1 || !Network::metered()));
    if (autoFav != m_autoFav) {
        m_autoFav = autoFav;
        reconcile();
    }
    if (wasAllowed != m_allowed.load())
        Q_EMIT changed();
    wake();
}

void Downloads::recount()
{
    QSqlDatabase db = Database::get();
    QSqlQuery q = Database::exec(db, QStringLiteral("SELECT state, COUNT(*), COALESCE(SUM(bytes), 0) FROM downloads GROUP BY state"));
    m_pending = m_finished = m_failed = 0;
    m_bytes = 0;
    while (q.next()) {
        const int n = q.value(1).toInt();
        switch (q.value(0).toInt()) {
        case Queued:
        case Running: m_pending += n; break;
        case Done: m_finished += n; m_bytes += q.value(2).toLongLong(); break;
        case Failed: m_failed += n; break;
        }
    }
    Q_EMIT changed();
}

QString Downloads::target(const QString &songId, const QString &suffix) const
{
    return QStringLiteral("%1/%2.%3").arg(m_dir, sha(songId), suffix.isEmpty() ? QStringLiteral("audio") : suffix);
}

int Downloads::state(const QString &songId) const
{
    QSqlDatabase db = Database::get();
    QSqlQuery q = Database::exec(db, QStringLiteral("SELECT state FROM downloads WHERE songId = ?"), {Gid::parent(songId)});
    return q.next() ? q.value(0).toInt() : int(None);
}

QString Downloads::fileFor(QSqlDatabase &db, const QStringList &songIds)
{
    for (const QString &id : songIds) {
        // a track of an album image lives in the image's file
        QSqlQuery q = Database::exec(db, QStringLiteral("SELECT filePath FROM downloads WHERE songId = ? AND state = 2"),
                                     {Gid::parent(id)});
        if (q.next() && QFile::exists(q.value(0).toString()))
            return q.value(0).toString();
    }
    return {};
}

void Downloads::download(const QStringList &songIds)
{
    QSqlDatabase db = Database::get();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    {
        Database::Transaction tx(db);
        for (const QString &given : songIds) {
            const QString id = Gid::parent(given);   // a track of an album image: the image
            if (Gid::isLocal(id))
                continue;
            // a rule may already have fetched it: then it only becomes "mine" and survives the rule
            Database::exec(db,
                           QStringLiteral("INSERT INTO downloads (songId, state, manual, bytes, totalBytes, updatedAt) "
                                          "VALUES (?, 0, 1, 0, 0, ?) ON CONFLICT(songId) DO UPDATE SET manual = 1, "
                                          "state = CASE WHEN state = 3 THEN 0 ELSE state END"),
                           {id, now});
        }
        tx.commit();
    }
    for (const QString &id : songIds)
        Q_EMIT songChanged(id, state(id));
    recount();
    wake();
}

void Downloads::remove(const QStringList &songIds)
{
    QSqlDatabase db = Database::get();
    for (const QString &given : songIds) {
        const QString id = Gid::parent(given);
        QSqlQuery q = Database::exec(db, QStringLiteral("SELECT filePath FROM downloads WHERE songId = ?"), {id});
        if (!q.next())
            continue;
        const QString file = q.value(0).toString();
        q.finish();
        Database::exec(db, QStringLiteral("DELETE FROM downloads WHERE songId = ?"), {id});
        if (!file.isEmpty())
            QFile::remove(file);
        Q_EMIT songChanged(id, None);
    }
    recount();
    wake();   // the worker notices that the row it was working on is gone
}

void Downloads::setPinned(const QString &kind, const QString &id, bool pinned)
{
    QSqlDatabase db = Database::get();
    if (pinned)
        Database::exec(db, QStringLiteral("INSERT OR IGNORE INTO offline_pins (kind, targetId, createdAt) VALUES (?,?,?)"),
                       {kind, id, QDateTime::currentMSecsSinceEpoch()});
    else
        Database::exec(db, QStringLiteral("DELETE FROM offline_pins WHERE kind = ? AND targetId = ?"), {kind, id});
    reconcile();
}

bool Downloads::isPinned(const QString &kind, const QString &id) const
{
    QSqlDatabase db = Database::get();
    QSqlQuery q = Database::exec(db, QStringLiteral("SELECT 1 FROM offline_pins WHERE kind = ? AND targetId = ?"), {kind, id});
    return q.next();
}

void Downloads::retryFailed()
{
    QSqlDatabase db = Database::get();
    Database::exec(db, QStringLiteral("UPDATE downloads SET state = 0, error = NULL WHERE state = 3"));
    recount();
    Q_EMIT songChanged(QString(), None);   // empty id: "look again at everything"
    wake();
}

void Downloads::deleteAll()
{
    QSqlDatabase db = Database::get();
    Database::exec(db, QStringLiteral("DELETE FROM downloads"));
    Database::exec(db, QStringLiteral("DELETE FROM offline_pins"));
    wake();
    QDir d(m_dir);
    for (const QString &name : d.entryList(QDir::Files))
        d.remove(name);
    recount();
    Q_EMIT songChanged(QString(), None);
}

void Downloads::reconcile()
{
    QSqlDatabase db = Database::get();
    // everything some rule wants on the device
    QSet<QString> wanted;
    auto collect = [&](const QString &sql, const QVariantList &args = {}) {
        QSqlQuery q = Database::exec(db, sql, args);
        while (q.next())
            if (!Gid::isLocal(q.value(0).toString()))
                wanted.insert(Gid::parent(q.value(0).toString()));   // an album image is fetched once, whole
    };
    collect(QStringLiteral("SELECT s.id FROM offline_pins p JOIN songs s ON COALESCE(s.groupAlbumId, s.albumId) = p.targetId "
                           "WHERE p.kind = 'album' AND s.isPrimary = 1"));
    collect(QStringLiteral("SELECT s.id FROM offline_pins p JOIN songs s ON COALESCE(s.groupArtistId, s.artistId) = p.targetId "
                           "WHERE p.kind = 'artist' AND s.isPrimary = 1"));
    collect(QStringLiteral("SELECT e.songId FROM offline_pins p JOIN playlist_entries e ON e.playlistId = p.targetId "
                           "JOIN songs s ON s.id = e.songId WHERE p.kind = 'playlist'"));
    collect(QStringLiteral("SELECT COALESCE((SELECT x.id FROM songs x WHERE x.id = e.songId), (SELECT x.id FROM songs x WHERE "
                           "e.mergeKey LIKE 'so:%' AND x.mergeKey = e.mergeKey ORDER BY x.isPrimary DESC LIMIT 1), 'local~') "
                           "FROM offline_pins p JOIN local_playlist_entries e ON e.playlistId = CAST(p.targetId AS INTEGER) "
                           "WHERE p.kind = 'localplaylist'"));
    {   // smart playlists kept offline: whatever their rules select right now (in a stable order)
        QList<QString> specs;
        QSqlQuery q = Database::exec(db, QStringLiteral("SELECT sp.specJson FROM offline_pins p JOIN smart_playlists sp "
                                                        "ON sp.id = CAST(p.targetId AS INTEGER) WHERE p.kind = 'smart'"));
        while (q.next())
            specs << q.value(0).toString();
        q.finish();
        for (const QString &spec : std::as_const(specs))
            for (const QString &id : Smart::evaluateIds(db, spec, true))
                if (!Gid::isLocal(id))
                    wanted.insert(Gid::parent(id));
    }
    if (m_settings->autoDownloadFavorites())
        collect(QStringLiteral("SELECT id FROM songs WHERE starred = 1 AND isPrimary = 1"));

    QSet<QString> have;
    QStringList drop;
    {
        QSqlQuery q = Database::exec(db, QStringLiteral("SELECT songId, manual FROM downloads"));
        while (q.next()) {
            const QString id = q.value(0).toString();
            have.insert(id);
            if (!q.value(1).toBool() && !wanted.contains(id))
                drop << id;   // only a rule wanted it, and that rule is gone
        }
    }
    QStringList added;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    {
        Database::Transaction tx(db);
        for (const QString &id : std::as_const(wanted)) {
            if (have.contains(id))
                continue;
            Database::exec(db, QStringLiteral("INSERT INTO downloads (songId, state, manual, bytes, totalBytes, updatedAt) "
                                              "VALUES (?, 0, 0, 0, 0, ?)"), {id, now});
            added << id;
        }
        tx.commit();
    }
    if (!drop.isEmpty())
        remove(drop);
    for (const QString &id : std::as_const(added))
        Q_EMIT songChanged(id, Queued);
    recount();
    wake();
}

// ---------------- the worker ----------------

void Downloads::work()
{
    QSqlDatabase db = Database::get();
    auto report = [this](const QString &id, int state) {
        QMetaObject::invokeMethod(this, [this, id, state] {
            Q_EMIT songChanged(id, state);
            recount();
        }, Qt::QueuedConnection);
    };
    auto exists = [&](const QString &id) {
        QSqlQuery q = Database::exec(db, QStringLiteral("SELECT 1 FROM downloads WHERE songId = ?"), {id});
        return q.next();
    };
    while (!m_quit.load()) {
        QString id;
        if (m_allowed.load()) {
            QSqlQuery q = Database::exec(db, QStringLiteral("SELECT songId FROM downloads WHERE state IN (0, 1) "
                                                            "ORDER BY manual DESC, updatedAt LIMIT 1"));
            if (q.next())
                id = q.value(0).toString();
        }
        if (id.isEmpty()) {
            std::unique_lock lk(m_mutex);
            m_wake.wait_for(lk, std::chrono::seconds(30), [this] { return m_kick || m_quit.load(); });
            m_kick = false;
            continue;
        }

        auto fail = [&](const QString &why) {
            qCWarning(lcOffline) << "download of" << id << "failed:" << why;
            Database::exec(db, QStringLiteral("UPDATE downloads SET state = 3, error = ?, updatedAt = ? WHERE songId = ?"),
                           {why, QDateTime::currentMSecsSinceEpoch(), id});
            report(id, Failed);
        };
        const QList<Song> songs = Store::songsByIds(db, {id});
        if (songs.isEmpty()) {
            fail(QStringLiteral("The track is gone from the library"));
            continue;
        }
        // the same recording may live on several servers: any of them will do
        QList<Song> copies = Store::copiesOf(db, songs.constFirst());
        const QList<Source> order = m_sources->all();
        auto rank = [&](const Song &c) {
            for (int i = 0; i < order.size(); ++i)
                if (order.at(i).id == c.sourceId)
                    return order.at(i).enabled ? i : 10000;
            return 10000;
        };
        std::stable_sort(copies.begin(), copies.end(), [&](const Song &a, const Song &b) { return rank(a) < rank(b); });
        const int bitRate = m_bitRate.load();
        const QString format = bitRate > 0 ? QStringLiteral("opus") : QStringLiteral("raw");
        Database::exec(db, QStringLiteral("UPDATE downloads SET state = 1, error = NULL WHERE songId = ?"), {id});
        report(id, Running);

        bool ok = false, interrupted = false;
        QString error = QStringLiteral("No server has this track");
        QString file;
        for (const Song &copy : std::as_const(copies)) {
            Credentials creds;
            if (Gid::isLocal(copy.id) || rank(copy) >= 10000 || !m_sources->credentialsFor(copy.id, &creds))
                continue;
            file = target(id, bitRate > 0 ? format : copy.suffix);
            // already streamed in this quality? then it is on the device and only has to be copied
            const QString cached = m_cache->lookup(StreamCache::key(copy.id, bitRate, format));
            if (!cached.isEmpty()) {
                QFile::remove(file);
                if ((ok = QFile::copy(cached, file)))
                    break;
            }
            const QUrl url = bitRate > 0
                ? SubsonicClient::streamUrl(creds, Gid::serverRaw(copy.id), bitRate, format)
                : SubsonicClient::url(creds, QStringLiteral("download"), {{QStringLiteral("id"), Gid::serverRaw(copy.id)}});
            const std::shared_ptr<Fetch> fetch = Fetch::start(url, file);
            qint64 reported = 0;
            while (!fetch->done() && !fetch->failed()) {
                {
                    std::unique_lock lk(m_mutex);
                    m_wake.wait_for(lk, std::chrono::milliseconds(400), [this] { return m_kick || m_quit.load(); });
                    m_kick = false;
                }
                if (m_quit.load() || !m_allowed.load() || !exists(id)) {
                    fetch->cancel();   // shutting down, mobile data now, or the user removed it
                    interrupted = true;
                    break;
                }
                if (fetch->have() - reported > 512 * 1024) {
                    reported = fetch->have();
                    Database::exec(db, QStringLiteral("UPDATE downloads SET bytes = ?, totalBytes = ? WHERE songId = ?"),
                                   {reported, qMax<qint64>(0, fetch->total()), id});
                }
            }
            ok = fetch->wait() && fetch->done();
            if (ok || interrupted)
                break;
            error = fetch->error();
            QFile::remove(file);
        }
        if (!ok && interrupted) {
            QFile::remove(file);
            if (m_quit.load())
                break;
            if (exists(id)) {   // back to the queue until the network is one we may use
                Database::exec(db, QStringLiteral("UPDATE downloads SET state = 0, bytes = 0 WHERE songId = ?"), {id});
                report(id, Queued);
            }
            continue;
        }
        if (!ok) {
            fail(error.isEmpty() ? QStringLiteral("Download failed") : error);
            continue;
        }
        if (!exists(id)) {   // removed in the last moment
            QFile::remove(file);
            continue;
        }
        const qint64 size = QFileInfo(file).size();
        Database::exec(db, QStringLiteral("UPDATE downloads SET state = 2, filePath = ?, bytes = ?, totalBytes = ?, "
                                          "error = NULL, updatedAt = ? WHERE songId = ?"),
                       {file, size, size, QDateTime::currentMSecsSinceEpoch(), id});
        report(id, Done);
    }
}
