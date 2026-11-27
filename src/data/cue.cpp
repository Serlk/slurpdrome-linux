#include "cue.h"
#include "api/subsonic.h"
#include "core/gid.h"
#include "core/text.h"
#include "database.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLoggingCategory>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSqlQuery>
#include <QSqlRecord>
#include <QStringDecoder>
#include <QTimer>

Q_LOGGING_CATEGORY(lcCue, "slurpdrome.cue")

namespace {
constexpr int kMinSeconds = 600;
constexpr qint64 kMaxMetadata = 48LL * 1024 * 1024;   // pictures included; a file with more is not looked into

QString trackName(int n) { return QCoreApplication::translate("Cue", "Track %1").arg(n); }

QString unquote(QString s)
{
    s = s.trimmed();
    if (s.size() >= 2 && s.startsWith(QLatin1Char('"')) && s.endsWith(QLatin1Char('"')))
        s = s.mid(1, s.size() - 2);
    return s.trimmed();
}

int yearOf(const QString &date) { return date.left(4).toInt(); }

quint64 be(const QByteArray &b, qsizetype at, int bytes)
{
    quint64 v = 0;
    for (int i = 0; i < bytes; ++i)
        v = (v << 8) | quint8(b.at(at + i));
    return v;
}
}

QJsonObject CueAlbum::toJson() const
{
    QJsonArray arr;
    for (const CueTrack &t : tracks)
        arr.append(QJsonObject{{QStringLiteral("number"), t.number}, {QStringLiteral("title"), t.title},
                               {QStringLiteral("performer"), t.performer}, {QStringLiteral("startMs"), t.startMs},
                               {QStringLiteral("endMs"), t.endMs}});
    return {{QStringLiteral("title"), title}, {QStringLiteral("performer"), performer}, {QStringLiteral("year"), year},
            {QStringLiteral("genre"), genre}, {QStringLiteral("tracks"), arr}};
}

CueAlbum CueAlbum::fromJson(const QJsonObject &o)
{
    CueAlbum a;
    a.title = o.value(QLatin1String("title")).toString();
    a.performer = o.value(QLatin1String("performer")).toString();
    a.genre = o.value(QLatin1String("genre")).toString();
    a.year = o.value(QLatin1String("year")).toInt();
    const QJsonArray arr = o.value(QLatin1String("tracks")).toArray();
    for (const QJsonValue &v : arr) {
        const QJsonObject t = v.toObject();
        a.tracks.append({t.value(QLatin1String("number")).toInt(), t.value(QLatin1String("title")).toString(),
                         t.value(QLatin1String("performer")).toString(),
                         qint64(t.value(QLatin1String("startMs")).toDouble()),
                         qint64(t.value(QLatin1String("endMs")).toDouble())});
    }
    return a;
}

QString CueSheet::decode(const QByteArray &bytes)
{
    QByteArray data = bytes;
    if (data.startsWith("\xEF\xBB\xBF"))
        data.remove(0, 3);
    QStringDecoder utf8(QStringDecoder::Utf8);
    const QString text = utf8(data);
    if (!utf8.hasError())
        return text;
    // Windows-1251: 0x80 … 0xBF by table, 0xC0 … 0xFF are А … я in order
    static const char16_t high[64] = {0x0402, 0x0403, 0x201A, 0x0453, 0x201E, 0x2026, 0x2020, 0x2021, 0x20AC, 0x2030, 0x0409, 0x2039, 0x040A, 0x040C, 0x040B, 0x040F, 0x0452, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0xFFFD, 0x2122, 0x0459, 0x203A, 0x045A, 0x045C, 0x045B, 0x045F, 0x00A0, 0x040E, 0x045E, 0x0408, 0x00A4, 0x0490, 0x00A6, 0x00A7, 0x0401, 0x00A9, 0x0404, 0x00AB, 0x00AC, 0x00AD, 0x00AE, 0x0407, 0x00B0, 0x00B1, 0x0406, 0x0456, 0x0491, 0x00B5, 0x00B6, 0x00B7, 0x0451, 0x2116, 0x0454, 0x00BB, 0x0458, 0x0405, 0x0455, 0x0457};
    QString out;
    out.reserve(data.size());
    for (const char c : std::as_const(data)) {
        const quint8 b = quint8(c);
        out.append(b < 0x80 ? QChar(b) : b < 0xC0 ? QChar(high[b - 0x80]) : QChar(0x0410 + (b - 0xC0)));
    }
    return out;
}

