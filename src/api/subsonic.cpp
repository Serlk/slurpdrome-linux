#include "subsonic.h"
#include <QCryptographicHash>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLoggingCategory>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRandomGenerator>
#include <QThread>
#include <QTimer>
#include <QUrlQuery>

Q_LOGGING_CATEGORY(lcApi, "slurpdrome.api")

namespace {
std::atomic<bool> g_fresh{false};

QString str(const QJsonValue &v)
{
    // ids are strings on Navidrome but numbers on some other servers
    if (v.isString())
        return v.toString();
    if (v.isDouble())
        return QString::number(qint64(v.toDouble()));
    return {};
}
}

Credentials Credentials::create(const QString &baseUrl, const QString &username, const QString &password)
{
    static const char alphabet[] = "abcdefghijklmnopqrstuvwxyz0123456789";
    QString salt;
    for (int i = 0; i < 12; ++i)
        salt += QLatin1Char(alphabet[QRandomGenerator::system()->bounded(36)]);
    Credentials c;
    c.baseUrl = normalizeUrl(baseUrl);
    c.username = username.trimmed();
    c.salt = salt;
    c.token = QString::fromLatin1(
        QCryptographicHash::hash((password + salt).toUtf8(), QCryptographicHash::Md5).toHex());
    return c;
}

QString Credentials::normalizeUrl(const QString &raw)
{
    QString url = raw.trimmed();
    while (url.endsWith(QLatin1Char('/')))
        url.chop(1);
    if (!url.isEmpty() && !url.startsWith(QLatin1String("http://")) && !url.startsWith(QLatin1String("https://")))
        url.prepend(QLatin1String("https://"));
    return url;
}

SubsonicClient::SubsonicClient(const Credentials &creds, const std::atomic<bool> *cancel)
    : m_creds(creds), m_cancel(cancel)
{
}

SubsonicClient::~SubsonicClient() = default;

bool SubsonicClient::freshConnections() { return g_fresh.load(); }

QUrl SubsonicClient::url(const Credentials &c, const QString &method, const Params &params)
{
    QUrl u(c.baseUrl + QLatin1String("/rest/") + method);
    QUrlQuery q;
    auto add = [&q](const QString &k, const QString &v) {
        q.addQueryItem(QString::fromLatin1(QUrl::toPercentEncoding(k)), QString::fromLatin1(QUrl::toPercentEncoding(v)));
    };
    add(QStringLiteral("u"), c.username);
    add(QStringLiteral("t"), c.token);
    add(QStringLiteral("s"), c.salt);
    add(QStringLiteral("v"), QLatin1String(ApiVersion));
    add(QStringLiteral("c"), QLatin1String(ClientName));
    add(QStringLiteral("f"), QStringLiteral("json"));
    for (const auto &p : params)
        add(p.first, p.second);
    u.setQuery(q.toString(QUrl::FullyEncoded), QUrl::StrictMode);
    return u;
}

QUrl SubsonicClient::coverArtUrl(const Credentials &c, const QString &coverArtId, int size)
{
    return url(c, QStringLiteral("getCoverArt"),
               {{QStringLiteral("id"), coverArtId}, {QStringLiteral("size"), QString::number(size)}});
}

QUrl SubsonicClient::streamUrl(const Credentials &c, const QString &songId, int maxBitRate, const QString &format)
{
    Params p{{QStringLiteral("id"), songId}};
    if (maxBitRate > 0)
        p.append({QStringLiteral("maxBitRate"), QString::number(maxBitRate)});
    p.append({QStringLiteral("format"), format.isEmpty() ? QStringLiteral("raw") : format});
    p.append({QStringLiteral("estimateContentLength"), QStringLiteral("true")});
    return url(c, QStringLiteral("stream"), p);
}

