#include "library.h"
#include "core/gid.h"
#include "core/text.h"
#include "database.h"
#include "smart.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include "store.h"
#include "sync.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QPointer>
#include <QRegularExpression>
#include <QThreadPool>

namespace {
Library *g_library = nullptr;

// The common row shape. Columns come in the order of LibraryModel::Role.
const QString kSongCols = QStringLiteral(
    "s.id, 'song', s.title, s.artist, s.artist, s.album, COALESCE(s.groupAlbumId, s.albumId), "
    "COALESCE(s.groupArtistId, s.artistId), s.coverArt, s.track, s.disc, s.year, s.duration, 0, s.starred, "
    "s.suffix, s.bitRate, (SELECT d.state FROM downloads d WHERE d.songId = "
    "CASE WHEN instr(s.id, '#cue') > 0 THEN substr(s.id, 1, instr(s.id, '#cue') - 1) ELSE s.id END)");
const QString kAlbumCols = QStringLiteral(
    "a.id, 'album', a.name, a.artist, a.artist, a.name, a.id, COALESCE(a.groupArtistId, a.artistId), a.coverArt, "
    "0, 0, a.year, a.duration, a.songCount, a.starred, NULL, 0, NULL");
const QString kArtistCols = QStringLiteral(
    "r.id, 'artist', r.name, '', r.name, '', NULL, r.id, r.coverArt, 0, 0, 0, 0, r.albumCount, r.starred, NULL, 0, NULL");
const QString kPlaylistCols = QStringLiteral(
    "p.id, 'playlist', p.name, COALESCE(p.owner, ''), '', '', NULL, NULL, p.coverArt, 0, 0, 0, p.duration, "
    "p.songCount, 0, NULL, 0, NULL");

QStringList idList(const QString &sql, const QVariantList &args)
{
    QSqlDatabase db = Database::get();
    QSqlQuery q = Database::exec(db, sql, args);
    QStringList out;
    while (q.next())
        out << q.value(0).toString();
    return out;
}

int scalar(const QString &sql, const QVariantList &args = {})
{
    QSqlDatabase db = Database::get();
    QSqlQuery q = Database::exec(db, sql, args);
    return q.next() ? q.value(0).toInt() : 0;
}

QVariantMap rowMap(const QVariantList &row)
{
    static const char *const names[] = {"id", "type", "title", "subtitle", "artist", "album", "albumId", "artistId",
                                        "coverArt", "track", "disc", "year", "duration", "count", "starred",
                                        "suffix", "bitRate", "downloaded"};
    QVariantMap m;
    for (int i = 0; i < row.size() && i < int(std::size(names)); ++i)
        m.insert(QLatin1String(names[i]), i == 14 ? QVariant(row.at(i).toBool())
                                         : i == 17 ? QVariant(row.at(i).isNull() ? -1 : row.at(i).toInt()) : row.at(i));
    return m;
}

QVariantMap one(const QString &sql, const QString &id)
{
    QSqlDatabase db = Database::get();
    QSqlQuery q = Database::exec(db, sql, {id});
    if (!q.next())
        return {};
    QVariantList row;
    for (int i = 0; i < LibraryModel::RoleCount - LibraryModel::IdRole; ++i)
        row << q.value(i);
    return rowMap(row);
}
}

Library::Library(SourceStore *sources, QObject *parent) : QObject(parent), m_sources(sources)
{
    g_library = this;
    refresh();
}

Library *Library::instance() { return g_library; }

void Library::refresh()
{
    m_songs = scalar(QStringLiteral("SELECT COUNT(*) FROM songs WHERE isPrimary = 1"));
    m_albums = scalar(QStringLiteral("SELECT COUNT(*) FROM albums WHERE isPrimary = 1"));
    m_artists = scalar(QStringLiteral("SELECT COUNT(*) FROM artists WHERE isPrimary = 1"));
    m_playlists = scalar(QStringLiteral("SELECT COUNT(*) FROM playlists"));
    Q_EMIT changed();
}

QVariantMap Library::album(const QString &id) const
{
    return one(QStringLiteral("SELECT %1 FROM albums a WHERE a.id = ?").arg(kAlbumCols), id);
}

QVariantMap Library::artist(const QString &id) const
{
    return one(QStringLiteral("SELECT %1 FROM artists r WHERE r.id = ?").arg(kArtistCols), id);
}

QVariantMap Library::playlist(const QString &id) const
{
    return one(QStringLiteral("SELECT %1 FROM playlists p WHERE p.id = ?").arg(kPlaylistCols), id);
}

QStringList Library::albumSongIds(const QString &id) const
{
    return idList(QStringLiteral("SELECT id FROM songs WHERE COALESCE(groupAlbumId, albumId) = ? AND isPrimary = 1 "
                                 "ORDER BY disc, track, title"), {id});
}

QStringList Library::artistSongIds(const QString &id) const
{
    return idList(QStringLiteral("SELECT id FROM songs WHERE COALESCE(groupArtistId, artistId) = ? AND isPrimary = 1 "
                                 "ORDER BY year DESC, album, disc, track"), {id});
}

QStringList Library::playlistSongIds(const QString &id) const
{
    return idList(QStringLiteral("SELECT e.songId FROM playlist_entries e JOIN songs s ON s.id = e.songId "
                                 "WHERE e.playlistId = ? ORDER BY e.position"), {id});
}

QStringList Library::randomSongIds(int limit) const
{
    return idList(QStringLiteral("SELECT id FROM songs WHERE isPrimary = 1 ORDER BY RANDOM() LIMIT ?"), {limit});
}

