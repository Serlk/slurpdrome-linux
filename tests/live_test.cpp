// A real sync against the public Navidrome demo server. Skips itself when the network is away.
#include "data/database.h"
#include "data/store.h"
#include "data/sync.h"
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>

class LiveTest : public QObject
{
    Q_OBJECT
    QTemporaryDir m_dir;
    Source m_demo;
    bool m_online = false;

    static int count(const QString &sql)
    {
        QSqlDatabase db = Database::get();
        QSqlQuery q = Database::exec(db, sql);
        return q.next() ? q.value(0).toInt() : -1;
    }

private Q_SLOTS:
    void initTestCase()
    {
        QVERIFY(Database::init(m_dir.filePath(QStringLiteral("library.db"))));
        const Credentials c = Credentials::create(QStringLiteral("demo.navidrome.org"), QStringLiteral("demo"), QStringLiteral("demo"));
        m_demo.id = QStringLiteral("s1");
        m_demo.name = QStringLiteral("Demo");
        m_demo.baseUrl = c.baseUrl;
        m_demo.username = c.username;
        m_demo.token = c.token;
        m_demo.salt = c.salt;
        // blocking calls are not allowed on the GUI thread, so the ping goes through a worker too
        QString failure;
        QThread *t = QThread::create([&] {
            try {
                SubsonicClient api(m_demo.credentials());
                m_online = api.call(QStringLiteral("ping"), {}, false).value(QLatin1String("type")).toString()
                    == QLatin1String("navidrome");
            } catch (const SubsonicError &e) {
                failure = e.message;
            }
        });
        t->start();
        QVERIFY(t->wait(60000));
        delete t;
        if (!m_online)
            QSKIP(qPrintable(QStringLiteral("demo.navidrome.org is not reachable: ") + failure));
    }

    void wrongPasswordIsAFinalError()
    {
        if (!m_online)
            QSKIP("offline");
        int code = 0;
        QThread *t = QThread::create([&] {
            try {
                Credentials bad = Credentials::create(m_demo.baseUrl, QStringLiteral("demo"), QStringLiteral("wrong"));
                SubsonicClient(bad).ping();
            } catch (const SubsonicError &e) {
                code = e.code;
            }
        });
        t->start();
        QVERIFY(t->wait(60000));
        delete t;
        QCOMPARE(code, 40);   // "Wrong username or password"
    }

    void fullSync()
    {
        if (!m_online)
            QSKIP("offline");
        SourceStore store(m_dir.filePath(QStringLiteral("sources.json")));
        store.upsert(m_demo);
        SyncManager sync(&store);
        QSignalSpy changed(&sync, &SyncManager::libraryChanged);
        sync.sync();
        QVERIFY(sync.running());
        QVERIFY(changed.wait(150000));
        QVERIFY2(sync.error().isEmpty(), qPrintable(sync.error()));
        QVERIFY(!sync.running());
        QVERIFY(sync.lastSync() > 0);

        const int songs = count(QStringLiteral("SELECT COUNT(*) FROM songs"));
        const int albums = count(QStringLiteral("SELECT COUNT(*) FROM albums"));
        qInfo() << "demo library:" << count(QStringLiteral("SELECT COUNT(*) FROM artists")) << "artists," << albums
                << "albums," << songs << "songs," << count(QStringLiteral("SELECT COUNT(*) FROM playlists")) << "playlists";
        QVERIFY(songs > 10);
        QVERIFY(albums > 1);
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM songs WHERE mergeKey = ''")), 0);
        QVERIFY(count(QStringLiteral("SELECT COUNT(*) FROM songs WHERE isPrimary = 1")) > 10);
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM songs WHERE id NOT LIKE 's1~%'")), 0);
        // every album that claims tracks has them
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM albums a WHERE a.isPrimary = 1 AND a.songCount > 0 AND NOT EXISTS "
                                      "(SELECT 1 FROM songs s WHERE COALESCE(s.groupAlbumId, s.albumId) = a.id)")), 0);

        // a second sync must not lose or duplicate anything
        sync.sync();
        QVERIFY(changed.wait(150000));
        QVERIFY2(sync.error().isEmpty(), qPrintable(sync.error()));
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM songs")), songs);
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM albums")), albums);

        sync.purge(QStringLiteral("s1"));
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM songs")), 0);
    }
};

QTEST_GUILESS_MAIN(LiveTest)
#include "live_test.moc"
