// A small in-process Subsonic server for tests: a generated library, paging, playlists,
// cover art, range-capable streaming, and a log of the mutating calls it received.
#pragma once
#include <QBuffer>
#include <QColor>
#include <QCryptographicHash>
#include <QSet>
#include <QFile>
#include <QHash>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUrl>
#include <QUrlQuery>
#include <algorithm>
#include <functional>

class FakeServer : public QObject
{
public:
    struct Track { QString id, title, albumId, file; int track; int duration; };

    int artists = 3, albumsPerArtist = 4, tracksPerAlbum = 5;
    bool emptySearch = true;        // false: search3 with an empty query returns nothing (old servers)
    bool down = false;              // answer 503 to everything
    QString password = QStringLiteral("demo");
    QHash<QString, QString> files;  // song id → local file served by /rest/stream
    QStringList calls;              // "star id=…", "scrobble id=… submission=true", …
    QList<QPair<QString, QStringList>> lists{{QStringLiteral("Mixtape"), {QStringLiteral("so7"), QStringLiteral("so2"), QStringLiteral("so11")}}};   // playlist n is "pl<n+1>"
    QSet<int> deletedLists;
    int requests = 0;

    explicit FakeServer(QObject *parent = nullptr) : QObject(parent)
    {
        connect(&m_server, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket *s = m_server.nextPendingConnection()) {
                connect(s, &QTcpSocket::readyRead, this, [this, s] { onData(s); });
                connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
            }
        });
        m_server.listen(QHostAddress::LocalHost);
    }
    QString url() const { return QStringLiteral("http://127.0.0.1:%1").arg(m_server.serverPort()); }
    QJsonArray bookmarks;           // what getBookmarks answers
    QList<QJsonObject> extraSongs;  // listed after the generated ones (album images and the like)
    int songCount() const { return artists * albumsPerArtist * tracksPerAlbum + int(extraSongs.size()); }

    QJsonObject artist(int a) const
    {
        return {{QStringLiteral("id"), QStringLiteral("ar%1").arg(a)},
                {QStringLiteral("name"), QStringLiteral("Artist %1").arg(a)},
                {QStringLiteral("albumCount"), albumsPerArtist},
                {QStringLiteral("coverArt"), QStringLiteral("ar-%1").arg(a)}};
    }
    QJsonObject album(int a, int b) const
    {
        return {{QStringLiteral("id"), QStringLiteral("al%1_%2").arg(a).arg(b)},
                {QStringLiteral("name"), QStringLiteral("Album %1.%2").arg(a).arg(b)},
                {QStringLiteral("artist"), QStringLiteral("Artist %1").arg(a)},
                {QStringLiteral("artistId"), QStringLiteral("ar%1").arg(a)},
                {QStringLiteral("coverArt"), QStringLiteral("al-%1_%2").arg(a).arg(b)},
                {QStringLiteral("songCount"), tracksPerAlbum},
                {QStringLiteral("duration"), tracksPerAlbum * 180},
                {QStringLiteral("year"), 1990 + b},
                {QStringLiteral("genre"), b % 2 ? QStringLiteral("Rock") : QStringLiteral("Jazz")},
                {QStringLiteral("created"), QStringLiteral("2024-0%1-1%2T10:00:00Z").arg(1 + a % 9).arg(b % 10)}};
    }
    QJsonObject song(int n) const
    {
        if (const int extra = n - artists * albumsPerArtist * tracksPerAlbum; extra >= 0)
            return extraSongs.at(extra);
        const int t = n % tracksPerAlbum, b = (n / tracksPerAlbum) % albumsPerArtist, a = n / (tracksPerAlbum * albumsPerArtist);
        const QString id = QStringLiteral("so%1").arg(n);
        QJsonObject o{{QStringLiteral("id"), id},
                      {QStringLiteral("title"), QStringLiteral("Song %1").arg(n)},
                      {QStringLiteral("album"), QStringLiteral("Album %1.%2").arg(a).arg(b)},
                      {QStringLiteral("albumId"), QStringLiteral("al%1_%2").arg(a).arg(b)},
                      {QStringLiteral("artist"), QStringLiteral("Artist %1").arg(a)},
                      {QStringLiteral("artistId"), QStringLiteral("ar%1").arg(a)},
                      {QStringLiteral("coverArt"), QStringLiteral("al-%1_%2").arg(a).arg(b)},
                      {QStringLiteral("track"), t + 1},
                      {QStringLiteral("year"), 1990 + b},
                      {QStringLiteral("genre"), b % 2 ? QStringLiteral("Rock") : QStringLiteral("Jazz")},
                      {QStringLiteral("discNumber"), 1},
                      {QStringLiteral("duration"), 180},
                      {QStringLiteral("bitRate"), 320},
                      {QStringLiteral("suffix"), QStringLiteral("flac")},
                      {QStringLiteral("size"), 1000000}};
        if (m_starred.contains(id))
            o[QStringLiteral("starred")] = QStringLiteral("2024-05-01T10:00:00Z");
        if (n % 3 == 0)
            o[QStringLiteral("replayGain")] = QJsonObject{{QStringLiteral("trackGain"), -6.0}};
        return o;
    }