CueAlbum CueSheet::parseText(const QString &text, qint64 totalMs, const QHash<QString, QString> &tags)
{
    struct T {
        int n;
        QString title, performer;
        qint64 start = -1;
    };
    CueAlbum album;
    QList<T> tracks;
    static const QRegularExpression spaces(QStringLiteral("\\s+"));
    const QStringList lines = text.split(QRegularExpression(QStringLiteral("[\\r\\n]+")));
    for (const QString &raw : lines) {
        const QString line = raw.trimmed();
        auto is = [&](const char *word) { return line.startsWith(QLatin1String(word), Qt::CaseInsensitive); };
        T *cur = tracks.isEmpty() ? nullptr : &tracks.last();
        if (is("TRACK ")) {
            bool ok = false;
            const int n = line.split(spaces).value(1).toInt(&ok);
            if (ok)
                tracks.append({n, {}, {}, -1});
        } else if (is("TITLE ")) {
            (cur ? cur->title : album.title) = unquote(line.mid(6));
        } else if (is("PERFORMER ")) {
            (cur ? cur->performer : album.performer) = unquote(line.mid(10));
        } else if (is("REM DATE ")) {
            if (const int y = yearOf(unquote(line.mid(9))); y > 0)
                album.year = y;
        } else if (is("REM GENRE ")) {
            album.genre = unquote(line.mid(10));
        } else if (is("INDEX 01 ") && cur) {
            const QStringList p = line.mid(9).trimmed().split(QLatin1Char(':'));
            cur->start = p.value(0).toLongLong() * 60000 + p.value(1).toLongLong() * 1000 + p.value(2).toLongLong() * 1000 / 75;
        }
    }
    tracks.removeIf([](const T &t) { return t.start < 0; });
    std::stable_sort(tracks.begin(), tracks.end(), [](const T &a, const T &b) { return a.start < b.start; });
    if (tracks.size() < 2)
        return {};
    if (album.title.isEmpty())
        album.title = tags.value(QStringLiteral("ALBUM"));
    if (album.performer.isEmpty())
        album.performer = tags.value(QStringLiteral("ARTIST"));
    if (album.year <= 0)
        album.year = yearOf(tags.value(QStringLiteral("DATE")));
    if (album.genre.isEmpty())
        album.genre = tags.value(QStringLiteral("GENRE"));
    for (qsizetype i = 0; i < tracks.size(); ++i) {
        const T &t = tracks.at(i);
        const qint64 end = i + 1 < tracks.size() ? tracks.at(i + 1).start : totalMs;
        if (end <= t.start)
            continue;   // a sheet longer than its file
        album.tracks.append({t.n, t.title.isEmpty() ? trackName(t.n) : t.title, t.performer, t.start, end});
    }
    if (!album.valid())
        return {};
    return album;
}