QByteArray SubsonicClient::get(const QUrl &url, int timeoutMs)
{
    // Fresh mode: a new manager per request is the only way to be sure nothing is reused —
    // over HTTP/2 every request would otherwise share one connection whatever the headers say.
    const bool fresh = g_fresh.load();
    if (!m_nam || fresh)
        m_nam = std::make_unique<QNetworkAccessManager>();
    QNetworkRequest req(url);
    req.setTransferTimeout(timeoutMs);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    if (fresh) {
        req.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
        req.setRawHeader("Connection", "close");
    }
    QNetworkReply *reply = m_nam->get(req);
    QEventLoop loop;
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QTimer poll;
    bool cancelled = false;
    if (m_cancel) {
        QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
            if (m_cancel->load()) {
                cancelled = true;
                reply->abort();
            }
        });
        poll.start(150);
    }
    loop.exec();
    reply->deleteLater();
    if (cancelled)
        throw SubsonicError(SubsonicError::Cancelled, QStringLiteral("Cancelled"));
    const int http = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (http >= 400)
        throw SubsonicError(http, QStringLiteral("HTTP %1").arg(http));
    if (reply->error() != QNetworkReply::NoError) {
        // may be a poisoned reused connection — the next attempt gets a fresh one
        const auto e = reply->error();
        const bool stall = e == QNetworkReply::OperationCanceledError || e == QNetworkReply::TimeoutError
            || e == QNetworkReply::RemoteHostClosedError;
        if (stall && !g_fresh.exchange(true))
            qCInfo(lcApi) << "connection reuse looks broken — switching to fresh connections";
        m_nam->clearConnectionCache();
        throw SubsonicError(SubsonicError::Network, reply->errorString());
    }
    return reply->readAll();
}

QByteArray SubsonicClient::fetch(const QUrl &url, int timeoutMs) { return get(url, timeoutMs); }

QJsonObject SubsonicClient::call(const QString &method, const Params &params, bool retry)
{
    if (!m_creds.valid())
        throw SubsonicError(SubsonicError::Generic, QStringLiteral("Not logged in"));
    const QUrl u = url(m_creds, method, params);
    const int attempts = retry ? 3 : 1;
    for (int attempt = 1;; ++attempt) {
        try {
            const QByteArray body = get(u, m_timeoutMs);
            const QJsonObject r = QJsonDocument::fromJson(body).object().value(QLatin1String("subsonic-response")).toObject();
            if (r.isEmpty())
                throw SubsonicError(SubsonicError::Generic, QStringLiteral("Not a Subsonic server"));
            if (r.value(QLatin1String("status")).toString() != QLatin1String("ok")) {
                const QJsonObject e = r.value(QLatin1String("error")).toObject();
                int code = e.value(QLatin1String("code")).toInt(SubsonicError::Generic);
                if (code <= 0 || code >= 100)
                    code = SubsonicError::Generic;
                throw SubsonicError(code, e.value(QLatin1String("message")).toString(QStringLiteral("Server error")));
            }
            return r;
        } catch (const SubsonicError &e) {
            if (!e.transient() || attempt >= attempts)
                throw;
        }
        QThread::msleep(700 * attempt);
    }
}

// ---- parsing ----

ApiSong SubsonicClient::parseSong(const QJsonObject &o)
{
    ApiSong s;
    s.id = str(o.value(QLatin1String("id")));
    s.title = o.value(QLatin1String("title")).toString();
    s.album = o.value(QLatin1String("album")).toString();
    s.albumId = str(o.value(QLatin1String("albumId")));
    s.artist = o.value(QLatin1String("artist")).toString();
    s.artistId = str(o.value(QLatin1String("artistId")));
    s.track = o.value(QLatin1String("track")).toInt();
    s.discNumber = o.value(QLatin1String("discNumber")).toInt();
    s.year = o.value(QLatin1String("year")).toInt();
    s.genre = o.value(QLatin1String("genre")).toString();
    s.coverArt = str(o.value(QLatin1String("coverArt")));
    s.size = qint64(o.value(QLatin1String("size")).toDouble());
    s.contentType = o.value(QLatin1String("contentType")).toString();
    s.suffix = o.value(QLatin1String("suffix")).toString();
    s.duration = o.value(QLatin1String("duration")).toInt();
    s.bitRate = o.value(QLatin1String("bitRate")).toInt();
    s.path = o.value(QLatin1String("path")).toString();
    s.playCount = qint64(o.value(QLatin1String("playCount")).toDouble());
    s.played = o.value(QLatin1String("played")).toString();
    s.created = o.value(QLatin1String("created")).toString();
    s.starred = o.value(QLatin1String("starred")).toString();
    s.userRating = o.value(QLatin1String("userRating")).toInt();
    s.bpm = o.value(QLatin1String("bpm")).toInt();
    const QJsonObject rg = o.value(QLatin1String("replayGain")).toObject();
    if (rg.value(QLatin1String("trackGain")).isDouble()) {
        s.hasTrackGain = true;
        s.trackGain = rg.value(QLatin1String("trackGain")).toDouble();
    }
    if (rg.value(QLatin1String("albumGain")).isDouble()) {
        s.hasAlbumGain = true;
        s.albumGain = rg.value(QLatin1String("albumGain")).toDouble();
    }
    return s;
}