void Library::setStarred(const QString &id, const QString &type, bool starred)
{
    const QString table = type == QLatin1String("album") ? QStringLiteral("albums")
        : type == QLatin1String("artist") ? QStringLiteral("artists") : QStringLiteral("songs");
    QSqlDatabase db = Database::get();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    // every copy of a merged entry carries the star, and every server hears about it
    QStringList ids = idList(QStringLiteral("SELECT id FROM %1 WHERE mergeKey != '' AND mergeKey = "
                                            "(SELECT mergeKey FROM %1 WHERE id = ?)").arg(table), {id});
    if (!ids.contains(id))
        ids << id;
    for (const QString &copy : std::as_const(ids)) {
        Database::exec(db, QStringLiteral("UPDATE %1 SET starred = ?, starredAt = ? WHERE id = ?").arg(table),
                       {starred, starred ? now : 0, copy});
        if (!Gid::isClientOnly(copy))
            Store::addPending(db, starred ? PendingType::Star : PendingType::Unstar, copy, type, 0);
        Q_EMIT starChanged(copy, type, starred);
    }
    SourceStore *sources = m_sources;
    QThreadPool::globalInstance()->start([sources] { SyncJob::flushPending(*sources); });
}

QString Library::formatDuration(qint64 seconds) const { return Text::duration(seconds); }

void Library::setRating(const QString &songId, int rating)
{
    rating = qBound(0, rating, 5);
    QSqlDatabase db = Database::get();
    QStringList ids = idList(QStringLiteral("SELECT id FROM songs WHERE mergeKey != '' AND mergeKey = "
                                            "(SELECT mergeKey FROM songs WHERE id = ?)"), {songId});
    if (!ids.contains(songId))
        ids << songId;
    for (const QString &copy : std::as_const(ids)) {
        Database::exec(db, QStringLiteral("UPDATE songs SET rating = ? WHERE id = ?"), {rating, copy});
        if (!Gid::isClientOnly(copy))
            Store::addPending(db, PendingType::Rate, copy, QStringLiteral("song"), rating);
        Q_EMIT ratingChanged(copy, rating);
    }
    SourceStore *sources = m_sources;
    QThreadPool::globalInstance()->start([sources] { SyncJob::flushPending(*sources); });
}

int Library::rating(const QString &songId) const { return scalar(QStringLiteral("SELECT rating FROM songs WHERE id = ?"), {songId}); }

// ---------------- server playlists ----------------

namespace {
// The id this song has on one particular server (its own, or that of a merged copy there).
QString rawOn(QSqlDatabase &db, const QString &songId, const QString &sourceId)
{
    if (Gid::source(songId) == sourceId)
        return Gid::serverRaw(songId);
    QSqlQuery q = Database::exec(db, QStringLiteral("SELECT id FROM songs WHERE sourceId = ? AND mergeKey != '' AND mergeKey = "
                                                    "(SELECT mergeKey FROM songs WHERE id = ?) LIMIT 1"), {sourceId, songId});
    return q.next() ? Gid::serverRaw(q.value(0).toString()) : QString();
}

// Brings one playlist's row and entries in line with the server.
void refreshPlaylist(SubsonicClient &api, QSqlDatabase &db, const QString &sid, const QString &raw)
{
    const ApiPlaylist full = api.getPlaylist(raw);
    const qint64 gen = QDateTime::currentMSecsSinceEpoch();
    ApiPlaylist row = full;
    row.id = raw;
    row.songCount = int(full.entries.size());
    row.duration = 0;
    for (const ApiSong &e : full.entries)
        row.duration += e.duration;
    Store::upsertPlaylists(db, {row}, gen, sid);
    // entries the library does not know yet (the sync generation of known songs stays as it is)
    QList<ApiSong> unknown;
    QStringList ids;
    for (const ApiSong &e : full.entries) {
        const QString gid = Gid::of(sid, e.id);
        ids << gid;
        QSqlQuery q = Database::exec(db, QStringLiteral("SELECT 1 FROM songs WHERE id = ?"), {gid});
        if (!q.next())
            unknown << e;
    }
    Store::upsertSongs(db, unknown, gen, sid);
    Store::replacePlaylistEntries(db, Gid::of(sid, raw), ids);
}
}

void Library::playlistJob(const QString &sourceId, std::function<QString(SubsonicClient &, QSqlDatabase &)> work)
{
    Source source;
    if (!m_sources->find(sourceId, &source) || !source.server) {
        Q_EMIT playlistDone(false, tr("This playlist's server is not set up any more"), {});
        return;
    }
    QPointer<Library> self(this);
    QThreadPool::globalInstance()->start([self, source, work] {
        QString error, playlistId;
        try {
            SubsonicClient api(source.credentials());
            api.setTimeout(20000);
            QSqlDatabase db = Database::get();
            playlistId = work(api, db);
        } catch (const SubsonicError &e) {
            error = e.message;
        }
        QMetaObject::invokeMethod(qApp, [self, error, playlistId] {
            if (!self)
                return;
            self->refresh();
            Q_EMIT self->playlistDone(error.isEmpty(), error, playlistId);
        }, Qt::QueuedConnection);
    });
}

void Library::createPlaylist(const QString &name, const QStringList &songIds)
{
    // the playlist goes to the server of its first track (or, for nothing yet, the first server)
    QString sid;
    for (const QString &id : songIds)
        if (!Gid::isLocal(id)) {
            sid = Gid::source(id);
            break;
        }
    if (sid.isEmpty())
        for (const Source &s : m_sources->enabled())
            if (s.server) {
                sid = s.id;
                break;
            }
    playlistJob(sid, [name, songIds, sid](SubsonicClient &api, QSqlDatabase &db) {
        QStringList raws;
        for (const QString &id : songIds) {
            const QString raw = rawOn(db, id, sid);
            if (!raw.isEmpty())
                raws << raw;
        }
        const QString raw = api.createPlaylist(name.trimmed(), raws);
        if (raw.isEmpty())
            throw SubsonicError(SubsonicError::Generic, QStringLiteral("The server did not create the playlist"));
        refreshPlaylist(api, db, sid, raw);
        return Gid::of(sid, raw);
    });
}

