// Sync against the in-process fake server: paging, the album-walk fallback, a dead server,
// wrong credentials, offline actions.
#include "core/gid.h"
#include "data/cue.h"
#include "data/database.h"
#include "data/library.h"
#include "data/store.h"
#include "data/sync.h"
#include "fakeserver.h"
#include <QProcess>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>

class SyncTest : public QObject
{
    Q_OBJECT
    QTemporaryDir m_dir;
    FakeServer m_server;
    SourceStore *m_store = nullptr;

    static int count(const QString &sql)
    {
        QSqlDatabase db = Database::get();
        QSqlQuery q = Database::exec(db, sql);
        return q.next() ? q.value(0).toInt() : -1;
    }
    Source source(const QString &id, const QString &password = QStringLiteral("demo"))
    {
        const Credentials c = Credentials::create(m_server.url(), QStringLiteral("demo"), password);
        Source s;
        s.id = id;
        s.name = QStringLiteral("Fake ") + id;
        s.baseUrl = c.baseUrl;
        s.username = c.username;
        s.token = c.token;
        s.salt = c.salt;
        return s;
    }
    bool runSync(SyncManager &sync)
    {
        QSignalSpy changed(&sync, &SyncManager::libraryChanged);
        sync.sync();
        return changed.wait(60000);
    }

private Q_SLOTS:
    void initTestCase()
    {
        QVERIFY(Database::init(m_dir.filePath(QStringLiteral("library.db"))));
        m_store = new SourceStore(m_dir.filePath(QStringLiteral("sources.json")), this);
        m_store->upsert(source(QStringLiteral("s1")));
    }

    void fullSyncWithPaging()
    {
        m_server.artists = 30;
        m_server.albumsPerArtist = 40;   // 1200 albums and 1200 songs: more than two pages each
        m_server.tracksPerAlbum = 1;
        SyncManager sync(m_store);
        QVERIFY(runSync(sync));
        QVERIFY2(sync.error().isEmpty(), qPrintable(sync.error()));
        QVERIFY(sync.lastSync() > 0);
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM artists")), 30);
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM albums")), 1200);
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM songs")), 1200);
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM playlists")), 1);
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM playlist_entries WHERE playlistId='s1~pl1'")), 3);
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM songs WHERE mergeKey = '' OR groupAlbumId IS NULL")), 0);
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM songs WHERE trackGain IS NOT NULL")), 400);
    }

    void shrinkingLibraryDropsStaleRows()
    {
        m_server.artists = 3;
        m_server.albumsPerArtist = 4;
        m_server.tracksPerAlbum = 5;
        SyncManager sync(m_store);
        QVERIFY(runSync(sync));
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM artists")), 3);
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM albums")), 12);
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM songs")), 60);
        QCOMPARE(count(QStringLiteral("SELECT songCount FROM albums WHERE id='s1~al0_0'")), 5);
    }

    void serverWithoutEmptySearchIsWalkedByAlbum()
    {
        QSqlDatabase db = Database::get();
        Database::exec(db, QStringLiteral("DELETE FROM songs"));
        m_server.emptySearch = false;
        SyncManager sync(m_store);
        QVERIFY(runSync(sync));
        m_server.emptySearch = true;
        QVERIFY2(sync.error().isEmpty(), qPrintable(sync.error()));
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM songs")), 60);
    }

    void deadServerKeepsItsSnapshot()
    {
        m_server.down = true;
        SyncManager sync(m_store);
        const qint64 before = sync.lastSync();
        QVERIFY(runSync(sync));
        m_server.down = false;
        QVERIFY(sync.error().contains(QStringLiteral("Fake s1")));
        QCOMPARE(sync.lastSync(), before);
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM songs")), 60);
    }

    void twoServersMergeAndPurge()
    {
        m_store->upsert(source(QStringLiteral("s2")));
        SyncManager sync(m_store);
        QVERIFY(runSync(sync));
        QVERIFY2(sync.error().isEmpty(), qPrintable(sync.error()));
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM songs")), 120);
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM songs WHERE isPrimary=1")), 60);
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM songs WHERE isPrimary=1 AND sourceId='s1'")), 60);
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM albums WHERE isPrimary=1")), 12);
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM artists WHERE isPrimary=1")), 3);
        m_store->remove(QStringLiteral("s2"));
        sync.purge(QStringLiteral("s2"));
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM songs")), 60);
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM songs WHERE isPrimary=1")), 60);
    }

    void wrongPassword()
    {
        m_store->upsert(source(QStringLiteral("s3"), QStringLiteral("nope")));
        SyncManager sync(m_store);
        QVERIFY(runSync(sync));
        QVERIFY2(sync.error().contains(QStringLiteral("Wrong username or password")), qPrintable(sync.error()));
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM songs")), 60);
        m_store->remove(QStringLiteral("s3"));
    }