ApiAlbum SubsonicClient::parseAlbum(const QJsonObject &o)
{
    ApiAlbum a;
    a.id = str(o.value(QLatin1String("id")));
    a.name = o.value(QLatin1String("name")).toString();
    a.artist = o.value(QLatin1String("artist")).toString();
    a.artistId = str(o.value(QLatin1String("artistId")));
    a.coverArt = str(o.value(QLatin1String("coverArt")));
    a.songCount = o.value(QLatin1String("songCount")).toInt();
    a.duration = o.value(QLatin1String("duration")).toInt();
    a.playCount = qint64(o.value(QLatin1String("playCount")).toDouble());
    a.created = o.value(QLatin1String("created")).toString();
    a.year = o.value(QLatin1String("year")).toInt();
    a.genre = o.value(QLatin1String("genre")).toString();
    a.starred = o.value(QLatin1String("starred")).toString();
    a.userRating = o.value(QLatin1String("userRating")).toInt();
    a.played = o.value(QLatin1String("played")).toString();
    return a;
}

ApiArtist SubsonicClient::parseArtist(const QJsonObject &o)
{
    ApiArtist a;
    a.id = str(o.value(QLatin1String("id")));
    a.name = o.value(QLatin1String("name")).toString();
    a.albumCount = o.value(QLatin1String("albumCount")).toInt();
    a.coverArt = str(o.value(QLatin1String("coverArt")));
    a.imageUrl = o.value(QLatin1String("artistImageUrl")).toString();
    a.starred = o.value(QLatin1String("starred")).toString();
    a.userRating = o.value(QLatin1String("userRating")).toInt();
    return a;
}

ApiPlaylist SubsonicClient::parsePlaylist(const QJsonObject &o)
{
    ApiPlaylist p;
    p.id = str(o.value(QLatin1String("id")));
    p.name = o.value(QLatin1String("name")).toString();
    p.comment = o.value(QLatin1String("comment")).toString();
    p.owner = o.value(QLatin1String("owner")).toString();
    p.songCount = o.value(QLatin1String("songCount")).toInt();
    p.duration = o.value(QLatin1String("duration")).toInt();
    p.created = o.value(QLatin1String("created")).toString();
    p.changed = o.value(QLatin1String("changed")).toString();
    p.coverArt = str(o.value(QLatin1String("coverArt")));
    const QJsonArray entries = o.value(QLatin1String("entry")).toArray();
    for (const auto &e : entries)
        p.entries.append(parseSong(e.toObject()));
    return p;
}

// ---- calls ----

ApiPing SubsonicClient::ping()
{
    const QJsonObject r = call(QStringLiteral("ping"));
    ApiPing p;
    p.type = r.value(QLatin1String("type")).toString();
    p.serverVersion = r.value(QLatin1String("serverVersion")).toString();
    p.openSubsonic = r.value(QLatin1String("openSubsonic")).toBool();
    return p;
}

QList<ApiArtist> SubsonicClient::getArtists()
{
    QList<ApiArtist> out;
    const QJsonArray index = call(QStringLiteral("getArtists"))
                                 .value(QLatin1String("artists")).toObject().value(QLatin1String("index")).toArray();
    for (const auto &i : index) {
        const QJsonArray artists = i.toObject().value(QLatin1String("artist")).toArray();
        for (const auto &a : artists)
            out.append(parseArtist(a.toObject()));
    }
    return out;
}