void Library::addToPlaylist(const QString &playlistId, const QStringList &songIds)
{
    const QString sid = Gid::source(playlistId);
    playlistJob(sid, [playlistId, songIds, sid](SubsonicClient &api, QSqlDatabase &db) {
        QStringList raws;
        for (const QString &id : songIds) {
            const QString raw = rawOn(db, id, sid);
            if (!raw.isEmpty())
                raws << raw;
        }
        if (raws.isEmpty())
            throw SubsonicError(SubsonicError::Generic, QStringLiteral("These tracks are not on the playlist's server"));
        api.updatePlaylist(Gid::raw(playlistId), {}, raws, {});
        refreshPlaylist(api, db, sid, Gid::raw(playlistId));
        return playlistId;
    });
}

void Library::removeFromPlaylist(const QString &playlistId, int index)
{
    const QString sid = Gid::source(playlistId);
    playlistJob(sid, [playlistId, index, sid](SubsonicClient &api, QSqlDatabase &db) {
        api.updatePlaylist(Gid::raw(playlistId), {}, {}, {index});
        refreshPlaylist(api, db, sid, Gid::raw(playlistId));
        return playlistId;
    });
}

void Library::renamePlaylist(const QString &playlistId, const QString &name)
{
    const QString sid = Gid::source(playlistId);
    playlistJob(sid, [playlistId, name, sid](SubsonicClient &api, QSqlDatabase &db) {
        api.updatePlaylist(Gid::raw(playlistId), name.trimmed(), {}, {});
        refreshPlaylist(api, db, sid, Gid::raw(playlistId));
        return playlistId;
    });
}

void Library::deletePlaylist(const QString &playlistId)
{
    playlistJob(Gid::source(playlistId), [playlistId](SubsonicClient &api, QSqlDatabase &db) {
        api.deletePlaylist(Gid::raw(playlistId));
        Database::exec(db, QStringLiteral("DELETE FROM playlists WHERE id = ?"), {playlistId});
        Database::exec(db, QStringLiteral("DELETE FROM playlist_entries WHERE playlistId = ?"), {playlistId});
        Database::exec(db, QStringLiteral("DELETE FROM offline_pins WHERE kind = 'playlist' AND targetId = ?"), {playlistId});
        return QString();
    });
}

void Library::fetchSimilarArtists(const QString &artistId)
{
    Credentials creds;
    if (!m_sources->credentialsFor(artistId, &creds))
        return;
    QPointer<Library> self(this);
    QThreadPool::globalInstance()->start([self, creds, artistId] {
        QVariantList found;
        try {
            SubsonicClient api(creds);
            api.setTimeout(8000);
            QSqlDatabase db = Database::get();
            const QString sid = Gid::source(artistId);
            for (const QString &raw : api.getSimilarArtistIds(Gid::raw(artistId))) {
                // show the entry that represents this artist in the merged library
                QSqlQuery q = Database::exec(db, QStringLiteral("SELECT %1 FROM artists r WHERE r.isPrimary = 1 AND r.mergeKey = "
                                                                "(SELECT mergeKey FROM artists WHERE id = ?)").arg(kArtistCols),
                                             {Gid::of(sid, raw)});
                if (!q.next())
                    continue;
                QVariantList row;
                for (int i = 0; i < LibraryModel::RoleCount - LibraryModel::IdRole; ++i)
                    row << q.value(i);
                found << rowMap(row);
            }
        } catch (const SubsonicError &) {
        }
        QMetaObject::invokeMethod(qApp, [self, artistId, found] {
            if (self)
                Q_EMIT self->similarArtists(artistId, found);
        }, Qt::QueuedConnection);
    });
}

// ---------------- playlists on this device ----------------

namespace {
// The tracks of a device playlist that still exist, in order: (position, song id). An entry
// whose track is gone resolves to another copy of the same recording, if there is one.
const QString kLocalResolved = QStringLiteral(
    "COALESCE((SELECT x.id FROM songs x WHERE x.id = e.songId), "
    "(SELECT x.id FROM songs x WHERE e.mergeKey LIKE 'so:%' AND x.mergeKey = e.mergeKey ORDER BY x.isPrimary DESC LIMIT 1))");

struct LocalEntry {
    QString songId, mergeKey;
};

QList<LocalEntry> localEntries(QSqlDatabase &db, qint64 id)
{
    QList<LocalEntry> out;
    QSqlQuery q = Database::exec(db, QStringLiteral("SELECT songId, mergeKey FROM local_playlist_entries WHERE playlistId = ? "
                                                    "ORDER BY position"), {id});
    while (q.next())
        out.append({q.value(0).toString(), q.value(1).toString()});
    return out;
}

// Positions (in the stored list) of the entries a page shows: its row n is entry rows[n].
QList<int> shownRows(QSqlDatabase &db, qint64 id)
{
    QList<int> rows;
    QSqlQuery q = Database::exec(db, QStringLiteral("SELECT e.position FROM local_playlist_entries e WHERE e.playlistId = ? "
                                                    "AND %1 IS NOT NULL ORDER BY e.position").arg(kLocalResolved), {id});
    while (q.next())
        rows << q.value(0).toInt();
    return rows;
}

void writeLocalEntries(QSqlDatabase &db, qint64 id, const QList<LocalEntry> &entries)
{
    Database::Transaction tx(db);
    Database::exec(db, QStringLiteral("DELETE FROM local_playlist_entries WHERE playlistId = ?"), {id});
    QSqlQuery q(db);
    q.prepare(QStringLiteral("INSERT INTO local_playlist_entries (playlistId, position, songId, mergeKey) VALUES (?,?,?,?)"));
    for (int i = 0; i < entries.size(); ++i) {
        q.addBindValue(id);
        q.addBindValue(i);
        q.addBindValue(entries.at(i).songId);
        q.addBindValue(entries.at(i).mergeKey);
        q.exec();
    }
    Database::exec(db, QStringLiteral("UPDATE local_playlists SET updatedAt = ? WHERE id = ?"),
                   {QDateTime::currentMSecsSinceEpoch(), id});
    tx.commit();
}

QList<LocalEntry> entriesFor(QSqlDatabase &db, const QStringList &songIds)
{
    QList<LocalEntry> out;
    for (const QString &id : songIds) {
        QSqlQuery q = Database::exec(db, QStringLiteral("SELECT mergeKey FROM songs WHERE id = ?"), {id});
        if (q.next())
            out.append({id, q.value(0).toString()});
    }
    return out;
}
}

