#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QPair>
#include <QString>
#include <QUrl>
#include <atomic>
#include <memory>
#include <stdexcept>

class QNetworkAccessManager;

// Credentials of a Navidrome account. The salt is fixed at login so that every cover-art and
// stream URL is stable (cache keys stay valid).
struct Credentials {
    QString baseUrl;
    QString username;
    QString token;
    QString salt;

    bool valid() const { return !baseUrl.isEmpty() && !username.isEmpty() && !token.isEmpty(); }
    static Credentials create(const QString &baseUrl, const QString &username, const QString &password);
    static QString normalizeUrl(const QString &raw);
};

// code: 1..99 Subsonic API error (final), >= 100 HTTP status, Network = no answer at all.
class SubsonicError : public std::runtime_error
{
public:
    enum { Generic = -1, Network = -2, Cancelled = -3 };
    SubsonicError(int code, const QString &message)
        : std::runtime_error(message.toStdString()), code(code), message(message) {}
    int code;
    QString message;
    bool transient() const { return code == Network || code >= 500; }
};

struct ApiArtist {
    QString id, name, coverArt, imageUrl, starred;
    int albumCount = 0, userRating = 0;
};
struct ApiAlbum {
    QString id, name, artist, artistId, coverArt, created, genre, starred, played;
    int songCount = 0, duration = 0, year = 0, userRating = 0;
    qint64 playCount = 0;
};
struct ApiSong {
    QString id, title, album, albumId, artist, artistId, genre, coverArt, contentType, suffix, path, played, created,
        starred;
    int track = 0, discNumber = 0, year = 0, duration = 0, bitRate = 0, userRating = 0, bpm = 0;
    qint64 size = 0, playCount = 0;
    bool hasTrackGain = false, hasAlbumGain = false;
    double trackGain = 0, albumGain = 0;
};
struct ApiPlaylist {
    QString id, name, comment, owner, created, changed, coverArt;
    int songCount = 0, duration = 0;
    QList<ApiSong> entries;   // filled by getPlaylist only
};
struct ApiSearch {
    QList<ApiArtist> artists;
    QList<ApiAlbum> albums;
    QList<ApiSong> songs;
};
struct ApiPing {
    QString type, serverVersion;
    bool openSubsonic = false;
};

using Params = QList<QPair<QString, QString>>;

// Blocking Subsonic / OpenSubsonic client. One instance belongs to one thread (never the GUI
// thread): calls spin a local event loop until the reply arrives. Failures throw SubsonicError.
class SubsonicClient
{
public:
    explicit SubsonicClient(const Credentials &creds, const std::atomic<bool> *cancel = nullptr);
    ~SubsonicClient();

    static constexpr const char *ApiVersion = "1.16.1";
    static constexpr const char *ClientName = "Slurpdrome";

    static QUrl url(const Credentials &creds, const QString &method, const Params &params = {});
    static QUrl coverArtUrl(const Credentials &creds, const QString &coverArtId, int size);
    // maxBitRate 0 = original; format "raw" = no transcoding.
    static QUrl streamUrl(const Credentials &creds, const QString &songId, int maxBitRate, const QString &format);

    // Some reverse proxies in front of self-hosted Navidrome break *reused* connections: the
    // first request works, later ones stall. After the first stall every client stops reusing.
    static bool freshConnections();

    // Transient failures (timeouts, resets, 5xx) are retried with backoff when retry is set;
    // non-idempotent calls pass false so a retry can never create a duplicate playlist.
    QJsonObject call(const QString &method, const Params &params = {}, bool retry = true);
    QByteArray fetch(const QUrl &url, int timeoutMs = 30000);

    ApiPing ping();
    QList<ApiArtist> getArtists();
    QList<ApiAlbum> getAlbumList(const QString &type, int size, int offset, bool retry = true);
    QList<ApiSong> getAlbumSongs(const QString &id);
    ApiSearch search(const QString &query, int artistCount, int albumCount, int songCount, int songOffset,
                     bool retry = true);
    QList<ApiPlaylist> getPlaylists();
    ApiPlaylist getPlaylist(const QString &id);
    // Last.fm-backed neighbours; `artist` asks by artist id (getSimilarSongs2) instead of song/album id.
    QList<ApiSong> getSimilarSongs(const QString &id, int count, bool artist);
    QStringList getSimilarArtistIds(const QString &artistId);
    struct LyricLine { qint64 startMs = -1; QString text; };   // startMs < 0: not synced
    // Structured lyrics (OpenSubsonic: embedded tags or .lrc files next to the track). The
    // synced variant is preferred when the server has several.
    QList<LyricLine> getLyricsBySongId(const QString &id, bool *synced);
    QString getLyricsText(const QString &artist, const QString &title);
    // Playlist editing. Creating is not idempotent and is never retried.
    QString createPlaylist(const QString &name, const QStringList &songIds);
    void updatePlaylist(const QString &id, const QString &name, const QStringList &addSongIds, const QList<int> &removeIndexes);
    void replacePlaylist(const QString &id, const QStringList &songIds);
    void deletePlaylist(const QString &id);
    // Per-request timeout for the calls that follow (default 30 s).
    void setTimeout(int ms) { m_timeoutMs = ms; }
    void star(const QString &id, const QString &kind, bool on);   // kind: song | album | artist
    void setRating(const QString &id, int rating);
    void scrobble(const QString &id, qint64 timeMs, bool submission);
    // Server-side bookmarks: one position per track and user (how audiobook clients share progress).
    void createBookmark(const QString &id, qint64 positionMs);
    QJsonArray getBookmarks();   // [{ position, changed, entry: { id, albumId, … } }]

    static ApiSong parseSong(const QJsonObject &o);
    static ApiAlbum parseAlbum(const QJsonObject &o);
    static ApiArtist parseArtist(const QJsonObject &o);
    static ApiPlaylist parsePlaylist(const QJsonObject &o);

private:
    QByteArray get(const QUrl &url, int timeoutMs);
    Credentials m_creds;
    const std::atomic<bool> *m_cancel;
    std::unique_ptr<QNetworkAccessManager> m_nam;
    int m_timeoutMs = 30000;
};
