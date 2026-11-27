#pragma once
#include "api/subsonic.h"
#include <QSqlDatabase>
#include <QStringList>

// A track as the player needs it.
struct Song {
    QString id, sourceId, title, album, albumId, artist, artistId, coverArt, suffix, path, mergeKey;
    int track = 0, disc = 0, year = 0, duration = 0, bitRate = 0, rating = 0;
    bool starred = false;
    bool hasTrackGain = false, hasAlbumGain = false;
    double trackGain = 0, albumGain = 0;
    qint64 clipStartMs = 0, clipEndMs = 0;
    bool valid() const { return !id.isEmpty(); }
};

namespace PendingType {
inline const QString Star = QStringLiteral("star");
inline const QString Unstar = QStringLiteral("unstar");
inline const QString Rate = QStringLiteral("rate");
inline const QString Scrobble = QStringLiteral("scrobble");
}

// Row-level reads and writes shared by sync, the deduper, the library and the player.
// Every function works on the connection it is given (so: on the calling thread's own).
namespace Store {
void upsertSongs(QSqlDatabase &db, const QList<ApiSong> &songs, qint64 gen, const QString &sid);
void upsertAlbums(QSqlDatabase &db, const QList<ApiAlbum> &albums, qint64 gen, const QString &sid);
void upsertArtists(QSqlDatabase &db, const QList<ApiArtist> &artists, qint64 gen, const QString &sid);
void upsertPlaylists(QSqlDatabase &db, const QList<ApiPlaylist> &playlists, qint64 gen, const QString &sid);
void replacePlaylistEntries(QSqlDatabase &db, const QString &playlistId, const QStringList &songIds);
void deleteStale(QSqlDatabase &db, const QString &sid, qint64 gen);
void purgeSource(QSqlDatabase &db, const QString &sid);
void deleteOrphanEntries(QSqlDatabase &db);

// Songs in the order of ids; unknown ids are skipped.
QList<Song> songsByIds(QSqlDatabase &db, const QStringList &ids);
// Every copy of the same recording (one per source), the given song first.
QList<Song> copiesOf(QSqlDatabase &db, const Song &song);

void addPending(QSqlDatabase &db, const QString &type, const QString &targetId, const QString &kind, qint64 value);
void markPlayed(QSqlDatabase &db, const Song &song, qint64 at);

QString meta(QSqlDatabase &db, const QString &key, const QString &fallback = {});
void setMeta(QSqlDatabase &db, const QString &key, const QString &value);
}