QVariantMap Library::localPlaylist(const QString &id) const
{
    QSqlDatabase db = Database::get();
    QSqlQuery q = Database::exec(db, QStringLiteral(
        "SELECT p.name, (SELECT COUNT(*) FROM local_playlist_entries e WHERE e.playlistId = p.id AND %1 IS NOT NULL), "
        "(SELECT COALESCE(SUM(s.duration), 0) FROM local_playlist_entries e JOIN songs s ON s.id = %1 WHERE e.playlistId = p.id), "
        "(SELECT s.coverArt FROM local_playlist_entries e JOIN songs s ON s.id = %1 WHERE e.playlistId = p.id ORDER BY e.position LIMIT 1) "
        "FROM local_playlists p WHERE p.id = ?").arg(kLocalResolved), {id.toLongLong()});
    if (!q.next())
        return {};
    return {{QStringLiteral("id"), id}, {QStringLiteral("name"), q.value(0)}, {QStringLiteral("count"), q.value(1)},
            {QStringLiteral("duration"), q.value(2)}, {QStringLiteral("coverArt"), q.value(3).toString()}};
}

QVariantList Library::localPlaylists() const
{
    QSqlDatabase db = Database::get();
    QVariantList out;
    QSqlQuery q = Database::exec(db, QStringLiteral(
        "SELECT p.id, p.name, (SELECT COUNT(*) FROM local_playlist_entries e WHERE e.playlistId = p.id) "
        "FROM local_playlists p ORDER BY p.name COLLATE NOCASE"));
    while (q.next())
        out.append(QVariantMap{{QStringLiteral("id"), q.value(0).toString()}, {QStringLiteral("name"), q.value(1)},
                               {QStringLiteral("count"), q.value(2)}});
    return out;
}

QStringList Library::localPlaylistSongIds(const QString &id) const
{
    return idList(QStringLiteral("SELECT %1 FROM local_playlist_entries e WHERE e.playlistId = ? AND %1 IS NOT NULL "
                                 "ORDER BY e.position").arg(kLocalResolved), {id.toLongLong()});
}

QString Library::createLocalPlaylist(const QString &name, const QStringList &songIds)
{
    QSqlDatabase db = Database::get();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QSqlQuery q = Database::exec(db, QStringLiteral("INSERT INTO local_playlists (name, createdAt, updatedAt) VALUES (?,?,?)"),
                                 {name.trimmed(), now, now});
    const qint64 id = q.lastInsertId().toLongLong();
    q.finish();
    writeLocalEntries(db, id, entriesFor(db, songIds));
    Q_EMIT changed();
    return QString::number(id);
}

void Library::addToLocalPlaylist(const QString &id, const QStringList &songIds)
{
    QSqlDatabase db = Database::get();
    writeLocalEntries(db, id.toLongLong(), localEntries(db, id.toLongLong()) + entriesFor(db, songIds));
    Q_EMIT changed();
}

void Library::removeFromLocalPlaylist(const QString &id, int index)
{
    QSqlDatabase db = Database::get();
    const QList<int> rows = shownRows(db, id.toLongLong());
    QList<LocalEntry> entries = localEntries(db, id.toLongLong());
    if (index < 0 || index >= rows.size() || rows.at(index) >= entries.size())
        return;
    entries.removeAt(rows.at(index));
    writeLocalEntries(db, id.toLongLong(), entries);
    Q_EMIT changed();
}

void Library::moveInLocalPlaylist(const QString &id, int from, int to)
{
    QSqlDatabase db = Database::get();
    const QList<int> rows = shownRows(db, id.toLongLong());
    QList<LocalEntry> entries = localEntries(db, id.toLongLong());
    if (from < 0 || to < 0 || from >= rows.size() || to >= rows.size() || from == to || rows.last() >= entries.size())
        return;
    entries.move(rows.at(from), rows.at(to));
    writeLocalEntries(db, id.toLongLong(), entries);
    Q_EMIT changed();
}

void Library::renameLocalPlaylist(const QString &id, const QString &name)
{
    if (name.trimmed().isEmpty())
        return;
    QSqlDatabase db = Database::get();
    Database::exec(db, QStringLiteral("UPDATE local_playlists SET name = ?, updatedAt = ? WHERE id = ?"),
                   {name.trimmed(), QDateTime::currentMSecsSinceEpoch(), id.toLongLong()});
    Q_EMIT changed();
}

void Library::deleteLocalPlaylist(const QString &id)
{
    QSqlDatabase db = Database::get();
    {
        Database::Transaction tx(db);
        Database::exec(db, QStringLiteral("DELETE FROM local_playlist_entries WHERE playlistId = ?"), {id.toLongLong()});
        Database::exec(db, QStringLiteral("DELETE FROM local_playlists WHERE id = ?"), {id.toLongLong()});
        Database::exec(db, QStringLiteral("DELETE FROM offline_pins WHERE kind = 'localplaylist' AND targetId = ?"), {id});
        tx.commit();
    }
    Q_EMIT changed();
}

QString Library::importServerPlaylist(const QString &playlistId)
{
    const QVariantMap p = playlist(playlistId);
    if (p.isEmpty())
        return {};
    return createLocalPlaylist(p.value(QStringLiteral("title")).toString(), playlistSongIds(playlistId));
}

