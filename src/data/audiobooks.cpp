#include "audiobooks.h"
#include "api/subsonic.h"
#include "core/gid.h"
#include "core/text.h"
#include "database.h"
#include "settings.h"
#include "sources.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QJsonArray>
#include <QPointer>
#include <QThreadPool>

namespace {
QString keyOf(const QString &albumId) { return QStringLiteral("album:") + albumId; }

QSet<QString> findLongAlbums(QSqlDatabase &db)
{
    QSet<QString> out;
    QSqlQuery q = Database::exec(db, QStringLiteral(
        "SELECT COALESCE(groupAlbumId, albumId) FROM songs WHERE isPrimary = 1 AND albumId IS NOT NULL "
        "GROUP BY 1 HAVING COUNT(*) >= 3 AND AVG(duration) >= 1200"));
    while (q.next())
        out.insert(q.value(0).toString());
    return out;
}

bool isBook(QSqlDatabase &db, const QString &songId, const QStringList &genres, bool longTracks, const QSet<QString> &longAlbums)
{
    QSqlQuery q = Database::exec(db, QStringLiteral("SELECT genre, duration, COALESCE(groupAlbumId, albumId) FROM songs WHERE id = ?"),
                                 {songId});
    if (!q.next())
        return false;
    const QString genre = q.value(0).toString().trimmed().toLower();
    if (!genre.isEmpty() && genres.contains(genre))
        return true;
    return longTracks && q.value(1).toInt() >= 600 && longAlbums.contains(q.value(2).toString());
}

QStringList splitGenres(const QString &list)
{
    QStringList out;
    for (const QString &g : list.split(QLatin1Char(',')))
        if (!g.trimmed().isEmpty())
            out << g.trimmed().toLower();
    return out;
}

// A book is one album however many servers hold a copy of it: positions are kept under the
// merged album and point at the copy the lists show.
struct Place {
    QString songId, albumId;
};
Place canonical(QSqlDatabase &db, const QString &songId)
{
    QSqlQuery q = Database::exec(db, QStringLiteral(
        "SELECT p.id, COALESCE(p.groupAlbumId, p.albumId, p.id) FROM songs s JOIN songs p ON p.id = s.id "
        "OR (s.mergeKey != '' AND p.mergeKey = s.mergeKey) WHERE s.id = ? ORDER BY p.isPrimary DESC LIMIT 1"), {songId});
    if (q.next())
        return {q.value(0).toString(), q.value(1).toString()};
    return {songId, songId};
}
QString groupAlbum(QSqlDatabase &db, const QString &albumId)
{
    QSqlQuery q = Database::exec(db, QStringLiteral("SELECT COALESCE(groupAlbumId, albumId) FROM songs WHERE albumId = ? LIMIT 1"),
                                 {albumId});
    return q.next() ? q.value(0).toString() : albumId;
}

// The chapters of an album in playing order.
QStringList chaptersOf(QSqlDatabase &db, const QString &albumId)
{
    QStringList ids;
    QSqlQuery q = Database::exec(db, QStringLiteral("SELECT id FROM songs WHERE COALESCE(groupAlbumId, albumId) = "
                                                    "(SELECT COALESCE(groupAlbumId, albumId) FROM songs WHERE albumId = ? LIMIT 1) "
                                                    "AND isPrimary = 1 ORDER BY disc, track, title"), {albumId});
    while (q.next())
        ids << q.value(0).toString();
    return ids;
}
}

Audiobooks::Audiobooks(SourceStore *sources, Settings *settings, QObject *parent)
    : QObject(parent), m_sources(sources), m_settings(settings)
{
    connect(settings, &Settings::changed, this, &Audiobooks::changed);
}

QStringList Audiobooks::genres() const { return splitGenres(m_settings->audiobookGenres()); }

const QSet<QString> &Audiobooks::longAlbums() const
{
    if (!m_longKnown) {
        QSqlDatabase db = Database::get();
        m_longAlbums = findLongAlbums(db);
        m_longKnown = true;
    }
    return m_longAlbums;
}

void Audiobooks::libraryChanged()
{
    m_longKnown = false;
    Q_EMIT changed();
}