CueAlbum CueSheet::fromFlac(const std::function<QByteArray(qint64)> &read, const std::function<bool(qint64)> &skip,
                            qint64 totalMs)
{
    if (read(4) != "fLaC")
        return {};
    qint64 sampleRate = 44100;
    QString textCue;
    QHash<QString, QString> tags;
    QList<QPair<int, qint64>> native;   // (track number, sample offset)
    qint64 seen = 0;
    for (;;) {
        const QByteArray h = read(4);
        if (h.size() < 4)
            break;
        const bool last = quint8(h.at(0)) & 0x80;
        const int type = quint8(h.at(0)) & 0x7F;
        const qint64 len = qint64(be(h, 1, 3));
        seen += len;
        if (seen > kMaxMetadata)
            break;
        if (type == 0 || type == 4 || type == 5) {
            const QByteArray b = read(len);
            if (b.size() < len)
                break;
            if (type == 0 && len >= 13) {   // STREAMINFO
                sampleRate = (qint64(quint8(b.at(10))) << 12) | (qint64(quint8(b.at(11))) << 4) | (quint8(b.at(12)) >> 4);
            } else if (type == 4) {         // VORBIS_COMMENT, little endian
                qsizetype p = 0;
                auto le32 = [&]() -> qint64 {
                    if (p + 4 > b.size())
                        return -1;
                    const quint32 v = quint8(b.at(p)) | (quint8(b.at(p + 1)) << 8) | (quint8(b.at(p + 2)) << 16)
                                      | (quint32(quint8(b.at(p + 3))) << 24);
                    p += 4;
                    return v;
                };
                const qint64 vendor = le32();
                if (vendor < 0 || p + vendor > b.size())
                    continue;
                p += vendor;
                const qint64 count = le32();
                for (qint64 i = 0; i < count; ++i) {
                    const qint64 l = le32();
                    if (l < 0 || p + l > b.size())
                        break;
                    const QString kv = QString::fromUtf8(b.constData() + p, l);
                    p += l;
                    const qsizetype eq = kv.indexOf(QLatin1Char('='));
                    if (eq <= 0)
                        continue;
                    const QString key = kv.left(eq).toUpper();
                    if (key == QLatin1String("CUESHEET"))
                        textCue = kv.mid(eq + 1);
                    else if (!tags.contains(key))
                        tags.insert(key, kv.mid(eq + 1));
                }
            } else if (type == 5) {         // CUESHEET block: offsets in samples
                qsizetype p = 128 + 8 + 1 + 258;
                if (p >= b.size())
                    continue;
                const int count = quint8(b.at(p++));
                for (int i = 0; i < count && p + 36 <= b.size(); ++i) {
                    const qint64 offset = qint64(be(b, p, 8));
                    const int number = quint8(b.at(p + 8));
                    p += 8 + 1 + 12 + 1 + 13;
                    const int indexes = quint8(b.at(p++));
                    qint64 index1 = 0;
                    for (int k = 0; k < indexes && p + 12 <= b.size(); ++k, p += 12)
                        if (quint8(b.at(p + 8)) == 1)
                            index1 = qint64(be(b, p, 8));
                    if (number >= 1 && number <= 99)   // 170 / 255 = the lead-out
                        native.append({number, offset + index1});
                }
            }
        } else if (!skip(len)) {
            break;
        }
        if (last)
            break;
    }
    if (!textCue.isEmpty()) {
        const CueAlbum a = parseText(textCue, totalMs, tags);
        if (a.valid())
            return a;
    }
    if (native.size() < 2 || sampleRate <= 0)
        return {};
    CueAlbum a;
    a.title = tags.value(QStringLiteral("ALBUM"));
    a.performer = tags.value(QStringLiteral("ARTIST"));
    a.year = yearOf(tags.value(QStringLiteral("DATE")));
    a.genre = tags.value(QStringLiteral("GENRE"));
    for (qsizetype i = 0; i < native.size(); ++i) {
        const qint64 start = native.at(i).second * 1000 / sampleRate;
        const qint64 end = i + 1 < native.size() ? native.at(i + 1).second * 1000 / sampleRate : totalMs;
        if (end > start)
            a.tracks.append({native.at(i).first, trackName(native.at(i).first), {}, start, end});
    }
    return a.valid() ? a : CueAlbum();
}

CueAlbum CueSheet::fromFlacFile(const QString &path, qint64 totalMs)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return fromFlac([&](qint64 n) { return f.read(n); }, [&](qint64 n) { return f.seek(f.pos() + n); }, totalMs);
}

CueAlbum CueSheet::fromSidecar(const QString &audioPath, qint64 totalMs)
{
    const QFileInfo info(audioPath);
    for (const QString &name : {info.path() + QLatin1Char('/') + info.completeBaseName() + QStringLiteral(".cue"),
                                audioPath + QStringLiteral(".cue")}) {
        QFile f(name);
        if (f.size() > 0 && f.size() < 1024 * 1024 && f.open(QIODevice::ReadOnly)) {
            const CueAlbum a = parseText(decode(f.readAll()), totalMs);
            if (a.valid())
                return a;
        }
    }
    return {};
}

// ---------------- the library side ----------------

namespace {
// The beginning of a file on a server, read as it arrives; the transfer is dropped as soon as
// the caller has seen enough. `failed` tells a network problem from "no sheet in there".
class RemoteHead
{
public:
    RemoteHead(QNetworkAccessManager *net, const QUrl &url, const std::atomic<bool> &cancel) : m_cancel(cancel)
    {
        QNetworkRequest req(url);
        req.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
        m_reply.reset(net->get(req));
    }
    ~RemoteHead() { m_reply->abort(); }

