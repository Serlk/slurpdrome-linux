#pragma once
#include "sources.h"
#include <QAbstractListModel>
#include <QSqlDatabase>
#include <functional>
#include <QQmlParserStatus>
#include <QSqlQuery>
#include <QVariantMap>

// QML-facing view of the library tables: lookups, lists of ids to play, stars.
class Library : public QObject
{
    Q_OBJECT
    Q_PROPERTY(int songCount READ songCount NOTIFY changed)
    Q_PROPERTY(int albumCount READ albumCount NOTIFY changed)
    Q_PROPERTY(int artistCount READ artistCount NOTIFY changed)
    Q_PROPERTY(int playlistCount READ playlistCount NOTIFY changed)
public:
    explicit Library(SourceStore *sources, QObject *parent = nullptr);
    static Library *instance();

    int songCount() const { return m_songs; }
    int albumCount() const { return m_albums; }
    int artistCount() const { return m_artists; }
    int playlistCount() const { return m_playlists; }

    Q_INVOKABLE QVariantMap album(const QString &id) const;
    Q_INVOKABLE QVariantMap artist(const QString &id) const;
    Q_INVOKABLE QVariantMap playlist(const QString &id) const;
    Q_INVOKABLE QStringList albumSongIds(const QString &id) const;
    Q_INVOKABLE QStringList artistSongIds(const QString &id) const;
    Q_INVOKABLE QStringList playlistSongIds(const QString &id) const;
    Q_INVOKABLE QStringList randomSongIds(int limit) const;
    // type: song | album | artist. Applied locally at once, sent to the server in the background
    // (and kept for later when the server is away).
    Q_INVOKABLE void setStarred(const QString &id, const QString &type, bool starred);
    Q_INVOKABLE QString formatDuration(qint64 seconds) const;
    // 0 (none) … 5 stars. Like stars: applied at once, sent to the servers in the background.
    Q_INVOKABLE void setRating(const QString &songId, int rating);
    Q_INVOKABLE int rating(const QString &songId) const;

    // ---- server playlists: each call works in the background and answers with playlistDone() ----
    Q_INVOKABLE void createPlaylist(const QString &name, const QStringList &songIds);
    Q_INVOKABLE void addToPlaylist(const QString &playlistId, const QStringList &songIds);
    Q_INVOKABLE void removeFromPlaylist(const QString &playlistId, int index);
    Q_INVOKABLE void renamePlaylist(const QString &playlistId, const QString &name);
    Q_INVOKABLE void deletePlaylist(const QString &playlistId);
    // Asks the artist's server who is similar; the ones that are in the library come back
    // through similarArtists().
    Q_INVOKABLE void fetchSimilarArtists(const QString &artistId);

    // ---- playlists on this device (ids are numbers; in lists they appear as "device~<id>") ----
    // They may mix tracks of every source, need no server, and can be sent to one later.
    Q_INVOKABLE QVariantMap localPlaylist(const QString &id) const;      // { id, name, count, duration }
    Q_INVOKABLE QVariantList localPlaylists() const;                     // [{ id, name, count }]
    Q_INVOKABLE QStringList localPlaylistSongIds(const QString &id) const;
    Q_INVOKABLE QString createLocalPlaylist(const QString &name, const QStringList &songIds);
    Q_INVOKABLE void addToLocalPlaylist(const QString &id, const QStringList &songIds);
    Q_INVOKABLE void removeFromLocalPlaylist(const QString &id, int index);
    Q_INVOKABLE void moveInLocalPlaylist(const QString &id, int from, int to);
    Q_INVOKABLE void renameLocalPlaylist(const QString &id, const QString &name);
    Q_INVOKABLE void deleteLocalPlaylist(const QString &id);
    // A copy of a server's playlist that lives here from now on. Returns its id.
    Q_INVOKABLE QString importServerPlaylist(const QString &playlistId);
    // Creates the playlist on a server from that server's copies of the tracks; what it does
    // not have is left out. Answers with playlistExported().
    Q_INVOKABLE void exportLocalPlaylist(const QString &id, const QString &sourceId);

    // ---- smart playlists (ids are numbers; in lists they appear as "smart~<id>") ----
    Q_INVOKABLE QVariantMap smartPlaylist(const QString &id) const;      // { id, name, spec (JSON text) }
    Q_INVOKABLE QString saveSmartPlaylist(const QString &id, const QString &name, const QString &specJson);
    Q_INVOKABLE void deleteSmartPlaylist(const QString &id);
    Q_INVOKABLE QStringList smartSongIds(const QString &id) const;
    Q_INVOKABLE int smartMatchCount(const QString &specJson) const;     // how many tracks the rules select
    Q_INVOKABLE QVariantList smartFields() const;                        // [{ code, label, type }]
    Q_INVOKABLE QVariantList smartOps(const QString &type) const;        // [{ code, label }]
    Q_INVOKABLE QVariantList smartSorts() const;                         // [{ code, label }]
    Q_INVOKABLE QVariantList smartTemplates() const;                     // [{ name, spec }]

