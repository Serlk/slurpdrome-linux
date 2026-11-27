#include "localscan.h"
#include "core/gid.h"
#include "core/text.h"
#include "database.h"
#include "store.h"
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>

extern "C" {
#include <libavformat/avformat.h>
}

namespace {
const QSet<QString> &audioSuffixes()
{
    static const QSet<QString> s{QStringLiteral("flac"), QStringLiteral("mp3"), QStringLiteral("ogg"), QStringLiteral("oga"),
                                 QStringLiteral("opus"), QStringLiteral("m4a"), QStringLiteral("aac"), QStringLiteral("wav"),
                                 QStringLiteral("wv"), QStringLiteral("ape"), QStringLiteral("aiff"), QStringLiteral("aif"),
                                 QStringLiteral("wma"), QStringLiteral("mka"), QStringLiteral("dsf"), QStringLiteral("alac"),
                                 QStringLiteral("mpc"), QStringLiteral("tta")};
    return s;
}

QString hash(const QString &s)
{
    return QString::fromLatin1(QCryptographicHash::hash(s.toUtf8(), QCryptographicHash::Sha1).toHex().left(20));
}

QString tag(const AVFormatContext *fmt, const char *key)
{
    const AVDictionaryEntry *e = av_dict_get(fmt->metadata, key, nullptr, 0);
    // Ogg and Opus keep their tags on the stream
    for (unsigned i = 0; !e && i < fmt->nb_streams; ++i)
        e = av_dict_get(fmt->streams[i]->metadata, key, nullptr, 0);
    return e ? Text::fixMojibake(QString::fromUtf8(e->value).trimmed()) : QString();
}

int leadingNumber(const QString &s)
{
    static const QRegularExpression digits(QStringLiteral("^\\s*(\\d+)"));
    const auto m = digits.match(s);
    return m.hasMatch() ? m.captured(1).toInt() : 0;
}

bool gain(const QString &s, double *out)
{
    static const QRegularExpression number(QStringLiteral("^\\s*([+-]?\\d+(?:\\.\\d+)?)"));
    const auto m = number.match(s);
    if (!m.hasMatch())
        return false;
    *out = m.captured(1).toDouble();
    return true;
}

QString iso(qint64 ms) { return ms > 0 ? QDateTime::fromMSecsSinceEpoch(ms, QTimeZone::UTC).toString(Qt::ISODateWithMs) : QString(); }
}

QStringList LocalScan::defaultFolders() { return QStandardPaths::standardLocations(QStandardPaths::MusicLocation).mid(0, 1); }

bool LocalScan::readTags(const QString &file, Tags *t)
{
    AVFormatContext *fmt = nullptr;
    if (avformat_open_input(&fmt, QFile::encodeName(file).constData(), nullptr, nullptr) < 0)
        return false;
    bool audio = false;
    if (avformat_find_stream_info(fmt, nullptr) >= 0)
        for (unsigned i = 0; i < fmt->nb_streams; ++i)
            audio = audio || fmt->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO;
    if (audio) {
        t->title = tag(fmt, "title");
        t->artist = tag(fmt, "artist");
        t->album = tag(fmt, "album");
        t->albumArtist = tag(fmt, "album_artist");
        t->genre = tag(fmt, "genre");
        t->track = leadingNumber(tag(fmt, "track"));
        t->disc = leadingNumber(tag(fmt, "disc"));
        t->year = leadingNumber(tag(fmt, "date"));
        if (t->year == 0)
            t->year = leadingNumber(tag(fmt, "year"));
        t->hasTrackGain = gain(tag(fmt, "replaygain_track_gain"), &t->trackGain);
        t->hasAlbumGain = gain(tag(fmt, "replaygain_album_gain"), &t->albumGain);
        t->durationSec = fmt->duration > 0 ? int((fmt->duration + AV_TIME_BASE / 2) / AV_TIME_BASE) : 0;
        t->bitRate = int(fmt->bit_rate / 1000);
    }
    avformat_close_input(&fmt);
    return audio;
}