    QByteArray read(qint64 n)
    {
        while (m_reply->bytesAvailable() < n && !m_reply->isFinished() && !m_cancel.load()) {
            QEventLoop loop;
            QTimer timer;
            timer.setSingleShot(true);
            QObject::connect(m_reply.get(), &QNetworkReply::readyRead, &loop, &QEventLoop::quit);
            QObject::connect(m_reply.get(), &QNetworkReply::finished, &loop, &QEventLoop::quit);
            QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
            const qint64 before = m_reply->bytesAvailable();
            timer.start(20000);
            loop.exec();
            if (!timer.isActive() && m_reply->bytesAvailable() == before) {
                m_failed = true;   // stalled
                break;
            }
        }
        const int status = m_reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (m_cancel.load() || (m_reply->isFinished() && m_reply->error() != QNetworkReply::NoError) || status >= 400)
            m_failed = true;
        return m_failed ? QByteArray() : m_reply->read(n);
    }
    bool skip(qint64 n)
    {
        while (n > 0) {
            const QByteArray part = read(qMin<qint64>(n, 256 * 1024));
            if (part.isEmpty())
                return false;
            n -= part.size();
        }
        return true;
    }
    bool failed() const { return m_failed; }

private:
    const std::atomic<bool> &m_cancel;
    std::unique_ptr<QNetworkReply> m_reply;
    bool m_failed = false;
};

QString columnList(const QSqlRecord &r)
{
    QStringList names;
    for (int i = 0; i < r.count(); ++i)
        names << r.fieldName(i);
    return names.join(QLatin1Char(','));
}

void insertRecord(QSqlDatabase &db, const QString &table, const QSqlRecord &r)
{
    QSqlQuery q(db);
    q.prepare(QStringLiteral("INSERT OR REPLACE INTO %1 (%2) VALUES (%3)")
                  .arg(table, columnList(r), QStringList(r.count(), QStringLiteral("?")).join(QLatin1Char(','))));
    for (int i = 0; i < r.count(); ++i)
        q.addBindValue(r.value(i));
    if (!q.exec())
        qCWarning(lcCue) << "cannot write to" << table;
}
}

int CueSplitter::scan(QSqlDatabase &db, const QList<Source> &sources, const std::atomic<bool> &cancel,
                      const std::function<void(int, int)> &progress)
{
    struct Candidate {
        QString id, sourceId, suffix, path, title;
        qint64 totalMs;
    };
    QList<Candidate> todo;
    {
        const qint64 dayAgo = QDateTime::currentMSecsSinceEpoch() - 86400000LL;
        QSqlQuery q = Database::exec(db, QStringLiteral(
            "SELECT s.id, s.sourceId, s.suffix, s.path, s.title, s.duration FROM songs s "
            "LEFT JOIN cue_splits c ON c.parentId = s.id "
            "WHERE s.duration >= ? AND s.track = 0 AND s.id NOT LIKE '%#cue%' "
            "AND (s.suffix = 'flac' OR s.sourceId = 'local') "
            "AND (c.parentId IS NULL OR (c.json = '' AND c.checkedAt < ?))"), {kMinSeconds, dayAgo});
        while (q.next())
            todo.append({q.value(0).toString(), q.value(1).toString(), q.value(2).toString(), q.value(3).toString(),
                         q.value(4).toString(), q.value(5).toLongLong() * 1000});
    }
    if (todo.isEmpty())
        return 0;
    qCInfo(lcCue) << "looking into" << todo.size() << "long files for cue sheets";
    QHash<QString, Source> byId;
    for (const Source &s : sources)
        byId.insert(s.id, s);
    QNetworkAccessManager net;
    int found = 0, done = 0;
    for (const Candidate &c : std::as_const(todo)) {
        if (cancel.load())
            break;
        if (progress)
            progress(done++, int(todo.size()));
        CueAlbum album;
        if (Gid::isLocal(c.id)) {
            if (c.path.isEmpty())
                continue;
            album = CueSheet::fromSidecar(c.path, c.totalMs);
            if (!album.valid() && c.suffix == QLatin1String("flac"))
                album = CueSheet::fromFlacFile(c.path, c.totalMs);
        } else {
            const auto src = byId.constFind(c.sourceId);
            if (src == byId.constEnd() || !src->server)
                continue;   // not part of this sync
            RemoteHead head(&net, SubsonicClient::streamUrl(src->credentials(), Gid::raw(c.id), 0, QStringLiteral("raw")),
                            cancel);
            album = CueSheet::fromFlac([&](qint64 n) { return head.read(n); }, [&](qint64 n) { return head.skip(n); },
                                       c.totalMs);
            if (head.failed())
                continue;   // the network, not the file: next time
        }
        Database::exec(db, QStringLiteral("INSERT OR REPLACE INTO cue_splits (parentId, json, checkedAt) VALUES (?,?,?)"),
                       {c.id, album.valid() ? QString::fromUtf8(QJsonDocument(album.toJson()).toJson(QJsonDocument::Compact))
                                            : QString(),
                        QDateTime::currentMSecsSinceEpoch()});
        if (album.valid()) {
            ++found;
            qCInfo(lcCue) << "image" << c.title << "→" << album.tracks.size() << "tracks";
        }
    }
    return found;
}