QList<ApiAlbum> SubsonicClient::getAlbumList(const QString &type, int size, int offset, bool retry)
{
    QList<ApiAlbum> out;
    const QJsonArray albums = call(QStringLiteral("getAlbumList2"),
                                   {{QStringLiteral("type"), type},
                                    {QStringLiteral("size"), QString::number(size)},
                                    {QStringLiteral("offset"), QString::number(offset)}},
                                   retry)
                                  .value(QLatin1String("albumList2")).toObject().value(QLatin1String("album")).toArray();
    for (const auto &a : albums)
        out.append(parseAlbum(a.toObject()));
    return out;
}

QList<ApiSong> SubsonicClient::getAlbumSongs(const QString &id)
{
    QList<ApiSong> out;
    const QJsonArray songs = call(QStringLiteral("getAlbum"), {{QStringLiteral("id"), id}})
                                 .value(QLatin1String("album")).toObject().value(QLatin1String("song")).toArray();
    for (const auto &s : songs)
        out.append(parseSong(s.toObject()));
    return out;
}

ApiSearch SubsonicClient::search(const QString &query, int artistCount, int albumCount, int songCount, int songOffset,
                                 bool retry)
{
    const QJsonObject r = call(QStringLiteral("search3"),
                               {{QStringLiteral("query"), query},
                                {QStringLiteral("artistCount"), QString::number(artistCount)},
                                {QStringLiteral("albumCount"), QString::number(albumCount)},
                                {QStringLiteral("songCount"), QString::number(songCount)},
                                {QStringLiteral("songOffset"), QString::number(songOffset)}},
                               retry)
                              .value(QLatin1String("searchResult3")).toObject();
    ApiSearch out;
    for (const auto &a : r.value(QLatin1String("artist")).toArray())
        out.artists.append(parseArtist(a.toObject()));
    for (const auto &a : r.value(QLatin1String("album")).toArray())
        out.albums.append(parseAlbum(a.toObject()));
    for (const auto &s : r.value(QLatin1String("song")).toArray())
        out.songs.append(parseSong(s.toObject()));
    return out;
}

QList<ApiPlaylist> SubsonicClient::getPlaylists()
{
    QList<ApiPlaylist> out;
    const QJsonArray lists = call(QStringLiteral("getPlaylists"))
                                 .value(QLatin1String("playlists")).toObject().value(QLatin1String("playlist")).toArray();
    for (const auto &p : lists)
        out.append(parsePlaylist(p.toObject()));
    return out;
}

ApiPlaylist SubsonicClient::getPlaylist(const QString &id)
{
    return parsePlaylist(call(QStringLiteral("getPlaylist"), {{QStringLiteral("id"), id}})
                             .value(QLatin1String("playlist")).toObject());
}

QList<ApiSong> SubsonicClient::getSimilarSongs(const QString &id, int count, bool artist)
{
    QList<ApiSong> out;
    const QJsonObject r = call(artist ? QStringLiteral("getSimilarSongs2") : QStringLiteral("getSimilarSongs"),
                               {{QStringLiteral("id"), id}, {QStringLiteral("count"), QString::number(count)}}, false);
    const QJsonArray songs = r.value(artist ? QLatin1String("similarSongs2") : QLatin1String("similarSongs"))
                                 .toObject().value(QLatin1String("song")).toArray();
    for (const auto &s : songs)
        out.append(parseSong(s.toObject()));
    return out;
}

QStringList SubsonicClient::getSimilarArtistIds(const QString &artistId)
{
    QStringList out;
    const QJsonArray artists = call(QStringLiteral("getArtistInfo2"),
                                    {{QStringLiteral("id"), artistId}, {QStringLiteral("count"), QStringLiteral("20")}}, false)
                                   .value(QLatin1String("artistInfo2")).toObject().value(QLatin1String("similarArtist")).toArray();
    for (const auto &a : artists)
        out << str(a.toObject().value(QLatin1String("id")));
    return out;
}

