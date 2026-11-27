#include "deduper.h"
#include "cue.h"
#include "core/gid.h"
#include "core/text.h"
#include "database.h"
#include <QHash>
#include <QSet>

namespace {
struct ArtistRow { QString id, sourceId, name, mergeKey; int albumCount; bool isPrimary; };
struct AlbumRow {
    QString id, sourceId, name, artist, artistId, mergeKey, groupArtistId;
    int songCount, duration;
    bool isPrimary;
};
struct SongRow {
    QString id, sourceId, title, artist, albumId, artistId, suffix, mergeKey, groupAlbumId, groupArtistId;
    int track, disc, duration, bitRate;
    bool isPrimary;
};

int qualityScore(const SongRow &s)
{
    static const QSet<QString> lossless{QStringLiteral("flac"), QStringLiteral("alac"), QStringLiteral("wav"),
                                        QStringLiteral("aiff"), QStringLiteral("ape"), QStringLiteral("wv"),
                                        QStringLiteral("dsf")};
    return (lossless.contains(s.suffix.toLower()) ? 10000 : 0) + s.bitRate;
}
}

Deduper::Result Deduper::run(QSqlDatabase &db, const QStringList &sourceOrder, bool merge)
{
    auto rank = [&](const QString &sid) {
        const int i = int(sourceOrder.indexOf(sid));
        if (sid == Gid::LocalSource)
            return -1;
        return i >= 0 ? i : 1000;
    };

    QList<ArtistRow> artists;
    QList<AlbumRow> albums;
    QList<SongRow> songs;
    {
        QSqlQuery q = Database::exec(db, QStringLiteral("SELECT id, sourceId, name, mergeKey, albumCount, isPrimary FROM artists"));
        while (q.next())
            artists.append({q.value(0).toString(), q.value(1).toString(), q.value(2).toString(),
                            q.value(3).toString(), q.value(4).toInt(), q.value(5).toBool()});
        q = Database::exec(db, QStringLiteral("SELECT id, sourceId, name, artist, artistId, mergeKey, groupArtistId, "
                                              "songCount, duration, isPrimary FROM albums"));
        while (q.next())
            albums.append({q.value(0).toString(), q.value(1).toString(), q.value(2).toString(), q.value(3).toString(),
                           q.value(4).toString(), q.value(5).toString(), q.value(6).toString(), q.value(7).toInt(),
                           q.value(8).toInt(), q.value(9).toBool()});
        q = Database::exec(db, QStringLiteral("SELECT id, sourceId, title, artist, albumId, artistId, suffix, mergeKey, "
                                              "groupAlbumId, groupArtistId, track, disc, duration, bitRate, isPrimary "
                                              "FROM songs"));
        while (q.next())
            songs.append({q.value(0).toString(), q.value(1).toString(), q.value(2).toString(), q.value(3).toString(),
                          q.value(4).toString(), q.value(5).toString(), q.value(6).toString(), q.value(7).toString(),
                          q.value(8).toString(), q.value(9).toString(), q.value(10).toInt(), q.value(11).toInt(),
                          q.value(12).toInt(), q.value(13).toInt(), q.value(14).toBool()});
    }

    // ---- artists: by normalised name
    QHash<QString, QString> artistKey;          // id → key
    QHash<QString, const ArtistRow *> artistBest;   // key → representative
    QHash<QString, QString> artistByName;       // normalised name → representative id
    for (const ArtistRow &a : artists) {
        const QString key = merge ? QStringLiteral("ar:") + Text::norm(a.name) : QStringLiteral("id:") + a.id;
        artistKey.insert(a.id, key);
        const ArtistRow *&best = artistBest[key];
        if (!best || rank(a.sourceId) < rank(best->sourceId)
            || (rank(a.sourceId) == rank(best->sourceId) && a.albumCount > best->albumCount))
            best = &a;
    }
    for (const ArtistRow &a : artists)
        artistByName.insert(Text::norm(a.name), artistBest.value(artistKey.value(a.id))->id);
    auto repArtistFor = [&](const QString &id, const QString &name) -> QString {
        if (!id.isEmpty()) {
            const auto it = artistKey.constFind(id);
            if (it != artistKey.constEnd())
                return artistBest.value(*it)->id;
        }
        return merge ? artistByName.value(Text::norm(name)) : id;
    };

    // ---- albums: by album artist + cleaned title
    QHash<QString, QString> albumKey;
    QHash<QString, const AlbumRow *> albumBest;
    for (const AlbumRow &a : albums) {
        const QString key = merge
            ? QStringLiteral("al:") + Text::norm(a.artist) + QLatin1Char('|') + Text::norm(Text::cleanEdition(a.name))
            : QStringLiteral("id:") + a.id;
        albumKey.insert(a.id, key);
        const AlbumRow *&best = albumBest[key];
        if (!best || rank(a.sourceId) < rank(best->sourceId)
            || (rank(a.sourceId) == rank(best->sourceId) && a.songCount > best->songCount))
            best = &a;
    }

    // ---- songs: album group + disc/track/title (or artist/title/duration when untagged)
    QHash<QString, QString> songKey;
    QHash<QString, const SongRow *> songBest;
    for (const SongRow &s : songs) {
        QString key;
        if (!merge) {
            key = QStringLiteral("id:") + s.id;
        } else {
            const QString ak = albumKey.value(s.albumId);
            const QString title = Text::norm(Text::cleanEdition(s.title));
            if (!ak.isEmpty() && s.track > 0)
                key = QStringLiteral("so:%1|%2|%3|%4").arg(ak).arg(s.disc).arg(s.track).arg(title);
            else
                key = QStringLiteral("so:%1|%2|%3").arg(Text::norm(s.artist), title).arg(s.duration / 10);
        }
        songKey.insert(s.id, key);
        const SongRow *&best = songBest[key];
        if (!best || rank(s.sourceId) < rank(best->sourceId)
            || (rank(s.sourceId) == rank(best->sourceId) && qualityScore(s) > qualityScore(*best)))
            best = &s;
    }

    Result res;
    res.songs = int(songs.size());
    res.unique = int(songBest.size());

    Database::Transaction tx(db);
    struct Totals { int count = 0, duration = 0; };
    QHash<QString, Totals> primarySongsByAlbum;
    QSqlQuery mark(db);
    mark.prepare(QStringLiteral("UPDATE songs SET mergeKey=?, isPrimary=?, groupAlbumId=?, groupArtistId=? WHERE id=?"));
    for (const SongRow &s : songs) {
        const QString key = songKey.value(s.id);
        const bool primary = songBest.value(key)->id == s.id;
        QString gAlbum = s.albumId;
        const auto ak = albumKey.constFind(s.albumId);
        if (ak != albumKey.constEnd())
            gAlbum = albumBest.value(*ak)->id;
        const QString gArtist = repArtistFor(s.artistId, s.artist);
        if (primary && !gAlbum.isEmpty()) {
            Totals &t = primarySongsByAlbum[gAlbum];
            ++t.count;
            t.duration += s.duration;
        }
        if (s.mergeKey != key || s.isPrimary != primary || s.groupAlbumId != gAlbum || s.groupArtistId != gArtist) {
            mark.addBindValue(key);
            mark.addBindValue(primary);
            mark.addBindValue(gAlbum.isEmpty() ? QVariant() : QVariant(gAlbum));
            mark.addBindValue(gArtist.isEmpty() ? QVariant() : QVariant(gArtist));
            mark.addBindValue(s.id);
            mark.exec();
            ++res.changed;
        }
    }

    QHash<QString, int> primaryAlbumsByArtist;
    mark.prepare(QStringLiteral("UPDATE albums SET mergeKey=?, isPrimary=?, groupArtistId=?, songCount=?, duration=? WHERE id=?"));
    for (const AlbumRow &a : albums) {
        const QString key = albumKey.value(a.id);
        const bool primary = albumBest.value(key)->id == a.id;
        const QString gArtist = repArtistFor(a.artistId, a.artist);
        const auto tracks = primary ? primarySongsByAlbum.constFind(a.id) : primarySongsByAlbum.constEnd();
        const bool known = tracks != primarySongsByAlbum.constEnd();
        const int count = known ? tracks->count : a.songCount;
        const int duration = known ? tracks->duration : a.duration;
        if (primary && !gArtist.isEmpty())
            ++primaryAlbumsByArtist[gArtist];
        if (a.mergeKey != key || a.isPrimary != primary || a.groupArtistId != gArtist || a.songCount != count
            || a.duration != duration) {
            mark.addBindValue(key);
            mark.addBindValue(primary);
            mark.addBindValue(gArtist.isEmpty() ? QVariant() : QVariant(gArtist));
            mark.addBindValue(count);
            mark.addBindValue(duration);
            mark.addBindValue(a.id);
            mark.exec();
            ++res.changed;
        }
    }

    mark.prepare(QStringLiteral("UPDATE artists SET mergeKey=?, isPrimary=?, albumCount=? WHERE id=?"));
    for (const ArtistRow &r : artists) {
        const QString key = artistKey.value(r.id);
        const bool primary = artistBest.value(key)->id == r.id;
        const int count = primary ? primaryAlbumsByArtist.value(r.id, r.albumCount) : r.albumCount;
        if (r.mergeKey != key || r.isPrimary != primary || r.albumCount != count) {
            mark.addBindValue(key);
            mark.addBindValue(primary);
            mark.addBindValue(count);
            mark.addBindValue(r.id);
            mark.exec();
            ++res.changed;
        }
    }
    CueSplitter::hideImages(db);
    tx.commit();
    return res;
}