bool Audiobooks::isAudiobook(const QString &songId) const
{
    if (songId.isEmpty())
        return false;
    QSqlDatabase db = Database::get();
    return isBook(db, songId, genres(), m_settings->audiobookLongTracks(), longAlbums());
}

bool Audiobooks::isBookAlbum(const QString &albumId) const
{
    QSqlDatabase db = Database::get();
    const QStringList ids = chaptersOf(db, albumId);
    for (const QString &id : ids)
        if (isAudiobook(id))
            return true;
    return false;
}

void Audiobooks::savePosition(const Song &song, qint64 positionMs, bool finishedBook)
{
    if (!song.valid())
        return;
    QSqlDatabase db = Database::get();
    const Place at = canonical(db, song.id);
    Database::exec(db, QStringLiteral("INSERT OR REPLACE INTO resume_points (contextKey, songId, positionMs, finished, updatedAt) "
                                      "VALUES (?,?,?,?,?)"),
                   {keyOf(at.albumId), at.songId, positionMs, finishedBook, QDateTime::currentMSecsSinceEpoch()});
    Q_EMIT changed();
}

void Audiobooks::pushServerBookmark(const Song &song, qint64 positionMs)
{
    Credentials creds;
    if (Gid::isClientOnly(song.id) || !m_sources->credentialsFor(song.id, &creds))
        return;
    const QString raw = Gid::raw(song.id);
    QThreadPool::globalInstance()->start([creds, raw, positionMs] {
        try {
            SubsonicClient(creds).createBookmark(raw, positionMs);
        } catch (const SubsonicError &) {
            // the position is kept here; the next pause tries again
        }
    });
}

QVariantMap Audiobooks::resume(const QString &albumId) const
{
    QSqlDatabase db = Database::get();
    QString songId;
    QVariantMap m;
    {
        QSqlQuery q = Database::exec(db, QStringLiteral("SELECT r.songId, r.positionMs, r.finished, s.title FROM resume_points r "
                                                        "JOIN songs s ON s.id = r.songId WHERE r.contextKey = ?"),
                                     {keyOf(groupAlbum(db, albumId))});
        if (!q.next())
            return {};
        songId = q.value(0).toString();
        m = {{QStringLiteral("songId"), songId}, {QStringLiteral("positionMs"), q.value(1)},
             {QStringLiteral("finished"), q.value(2).toBool()}, {QStringLiteral("title"), q.value(3)}};
    }
    const QStringList chapters = chaptersOf(db, albumId);
    m.insert(QStringLiteral("chapter"), int(chapters.indexOf(songId)) + 1);
    m.insert(QStringLiteral("chapters"), int(chapters.size()));
    return m;
}

QVariantList Audiobooks::inProgress(int limit) const
{
    struct Row {
        QString albumId, name, artist, coverArt, songId;
        qint64 positionMs;
    };
    QSqlDatabase db = Database::get();
    QList<Row> rows;
    {
        QSqlQuery q = Database::exec(db, QStringLiteral(
            "SELECT a.id, a.name, a.artist, a.coverArt, r.songId, r.positionMs FROM resume_points r "
            "JOIN songs s ON s.id = r.songId JOIN albums a ON a.id = COALESCE(s.groupAlbumId, s.albumId) "
            "WHERE r.finished = 0 ORDER BY r.updatedAt DESC LIMIT ?"), {limit});
        while (q.next())
            rows.append({q.value(0).toString(), q.value(1).toString(), q.value(2).toString(), q.value(3).toString(),
                         q.value(4).toString(), q.value(5).toLongLong()});
    }
    QVariantList out;
    for (const Row &r : std::as_const(rows)) {
        if (!isAudiobook(r.songId))
            continue;   // the rules changed, or another client bookmarked ordinary music
        const QStringList chapters = chaptersOf(db, r.albumId);
        out.append(QVariantMap{{QStringLiteral("albumId"), r.albumId}, {QStringLiteral("name"), r.name},
                               {QStringLiteral("artist"), r.artist}, {QStringLiteral("coverArt"), r.coverArt},
                               {QStringLiteral("songId"), r.songId}, {QStringLiteral("positionMs"), r.positionMs},
                               {QStringLiteral("chapter"), int(chapters.indexOf(r.songId)) + 1},
                               {QStringLiteral("chapters"), int(chapters.size())}});
    }
    return out;
}