void Library::exportLocalPlaylist(const QString &id, const QString &sourceId)
{
    Source source;
    const QString name = localPlaylist(id).value(QStringLiteral("name")).toString();
    if (name.isEmpty() || !m_sources->find(sourceId, &source) || !source.server) {
        Q_EMIT playlistExported(false, tr("This playlist's server is not set up any more"), 0, 0);
        return;
    }
    const QStringList songIds = localPlaylistSongIds(id);
    QPointer<Library> self(this);
    QThreadPool::globalInstance()->start([self, source, name, songIds] {
        QString error;
        int missing = 0;
        QStringList raws;
        try {
            QSqlDatabase db = Database::get();
            for (const QString &songId : songIds) {
                const QString raw = Gid::isVirtual(songId) ? QString() : rawOn(db, songId, source.id);
                if (raw.isEmpty())
                    ++missing;   // this server has no copy of it
                else
                    raws << raw;
            }
            SubsonicClient api(source.credentials());
            api.setTimeout(20000);
            const QString created = api.createPlaylist(name, raws);
            if (!created.isEmpty())
                refreshPlaylist(api, db, source.id, created);
        } catch (const SubsonicError &e) {
            error = e.message;
        }
        QMetaObject::invokeMethod(qApp, [self, error, added = int(raws.size()), missing] {
            if (!self)
                return;
            self->refresh();
            Q_EMIT self->playlistExported(error.isEmpty(), error, added, missing);
        }, Qt::QueuedConnection);
    });
}

// ---------------- smart playlists ----------------

QVariantMap Library::smartPlaylist(const QString &id) const
{
    QSqlDatabase db = Database::get();
    QString name, spec;
    if (!Smart::load(db, id.toLongLong(), &name, &spec))
        return {};
    return {{QStringLiteral("id"), id}, {QStringLiteral("name"), name}, {QStringLiteral("spec"), spec}};
}

QString Library::saveSmartPlaylist(const QString &id, const QString &name, const QString &specJson)
{
    QSqlDatabase db = Database::get();
    const qint64 saved = Smart::save(db, id.toLongLong(), name.trimmed(), specJson);
    Q_EMIT changed();
    return QString::number(saved);
}

void Library::deleteSmartPlaylist(const QString &id)
{
    QSqlDatabase db = Database::get();
    Smart::remove(db, id.toLongLong());
    Q_EMIT changed();
}

QStringList Library::smartSongIds(const QString &id) const
{
    QSqlDatabase db = Database::get();
    QString spec;
    return Smart::load(db, id.toLongLong(), nullptr, &spec) ? Smart::evaluateIds(db, spec) : QStringList();
}

int Library::smartMatchCount(const QString &specJson) const
{
    QJsonObject spec = QJsonDocument::fromJson(specJson.toUtf8()).object();
    spec.insert(QLatin1String("limit"), 0);
    const Smart::Query c = Smart::compile(spec, QDateTime::currentMSecsSinceEpoch(), true);
    return scalar(QStringLiteral("SELECT COUNT(*) FROM songs s WHERE s.isPrimary = 1") + c.where, c.args);
}

QVariantList Library::smartFields() const
{
    const QHash<QString, QString> labels{
        {QStringLiteral("TITLE"), tr("Title")}, {QStringLiteral("ARTIST"), tr("Artist")}, {QStringLiteral("ALBUM"), tr("Album")},
        {QStringLiteral("GENRE"), tr("Genre")}, {QStringLiteral("FORMAT"), tr("Format")}, {QStringLiteral("YEAR"), tr("Year")},
        {QStringLiteral("RATING"), tr("Rating")}, {QStringLiteral("PLAY_COUNT"), tr("Play count")},
        {QStringLiteral("DURATION"), tr("Duration, sec")}, {QStringLiteral("BITRATE"), tr("Bitrate, kbps")},
        {QStringLiteral("BPM"), QStringLiteral("BPM")}, {QStringLiteral("STARRED"), tr("Favourite")},
        {QStringLiteral("DOWNLOADED"), tr("Downloaded")}, {QStringLiteral("ADDED"), tr("Added")},
        {QStringLiteral("PLAYED"), tr("Played")}};
    QVariantList out;
    for (const QString &f : Smart::fields())
        out << QVariantMap{{QStringLiteral("code"), f}, {QStringLiteral("label"), labels.value(f, f)},
                           {QStringLiteral("type"), Smart::fieldType(f)}};
    return out;
}

QVariantList Library::smartOps(const QString &type) const
{
    const QHash<QString, QString> labels{
        {QStringLiteral("CONTAINS"), tr("contains")}, {QStringLiteral("NOT_CONTAINS"), tr("does not contain")},
        {QStringLiteral("IS"), tr("is")}, {QStringLiteral("IS_NOT"), tr("is not")},
        {QStringLiteral("STARTS_WITH"), tr("starts with")}, {QStringLiteral("GT"), tr("greater than")},
        {QStringLiteral("LT"), tr("less than")}, {QStringLiteral("BETWEEN"), tr("between")},
        {QStringLiteral("TRUE"), tr("yes")}, {QStringLiteral("FALSE"), tr("no")},
        {QStringLiteral("IN_LAST"), tr("in the last N days")}, {QStringLiteral("NOT_IN_LAST"), tr("not in the last N days")},
        {QStringLiteral("NEVER"), tr("never")}};
    QVariantList out;
    for (const QString &op : Smart::opsFor(type))
        out << QVariantMap{{QStringLiteral("code"), op}, {QStringLiteral("label"), labels.value(op, op)}};
    return out;
}

