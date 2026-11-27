#include "database.h"
#include <QDir>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QMutex>
#include <QSqlError>
#include <QThread>

Q_LOGGING_CATEGORY(lcDb, "slurpdrome.db")

namespace {
QString g_path;
QMutex g_mutex;

// Same tables and column names as the Android app's Room schema, so queries port 1:1.
// Added here: `search` — the normalised text (Text::norm) that filters and name ordering use,
// because SQLite's LIKE and NOCASE only fold ASCII ("кино" would not find "Кино").
const char *const kSchemaV1[] = {
    R"(CREATE TABLE songs (
        id TEXT PRIMARY KEY NOT NULL, sourceId TEXT NOT NULL, title TEXT NOT NULL, album TEXT NOT NULL,
        albumId TEXT, artist TEXT NOT NULL, artistId TEXT, track INTEGER NOT NULL, disc INTEGER NOT NULL,
        year INTEGER NOT NULL, genre TEXT, duration INTEGER NOT NULL, bitRate INTEGER NOT NULL, suffix TEXT,
        contentType TEXT, size INTEGER NOT NULL, coverArt TEXT, created INTEGER NOT NULL,
        playCount INTEGER NOT NULL, lastPlayed INTEGER NOT NULL, starred INTEGER NOT NULL,
        starredAt INTEGER NOT NULL, rating INTEGER NOT NULL, bpm INTEGER NOT NULL, trackGain REAL,
        albumGain REAL, syncGen INTEGER NOT NULL, mergeKey TEXT NOT NULL DEFAULT '',
        isPrimary INTEGER NOT NULL DEFAULT 1, groupAlbumId TEXT, groupArtistId TEXT,
        clipStartMs INTEGER NOT NULL DEFAULT 0, clipEndMs INTEGER NOT NULL DEFAULT 0, path TEXT,
        search TEXT NOT NULL DEFAULT ''))",
    "CREATE INDEX songs_albumId ON songs(albumId)",
    "CREATE INDEX songs_artistId ON songs(artistId)",
    "CREATE INDEX songs_genre ON songs(genre)",
    "CREATE INDEX songs_title ON songs(title)",
    "CREATE INDEX songs_starred ON songs(starred)",
    "CREATE INDEX songs_sourceId ON songs(sourceId)",
    "CREATE INDEX songs_mergeKey ON songs(mergeKey)",
    "CREATE INDEX songs_groupAlbumId ON songs(groupAlbumId)",
    "CREATE INDEX songs_groupArtistId ON songs(groupArtistId)",
    R"(CREATE TABLE albums (
        id TEXT PRIMARY KEY NOT NULL, sourceId TEXT NOT NULL, name TEXT NOT NULL, artist TEXT NOT NULL,
        artistId TEXT, coverArt TEXT, songCount INTEGER NOT NULL, duration INTEGER NOT NULL,
        year INTEGER NOT NULL, genre TEXT, created INTEGER NOT NULL, playCount INTEGER NOT NULL,
        lastPlayed INTEGER NOT NULL, starred INTEGER NOT NULL, starredAt INTEGER NOT NULL,
        rating INTEGER NOT NULL, syncGen INTEGER NOT NULL, mergeKey TEXT NOT NULL DEFAULT '',
        isPrimary INTEGER NOT NULL DEFAULT 1, groupArtistId TEXT, search TEXT NOT NULL DEFAULT ''))",
    "CREATE INDEX albums_artistId ON albums(artistId)",
    "CREATE INDEX albums_name ON albums(name)",
    "CREATE INDEX albums_sourceId ON albums(sourceId)",
    "CREATE INDEX albums_mergeKey ON albums(mergeKey)",
    "CREATE INDEX albums_groupArtistId ON albums(groupArtistId)",
    R"(CREATE TABLE artists (
        id TEXT PRIMARY KEY NOT NULL, sourceId TEXT NOT NULL, name TEXT NOT NULL, albumCount INTEGER NOT NULL,
        coverArt TEXT, imageUrl TEXT, starred INTEGER NOT NULL, starredAt INTEGER NOT NULL,
        rating INTEGER NOT NULL, syncGen INTEGER NOT NULL, mergeKey TEXT NOT NULL DEFAULT '',
        isPrimary INTEGER NOT NULL DEFAULT 1, search TEXT NOT NULL DEFAULT ''))",
    "CREATE INDEX artists_name ON artists(name)",
    "CREATE INDEX artists_sourceId ON artists(sourceId)",
    "CREATE INDEX artists_mergeKey ON artists(mergeKey)",
    R"(CREATE TABLE playlists (
        id TEXT PRIMARY KEY NOT NULL, sourceId TEXT NOT NULL, name TEXT NOT NULL, comment TEXT, owner TEXT,
        songCount INTEGER NOT NULL, duration INTEGER NOT NULL, coverArt TEXT, changed INTEGER NOT NULL,
        syncGen INTEGER NOT NULL))",
    "CREATE INDEX playlists_sourceId ON playlists(sourceId)",
    R"(CREATE TABLE playlist_entries (
        playlistId TEXT NOT NULL, position INTEGER NOT NULL, songId TEXT NOT NULL,
        PRIMARY KEY (playlistId, position)))",
    "CREATE INDEX playlist_entries_songId ON playlist_entries(songId)",
    // Mutations made while offline, flushed to the server when it is reachable again.
    R"(CREATE TABLE pending_actions (
        id INTEGER PRIMARY KEY AUTOINCREMENT, type TEXT NOT NULL, targetId TEXT NOT NULL,
        targetKind TEXT NOT NULL, value INTEGER NOT NULL DEFAULT 0, createdAt INTEGER NOT NULL))",
    "CREATE TABLE queue_items (position INTEGER PRIMARY KEY NOT NULL, songId TEXT NOT NULL)",
    "CREATE TABLE meta (key TEXT PRIMARY KEY NOT NULL, value TEXT)",
};