private:
    QTcpServer m_server;
    QHash<QTcpSocket *, QByteArray> m_buf;
    QSet<QString> m_starred;

    void onData(QTcpSocket *s)
    {
        QByteArray &buf = m_buf[s];
        buf += s->readAll();
        for (;;) {
            const int end = buf.indexOf("\r\n\r\n");
            if (end < 0)
                return;
            const QByteArray head = buf.left(end);
            buf.remove(0, end + 4);
            const QList<QByteArray> lines = head.split('\n');
            const QList<QByteArray> first = lines.value(0).trimmed().split(' ');
            QByteArray range;
            for (const QByteArray &l : lines)
                if (l.toLower().startsWith("range:"))
                    range = l.mid(6).trimmed();
            ++requests;
            respond(s, QUrl::fromEncoded(first.value(1)), range, first.value(0) == "HEAD");
        }
    }

    void send(QTcpSocket *s, int status, const QByteArray &type, const QByteArray &body, const QByteArray &extra = {},
              bool head = false)
    {
        QByteArray h = "HTTP/1.1 " + QByteArray::number(status) + (status == 206 ? " Partial Content" : status == 200 ? " OK" : " Error")
            + "\r\nContent-Type: " + type + "\r\nContent-Length: " + QByteArray::number(body.size())
            + "\r\nAccept-Ranges: bytes\r\n" + extra + "\r\n";
        s->write(h);
        if (!head)
            s->write(body);
    }
    void ok(QTcpSocket *s, QJsonObject payload = {})
    {
        payload[QStringLiteral("status")] = QStringLiteral("ok");
        payload[QStringLiteral("version")] = QStringLiteral("1.16.1");
        payload[QStringLiteral("type")] = QStringLiteral("navidrome");
        payload[QStringLiteral("serverVersion")] = QStringLiteral("fake");
        payload[QStringLiteral("openSubsonic")] = true;
        send(s, 200, "application/json",
             QJsonDocument(QJsonObject{{QStringLiteral("subsonic-response"), payload}}).toJson(QJsonDocument::Compact));
    }
    void fail(QTcpSocket *s, int code, const QString &message)
    {
        const QJsonObject r{{QStringLiteral("status"), QStringLiteral("failed")},
                            {QStringLiteral("error"), QJsonObject{{QStringLiteral("code"), code}, {QStringLiteral("message"), message}}}};
        send(s, 200, "application/json",
             QJsonDocument(QJsonObject{{QStringLiteral("subsonic-response"), r}}).toJson(QJsonDocument::Compact));
    }

    void respond(QTcpSocket *s, const QUrl &url, const QByteArray &range, bool head)
    {
        if (down) {
            send(s, 503, "text/plain", "down");
            return;
        }
        const QUrlQuery q(url);
        auto arg = [&](const char *k) { return q.queryItemValue(QLatin1String(k), QUrl::FullyDecoded); };
        const QString method = url.path().section(QLatin1Char('/'), -1).remove(QStringLiteral(".view"));
        const QByteArray expected = QCryptographicHash::hash((password + arg("s")).toUtf8(), QCryptographicHash::Md5).toHex();
        if (arg("t").toLatin1() != expected) {
            fail(s, 40, QStringLiteral("Wrong username or password"));
            return;
        }
        if (method == QLatin1String("ping")) {
            ok(s);
        } else if (method == QLatin1String("getArtists")) {
            QJsonArray list;
            for (int a = 0; a < artists; ++a)
                list.append(artist(a));
            ok(s, {{QStringLiteral("artists"),
                    QJsonObject{{QStringLiteral("index"),
                                 QJsonArray{QJsonObject{{QStringLiteral("name"), QStringLiteral("A")}, {QStringLiteral("artist"), list}}}}}}});
        } else if (method == QLatin1String("getAlbumList2")) {
            QJsonArray list;
            const int total = artists * albumsPerArtist;
            for (int i = arg("offset").toInt(); i < qMin(total, arg("offset").toInt() + arg("size").toInt()); ++i)
                list.append(album(i / albumsPerArtist, i % albumsPerArtist));
            ok(s, {{QStringLiteral("albumList2"), QJsonObject{{QStringLiteral("album"), list}}}});
        } else if (method == QLatin1String("getAlbum")) {
            QJsonArray list;
            for (int n = 0; n < songCount(); ++n)
                if (song(n).value(QStringLiteral("albumId")).toString() == arg("id"))
                    list.append(song(n));
            ok(s, {{QStringLiteral("album"), QJsonObject{{QStringLiteral("id"), arg("id")}, {QStringLiteral("song"), list}}}});
        } else if (method == QLatin1String("createBookmark")) {
            calls << QStringLiteral("createBookmark id=%1").arg(arg("id"));
            ok(s);
        } else if (method == QLatin1String("getBookmarks")) {
            ok(s, {{QStringLiteral("bookmarks"), QJsonObject{{QStringLiteral("bookmark"), bookmarks}}}});
        } else if (method == QLatin1String("search3")) {
            QJsonArray list;
            if (emptySearch)
                for (int n = arg("songOffset").toInt(); n < qMin(songCount(), arg("songOffset").toInt() + arg("songCount").toInt()); ++n)
                    list.append(song(n));
            ok(s, {{QStringLiteral("searchResult3"), QJsonObject{{QStringLiteral("song"), list}}}});
        } else if (method == QLatin1String("getPlaylists")) {
            QJsonArray arr;
            for (int i = 0; i < lists.size(); ++i)
                if (!deletedLists.contains(i))
                    arr.append(QJsonObject{{QStringLiteral("id"), QStringLiteral("pl%1").arg(i + 1)},
                                           {QStringLiteral("name"), lists.at(i).first},
                                           {QStringLiteral("songCount"), int(lists.at(i).second.size())},
                                           {QStringLiteral("duration"), int(lists.at(i).second.size()) * 180}});
            ok(s, {{QStringLiteral("playlists"), QJsonObject{{QStringLiteral("playlist"), arr}}}});
        } else if (method == QLatin1String("getPlaylist") || method == QLatin1String("createPlaylist")
                   || method == QLatin1String("updatePlaylist") || method == QLatin1String("deletePlaylist")) {
            int n = (arg("id") + arg("playlistId")).mid(2).toInt() - 1;
            if (method == QLatin1String("createPlaylist")) {
                if (n < 0) {
                    lists.append({arg("name"), {}});
                    n = int(lists.size()) - 1;
                } else {
                    lists[n].second.clear();
                }
                lists[n].second = q.allQueryItemValues(QStringLiteral("songId"), QUrl::FullyDecoded);
                calls << QStringLiteral("createPlaylist %1 %2").arg(lists.at(n).first).arg(lists.at(n).second.join(QLatin1Char(',')));
            }
            if (n < 0 || n >= lists.size() || deletedLists.contains(n)) {
                fail(s, 70, QStringLiteral("Playlist not found"));
                return;
            }
            if (method == QLatin1String("deletePlaylist")) {
                deletedLists.insert(n);
                calls << QStringLiteral("deletePlaylist pl%1").arg(n + 1);
                ok(s);
                return;
            }
            if (method == QLatin1String("updatePlaylist")) {
                if (!arg("name").isEmpty())
                    lists[n].first = arg("name");
                QList<int> gone;
                for (const QString &i : q.allQueryItemValues(QStringLiteral("songIndexToRemove")))
                    gone << i.toInt();
                std::sort(gone.begin(), gone.end(), std::greater<int>());
                for (int i : std::as_const(gone))
                    if (i >= 0 && i < lists[n].second.size())
                        lists[n].second.removeAt(i);
                lists[n].second += q.allQueryItemValues(QStringLiteral("songIdToAdd"), QUrl::FullyDecoded);
                calls << QStringLiteral("updatePlaylist pl%1").arg(n + 1);
            }
            QJsonArray entries;
            for (const QString &id : std::as_const(lists.at(n).second))
                entries.append(song(id.mid(2).toInt()));
            ok(s, {{QStringLiteral("playlist"),
                    QJsonObject{{QStringLiteral("id"), QStringLiteral("pl%1").arg(n + 1)},
                                {QStringLiteral("name"), lists.at(n).first},
                                {QStringLiteral("entry"), entries}}}});
        } else if (method == QLatin1String("getLyricsBySongId")) {
            calls << QStringLiteral("getLyricsBySongId %1").arg(arg("id"));
            QJsonArray list;
            if (arg("id") != QLatin1String("so59"))   // one track has none
                list.append(QJsonObject{{QStringLiteral("synced"), true},
                                        {QStringLiteral("line"), QJsonArray{QJsonObject{{QStringLiteral("start"), 0}, {QStringLiteral("value"), QStringLiteral("First line")}},
                                                                             QJsonObject{{QStringLiteral("start"), 400}, {QStringLiteral("value"), QStringLiteral("Вторая строка")}},
                                                                             QJsonObject{{QStringLiteral("start"), 800}, {QStringLiteral("value"), QStringLiteral("Third line")}}}}});
            ok(s, {{QStringLiteral("lyricsList"), QJsonObject{{QStringLiteral("structuredLyrics"), list}}}});
        } else if (method == QLatin1String("getLyrics")) {
            ok(s, {{QStringLiteral("lyrics"), QJsonObject{}}});
        } else if (method == QLatin1String("star") || method == QLatin1String("unstar")) {
            const QString id = arg("id") + arg("albumId") + arg("artistId");
            if (method == QLatin1String("star"))
                m_starred.insert(id);
            else
                m_starred.remove(id);
            calls << method + QLatin1Char(' ') + id;
            ok(s);
        } else if (method == QLatin1String("scrobble")) {
            calls << QStringLiteral("scrobble %1 submission=%2").arg(arg("id"), arg("submission"));
            ok(s);
        } else if (method == QLatin1String("setRating")) {
            calls << QStringLiteral("setRating %1 %2").arg(arg("id"), arg("rating"));
            ok(s);
        } else if (method == QLatin1String("getSimilarSongs") || method == QLatin1String("getSimilarSongs2")) {
            // "similar" here: everything by the neighbouring artist
            calls << method + QLatin1Char(' ') + arg("id");
            QJsonArray list;
            int a = 0;
            const QString id = arg("id");
            if (id.startsWith(QLatin1String("ar")))
                a = id.mid(2).toInt();
            else if (id.startsWith(QLatin1String("so")))
                a = id.mid(2).toInt() / (tracksPerAlbum * albumsPerArtist);
            const int neighbour = (a + 1) % qMax(1, artists);
            for (int n = 0; n < songCount() && list.size() < arg("count").toInt(); ++n)
                if (n / (tracksPerAlbum * albumsPerArtist) == neighbour)
                    list.append(song(n));
            ok(s, {{method == QLatin1String("getSimilarSongs") ? QStringLiteral("similarSongs") : QStringLiteral("similarSongs2"),
                    QJsonObject{{QStringLiteral("song"), list}}}});
        } else if (method == QLatin1String("getCoverArt")) {
            QImage img(64, 64, QImage::Format_RGB32);
            img.fill(QColor::fromHsv(int(qHash(arg("id")) % 360), 160, 200));
            QByteArray png;
            QBuffer b(&png);
            b.open(QIODevice::WriteOnly);
            img.save(&b, "PNG");
            send(s, 200, "image/png", png);
        } else if (method == QLatin1String("stream") || method == QLatin1String("download")) {
            QFile f(files.value(arg("id")));
            if (f.fileName().isEmpty() || !f.open(QIODevice::ReadOnly)) {
                send(s, 404, "text/plain", "no such song");
                return;
            }
            const QByteArray all = f.readAll();
            calls << QStringLiteral("%1 %2").arg(method, arg("id"));
            if (range.startsWith("bytes=")) {
                const QList<QByteArray> parts = range.mid(6).split('-');
                const qint64 from = parts.value(0).toLongLong();
                const qint64 to = parts.value(1).isEmpty() ? all.size() - 1 : parts.value(1).toLongLong();
                send(s, 206, "audio/flac", all.mid(from, to - from + 1),
                     "Content-Range: bytes " + QByteArray::number(from) + "-" + QByteArray::number(to) + "/"
                         + QByteArray::number(all.size()) + "\r\n", head);
            } else {
                send(s, 200, "audio/flac", all, {}, head);
            }
        } else {
            fail(s, 70, QStringLiteral("Not found"));
        }
    }
};