QVariantList Library::smartSorts() const
{
    const QHash<QString, QString> labels{
        {QStringLiteral("RANDOM"), tr("Random")}, {QStringLiteral("TITLE"), tr("By title")},
        {QStringLiteral("ARTIST"), tr("By artist")}, {QStringLiteral("ALBUM"), tr("By album")},
        {QStringLiteral("ADDED"), tr("Newest first")}, {QStringLiteral("YEAR"), tr("By year")},
        {QStringLiteral("PLAYS"), tr("Most played first")}, {QStringLiteral("LAST_PLAYED"), tr("Recently played first")},
        {QStringLiteral("RATING"), tr("By rating")}, {QStringLiteral("DURATION"), tr("Longest first")}};
    QVariantList out;
    for (const QString &sort : Smart::sorts())
        out << QVariantMap{{QStringLiteral("code"), sort}, {QStringLiteral("label"), labels.value(sort, sort)}};
    return out;
}

QVariantList Library::smartTemplates() const
{
    // ready-made starting points, the same ones as in the Android app
    const QList<QPair<QString, QString>> list{
        {tr("Loved but forgotten"), QStringLiteral(R"({"matchAll":true,"rules":[{"field":"STARRED","op":"TRUE","value":""},{"field":"PLAYED","op":"NOT_IN_LAST","value":"60"}],"sort":"RANDOM","limit":100})")},
        {tr("Never played"), QStringLiteral(R"({"matchAll":true,"rules":[{"field":"PLAYED","op":"NEVER","value":""}],"sort":"RANDOM","limit":100})")},
        {tr("Fresh arrivals"), QStringLiteral(R"({"matchAll":true,"rules":[{"field":"ADDED","op":"IN_LAST","value":"30"}],"sort":"ADDED","limit":200})")},
        {tr("Top rated"), QStringLiteral(R"({"matchAll":true,"rules":[{"field":"RATING","op":"GT","value":"3"}],"sort":"RANDOM","limit":200})")},
        {tr("Lossless"), QStringLiteral(R"({"matchAll":false,"rules":[{"field":"FORMAT","op":"IS","value":"flac"},{"field":"FORMAT","op":"IS","value":"alac"},{"field":"FORMAT","op":"IS","value":"wav"}],"sort":"ARTIST","limit":0})")},
        {tr("The 2000s"), QStringLiteral(R"({"matchAll":true,"rules":[{"field":"YEAR","op":"BETWEEN","value":"2000..2009"}],"sort":"RANDOM","limit":100})")}};
    QVariantList out;
    for (const auto &t : list)
        out << QVariantMap{{QStringLiteral("name"), t.first}, {QStringLiteral("spec"), t.second}};
    return out;
}

// ---------------- LibraryModel ----------------

LibraryModel::LibraryModel(QObject *parent) : QAbstractListModel(parent)
{
    if (Library *lib = Library::instance()) {
        connect(lib, &Library::changed, this, &LibraryModel::reload);
        connect(lib, &Library::starChanged, this, &LibraryModel::onStar);
        connect(lib, &Library::downloadChanged, this, &LibraryModel::onDownload);
    }
}

void LibraryModel::set(QString &field, const QString &value)
{
    if (field == value)
        return;
    field = value;
    Q_EMIT queryChanged();
    if (m_complete)
        reload();
}

void LibraryModel::setSongIds(const QStringList &ids)
{
    if (m_songIds == ids)
        return;
    m_songIds = ids;
    Q_EMIT queryChanged();
    if (m_complete)
        reload();
}

void LibraryModel::setLimit(int v)
{
    if (m_limit == v)
        return;
    m_limit = v;
    Q_EMIT queryChanged();
    if (m_complete)
        reload();
}

void LibraryModel::componentComplete()
{
    m_complete = true;
    reload();
}