    void offlineActionsAreSentLater()
    {
        QSqlDatabase db = Database::get();
        Store::addPending(db, PendingType::Star, QStringLiteral("s1~so4"), QStringLiteral("song"), 0);
        Store::addPending(db, PendingType::Scrobble, QStringLiteral("s1~so5"), QStringLiteral("song"), 1700000000000LL);
        Store::addPending(db, PendingType::Star, QStringLiteral("gone~x"), QStringLiteral("song"), 0);
        m_server.calls.clear();
        m_server.down = true;
        QThread *t = QThread::create([this] { SyncJob::flushPending(*m_store); });
        t->start();
        QTRY_VERIFY_WITH_TIMEOUT(t->isFinished(), 30000);
        delete t;
        // the server was away: its actions wait, the one for a removed source is dropped
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM pending_actions")), 2);
        m_server.down = false;
        SyncManager sync(m_store);
        QVERIFY(runSync(sync));
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM pending_actions")), 0);
        QVERIFY(m_server.calls.contains(QStringLiteral("star so4")));
        QVERIFY(m_server.calls.contains(QStringLiteral("scrobble so5 submission=true")));
        // and the fresh snapshot already carries the star
        QCOMPARE(count(QStringLiteral("SELECT starred FROM songs WHERE id='s1~so4'")), 1);
    }

    void cueSheetsAreUnderstood()
    {
        const QString sheet = QStringLiteral(
            "REM GENRE \"Art Rock\"\r\nREM DATE 1973\r\nPERFORMER \"The Band\"\r\nTITLE \"The Album\"\r\n"
            "FILE \"image.flac\" WAVE\r\n  TRACK 01 AUDIO\r\n    TITLE \"Opening\"\r\n    INDEX 01 00:00:00\r\n"
            "  TRACK 02 AUDIO\r\n    TITLE \"Middle\"\r\n    PERFORMER \"A Guest\"\r\n    INDEX 00 03:58:10\r\n"
            "    INDEX 01 04:00:37\r\n  TRACK 03 AUDIO\r\n    INDEX 01 10:30:00\r\n");
        const CueAlbum a = CueSheet::parseText(sheet, 900000);
        QVERIFY(a.valid());
        QCOMPARE(a.title, QStringLiteral("The Album"));
        QCOMPARE(a.performer, QStringLiteral("The Band"));
        QCOMPARE(a.year, 1973);
        QCOMPARE(a.genre, QStringLiteral("Art Rock"));
        QCOMPARE(a.tracks.size(), 3);
        QCOMPARE(a.tracks.at(0).endMs, 240000 + 37 * 1000 / 75);
        QCOMPARE(a.tracks.at(1).startMs, 240000 + 37 * 1000 / 75);
        QCOMPARE(a.tracks.at(1).performer, QStringLiteral("A Guest"));
        QCOMPARE(a.tracks.at(2).title, QStringLiteral("Track 3"));
        QCOMPARE(a.tracks.at(2).endMs, 900000);
        QCOMPARE(CueAlbum::fromJson(a.toJson()).toJson(), a.toJson());
        // one track is no image; tags fill in what a sheet leaves out
        QVERIFY(!CueSheet::parseText(QStringLiteral("TRACK 01 AUDIO\nINDEX 01 00:00:00\n"), 1000).valid());
        const CueAlbum bare = CueSheet::parseText(QStringLiteral("TRACK 01 AUDIO\nINDEX 01 00:00:00\nTRACK 02 AUDIO\nINDEX 01 01:00:00\n"),
                                                  120000, {{QStringLiteral("ALBUM"), QStringLiteral("From Tags")},
                                                           {QStringLiteral("DATE"), QStringLiteral("2001-05-04")}});
        QCOMPARE(bare.title, QStringLiteral("From Tags"));
        QCOMPARE(bare.year, 2001);
        // old rips: Windows-1251
        const QByteArray cp1251("TITLE \"\xCA\xE8\xED\xEE\"\n");
        QVERIFY(CueSheet::decode(cp1251).contains(QStringLiteral("Кино")));
        QCOMPARE(CueSheet::decode(QByteArray("\xEF\xBB\xBFTITLE \"Кино\"")), QStringLiteral("TITLE \"Кино\""));
    }

