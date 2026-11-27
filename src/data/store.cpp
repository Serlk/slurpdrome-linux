#include "store.h"
#include "core/gid.h"
#include "core/text.h"
#include "database.h"
#include <QDateTime>
#include <QFileInfo>
#include <QHash>
#include <QSqlError>
#include <QSqlRecord>

namespace {
QVariant orNull(const QString &s) { return s.isEmpty() ? QVariant() : QVariant(s); }

// "INSERT … ON CONFLICT(id) DO UPDATE" over the synced columns only: what the deduper wrote
// (mergeKey, isPrimary, group ids) survives a re-sync.
QString upsertSql(const QString &table, const QStringList &cols)
{
    QStringList marks, sets;
    for (const QString &c : cols) {
        marks << QStringLiteral("?");
        if (c != QLatin1String("id"))
            sets << QStringLiteral("%1=excluded.%1").arg(c);
    }
    return QStringLiteral("INSERT INTO %1 (%2) VALUES (%3) ON CONFLICT(id) DO UPDATE SET %4")
        .arg(table, cols.join(QLatin1Char(',')), marks.join(QLatin1Char(',')), sets.join(QLatin1Char(',')));
}

bool run(QSqlQuery &q)
{
    if (q.exec())
        return true;
    qWarning("slurpdrome.db: %s", qPrintable(q.lastError().text()));
    return false;
}

Song readSong(const QSqlQuery &q)
{
    const QSqlRecord r = q.record();
    auto s = [&](const char *n) { return q.value(r.indexOf(QLatin1String(n))).toString(); };
    auto v = [&](const char *n) { return q.value(r.indexOf(QLatin1String(n))); };
    Song o;
    o.id = s("id");
    o.sourceId = s("sourceId");
    o.title = s("title");
    o.album = s("album");
    o.albumId = s("albumId");
    o.artist = s("artist");
    o.artistId = s("artistId");
    o.coverArt = s("coverArt");
    o.suffix = s("suffix");
    o.path = s("path");
    o.mergeKey = s("mergeKey");
    o.track = v("track").toInt();
    o.disc = v("disc").toInt();
    o.year = v("year").toInt();
    o.duration = v("duration").toInt();
    o.bitRate = v("bitRate").toInt();
    o.rating = v("rating").toInt();
    o.starred = v("starred").toBool();
    o.hasTrackGain = !v("trackGain").isNull();
    o.trackGain = v("trackGain").toDouble();
    o.hasAlbumGain = !v("albumGain").isNull();
    o.albumGain = v("albumGain").toDouble();
    o.clipStartMs = v("clipStartMs").toLongLong();
    o.clipEndMs = v("clipEndMs").toLongLong();
    return o;
}
}