QByteArray LocalScan::cover(const QString &file)
{
    QByteArray picture;
    AVFormatContext *fmt = nullptr;
    if (avformat_open_input(&fmt, QFile::encodeName(file).constData(), nullptr, nullptr) >= 0) {
        if (avformat_find_stream_info(fmt, nullptr) >= 0)
            for (unsigned i = 0; i < fmt->nb_streams && picture.isEmpty(); ++i)
                if (fmt->streams[i]->disposition & AV_DISPOSITION_ATTACHED_PIC)
                    picture = QByteArray(reinterpret_cast<const char *>(fmt->streams[i]->attached_pic.data),
                                         fmt->streams[i]->attached_pic.size);
        avformat_close_input(&fmt);
    }
    if (!picture.isEmpty())
        return picture;
    const QDir dir = QFileInfo(file).dir();
    for (const QString &name : dir.entryList({QStringLiteral("cover.*"), QStringLiteral("folder.*"), QStringLiteral("front.*"),
                                              QStringLiteral("albumart*.*")}, QDir::Files)) {
        const QString suffix = QFileInfo(name).suffix().toLower();
        if (suffix != QLatin1String("jpg") && suffix != QLatin1String("jpeg") && suffix != QLatin1String("png")
            && suffix != QLatin1String("webp"))
            continue;
        QFile f(dir.filePath(name));
        if (f.open(QIODevice::ReadOnly))
            return f.readAll();
    }
    return {};
}

