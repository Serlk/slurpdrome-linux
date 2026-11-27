// Logic that needs no network and no audio: ids, text repair, URLs, parsing, the database,
// duplicate merging.
#include "api/subsonic.h"
#include "core/gid.h"
#include "core/text.h"
#include "data/database.h"
#include "data/deduper.h"
#include "data/sources.h"
#include "smart_cases.h"
#include "data/store.h"
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QTest>
#include <QUrlQuery>

class CoreTest : public QObject
{
    Q_OBJECT
    QTemporaryDir m_dir;

    static ApiSong song(const QString &id, const QString &title, const QString &album, const QString &albumId,
                        const QString &artist, const QString &artistId, int track, const QString &suffix = QStringLiteral("mp3"),
                        int bitRate = 320)
    {
        ApiSong s;
        s.id = id;
        s.title = title;
        s.album = album;
        s.albumId = albumId;
        s.artist = artist;
        s.artistId = artistId;
        s.track = track;
        s.discNumber = 1;
        s.duration = 200;
        s.suffix = suffix;
        s.bitRate = bitRate;
        return s;
    }
    static int count(QSqlDatabase &db, const QString &sql)
    {
        QSqlQuery q = Database::exec(db, sql);
        return q.next() ? q.value(0).toInt() : -1;
    }

private Q_SLOTS:
    void initTestCase()
    {
        QString error;
        QVERIFY2(Database::init(m_dir.filePath(QStringLiteral("library.db")), &error), qPrintable(error));
    }

    void gids()
    {
        QCOMPARE(Gid::of(QStringLiteral("s1"), QStringLiteral("abc")), QStringLiteral("s1~abc"));
        QCOMPARE(Gid::source(QStringLiteral("s1~abc")), QStringLiteral("s1"));
        QCOMPARE(Gid::raw(QStringLiteral("s1~a~b")), QStringLiteral("a~b"));
        QCOMPARE(Gid::source(QStringLiteral("plain")), QString());
        QVERIFY(Gid::ofOrNull(QStringLiteral("s1"), QStringLiteral(" ")).isEmpty());
        QVERIFY(Gid::isLocal(QStringLiteral("local~42")));
        const QString v = Gid::virtualId(QStringLiteral("s2~file"), 3);
        QVERIFY(Gid::isVirtual(v));
        QCOMPARE(Gid::parent(v), QStringLiteral("s2~file"));
        QCOMPARE(Gid::serverRaw(v), QStringLiteral("file"));
    }

    void mojibake()
    {
        QCOMPARE(Text::fixMojibake(QString::fromLatin1("\xCE\xED\xE8 \xF0\xEE\xF2\xFF\xF2")), QStringLiteral("Они ротят"));
        QCOMPARE(Text::fixMojibake(QStringLiteral("Björk")), QStringLiteral("Björk"));
        QCOMPARE(Text::fixMojibake(QStringLiteral("Motörhead")), QStringLiteral("Motörhead"));
        QCOMPARE(Text::fixMojibake(QStringLiteral("Café Société")), QStringLiteral("Café Société"));
        QCOMPARE(Text::fixMojibake(QStringLiteral("Кино")), QStringLiteral("Кино"));
        QCOMPARE(Text::fixMojibake(QString()), QString());
    }

    void isoDates()
    {
        QCOMPARE(Text::parseIso(QStringLiteral("2023-01-01T12:00:00Z")), 1672574400000LL);
        QCOMPARE(Text::parseIso(QStringLiteral("2023-01-01T12:00:00.123456789Z")), 1672574400123LL);
        QCOMPARE(Text::parseIso(QStringLiteral("2023-01-01T15:00:00+03:00")), 1672574400000LL);
        QCOMPARE(Text::parseIso(QString()), 0LL);
        QCOMPARE(Text::parseIso(QStringLiteral("yesterday")), 0LL);
    }

    void normalisation()
    {
        QCOMPARE(Text::norm(QStringLiteral("Björk")), QStringLiteral("bjork"));
        QCOMPARE(Text::norm(QStringLiteral("The Beatles")), QStringLiteral("beatles"));
        QCOMPARE(Text::norm(QStringLiteral("Simon & Garfunkel")), Text::norm(QStringLiteral("simon and garfunkel")));
        QCOMPARE(Text::norm(QStringLiteral("Ёлка")), Text::norm(QStringLiteral("елка")));
        QCOMPARE(Text::norm(QStringLiteral("AC/DC")), QStringLiteral("ac dc"));
        QCOMPARE(Text::cleanEdition(QStringLiteral("Abbey Road (Remastered 2019)")), QStringLiteral("Abbey Road"));
        QCOMPARE(Text::cleanEdition(QStringLiteral("OK Computer [Deluxe Edition]")), QStringLiteral("OK Computer"));
        QCOMPARE(Text::cleanEdition(QStringLiteral("Unplugged (Live)")), QStringLiteral("Unplugged (Live)"));
        QCOMPARE(Text::duration(225), QStringLiteral("3:45"));
        QCOMPARE(Text::duration(3725), QStringLiteral("1:02:05"));
    }