void Store::upsertSongs(QSqlDatabase &db, const QList<ApiSong> &songs, qint64 gen, const QString &sid)
{
    if (songs.isEmpty())
        return;
    static const QStringList cols{
        QStringLiteral("id"), QStringLiteral("sourceId"), QStringLiteral("title"), QStringLiteral("album"),
        QStringLiteral("albumId"), QStringLiteral("artist"), QStringLiteral("artistId"), QStringLiteral("track"),
        QStringLiteral("disc"), QStringLiteral("year"), QStringLiteral("genre"), QStringLiteral("duration"),
        QStringLiteral("bitRate"), QStringLiteral("suffix"), QStringLiteral("contentType"), QStringLiteral("size"),
        QStringLiteral("coverArt"), QStringLiteral("created"), QStringLiteral("playCount"),
        QStringLiteral("lastPlayed"), QStringLiteral("starred"), QStringLiteral("starredAt"),
        QStringLiteral("rating"), QStringLiteral("bpm"), QStringLiteral("trackGain"), QStringLiteral("albumGain"),
        QStringLiteral("syncGen"), QStringLiteral("path"), QStringLiteral("search")};
    Database::Transaction tx(db);
    QSqlQuery q(db);
    q.prepare(upsertSql(QStringLiteral("songs"), cols));
    for (const ApiSong &s : songs) {
        QString title = s.title.trimmed().isEmpty()
            ? (s.path.isEmpty() ? s.id : QFileInfo(s.path).fileName()) : s.title;
        q.addBindValue(Gid::of(sid, s.id));
        q.addBindValue(sid);
        q.addBindValue(Text::fixMojibake(title));
        q.addBindValue(Text::fixMojibake(s.album));
        q.addBindValue(orNull(Gid::ofOrNull(sid, s.albumId)));
        q.addBindValue(Text::fixMojibake(s.artist));
        q.addBindValue(orNull(Gid::ofOrNull(sid, s.artistId)));
        q.addBindValue(s.track);
        q.addBindValue(s.discNumber);
        q.addBindValue(s.year);
        q.addBindValue(orNull(s.genre.trimmed()));
        q.addBindValue(s.duration);
        q.addBindValue(s.bitRate);
        q.addBindValue(orNull(s.suffix));
        q.addBindValue(orNull(s.contentType));
        q.addBindValue(s.size);
        q.addBindValue(orNull(Gid::ofOrNull(sid, s.coverArt)));
        q.addBindValue(Text::parseIso(s.created));
        q.addBindValue(s.playCount);
        q.addBindValue(Text::parseIso(s.played));
        q.addBindValue(!s.starred.isEmpty());
        q.addBindValue(Text::parseIso(s.starred));
        q.addBindValue(s.userRating);
        q.addBindValue(s.bpm);
        q.addBindValue(s.hasTrackGain ? QVariant(s.trackGain) : QVariant());
        q.addBindValue(s.hasAlbumGain ? QVariant(s.albumGain) : QVariant());
        q.addBindValue(gen);
        q.addBindValue(orNull(s.path));
        q.addBindValue(Text::norm(Text::fixMojibake(title) + QLatin1Char(' ') + Text::fixMojibake(s.artist) + QLatin1Char(' ')
                                  + Text::fixMojibake(s.album)));
        run(q);
    }
    tx.commit();
}

void Store::upsertAlbums(QSqlDatabase &db, const QList<ApiAlbum> &albums, qint64 gen, const QString &sid)
{
    if (albums.isEmpty())
        return;
    static const QStringList cols{
        QStringLiteral("id"), QStringLiteral("sourceId"), QStringLiteral("name"), QStringLiteral("artist"),
        QStringLiteral("artistId"), QStringLiteral("coverArt"), QStringLiteral("songCount"),
        QStringLiteral("duration"), QStringLiteral("year"), QStringLiteral("genre"), QStringLiteral("created"),
        QStringLiteral("playCount"), QStringLiteral("lastPlayed"), QStringLiteral("starred"),
        QStringLiteral("starredAt"), QStringLiteral("rating"), QStringLiteral("syncGen"), QStringLiteral("search")};
    Database::Transaction tx(db);
    QSqlQuery q(db);
    q.prepare(upsertSql(QStringLiteral("albums"), cols));
    for (const ApiAlbum &a : albums) {
        q.addBindValue(Gid::of(sid, a.id));
        q.addBindValue(sid);
        q.addBindValue(Text::fixMojibake(a.name));
        q.addBindValue(Text::fixMojibake(a.artist));
        q.addBindValue(orNull(Gid::ofOrNull(sid, a.artistId)));
        q.addBindValue(orNull(Gid::ofOrNull(sid, a.coverArt)));
        q.addBindValue(a.songCount);
        q.addBindValue(a.duration);
        q.addBindValue(a.year);
        q.addBindValue(orNull(a.genre.trimmed()));
        q.addBindValue(Text::parseIso(a.created));
        q.addBindValue(a.playCount);
        q.addBindValue(Text::parseIso(a.played));
        q.addBindValue(!a.starred.isEmpty());
        q.addBindValue(Text::parseIso(a.starred));
        q.addBindValue(a.userRating);
        q.addBindValue(gen);
        q.addBindValue(Text::norm(Text::fixMojibake(a.name) + QLatin1Char(' ') + Text::fixMojibake(a.artist)));
        run(q);
    }
    tx.commit();
}