int LocalScan::scan(const Source &source, const std::atomic<bool> &cancel, const SyncJob::Report &report)
{
    QSqlDatabase db = Database::get();
    const QString sid = source.id;
    const qint64 gen = QDateTime::currentMSecsSinceEpoch();
    SyncJob::Progress progress;
    progress.sourceName = source.name;
    progress.stage = SyncJob::Device;
    report(progress);

    // what is known already: unchanged files keep their row, and everything keeps the listener's marks
    struct Known { qint64 size, created, playCount, lastPlayed, starredAt; bool starred; int rating; };
    QHash<QString, Known> known;
    {
        QSqlQuery q = Database::exec(db, QStringLiteral("SELECT id, size, created, playCount, lastPlayed, starred, starredAt, rating "
                                                        "FROM songs WHERE sourceId = ?"), {sid});
        while (q.next())
            known.insert(q.value(0).toString(), {q.value(1).toLongLong(), q.value(2).toLongLong(), q.value(3).toLongLong(),
                                                 q.value(4).toLongLong(), q.value(6).toLongLong(), q.value(5).toBool(),
                                                 q.value(7).toInt()});
    }
    QStringList folders = source.folders;
    if (folders.isEmpty())
        folders = defaultFolders();

    QList<ApiSong> fresh;
    QStringList unchanged;
    QHash<QString, QString> artistNames;   // raw artist id → display name
    int seen = 0;
    QSet<QString> visited;
    for (const QString &folder : std::as_const(folders)) {
        QDirIterator it(folder, QDir::Files | QDir::Readable, QDirIterator::Subdirectories | QDirIterator::FollowSymlinks);
        while (it.hasNext()) {
            if (cancel.load())
                throw SubsonicError(SubsonicError::Cancelled, QStringLiteral("Cancelled"));
            const QFileInfo info(it.next());
            if (!audioSuffixes().contains(info.suffix().toLower()))
                continue;
            const QString path = info.canonicalFilePath();
            if (path.isEmpty() || visited.contains(path))
                continue;
            visited.insert(path);
            const QString raw = hash(path);
            const QString gid = Gid::of(sid, raw);
            const qint64 mtime = info.lastModified().toMSecsSinceEpoch();
            const auto old = known.constFind(gid);
            if (++seen % 50 == 0) {
                progress.done = seen;
                report(progress);
            }
            if (old != known.constEnd() && old->size == info.size() && old->created == mtime) {
                unchanged << gid;
                continue;
            }
            Tags t;
            if (!readTags(path, &t))
                continue;   // not audio after all
            const QString albumArtist = !t.albumArtist.isEmpty() ? t.albumArtist : t.artist;
            const QString album = t.album;
            ApiSong s;
            s.id = raw;
            s.title = t.title.isEmpty() ? info.completeBaseName() : t.title;
            s.artist = t.artist.isEmpty() ? albumArtist : t.artist;
            s.album = album;
            s.artistId = QStringLiteral("r") + hash(Text::norm(albumArtist));
            // tracks without an album tag are grouped by folder, so that they do not all end up in one "album"
            s.albumId = QStringLiteral("a") + hash(Text::norm(albumArtist) + QLatin1Char('|')
                                                   + (album.isEmpty() ? info.absolutePath() : Text::norm(album)));
            s.track = t.track;
            s.discNumber = qMax(1, t.disc);
            s.year = t.year;
            s.genre = t.genre;
            s.duration = t.durationSec;
            s.bitRate = t.bitRate;
            s.suffix = info.suffix().toLower();
            s.size = info.size();
            s.path = path;
            s.created = iso(mtime);
            s.coverArt = raw;   // resolved to the embedded picture or the folder's cover on demand
            s.hasTrackGain = t.hasTrackGain;
            s.trackGain = t.trackGain;
            s.hasAlbumGain = t.hasAlbumGain;
            s.albumGain = t.albumGain;
            if (old != known.constEnd()) {
                s.playCount = old->playCount;
                s.played = iso(old->lastPlayed);
                s.starred = old->starred ? iso(qMax<qint64>(1, old->starredAt)) : QString();
                s.userRating = old->rating;
            }
            artistNames.insert(s.artistId, albumArtist);
            fresh << s;
        }
    }
    Store::upsertSongs(db, fresh, gen, sid);
    {
        Database::Transaction tx(db);
        QSqlQuery bump(db);
        bump.prepare(QStringLiteral("UPDATE songs SET syncGen = ? WHERE id = ?"));
        for (const QString &id : std::as_const(unchanged)) {
            bump.addBindValue(gen);
            bump.addBindValue(id);
            bump.exec();
        }
        tx.commit();
    }
    Database::exec(db, QStringLiteral("DELETE FROM songs WHERE sourceId = ? AND syncGen != ?"), {sid, gen});

    // albums and artists are whatever the tracks add up to
    struct AlbumAcc { ApiAlbum a; qint64 created = 0, lastPlayed = 0; };
    QHash<QString, AlbumAcc> albums;
    QHash<QString, ApiArtist> artists;
    QHash<QString, QSet<QString>> artistAlbums;
    QHash<QString, QPair<bool, qint64>> albumStars, artistStars;
    {
        QSqlQuery q = Database::exec(db, QStringLiteral("SELECT id, starred, starredAt FROM albums WHERE sourceId = ?"), {sid});
        while (q.next())
            albumStars.insert(Gid::raw(q.value(0).toString()), {q.value(1).toBool(), q.value(2).toLongLong()});
        q = Database::exec(db, QStringLiteral("SELECT id, starred, starredAt, name FROM artists WHERE sourceId = ?"), {sid});
        while (q.next()) {
            const QString raw = Gid::raw(q.value(0).toString());
            artistStars.insert(raw, {q.value(1).toBool(), q.value(2).toLongLong()});
            if (!artistNames.contains(raw))
                artistNames.insert(raw, q.value(3).toString());
        }
    }
    QSqlQuery q = Database::exec(db, QStringLiteral("SELECT albumId, artistId, album, artist, coverArt, duration, year, genre, created, "
                                                    "playCount, lastPlayed, track FROM songs WHERE sourceId = ? ORDER BY disc, track"), {sid});
    while (q.next()) {
        const QString albumRaw = Gid::raw(q.value(0).toString()), artistRaw = Gid::raw(q.value(1).toString());
        const QString artistName = artistNames.value(artistRaw, q.value(3).toString());
        AlbumAcc &acc = albums[albumRaw];
        ApiAlbum &a = acc.a;
        if (a.id.isEmpty()) {
            a.id = albumRaw;
            a.name = q.value(2).toString();
            a.artist = artistName;
            a.artistId = artistRaw;
            a.coverArt = Gid::raw(q.value(4).toString());
        }
        ++a.songCount;
        a.duration += q.value(5).toInt();
        a.year = qMax(a.year, q.value(6).toInt());
        if (a.genre.isEmpty())
            a.genre = q.value(7).toString();
        acc.created = qMax(acc.created, q.value(8).toLongLong());
        a.playCount += q.value(9).toLongLong();
        acc.lastPlayed = qMax(acc.lastPlayed, q.value(10).toLongLong());
        ApiArtist &r = artists[artistRaw];
        if (r.id.isEmpty()) {
            r.id = artistRaw;
            r.name = artistName;
            r.coverArt = a.coverArt;
        }
        artistAlbums[artistRaw].insert(albumRaw);
    }
    QList<ApiAlbum> albumRows;
    for (auto it = albums.begin(); it != albums.end(); ++it) {
        ApiAlbum a = it->a;
        a.created = iso(it->created);
        a.played = iso(it->lastPlayed);
        const auto star = albumStars.value(a.id);
        if (star.first)
            a.starred = iso(qMax<qint64>(1, star.second));
        albumRows << a;
    }
    QList<ApiArtist> artistRows;
    for (auto it = artists.begin(); it != artists.end(); ++it) {
        ApiArtist r = *it;
        r.albumCount = int(artistAlbums.value(r.id).size());
        const auto star = artistStars.value(r.id);
        if (star.first)
            r.starred = iso(qMax<qint64>(1, star.second));
        artistRows << r;
    }
    Store::upsertAlbums(db, albumRows, gen, sid);
    Store::upsertArtists(db, artistRows, gen, sid);
    Database::exec(db, QStringLiteral("DELETE FROM albums WHERE sourceId = ? AND syncGen != ?"), {sid, gen});
    Database::exec(db, QStringLiteral("DELETE FROM artists WHERE sourceId = ? AND syncGen != ?"), {sid, gen});
    progress.done = seen;
    report(progress);
    return int(fresh.size() + unchanged.size());
}