    void albumImagesBecomeTracks()
    {
        // a twelve-second FLAC with the sheet in its tags, listed by the server as a long untagged file
        const QString image = m_dir.filePath(QStringLiteral("image.flac"));
        const QString sheet = QStringLiteral("PERFORMER \"The Band\"\nTITLE \"Live\"\nREM DATE 1999\nFILE \"image.flac\" WAVE\n"
                                             "TRACK 01 AUDIO\nTITLE \"One\"\nINDEX 01 00:00:00\n"
                                             "TRACK 02 AUDIO\nTITLE \"Two\"\nINDEX 01 00:04:00\n"
                                             "TRACK 03 AUDIO\nTITLE \"Three\"\nINDEX 01 00:08:00\n");
        if (QProcess::execute(QStringLiteral("ffmpeg"), {QStringLiteral("-v"), QStringLiteral("error"), QStringLiteral("-f"),
                QStringLiteral("lavfi"), QStringLiteral("-i"), QStringLiteral("sine=frequency=440:duration=12"),
                QStringLiteral("-metadata"), QStringLiteral("CUESHEET=") + sheet, QStringLiteral("-y"), image}) != 0)
            QSKIP("the ffmpeg command-line tool is needed to make an album image");
        const CueAlbum local = CueSheet::fromFlacFile(image, 12000);
        QVERIFY(local.valid());
        QCOMPARE(local.tracks.size(), 3);
        QCOMPARE(local.tracks.at(2).endMs, 12000);

        m_server.down = false;
        m_server.emptySearch = true;
        m_server.extraSongs = {QJsonObject{{QStringLiteral("id"), QStringLiteral("img1")},
            {QStringLiteral("title"), QStringLiteral("The Band - Live")}, {QStringLiteral("album"), QStringLiteral("[Unknown Album]")},
            {QStringLiteral("albumId"), QStringLiteral("alimg")}, {QStringLiteral("artist"), QStringLiteral("[Unknown Artist]")},
            {QStringLiteral("track"), 0}, {QStringLiteral("discNumber"), 1}, {QStringLiteral("duration"), 700},
            {QStringLiteral("bitRate"), 900}, {QStringLiteral("suffix"), QStringLiteral("flac")}, {QStringLiteral("size"), 5000000}}};
        m_server.files.insert(QStringLiteral("img1"), image);
        const int before = count(QStringLiteral("SELECT COUNT(*) FROM songs WHERE sourceId = 's1' AND isPrimary = 1"));
        SyncManager sync(m_store);
        QVERIFY(runSync(sync));
        QVERIFY2(sync.error().isEmpty(), qPrintable(sync.error()));
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM songs WHERE id LIKE 's1~img1#cue%'")), 3);
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM songs WHERE id LIKE 's1~img1#cue%' AND isPrimary = 1 AND mergeKey != ''")), 3);
        QCOMPARE(count(QStringLiteral("SELECT isPrimary FROM songs WHERE id = 's1~img1'")), 0);   // the file itself is hidden
        QCOMPARE(count(QStringLiteral("SELECT clipStartMs FROM songs WHERE id = 's1~img1#cue2'")), 4000);
        QCOMPARE(count(QStringLiteral("SELECT clipEndMs FROM songs WHERE id = 's1~img1#cue2'")), 8000);
        QCOMPARE(count(QStringLiteral("SELECT duration FROM songs WHERE id = 's1~img1#cue3'")), 692);   // to the end of the file
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM albums WHERE id = 's1~cue:img1' AND name = 'Live' AND artist = 'The Band' "
                                      "AND year = 1999 AND songCount = 3 AND isPrimary = 1")), 1);
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM songs WHERE sourceId = 's1' AND isPrimary = 1")), before + 3);
        QVERIFY(Gid::isVirtual(QStringLiteral("s1~img1#cue2")));
        QCOMPARE(Gid::serverRaw(QStringLiteral("s1~img1#cue2")), QStringLiteral("img1"));

        // a star on a slice stays here (the server only knows the whole file) and survives a sync
        m_server.calls.clear();
        Library lib(m_store);
        lib.setStarred(QStringLiteral("s1~img1#cue2"), QStringLiteral("song"), true);
        lib.setRating(QStringLiteral("s1~img1#cue2"), 4);
        QTest::qWait(300);
        QVERIFY2(m_server.calls.isEmpty(), qPrintable(m_server.calls.join(QLatin1Char(' '))));
        const int streams = m_server.requests;
        QVERIFY(runSync(sync));
        QCOMPARE(count(QStringLiteral("SELECT starred * 10 + rating FROM songs WHERE id = 's1~img1#cue2'")), 14);
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM songs WHERE id LIKE 's1~img1#cue%'")), 3);
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM cue_splits WHERE json != ''")), 1);
        Q_UNUSED(streams)

        // the file leaves the server: so do its tracks and its album
        m_server.extraSongs.clear();
        QVERIFY(runSync(sync));
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM songs WHERE id LIKE '%img1%'")), 0);
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM albums WHERE id = 's1~cue:img1'")), 0);
    }
};

QTEST_GUILESS_MAIN(SyncTest)
#include "sync_test.moc"
