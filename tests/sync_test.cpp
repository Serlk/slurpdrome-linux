// Sync against the in-process fake server: paging, the album-walk fallback, a dead server,
// wrong credentials, offline actions.
#include "data/database.h"
#include "data/store.h"
#include "data/sync.h"
#include "fakeserver.h"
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
};

QTEST_GUILESS_MAIN(SyncTest)
#include "sync_test.moc"