    // Tables were rewritten (sync, purge): recount and tell the models.
    void refresh();

Q_SIGNALS:
    void changed();
    void starChanged(const QString &id, const QString &type, bool starred);
    // state: Downloads::State; an empty id means "any row may have changed"
    void downloadChanged(const QString &songId, int state);
    void ratingChanged(const QString &songId, int rating);
    void playlistDone(bool ok, const QString &message, const QString &playlistId);
    void playlistExported(bool ok, const QString &message, int added, int missing);
    void similarArtists(const QString &artistId, const QVariantList &artists);

private:
    void playlistJob(const QString &sourceId, std::function<QString(SubsonicClient &, QSqlDatabase &)> work);
    SourceStore *m_sources;
    int m_songs = 0, m_albums = 0, m_artists = 0, m_playlists = 0;
};

// One list out of the library. `kind` picks the table and the shape, the rest narrows it:
//   albums, artists, songs, playlists, genres    (filter, sort)
//   albumSongs, artistAlbums, artistSongs, playlistSongs, smartSongs, genreSongs   (arg = the parent's id)
// sort: name | recent | year | artist | played | mostPlayed | starred | random | downloaded
// Every kind exposes the same roles, so one delegate can show any row. Rows are fetched from
// SQLite in batches while the view scrolls.
class LibraryModel : public QAbstractListModel, public QQmlParserStatus
{
    Q_OBJECT
    Q_INTERFACES(QQmlParserStatus)
    Q_PROPERTY(QString kind READ kind WRITE setKind NOTIFY queryChanged)
    Q_PROPERTY(QString arg READ arg WRITE setArg NOTIFY queryChanged)
    Q_PROPERTY(QString filter READ filter WRITE setFilter NOTIFY queryChanged)
    Q_PROPERTY(QString sort READ sort WRITE setSort NOTIFY queryChanged)
    Q_PROPERTY(int limit READ limit WRITE setLimit NOTIFY queryChanged)
    Q_PROPERTY(QStringList songIds READ songIds WRITE setSongIds NOTIFY queryChanged)   // kind "list": exactly these, in this order
    Q_PROPERTY(int count READ count NOTIFY countChanged)
public:
    enum Role { IdRole = Qt::UserRole + 1, TypeRole, TitleRole, SubtitleRole, ArtistRole, AlbumRole, AlbumIdRole,
                ArtistIdRole, CoverArtRole, TrackRole, DiscRole, YearRole, DurationRole, CountRole, StarredRole,
                SuffixRole, BitRateRole, DownloadRole, RoleCount };

    explicit LibraryModel(QObject *parent = nullptr);

    QString kind() const { return m_kind; }
    void setKind(const QString &v) { set(m_kind, v); }
    QString arg() const { return m_arg; }
    void setArg(const QString &v) { set(m_arg, v); }
    QString filter() const { return m_filter; }
    void setFilter(const QString &v) { set(m_filter, v); }
    QString sort() const { return m_sort; }
    void setSort(const QString &v) { set(m_sort, v); }
    QStringList songIds() const { return m_songIds; }
    void setSongIds(const QStringList &ids);
    int limit() const { return m_limit; }
    void setLimit(int v);
    int count() const { return m_count; }

    // Ids of every row of the list (not only the loaded ones), in order.
    Q_INVOKABLE QStringList ids() const;
    Q_INVOKABLE QVariantMap get(int row) const;
    Q_INVOKABLE void reload();

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    bool canFetchMore(const QModelIndex &parent) const override;
    void fetchMore(const QModelIndex &parent) override;
    void classBegin() override {}
    void componentComplete() override;

Q_SIGNALS:
    void queryChanged();
    void countChanged();

private:
    void set(QString &field, const QString &value);
    QString sql(QVariantList *args) const;
    void onStar(const QString &id, const QString &type, bool starred);
    void onDownload(const QString &songId, int state);

    QString m_kind, m_arg, m_filter, m_sort;
    QStringList m_songIds;
    int m_limit = 0;
    int m_count = 0;
    bool m_complete = false;
    mutable QSqlQuery m_query;
    bool m_more = false;
    QList<QVariantList> m_rows;
};