QList<SubsonicClient::LyricLine> SubsonicClient::getLyricsBySongId(const QString &id, bool *synced)
{
    const QJsonArray all = call(QStringLiteral("getLyricsBySongId"), {{QStringLiteral("id"), id}})
                               .value(QLatin1String("lyricsList")).toObject().value(QLatin1String("structuredLyrics")).toArray();
    QJsonObject best;
    for (const auto &v : all) {
        const QJsonObject o = v.toObject();
        if (o.value(QLatin1String("line")).toArray().isEmpty())
            continue;
        if (best.isEmpty() || (o.value(QLatin1String("synced")).toBool() && !best.value(QLatin1String("synced")).toBool()))
            best = o;
    }
    QList<LyricLine> out;
    const bool isSynced = best.value(QLatin1String("synced")).toBool();
    const qint64 offset = qint64(best.value(QLatin1String("offset")).toDouble());
    for (const auto &v : best.value(QLatin1String("line")).toArray()) {
        const QJsonObject l = v.toObject();
        LyricLine line;
        line.text = l.value(QLatin1String("value")).toString();
        if (isSynced && l.value(QLatin1String("start")).isDouble())
            line.startMs = qint64(l.value(QLatin1String("start")).toDouble()) + offset;
        out.append(line);
    }
    if (synced)
        *synced = isSynced && !out.isEmpty();
    return out;
}

QString SubsonicClient::getLyricsText(const QString &artist, const QString &title)
{
    return call(QStringLiteral("getLyrics"), {{QStringLiteral("artist"), artist}, {QStringLiteral("title"), title}})
        .value(QLatin1String("lyrics")).toObject().value(QLatin1String("value")).toString();
}

QString SubsonicClient::createPlaylist(const QString &name, const QStringList &songIds)
{
    Params p{{QStringLiteral("name"), name}};
    for (const QString &id : songIds)
        p.append({QStringLiteral("songId"), id});
    return str(call(QStringLiteral("createPlaylist"), p, false).value(QLatin1String("playlist")).toObject().value(QLatin1String("id")));
}

void SubsonicClient::updatePlaylist(const QString &id, const QString &name, const QStringList &addSongIds,
                                    const QList<int> &removeIndexes)
{
    Params p{{QStringLiteral("playlistId"), id}};
    if (!name.isEmpty())
        p.append({QStringLiteral("name"), name});
    for (const QString &song : addSongIds)
        p.append({QStringLiteral("songIdToAdd"), song});
    for (int index : removeIndexes)
        p.append({QStringLiteral("songIndexToRemove"), QString::number(index)});
    call(QStringLiteral("updatePlaylist"), p, false);
}

void SubsonicClient::replacePlaylist(const QString &id, const QStringList &songIds)
{
    Params p{{QStringLiteral("playlistId"), id}};
    for (const QString &song : songIds)
        p.append({QStringLiteral("songId"), song});
    call(QStringLiteral("createPlaylist"), p);
}

void SubsonicClient::deletePlaylist(const QString &id)
{
    call(QStringLiteral("deletePlaylist"), {{QStringLiteral("id"), id}});
}

void SubsonicClient::star(const QString &id, const QString &kind, bool on)
{
    const QString param = kind == QLatin1String("album") ? QStringLiteral("albumId")
        : kind == QLatin1String("artist") ? QStringLiteral("artistId") : QStringLiteral("id");
    call(on ? QStringLiteral("star") : QStringLiteral("unstar"), {{param, id}});
}

void SubsonicClient::setRating(const QString &id, int rating)
{
    call(QStringLiteral("setRating"), {{QStringLiteral("id"), id}, {QStringLiteral("rating"), QString::number(rating)}});
}

void SubsonicClient::createBookmark(const QString &id, qint64 positionMs)
{
    call(QStringLiteral("createBookmark"), {{QStringLiteral("id"), id}, {QStringLiteral("position"), QString::number(positionMs)}});
}

QJsonArray SubsonicClient::getBookmarks()
{
    return call(QStringLiteral("getBookmarks")).value(QLatin1String("bookmarks")).toObject().value(QLatin1String("bookmark")).toArray();
}

void SubsonicClient::scrobble(const QString &id, qint64 timeMs, bool submission)
{
    call(QStringLiteral("scrobble"),
         {{QStringLiteral("id"), id},
          {QStringLiteral("time"), QString::number(timeMs)},
          {QStringLiteral("submission"), submission ? QStringLiteral("true") : QStringLiteral("false")}});
}