void Store::upsertArtists(QSqlDatabase &db, const QList<ApiArtist> &artists, qint64 gen, const QString &sid)
{
    if (artists.isEmpty())
        return;
    static const QStringList cols{
        QStringLiteral("id"), QStringLiteral("sourceId"), QStringLiteral("name"), QStringLiteral("albumCount"),
        QStringLiteral("coverArt"), QStringLiteral("imageUrl"), QStringLiteral("starred"),
        QStringLiteral("starredAt"), QStringLiteral("rating"), QStringLiteral("syncGen"), QStringLiteral("search")};
    Database::Transaction tx(db);
    QSqlQuery q(db);
    q.prepare(upsertSql(QStringLiteral("artists"), cols));
    for (const ApiArtist &a : artists) {
        q.addBindValue(Gid::of(sid, a.id));
        q.addBindValue(sid);
        q.addBindValue(Text::fixMojibake(a.name));
        q.addBindValue(a.albumCount);
        q.addBindValue(orNull(Gid::ofOrNull(sid, a.coverArt)));
        q.addBindValue(orNull(a.imageUrl));
        q.addBindValue(!a.starred.isEmpty());
        q.addBindValue(Text::parseIso(a.starred));
        q.addBindValue(a.userRating);
        q.addBindValue(gen);
        q.addBindValue(Text::norm(Text::fixMojibake(a.name)));
        run(q);
    }
    tx.commit();
}

void Store::upsertPlaylists(QSqlDatabase &db, const QList<ApiPlaylist> &playlists, qint64 gen, const QString &sid)
{
    if (playlists.isEmpty())
        return;
    static const QStringList cols{
        QStringLiteral("id"), QStringLiteral("sourceId"), QStringLiteral("name"), QStringLiteral("comment"),
        QStringLiteral("owner"), QStringLiteral("songCount"), QStringLiteral("duration"),
        QStringLiteral("coverArt"), QStringLiteral("changed"), QStringLiteral("syncGen")};
    Database::Transaction tx(db);
    QSqlQuery q(db);
    q.prepare(upsertSql(QStringLiteral("playlists"), cols));
    for (const ApiPlaylist &p : playlists) {
        q.addBindValue(Gid::of(sid, p.id));
        q.addBindValue(sid);
        q.addBindValue(p.name);
        q.addBindValue(orNull(p.comment));
        q.addBindValue(orNull(p.owner));
        q.addBindValue(p.songCount);
        q.addBindValue(p.duration);
        q.addBindValue(orNull(Gid::ofOrNull(sid, p.coverArt)));
        q.addBindValue(Text::parseIso(p.changed));
        q.addBindValue(gen);
        run(q);
    }
    tx.commit();
}

void Store::replacePlaylistEntries(QSqlDatabase &db, const QString &playlistId, const QStringList &songIds)
{
    Database::Transaction tx(db);
    Database::exec(db, QStringLiteral("DELETE FROM playlist_entries WHERE playlistId = ?"), {playlistId});
    QSqlQuery q(db);
    q.prepare(QStringLiteral("INSERT INTO playlist_entries (playlistId, position, songId) VALUES (?,?,?)"));
    int pos = 0;
    for (const QString &id : songIds) {
        q.addBindValue(playlistId);
        q.addBindValue(pos++);
        q.addBindValue(id);
        run(q);
    }
    tx.commit();
}