QString LibraryModel::sql(QVariantList *args) const
{
    const QString like = QLatin1Char('%') + Text::norm(m_filter) + QLatin1Char('%');
    const bool filtered = !Text::norm(m_filter).isEmpty();
    QString q;
    if (m_kind == QLatin1String("albums") || m_kind == QLatin1String("artistAlbums")) {
        q = QStringLiteral("SELECT %1 FROM albums a WHERE a.isPrimary = 1").arg(kAlbumCols);
        if (m_kind == QLatin1String("artistAlbums")) {
            q += QStringLiteral(" AND COALESCE(a.groupArtistId, a.artistId) = ?");
            args->append(m_arg);
        }
        if (filtered) {
            q += QStringLiteral(" AND a.search LIKE ?");
            args->append(like);
        }
        if (m_sort == QLatin1String("recent"))
            q += QStringLiteral(" ORDER BY a.created DESC, a.search");
        else if (m_sort == QLatin1String("year") || m_kind == QLatin1String("artistAlbums"))
            q += QStringLiteral(" ORDER BY a.year DESC, a.search");
        else if (m_sort == QLatin1String("artist"))
            q += QStringLiteral(" ORDER BY a.artist COLLATE NOCASE, a.year, a.search");
        else if (m_sort == QLatin1String("played"))
            q += QStringLiteral(" AND a.lastPlayed > 0 ORDER BY a.lastPlayed DESC");
        else if (m_sort == QLatin1String("mostPlayed"))
            q += QStringLiteral(" AND a.playCount > 0 ORDER BY a.playCount DESC");
        else if (m_sort == QLatin1String("starred"))
            q += QStringLiteral(" AND a.starred = 1 ORDER BY a.starredAt DESC");
        else if (m_sort == QLatin1String("random"))
            q += QStringLiteral(" ORDER BY RANDOM()");
        else
            q += QStringLiteral(" ORDER BY a.search");
    } else if (m_kind == QLatin1String("artists")) {
        q = QStringLiteral("SELECT %1 FROM artists r WHERE r.isPrimary = 1").arg(kArtistCols);
        if (filtered) {
            q += QStringLiteral(" AND r.search LIKE ?");
            args->append(like);
        }
        q += m_sort == QLatin1String("starred") ? QStringLiteral(" AND r.starred = 1 ORDER BY r.starredAt DESC")
                                                : QStringLiteral(" ORDER BY r.search");
    } else if (m_kind == QLatin1String("playlists")) {
        // smart playlists first, then those on this device, then the servers' own
        const QString localCols = QStringLiteral(
            "'device~' || p.id, 'local', p.name, '', '', '', NULL, NULL, NULL, 0, 0, 0, 0, "
            "(SELECT COUNT(*) FROM local_playlist_entries e WHERE e.playlistId = p.id), 0, NULL, 0, NULL");
        QString local = QStringLiteral("SELECT %1 FROM local_playlists p").arg(localCols);
        const QString smartCols = QStringLiteral(
            "'smart~' || p.id, 'smart' AS kind, p.name AS title, '', '', '', NULL, NULL, NULL, 0, 0, 0, 0, 0, 0, NULL, 0, NULL");
        QString smart = QStringLiteral("SELECT %1 FROM smart_playlists p").arg(smartCols);
        QString server = QStringLiteral("SELECT %1 FROM playlists p").arg(kPlaylistCols);
        if (filtered) {
            const QString pattern = QStringLiteral("(?i)") + QRegularExpression::escape(m_filter.trimmed());
            smart += QStringLiteral(" WHERE p.name REGEXP ?");
            server += QStringLiteral(" WHERE p.name REGEXP ?");
            local += QStringLiteral(" WHERE p.name REGEXP ?");
            args->append(pattern);
            args->append(pattern);
            args->append(pattern);
        }
        q = QStringLiteral("SELECT * FROM (%1 UNION ALL %2 UNION ALL %3) ORDER BY CASE kind WHEN 'smart' THEN 0 WHEN 'local' THEN 1 "
                           "ELSE 2 END, title COLLATE NOCASE")
                .arg(smart, local, server);
    } else if (m_kind == QLatin1String("smartSongs")) {
        QSqlDatabase db = Database::get();
        QString spec;
        if (!Smart::load(db, m_arg.toLongLong(), nullptr, &spec))
            return {};
        const Smart::Query c = Smart::compile(QJsonDocument::fromJson(spec.toUtf8()).object(), QDateTime::currentMSecsSinceEpoch());
        q = QStringLiteral("SELECT %1 FROM songs s WHERE s.isPrimary = 1").arg(kSongCols) + c.where
            + QStringLiteral(" ORDER BY ") + c.order;
        args->append(c.args);
        if (c.limit > 0)
            q += QStringLiteral(" LIMIT %1").arg(c.limit);
    } else if (m_kind == QLatin1String("list")) {
        if (m_songIds.isEmpty())
            return {};
        // a temporary ranking table in the query itself keeps the given order
        QStringList rows;
        for (int i = 0; i < m_songIds.size(); ++i) {
            rows << QStringLiteral("(?, %1)").arg(i);
            args->append(m_songIds.at(i));
        }
        q = QStringLiteral("WITH wanted(id, pos) AS (VALUES %1) SELECT %2 FROM wanted w JOIN songs s ON s.id = w.id ORDER BY w.pos")
                .arg(rows.join(QLatin1Char(',')), kSongCols);
    } else if (m_kind == QLatin1String("genres")) {
        q = QStringLiteral("SELECT s.genre, 'genre', s.genre, '', '', '', NULL, NULL, MIN(s.coverArt), 0, 0, 0, 0, COUNT(*), 0, "
                           "NULL, 0, NULL FROM songs s WHERE s.isPrimary = 1 AND s.genre IS NOT NULL AND s.genre != ''");
        if (filtered) {
            q += QStringLiteral(" AND s.genre REGEXP ?");
            args->append(QStringLiteral("(?i)") + QRegularExpression::escape(m_filter.trimmed()));
        }
        q += QStringLiteral(" GROUP BY s.genre ORDER BY COUNT(*) DESC, s.genre");
    } else if (m_kind == QLatin1String("genreSongs")) {
        q = QStringLiteral("SELECT %1 FROM songs s WHERE s.isPrimary = 1 AND s.genre = ? ORDER BY s.artist COLLATE NOCASE, "
                           "s.year, s.album, s.disc, s.track").arg(kSongCols);
        args->append(m_arg);
    } else if (m_kind == QLatin1String("localSongs")) {
        q = QStringLiteral("SELECT %1 FROM local_playlist_entries e JOIN songs s ON s.id = %2 WHERE e.playlistId = ? "
                           "ORDER BY e.position").arg(kSongCols, kLocalResolved);
        args->append(m_arg.toLongLong());
    } else if (m_kind == QLatin1String("playlistSongs")) {
        q = QStringLiteral("SELECT %1 FROM playlist_entries e JOIN songs s ON s.id = e.songId WHERE e.playlistId = ? "
                           "ORDER BY e.position").arg(kSongCols);
        args->append(m_arg);
    } else if (m_kind == QLatin1String("albumSongs")) {
        q = QStringLiteral("SELECT %1 FROM songs s WHERE COALESCE(s.groupAlbumId, s.albumId) = ? AND s.isPrimary = 1 "
                           "ORDER BY s.disc, s.track, s.title").arg(kSongCols);
        args->append(m_arg);
    } else if (m_kind == QLatin1String("artistSongs")) {
        q = QStringLiteral("SELECT %1 FROM songs s WHERE COALESCE(s.groupArtistId, s.artistId) = ? AND s.isPrimary = 1 "
                           "ORDER BY s.playCount DESC, s.rating DESC, s.year DESC, s.album, s.disc, s.track").arg(kSongCols);
        args->append(m_arg);
    } else if (m_kind == QLatin1String("songs")) {
        q = QStringLiteral("SELECT %1 FROM songs s WHERE s.isPrimary = 1").arg(kSongCols);
        if (filtered) {
            q += QStringLiteral(" AND s.search LIKE ?");
            args->append(like);
        }
        if (m_sort == QLatin1String("recent"))
            q += QStringLiteral(" ORDER BY s.created DESC, s.album, s.disc, s.track");
        else if (m_sort == QLatin1String("played"))
            q += QStringLiteral(" AND s.lastPlayed > 0 ORDER BY s.lastPlayed DESC");
        else if (m_sort == QLatin1String("mostPlayed"))
            q += QStringLiteral(" AND s.playCount > 0 ORDER BY s.playCount DESC");
        else if (m_sort == QLatin1String("starred"))
            q += QStringLiteral(" AND s.starred = 1 ORDER BY s.starredAt DESC");
        else if (m_sort == QLatin1String("downloaded"))
            q += QStringLiteral(" AND s.id IN (SELECT songId FROM downloads) ORDER BY s.artist COLLATE NOCASE, s.album, "
                                "s.disc, s.track");
        else if (m_sort == QLatin1String("random"))
            q += QStringLiteral(" ORDER BY RANDOM()");
        else if (filtered)   // a search: titles that start with the words first, then the favourites
            q += QStringLiteral(" ORDER BY CASE WHEN s.search LIKE ? THEN 0 ELSE 1 END, s.playCount DESC, s.search"),
                args->append(Text::norm(m_filter) + QLatin1Char('%'));
        else
            q += QStringLiteral(" ORDER BY s.search");
    } else {
        return {};
    }
    if (m_limit > 0)
        q += QStringLiteral(" LIMIT %1").arg(m_limit);
    return q;
}