void Audiobooks::forget(const QString &albumId)
{
    QSqlDatabase db = Database::get();
    Database::exec(db, QStringLiteral("DELETE FROM resume_points WHERE contextKey = ?"), {keyOf(groupAlbum(db, albumId))});
    Q_EMIT changed();
}

QVariantList Audiobooks::bookmarks(const QString &songId) const
{
    QSqlDatabase db = Database::get();
    QVariantList out;
    QSqlQuery q = Database::exec(db, QStringLiteral("SELECT id, positionMs, note FROM bookmarks WHERE songId = ? ORDER BY positionMs"),
                                 {songId});
    while (q.next())
        out.append(QVariantMap{{QStringLiteral("id"), q.value(0)}, {QStringLiteral("positionMs"), q.value(1)},
                               {QStringLiteral("note"), q.value(2)}});
    return out;
}

void Audiobooks::addBookmark(const QString &songId, qint64 positionMs, const QString &note)
{
    QSqlDatabase db = Database::get();
    Database::exec(db, QStringLiteral("INSERT INTO bookmarks (songId, positionMs, note, createdAt) VALUES (?,?,?,?)"),
                   {songId, positionMs, note.trimmed(), QDateTime::currentMSecsSinceEpoch()});
    Q_EMIT changed();
}

void Audiobooks::deleteBookmark(qint64 id)
{
    QSqlDatabase db = Database::get();
    Database::exec(db, QStringLiteral("DELETE FROM bookmarks WHERE id = ?"), {id});
    Q_EMIT changed();
}

void Audiobooks::pullServerBookmarks()
{
    QList<Source> servers;
    for (const Source &s : m_sources->all())
        if (s.server && s.enabled)
            servers << s;
    if (servers.isEmpty())
        return;
    const QStringList genreList = genres();
    const bool longTracks = m_settings->audiobookLongTracks();
    QPointer<Audiobooks> self(this);
    QThreadPool::globalInstance()->start([self, servers, genreList, longTracks] {
        QSqlDatabase db = Database::get();
        const QSet<QString> longAlbums = findLongAlbums(db);
        bool any = false;
        for (const Source &s : servers) {
            QJsonArray list;
            try {
                SubsonicClient api(s.credentials());
                api.setTimeout(15000);
                list = api.getBookmarks();
            } catch (const SubsonicError &) {
                continue;
            }
            for (const QJsonValue &v : std::as_const(list)) {
                const QJsonObject b = v.toObject();
                const QJsonObject entry = b.value(QLatin1String("entry")).toObject();
                const QString rawId = entry.value(QLatin1String("id")).toString();
                if (rawId.isEmpty())
                    continue;
                const QString songId = Gid::of(s.id, rawId);
                // other clients bookmark ordinary music too; only books belong in "continue"
                if (!isBook(db, songId, genreList, longTracks, longAlbums))
                    continue;
                const Place at = canonical(db, songId);
                const QString key = keyOf(at.albumId);
                const qint64 changed = Text::parseIso(b.value(QLatin1String("changed")).toString());
                qint64 local = -1;
                {
                    QSqlQuery q = Database::exec(db, QStringLiteral("SELECT updatedAt FROM resume_points WHERE contextKey = ?"), {key});
                    if (q.next())
                        local = q.value(0).toLongLong();
                }
                if (local >= changed)
                    continue;
                Database::exec(db, QStringLiteral("INSERT OR REPLACE INTO resume_points (contextKey, songId, positionMs, finished, "
                                                  "updatedAt) VALUES (?,?,?,0,?)"),
                               {key, at.songId, qint64(b.value(QLatin1String("position")).toDouble()), changed});
                any = true;
            }
        }
        if (any)
            QMetaObject::invokeMethod(qApp, [self] {
                if (self)
                    Q_EMIT self->changed();
            }, Qt::QueuedConnection);
    });
}