void CueSplitter::materialize(QSqlDatabase &db)
{
    struct Split {
        QString parentId, json;
    };
    QList<Split> splits;
    {
        QSqlQuery q = Database::exec(db, QStringLiteral("SELECT parentId, json FROM cue_splits WHERE json != ''"));
        while (q.next())
            splits.append({q.value(0).toString(), q.value(1).toString()});
    }
    Database::Transaction tx(db);
    for (const Split &split : std::as_const(splits)) {
        const CueAlbum cue = CueAlbum::fromJson(QJsonDocument::fromJson(split.json.toUtf8()).object());
        QSqlRecord parent;
        {
            QSqlQuery q = Database::exec(db, QStringLiteral("SELECT * FROM songs WHERE id = ?"), {split.parentId});
            if (!q.next() || !cue.valid())
                continue;
            parent = q.record();
        }
        const QString sid = parent.value(QStringLiteral("sourceId")).toString();
        const QString albumId = Gid::of(sid, QStringLiteral("cue:") + Gid::raw(split.parentId));
        // what the sheet does not say comes from the file's name: "Artist - Album"
        const QString fileTitle = parent.value(QStringLiteral("title")).toString();
        const QString fileArtist = parent.value(QStringLiteral("artist")).toString();
        const QStringList nameParts = fileTitle.split(QStringLiteral(" - "));
        const bool namedArtist = !fileArtist.isEmpty() && !fileArtist.startsWith(QLatin1Char('['));
        const QString albumTitle = !cue.title.isEmpty() ? cue.title
                                   : nameParts.size() > 1 ? nameParts.mid(1).join(QStringLiteral(" - ")) : fileTitle;
        const QString albumArtist = !cue.performer.isEmpty() ? cue.performer : namedArtist ? fileArtist : nameParts.first();
        const int year = cue.year > 0 ? cue.year : parent.value(QStringLiteral("year")).toInt();
        const QVariant genre = cue.genre.isEmpty() ? parent.value(QStringLiteral("genre")) : QVariant(cue.genre);
        const QVariant artistId = namedArtist ? parent.value(QStringLiteral("artistId")) : QVariant();

        int total = 0, plays = 0;
        qint64 lastPlayed = 0;
        for (const CueTrack &t : cue.tracks) {
            const QString id = Gid::virtualId(split.parentId, t.number);
            QSqlRecord r = parent;
            const int seconds = int((t.endMs - t.startMs) / 1000);
            const QString artist = t.performer.isEmpty() ? albumArtist : t.performer;
            r.setValue(QStringLiteral("id"), id);
            r.setValue(QStringLiteral("title"), t.title);
            r.setValue(QStringLiteral("artist"), artist);
            r.setValue(QStringLiteral("album"), albumTitle);
            r.setValue(QStringLiteral("albumId"), albumId);
            r.setValue(QStringLiteral("artistId"), artistId);
            r.setValue(QStringLiteral("track"), t.number);
            r.setValue(QStringLiteral("disc"), 1);
            r.setValue(QStringLiteral("year"), year);
            r.setValue(QStringLiteral("genre"), genre);
            r.setValue(QStringLiteral("duration"), seconds);
            r.setValue(QStringLiteral("size"), 0);
            r.setValue(QStringLiteral("clipStartMs"), t.startMs);
            r.setValue(QStringLiteral("clipEndMs"), t.endMs);
            r.setValue(QStringLiteral("search"), Text::norm(t.title + QLatin1Char(' ') + artist + QLatin1Char(' ') + albumTitle));
            // what the listener did with this track before stays
            bool known = false;
            {
                QSqlQuery old = Database::exec(db, QStringLiteral("SELECT playCount, lastPlayed, starred, starredAt, rating, "
                                                                  "mergeKey, isPrimary, groupAlbumId, groupArtistId FROM songs WHERE id = ?"), {id});
                if (old.next()) {
                    known = true;
                    for (const char *col : {"playCount", "lastPlayed", "starred", "starredAt", "rating", "mergeKey",
                                            "isPrimary", "groupAlbumId", "groupArtistId"})
                        r.setValue(QLatin1String(col), old.value(QLatin1String(col)));
                }
            }
            if (!known) {
                for (const char *col : {"playCount", "lastPlayed", "starred", "starredAt", "rating"})
                    r.setValue(QLatin1String(col), 0);
                r.setValue(QStringLiteral("mergeKey"), QString());
                r.setValue(QStringLiteral("isPrimary"), 1);
                r.setValue(QStringLiteral("groupAlbumId"), QVariant());
                r.setValue(QStringLiteral("groupArtistId"), QVariant());
            }
            insertRecord(db, QStringLiteral("songs"), r);
            total += seconds;
            plays += r.value(QStringLiteral("playCount")).toInt();
            lastPlayed = qMax(lastPlayed, r.value(QStringLiteral("lastPlayed")).toLongLong());
        }
        // tracks the sheet no longer lists
        QStringList keep;
        for (const CueTrack &t : cue.tracks)
            keep << Gid::virtualId(split.parentId, t.number);
        {
            QStringList gone;
            QSqlQuery q = Database::exec(db, QStringLiteral("SELECT id FROM songs WHERE albumId = ?"), {albumId});
            while (q.next())
                if (!keep.contains(q.value(0).toString()))
                    gone << q.value(0).toString();
            q.finish();
            for (const QString &id : std::as_const(gone))
                Database::exec(db, QStringLiteral("DELETE FROM songs WHERE id = ?"), {id});
        }

        bool starred = false;
        qint64 starredAt = 0;
        int rating = 0;
        {
            QSqlQuery old = Database::exec(db, QStringLiteral("SELECT starred, starredAt, rating FROM albums WHERE id = ?"), {albumId});
            if (old.next()) {
                starred = old.value(0).toBool();
                starredAt = old.value(1).toLongLong();
                rating = old.value(2).toInt();
            }
        }
        Database::exec(db, QStringLiteral(
            "INSERT OR REPLACE INTO albums (id, sourceId, name, artist, artistId, coverArt, songCount, duration, year, genre, "
            "created, playCount, lastPlayed, starred, starredAt, rating, syncGen, search) VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)"),
            {albumId, sid, albumTitle, albumArtist, artistId, parent.value(QStringLiteral("coverArt")), cue.tracks.size(),
             total, year, genre, parent.value(QStringLiteral("created")), plays, lastPlayed, starred, starredAt, rating,
             parent.value(QStringLiteral("syncGen")), Text::norm(albumTitle + QLatin1Char(' ') + albumArtist)});
    }
    // images whose file left the library (or lost its sheet) take their tracks along
    Database::exec(db, QStringLiteral(
        "DELETE FROM songs WHERE id LIKE '%#cue%' AND substr(id, 1, instr(id, '#cue') - 1) NOT IN "
        "(SELECT s.id FROM songs s JOIN cue_splits c ON c.parentId = s.id WHERE c.json != '')"));
    Database::exec(db, QStringLiteral(
        "DELETE FROM albums WHERE instr(id, '~cue:') > 0 AND id NOT IN (SELECT albumId FROM songs WHERE albumId IS NOT NULL)"));
    Database::exec(db, QStringLiteral("DELETE FROM cue_splits WHERE parentId NOT IN (SELECT id FROM songs) AND checkedAt < ?"),
                   {QDateTime::currentMSecsSinceEpoch() - 30LL * 86400000LL});
    tx.commit();
}

void CueSplitter::hideImages(QSqlDatabase &db)
{
    static const QString parents = QStringLiteral("(SELECT parentId FROM cue_splits WHERE json != '')");
    Database::exec(db, QStringLiteral("UPDATE songs SET isPrimary = 0 WHERE isPrimary != 0 AND id IN %1").arg(parents));
    Database::exec(db, QStringLiteral(
        "UPDATE albums SET isPrimary = 0 WHERE isPrimary != 0 AND id IN (SELECT albumId FROM songs WHERE id IN %1) "
        "AND NOT EXISTS (SELECT 1 FROM songs s WHERE s.albumId = albums.id AND s.id NOT IN %1)").arg(parents));
}