    void credentialsAndUrls()
    {
        QCOMPARE(Credentials::normalizeUrl(QStringLiteral(" music.example.org/ ")), QStringLiteral("https://music.example.org"));
        QCOMPARE(Credentials::normalizeUrl(QStringLiteral("http://10.0.0.2:4533//")), QStringLiteral("http://10.0.0.2:4533"));
        const Credentials c = Credentials::create(QStringLiteral("host"), QStringLiteral(" me "), QStringLiteral("sesame"));
        QCOMPARE(c.username, QStringLiteral("me"));
        QCOMPARE(c.salt.size(), 12);
        QCOMPARE(c.token.size(), 32);
        // the reference vector from the Subsonic API documentation
        Credentials doc{QStringLiteral("https://h"), QStringLiteral("u"), QStringLiteral("26719a1196d2a940705a59634eb18eab"),
                        QStringLiteral("c19b2d")};
        const QUrl u = SubsonicClient::url(doc, QStringLiteral("search3"),
                                           {{QStringLiteral("query"), QStringLiteral("a b&c=d")}});
        QCOMPARE(u.path(), QStringLiteral("/rest/search3"));
        const QUrlQuery q(u);
        QCOMPARE(q.queryItemValue(QStringLiteral("t")), doc.token);
        QCOMPARE(q.queryItemValue(QStringLiteral("f")), QStringLiteral("json"));
        QCOMPARE(q.queryItemValue(QStringLiteral("query"), QUrl::FullyDecoded), QStringLiteral("a b&c=d"));
        QVERIFY(u.toString(QUrl::FullyEncoded).contains(QStringLiteral("query=a%20b%26c%3Dd")));
        const QUrl s = SubsonicClient::streamUrl(doc, QStringLiteral("42"), 0, QStringLiteral("raw"));
        QVERIFY(!QUrlQuery(s).hasQueryItem(QStringLiteral("maxBitRate")));
        QCOMPARE(QUrlQuery(s).queryItemValue(QStringLiteral("format")), QStringLiteral("raw"));
        QCOMPARE(QUrlQuery(SubsonicClient::streamUrl(doc, QStringLiteral("42"), 192, QStringLiteral("opus")))
                     .queryItemValue(QStringLiteral("maxBitRate")), QStringLiteral("192"));
    }