void LibraryModel::reload()
{
    QVariantList args;
    const QString q = sql(&args);
    beginResetModel();
    m_rows.clear();
    m_query = QSqlQuery();
    m_more = false;
    int count = 0;
    if (!q.isEmpty()) {
        QSqlDatabase db = Database::get();
        count = scalar(QStringLiteral("SELECT COUNT(*) FROM (%1)").arg(q), args);
        m_query = Database::exec(db, q, args);
        m_more = m_query.isActive();
    }
    endResetModel();
    if (m_more)
        fetchMore({});
    if (count != m_count) {
        m_count = count;
        Q_EMIT countChanged();
    }
}

int LibraryModel::rowCount(const QModelIndex &parent) const { return parent.isValid() ? 0 : int(m_rows.size()); }

bool LibraryModel::canFetchMore(const QModelIndex &parent) const { return !parent.isValid() && m_more; }

void LibraryModel::fetchMore(const QModelIndex &parent)
{
    if (parent.isValid() || !m_more)
        return;
    QList<QVariantList> batch;
    while (batch.size() < 200) {
        if (!m_query.next()) {
            m_more = false;
            m_query.finish();
            break;
        }
        QVariantList row;
        row.reserve(RoleCount - IdRole);
        for (int i = 0; i < RoleCount - IdRole; ++i)
            row << m_query.value(i);
        batch << row;
    }
    if (batch.isEmpty())
        return;
    beginInsertRows({}, int(m_rows.size()), int(m_rows.size() + batch.size()) - 1);
    m_rows += batch;
    endInsertRows();
}

QVariant LibraryModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_rows.size() || role < IdRole || role >= RoleCount)
        return {};
    const QVariant v = m_rows.at(index.row()).at(role - IdRole);
    if (role == StarredRole)
        return v.toBool();
    if (role == DownloadRole)
        return v.isNull() ? -1 : v.toInt();
    if (role == TrackRole || role == DiscRole || role == YearRole || role == DurationRole || role == CountRole
        || role == BitRateRole)
        return v.toInt();
    return v.isNull() ? QVariant(QString()) : v;
}

QHash<int, QByteArray> LibraryModel::roleNames() const
{
    return {{IdRole, "id"}, {TypeRole, "type"}, {TitleRole, "title"}, {SubtitleRole, "subtitle"},
            {ArtistRole, "artist"}, {AlbumRole, "album"}, {AlbumIdRole, "albumId"}, {ArtistIdRole, "artistId"},
            {CoverArtRole, "coverArt"}, {TrackRole, "track"}, {DiscRole, "disc"}, {YearRole, "year"},
            {DurationRole, "duration"}, {CountRole, "count"}, {StarredRole, "starred"}, {SuffixRole, "suffix"},
            {BitRateRole, "bitRate"}, {DownloadRole, "downloaded"}};
}

QStringList LibraryModel::ids() const
{
    QVariantList args;
    const QString q = sql(&args);
    if (q.isEmpty())
        return {};
    if (!m_more) {   // everything is loaded: keep exactly the order on screen (matters for "random")
        QStringList out;
        for (const QVariantList &row : m_rows)
            out << row.at(0).toString();
        return out;
    }
    return idList(q, args);
}

QVariantMap LibraryModel::get(int row) const
{
    return row >= 0 && row < m_rows.size() ? rowMap(m_rows.at(row)) : QVariantMap();
}

void LibraryModel::onStar(const QString &id, const QString &type, bool starred)
{
    for (int i = 0; i < m_rows.size(); ++i) {
        QVariantList &row = m_rows[i];
        if (row.at(0).toString() == id && row.at(1).toString() == type) {
            row[StarredRole - IdRole] = starred;
            Q_EMIT dataChanged(index(i), index(i), {StarredRole});
        }
    }
}

void LibraryModel::onDownload(const QString &songId, int state)
{
    if (songId.isEmpty() || m_sort == QLatin1String("downloaded")) {
        reload();   // the list of downloads itself, or a change to all of them
        return;
    }
    for (int i = 0; i < m_rows.size(); ++i) {
        QVariantList &row = m_rows[i];
        if (row.at(0).toString() == songId && row.at(1).toString() == QLatin1String("song")) {
            row[DownloadRole - IdRole] = state < 0 ? QVariant() : QVariant(state);
            Q_EMIT dataChanged(index(i), index(i), {DownloadRole});
        }
    }
}