// v2: downloads and "keep offline" rules
const char *const kSchemaV2[] = {
    R"(CREATE TABLE downloads (
        songId TEXT PRIMARY KEY NOT NULL, state INTEGER NOT NULL, manual INTEGER NOT NULL, filePath TEXT,
        bytes INTEGER NOT NULL, totalBytes INTEGER NOT NULL, error TEXT, updatedAt INTEGER NOT NULL))",
    "CREATE INDEX downloads_state ON downloads(state)",
    R"(CREATE TABLE offline_pins (
        kind TEXT NOT NULL, targetId TEXT NOT NULL, createdAt INTEGER NOT NULL, PRIMARY KEY (kind, targetId)))",
};

// v3: the listening log (what mixes and radio learn from) and smart playlists
const char *const kSchemaV3[] = {
    R"(CREATE TABLE play_events (
        id INTEGER PRIMARY KEY AUTOINCREMENT, songId TEXT NOT NULL, artistId TEXT, albumId TEXT, genre TEXT,
        startedAt INTEGER NOT NULL, listenedMs INTEGER NOT NULL, durationMs INTEGER NOT NULL,
        skipped INTEGER NOT NULL, completed INTEGER NOT NULL, source TEXT))",
    "CREATE INDEX play_events_songId ON play_events(songId)",
    "CREATE INDEX play_events_startedAt ON play_events(startedAt)",
    R"(CREATE TABLE smart_playlists (
        id INTEGER PRIMARY KEY AUTOINCREMENT, name TEXT NOT NULL, specJson TEXT NOT NULL,
        createdAt INTEGER NOT NULL))",
};

// v4: lyrics, kept so that they are there offline
const char *const kSchemaV4[] = {
    "CREATE TABLE lyrics (songId TEXT PRIMARY KEY NOT NULL, synced INTEGER NOT NULL, linesJson TEXT NOT NULL, "
    "fetchedAt INTEGER NOT NULL)",
};

const char *const kSchemaV5[] = {
    // what looking for a cue sheet inside a long file found (json empty = none)
    "CREATE TABLE cue_splits (parentId TEXT PRIMARY KEY NOT NULL, json TEXT NOT NULL, checkedAt INTEGER NOT NULL)",
    // audiobooks: where the listener is in each book, and the bookmarks they left
    "CREATE TABLE resume_points (contextKey TEXT PRIMARY KEY NOT NULL, songId TEXT NOT NULL, positionMs INTEGER NOT NULL, "
    "finished INTEGER NOT NULL, updatedAt INTEGER NOT NULL)",
    "CREATE TABLE bookmarks (id INTEGER PRIMARY KEY AUTOINCREMENT, songId TEXT NOT NULL, positionMs INTEGER NOT NULL, "
    "note TEXT NOT NULL, createdAt INTEGER NOT NULL)",
    "CREATE INDEX bookmarks_songId ON bookmarks(songId)",
};