void Store::deleteStale(QSqlDatabase &db, const QString &sid, qint64 gen)
{
    Database::Transaction tx(db);
    // the tracks of split album images are not something a source lists: CueSplitter keeps them
    Database::exec(db, QStringLiteral("DELETE FROM songs WHERE sourceId = ? AND syncGen != ? AND id NOT LIKE '%#cue%'"), {sid, gen});
    Database::exec(db, QStringLiteral("DELETE FROM albums WHERE sourceId = ? AND syncGen != ? AND instr(id, '~cue:') = 0"), {sid, gen});
    for (const char *t : {"artists", "playlists"})
        Database::exec(db, QStringLiteral("DELETE FROM %1 WHERE sourceId = ? AND syncGen != ?").arg(QLatin1String(t)),
                       {sid, gen});
    tx.commit();
}

void Store::purgeSource(QSqlDatabase &db, const QString &sid)
{
    Database::Transaction tx(db);
    for (const char *t : {"songs", "albums", "artists", "playlists"})
        Database::exec(db, QStringLiteral("DELETE FROM %1 WHERE sourceId = ?").arg(QLatin1String(t)), {sid});
    tx.commit();
    deleteOrphanEntries(db);
}

void Store::deleteOrphanEntries(QSqlDatabase &db)
{
    Database::exec(db, QStringLiteral("DELETE FROM playlist_entries WHERE playlistId NOT IN (SELECT id FROM playlists)"));
}

QList<Song> Store::songsByIds(QSqlDatabase &db, const QStringList &ids)
{
    QHash<QString, Song> found;
    for (qsizetype from = 0; from < ids.size(); from += 500) {
        const QStringList chunk = ids.mid(from, 500);
        QStringList marks;
        QVariantList args;
        for (const QString &id : chunk) {
            marks << QStringLiteral("?");
            args << id;
        }
        QSqlQuery q = Database::exec(
            db, QStringLiteral("SELECT * FROM songs WHERE id IN (%1)").arg(marks.join(QLatin1Char(','))), args);
        while (q.next()) {
            Song s = readSong(q);
            found.insert(s.id, s);
        }
    }
    QList<Song> out;
    out.reserve(ids.size());
    for (const QString &id : ids) {
        const auto it = found.constFind(id);
        if (it != found.constEnd())
            out.append(*it);
    }
    return out;
}

QList<Song> Store::copiesOf(QSqlDatabase &db, const Song &song)
{
    QList<Song> out{song};
    if (song.mergeKey.isEmpty())
        return out;
    QSqlQuery q = Database::exec(db, QStringLiteral("SELECT * FROM songs WHERE mergeKey = ? AND id != ?"),
                                 {song.mergeKey, song.id});
    while (q.next())
        out.append(readSong(q));
    return out;
}

void Store::addPending(QSqlDatabase &db, const QString &type, const QString &targetId, const QString &kind,
                       qint64 value)
{
    Database::exec(db,
                   QStringLiteral("INSERT INTO pending_actions (type, targetId, targetKind, value, createdAt) "
                                  "VALUES (?,?,?,?,?)"),
                   {type, targetId, kind, value, QDateTime::currentMSecsSinceEpoch()});
}

void Store::markPlayed(QSqlDatabase &db, const Song &song, qint64 at)
{
    Database::exec(db, QStringLiteral("UPDATE songs SET playCount = playCount + 1, lastPlayed = ? WHERE id = ?"),
                   {at, song.id});
    if (!song.albumId.isEmpty())
        Database::exec(db,
                       QStringLiteral("UPDATE albums SET playCount = playCount + 1, lastPlayed = ? "
                                      "WHERE id = ? OR id = (SELECT groupAlbumId FROM songs WHERE id = ?)"),
                       {at, song.albumId, song.id});
}

QString Store::meta(QSqlDatabase &db, const QString &key, const QString &fallback)
{
    QSqlQuery q = Database::exec(db, QStringLiteral("SELECT value FROM meta WHERE key = ?"), {key});
    return q.next() ? q.value(0).toString() : fallback;
}

void Store::setMeta(QSqlDatabase &db, const QString &key, const QString &value)
{
    Database::exec(db, QStringLiteral("INSERT OR REPLACE INTO meta (key, value) VALUES (?,?)"), {key, value});
}