    void parsing()
    {
        const QJsonObject o = QJsonDocument::fromJson(R"({"id":"x1","title":"T","albumId":77,"track":3,
            "discNumber":2,"duration":181,"size":12345678901,"starred":"2024-05-01T10:00:00Z",
            "replayGain":{"trackGain":-6.5,"albumPeak":1}})").object();
        const ApiSong s = SubsonicClient::parseSong(o);
        QCOMPARE(s.id, QStringLiteral("x1"));
        QCOMPARE(s.albumId, QStringLiteral("77"));
        QCOMPARE(s.track, 3);
        QCOMPARE(s.size, 12345678901LL);
        QVERIFY(s.hasTrackGain);
        QVERIFY(!s.hasAlbumGain);
        QCOMPARE(s.trackGain, -6.5);
    }

    void upsertKeepsMergeState()
    {
        QSqlDatabase db = Database::get();
        Store::upsertSongs(db, {song(QStringLiteral("a"), QStringLiteral("One"), QStringLiteral("Al"), QStringLiteral("al"),
                                     QStringLiteral("Ar"), QStringLiteral("ar"), 1)}, 1, QStringLiteral("t1"));
        Database::exec(db, QStringLiteral("UPDATE songs SET mergeKey='k', isPrimary=0 WHERE id='t1~a'"));
        ApiSong changed = song(QStringLiteral("a"), QStringLiteral("One (edit)"), QStringLiteral("Al"), QStringLiteral("al"),
                               QStringLiteral("Ar"), QStringLiteral("ar"), 1);
        changed.starred = QStringLiteral("2024-05-01T10:00:00Z");
        Store::upsertSongs(db, {changed}, 2, QStringLiteral("t1"));
        QSqlQuery q = Database::exec(db, QStringLiteral("SELECT title, mergeKey, isPrimary, starred, syncGen FROM songs WHERE id='t1~a'"));
        QVERIFY(q.next());
        QCOMPARE(q.value(0).toString(), QStringLiteral("One (edit)"));
        QCOMPARE(q.value(1).toString(), QStringLiteral("k"));
        QCOMPARE(q.value(2).toInt(), 0);
        QCOMPARE(q.value(3).toInt(), 1);
        QCOMPARE(q.value(4).toInt(), 2);
        q.finish();
        Store::deleteStale(db, QStringLiteral("t1"), 3);
        QCOMPARE(count(db, QStringLiteral("SELECT COUNT(*) FROM songs WHERE sourceId='t1'")), 0);
    }

    void dedupAcrossSources()
    {
        QSqlDatabase db = Database::get();
        // the same album on two servers: s1 has MP3s, s2 has FLACs and one extra track
        for (const QString &sid : {QStringLiteral("s1"), QStringLiteral("s2")}) {
            ApiArtist ar;
            ar.id = QStringLiteral("ar");
            ar.name = sid == QLatin1String("s1") ? QStringLiteral("Björk") : QStringLiteral("Bjork");
            ar.albumCount = 1;
            Store::upsertArtists(db, {ar}, 1, sid);
            ApiAlbum al;
            al.id = QStringLiteral("al");
            al.name = sid == QLatin1String("s1") ? QStringLiteral("Homogenic") : QStringLiteral("Homogenic (Remastered 2015)");
            al.artist = ar.name;
            al.artistId = ar.id;
            al.songCount = 2;
            Store::upsertAlbums(db, {al}, 1, sid);
            const bool flac = sid == QLatin1String("s2");
            QList<ApiSong> songs{
                song(QStringLiteral("1"), QStringLiteral("Hunter"), al.name, al.id, ar.name, ar.id, 1,
                     flac ? QStringLiteral("flac") : QStringLiteral("mp3"), flac ? 900 : 320),
                song(QStringLiteral("2"), QStringLiteral("Jóga"), al.name, al.id, ar.name, ar.id, 2,
                     flac ? QStringLiteral("flac") : QStringLiteral("mp3"), flac ? 900 : 320)};
            if (flac)
                songs << song(QStringLiteral("3"), QStringLiteral("Unravel"), al.name, al.id, ar.name, ar.id, 3,
                              QStringLiteral("flac"), 900);
            Store::upsertSongs(db, songs, 1, sid);
        }
        // s1 is preferred: its rows represent the groups, s2 fills in what s1 lacks
        Deduper::Result r = Deduper::run(db, {QStringLiteral("s1"), QStringLiteral("s2")});
        QCOMPARE(r.songs, 5);
        QCOMPARE(r.unique, 3);
        QCOMPARE(count(db, QStringLiteral("SELECT COUNT(*) FROM artists WHERE isPrimary=1")), 1);
        QCOMPARE(count(db, QStringLiteral("SELECT COUNT(*) FROM albums WHERE isPrimary=1")), 1);
        QCOMPARE(count(db, QStringLiteral("SELECT COUNT(*) FROM songs WHERE isPrimary=1")), 3);
        QCOMPARE(count(db, QStringLiteral("SELECT COUNT(*) FROM songs WHERE isPrimary=1 AND sourceId='s1'")), 2);
        QCOMPARE(count(db, QStringLiteral("SELECT COUNT(*) FROM songs WHERE COALESCE(groupAlbumId, albumId)='s1~al' AND isPrimary=1")), 3);
        QCOMPARE(count(db, QStringLiteral("SELECT songCount FROM albums WHERE id='s1~al'")), 3);
        // a second run changes nothing
        QCOMPARE(Deduper::run(db, {QStringLiteral("s1"), QStringLiteral("s2")}).changed, 0);
        // with the order reversed the lossless copies win
        Deduper::run(db, {QStringLiteral("s2"), QStringLiteral("s1")});
        QCOMPARE(count(db, QStringLiteral("SELECT COUNT(*) FROM songs WHERE isPrimary=1 AND sourceId='s2'")), 3);

        const QList<Song> one = Store::songsByIds(db, {QStringLiteral("s2~2"), QStringLiteral("nope"), QStringLiteral("s2~1")});
        QCOMPARE(one.size(), 2);
        QCOMPARE(one.at(0).title, QStringLiteral("Jóga"));
        QCOMPARE(Store::copiesOf(db, one.at(0)).size(), 2);

        Store::purgeSource(db, QStringLiteral("s1"));
        Store::purgeSource(db, QStringLiteral("s2"));
    }

    void smartPlaylistRules() { smartPlaylistCases(); }

    void sourceStore()
    {
        const QString file = m_dir.filePath(QStringLiteral("cfg/sources.json"));
        {
            SourceStore store(file);
            QCOMPARE(store.count(), 0);
            QCOMPARE(store.nextServerId(), QStringLiteral("s1"));
            Source s;
            s.id = QStringLiteral("s1");
            s.name = QStringLiteral("Home");
            s.baseUrl = QStringLiteral("https://h");
            s.username = QStringLiteral("u");
            s.token = QStringLiteral("t");
            s.salt = QStringLiteral("x");
            store.upsert(s);
            QCOMPARE(store.nextServerId(), QStringLiteral("s2"));
        }
        QCOMPARE(QFile::permissions(file) & (QFileDevice::ReadGroup | QFileDevice::ReadOther), QFileDevice::Permissions());
        SourceStore again(file);
        QCOMPARE(again.count(), 1);
        Credentials c;
        QVERIFY(again.credentialsFor(QStringLiteral("s1~song"), &c));
        QCOMPARE(c.baseUrl, QStringLiteral("https://h"));
        QVERIFY(!again.credentialsFor(QStringLiteral("local~1"), &c));
        again.remove(QStringLiteral("s1"));
        QCOMPARE(SourceStore(file).count(), 0);
    }
};

QTEST_GUILESS_MAIN(CoreTest)
#include "core_test.moc"
