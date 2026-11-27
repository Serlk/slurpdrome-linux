// Smart playlist rule cases. Kept out of core_test.cpp: its raw string literals (JSON with
// quotes of every kind) are more than moc's scanner copes with.
#pragma once
#include "data/database.h"
#include "data/smart.h"
#include "data/store.h"
#include <QJsonDocument>
#include <QTest>

inline void smartPlaylistCases()
{
        QSqlDatabase db = Database::get();
        struct Row { const char *id, *title, *genre; int year; bool starred; int daysSincePlayed; const char *suffix; };
        const Row rows[] = {
            {"1", "Группа крови", "Рок", 1988, true, 100, "flac"},
            {"2", "Blue in Green", "Jazz", 1959, false, -1, "mp3"},
            {"3", "Smells Like Teen Spirit", "Grunge Rock", 1991, true, 3, "flac"},
            {"4", "Звезда по имени Солнце", "русский рок", 1989, false, 10, "mp3"},
            {"5", "Toxic", "Pop", 2003, false, -1, "opus"},
        };
        const qint64 now = 1800000000000LL, day = 86400000LL;
        for (const Row &r : rows) {
            ApiSong s;
            s.id = QString::fromLatin1(r.id);
            s.title = QString::fromUtf8(r.title);
            s.album = QStringLiteral("A");
            s.albumId = QStringLiteral("al");
            s.artist = QStringLiteral("X");
            s.artistId = QStringLiteral("ar");
            s.track = 1;
            s.duration = 200;
            s.suffix = QString::fromLatin1(r.suffix);
            s.genre = QString::fromUtf8(r.genre);
            s.year = r.year;
            if (r.starred)
                s.starred = QStringLiteral("2024-01-01T00:00:00Z");
            Store::upsertSongs(db, {s}, 1, QStringLiteral("q"));
            Database::exec(db, QStringLiteral("UPDATE songs SET lastPlayed = ?, created = ? WHERE id = ?"),
                           {r.daysSincePlayed < 0 ? 0 : now - r.daysSincePlayed * day, now - 5 * day, QStringLiteral("q~") + QLatin1String(r.id)});
        }
        const auto ids = [&](const char *spec) {
            const Smart::Query c = Smart::compile(QJsonDocument::fromJson(spec).object(), now, true);
            QString sql = QStringLiteral("SELECT s.id FROM songs s WHERE s.sourceId = 'q'") + c.where + QStringLiteral(" ORDER BY s.id");
            if (c.limit > 0)
                sql += QStringLiteral(" LIMIT %1").arg(c.limit);
            QSqlQuery q = Database::exec(db, sql, c.args);
            QStringList out;
            while (q.next())
                out << q.value(0).toString().mid(2);
            return out.join(QLatin1Char(','));
        };
        // text matches regardless of case, in Cyrillic too (SQLite's LIKE cannot do that)
        QCOMPARE(ids(R"({"rules":[{"field":"GENRE","op":"CONTAINS","value":"рок"}],"limit":0})"), QStringLiteral("1,4"));
        QCOMPARE(ids(R"({"rules":[{"field":"GENRE","op":"CONTAINS","value":"ROCK"}],"limit":0})"), QStringLiteral("3"));
        QCOMPARE(ids(R"({"rules":[{"field":"GENRE","op":"IS","value":"рок"}],"limit":0})"), QStringLiteral("1"));
        QCOMPARE(ids(R"({"rules":[{"field":"GENRE","op":"NOT_CONTAINS","value":"rock"}],"limit":0})"), QStringLiteral("1,2,4,5"));
        QCOMPARE(ids(R"({"rules":[{"field":"TITLE","op":"STARTS_WITH","value":"звезда"}],"limit":0})"), QStringLiteral("4"));
        // a value with regex characters is taken literally
        QCOMPARE(ids(R"({"rules":[{"field":"TITLE","op":"CONTAINS","value":".*"}],"limit":0})"), QString());
        QCOMPARE(ids(R"({"rules":[{"field":"YEAR","op":"BETWEEN","value":"1985..1995"}],"limit":0})"), QStringLiteral("1,3,4"));
        QCOMPARE(ids(R"({"rules":[{"field":"YEAR","op":"GT","value":"2000"}],"limit":0})"), QStringLiteral("5"));
        QCOMPARE(ids(R"({"rules":[{"field":"STARRED","op":"TRUE","value":""},{"field":"PLAYED","op":"NOT_IN_LAST","value":"60"}],"limit":0})"),
                 QStringLiteral("1"));
        QCOMPARE(ids(R"({"rules":[{"field":"PLAYED","op":"NEVER","value":""}],"limit":0})"), QStringLiteral("2,5"));
        QCOMPARE(ids(R"({"rules":[{"field":"PLAYED","op":"IN_LAST","value":"30"}],"limit":0})"), QStringLiteral("3,4"));
        QCOMPARE(ids(R"({"matchAll":false,"rules":[{"field":"FORMAT","op":"IS","value":"FLAC"},{"field":"FORMAT","op":"IS","value":"opus"}],"limit":0})"),
                 QStringLiteral("1,3,5"));
        QCOMPARE(ids(R"({"rules":[{"field":"FORMAT","op":"IS","value":"flac"},{"field":"YEAR","op":"LT","value":"1990"}],"limit":0})"), QStringLiteral("1"));
        // rules that make no sense are left out instead of selecting nothing
        QCOMPARE(ids(R"({"rules":[{"field":"YEAR","op":"GT","value":"soon"},{"field":"NOPE","op":"IS","value":"x"},{"field":"GENRE","op":"IS","value":"jazz"}],"limit":0})"),
                 QStringLiteral("2"));
        QCOMPARE(ids(R"({"rules":[],"limit":2})"), QStringLiteral("1,2"));
        // nothing a user types can end up in the SQL text
        const Smart::Query evil = Smart::compile(QJsonDocument::fromJson(R"({"rules":[{"field":"TITLE","op":"IS","value":"x'; DROP TABLE songs;--"}]})").object(), now);
        QVERIFY(!evil.where.contains(QStringLiteral("DROP")));
        QCOMPARE(evil.args.size(), 1);

        const qint64 id = Smart::save(db, 0, QStringLiteral("Рок"), QStringLiteral(R"({"rules":[{"field":"GENRE","op":"CONTAINS","value":"рок"}],"sort":"YEAR","limit":0})"));
        QVERIFY(id > 0);
        QString name, spec;
        QVERIFY(Smart::load(db, id, &name, &spec));
        QCOMPARE(name, QStringLiteral("Рок"));
        QCOMPARE(Smart::evaluateIds(db, spec), (QStringList{QStringLiteral("q~4"), QStringLiteral("q~1")}));
        Smart::remove(db, id);
        QVERIFY(!Smart::load(db, id, nullptr, nullptr));
        Store::purgeSource(db, QStringLiteral("q"));
    }