const char *const kSchemaV6[] = {
    // playlists kept on this device; they may mix tracks of every source. An entry remembers the
    // recording's mergeKey: when its track leaves one server, a copy elsewhere takes its place.
    "CREATE TABLE local_playlists (id INTEGER PRIMARY KEY AUTOINCREMENT, name TEXT NOT NULL, comment TEXT NOT NULL DEFAULT '', "
    "createdAt INTEGER NOT NULL, updatedAt INTEGER NOT NULL)",
    "CREATE TABLE local_playlist_entries (playlistId INTEGER NOT NULL, position INTEGER NOT NULL, songId TEXT NOT NULL, "
    "mergeKey TEXT NOT NULL, PRIMARY KEY (playlistId, position))",
    "CREATE INDEX local_playlist_entries_songId ON local_playlist_entries(songId)",
};

bool configure(QSqlDatabase &db)
{
    QSqlQuery q(db);
    return q.exec(QStringLiteral("PRAGMA journal_mode=WAL")) && q.exec(QStringLiteral("PRAGMA synchronous=NORMAL"))
        && q.exec(QStringLiteral("PRAGMA busy_timeout=8000")) && q.exec(QStringLiteral("PRAGMA temp_store=MEMORY"));
}

bool migrate(QSqlDatabase &db, QString *error)
{
    QSqlQuery q(db);
    q.exec(QStringLiteral("PRAGMA user_version"));
    int version = q.next() ? q.value(0).toInt() : 0;
    q.finish();
    if (version > Database::SchemaVersion) {
        if (error)
            *error = QStringLiteral("The library was written by a newer version of Slurpdrome");
        return false;
    }
    if (version == Database::SchemaVersion)
        return true;
    Database::Transaction tx(db);
    auto apply = [&](const char *const *statements, size_t count) {
        for (size_t i = 0; i < count; ++i) {
            if (!q.exec(QString::fromUtf8(statements[i]))) {
                if (error)
                    *error = q.lastError().text();
                return false;
            }
        }
        return true;
    };
    if (version < 1 && !apply(kSchemaV1, std::size(kSchemaV1)))
        return false;
    if (version < 2 && !apply(kSchemaV2, std::size(kSchemaV2)))
        return false;
    if (version < 3 && !apply(kSchemaV3, std::size(kSchemaV3)))
        return false;
    if (version < 4 && !apply(kSchemaV4, std::size(kSchemaV4)))
        return false;
    if (version < 5 && !apply(kSchemaV5, std::size(kSchemaV5)))
        return false;
    if (version < 6 && !apply(kSchemaV6, std::size(kSchemaV6)))
        return false;
    q.exec(QStringLiteral("PRAGMA user_version=%1").arg(Database::SchemaVersion));
    return tx.commit();
}
}

bool Database::init(const QString &path, QString *error)
{
    {
        QMutexLocker lock(&g_mutex);
        g_path = path;
    }
    if (path != QLatin1String(":memory:"))
        QDir().mkpath(QFileInfo(path).absolutePath());
    QSqlDatabase db = get();
    if (!db.isOpen()) {
        if (error)
            *error = db.lastError().text();
        return false;
    }
    return migrate(db, error);
}

QString Database::path()
{
    QMutexLocker lock(&g_mutex);
    return g_path;
}

QSqlDatabase Database::get()
{
    const QString name = QStringLiteral("slurp-%1").arg(quintptr(QThread::currentThreadId()), 0, 16);
    if (QSqlDatabase::contains(name)) {
        QSqlDatabase db = QSqlDatabase::database(name, false);
        if (db.isOpen() && db.databaseName() == path())
            return db;
        db = QSqlDatabase();
        QSqlDatabase::removeDatabase(name);
    }
    QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), name);
    db.setDatabaseName(path());
    // REGEXP is Qt's own, Unicode-aware: the only way here to match text regardless of case
    // beyond ASCII (smart playlist rules such as "genre contains рок").
    db.setConnectOptions(QStringLiteral("QSQLITE_ENABLE_REGEXP"));
    if (!db.open()) {
        qCWarning(lcDb) << "cannot open" << path() << db.lastError().text();
        return db;
    }
    configure(db);
    // a pool thread that goes away takes its connection with it
    QThread *t = QThread::currentThread();
    QObject::connect(t, &QThread::finished, t, [name] { QSqlDatabase::removeDatabase(name); }, Qt::DirectConnection);
    return db;
}

QSqlQuery Database::exec(QSqlDatabase &db, const QString &sql, const QVariantList &args)
{
    QSqlQuery q(db);
    q.setForwardOnly(true);
    if (!q.prepare(sql)) {
        qCWarning(lcDb) << "prepare failed:" << q.lastError().text() << sql;
        return q;
    }
    for (const auto &a : args)
        q.addBindValue(a);
    if (!q.exec())
        qCWarning(lcDb) << "exec failed:" << q.lastError().text() << sql;
    return q;
}
