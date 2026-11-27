#include "smart.h"
#include "database.h"
#include <QDateTime>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>

namespace {
struct Field { const char *name, *type, *column; };
const Field kFields[] = {
    {"TITLE", "text", "s.title"}, {"ARTIST", "text", "s.artist"}, {"ALBUM", "text", "s.album"},
    {"GENRE", "text", "s.genre"}, {"FORMAT", "text", "s.suffix"}, {"YEAR", "number", "s.year"},
    {"RATING", "number", "s.rating"}, {"PLAY_COUNT", "number", "s.playCount"}, {"DURATION", "number", "s.duration"},
    {"BITRATE", "number", "s.bitRate"}, {"BPM", "number", "s.bpm"}, {"STARRED", "bool", "s.starred"},
    {"DOWNLOADED", "bool", "__downloaded"}, {"ADDED", "days", "s.created"}, {"PLAYED", "days", "s.lastPlayed"},
};
const Field *find(const QString &name)
{
    for (const Field &f : kFields)
        if (name == QLatin1String(f.name))
            return &f;
    return nullptr;
}
const QHash<QString, QString> &sortSql()
{
    static const QHash<QString, QString> map{
        {QStringLiteral("TITLE"), QStringLiteral("s.search")},
        {QStringLiteral("ARTIST"), QStringLiteral("s.artist COLLATE NOCASE, s.album COLLATE NOCASE, s.disc, s.track")},
        {QStringLiteral("ALBUM"), QStringLiteral("s.album COLLATE NOCASE, s.disc, s.track")},
        {QStringLiteral("ADDED"), QStringLiteral("s.created DESC")},
        {QStringLiteral("YEAR"), QStringLiteral("s.year DESC, s.album COLLATE NOCASE, s.disc, s.track")},
        {QStringLiteral("PLAYS"), QStringLiteral("s.playCount DESC")},
        {QStringLiteral("LAST_PLAYED"), QStringLiteral("s.lastPlayed DESC")},
        {QStringLiteral("RATING"), QStringLiteral("s.rating DESC, s.playCount DESC")},
        {QStringLiteral("DURATION"), QStringLiteral("s.duration DESC")}};
    return map;
}

// One rule → one SQL condition (empty when the rule makes no sense).
QString clause(const QJsonObject &rule, QVariantList &args, qint64 now)
{
    const Field *f = find(rule.value(QLatin1String("field")).toString());
    if (!f)
        return {};
    const QString op = rule.value(QLatin1String("op")).toString();
    const QString v = rule.value(QLatin1String("value")).toString().trimmed();
    const QString col = QLatin1String(f->column);
    const QString type = QLatin1String(f->type);
    if (type == QLatin1String("text")) {
        // case-insensitive in every alphabet (SQLite's LIKE only folds ASCII)
        const QString text = QRegularExpression::escape(v);
        const QString cell = QStringLiteral("IFNULL(%1,'')").arg(col);
        if (op == QLatin1String("CONTAINS")) { args << QStringLiteral("(?i)") + text; return cell + QStringLiteral(" REGEXP ?"); }
        if (op == QLatin1String("NOT_CONTAINS")) { args << QStringLiteral("(?i)") + text; return QStringLiteral("NOT (") + cell + QStringLiteral(" REGEXP ?)"); }
        if (op == QLatin1String("IS")) { args << QStringLiteral("(?i)^") + text + QLatin1Char('$'); return cell + QStringLiteral(" REGEXP ?"); }
        if (op == QLatin1String("IS_NOT")) { args << QStringLiteral("(?i)^") + text + QLatin1Char('$'); return QStringLiteral("NOT (") + cell + QStringLiteral(" REGEXP ?)"); }
        if (op == QLatin1String("STARTS_WITH")) { args << QStringLiteral("(?i)^") + text; return cell + QStringLiteral(" REGEXP ?"); }
        return {};
    }
    if (type == QLatin1String("number")) {
        if (op == QLatin1String("BETWEEN")) {
            static const QRegularExpression split(QStringLiteral("\\.\\.|-|\\s+"));
            QList<double> parts;
            for (const QString &p : v.split(split, Qt::SkipEmptyParts)) {
                bool ok = false;
                const double n = p.trimmed().toDouble(&ok);
                if (ok)
                    parts << n;
            }
            if (parts.size() < 2)
                return {};
            args << parts.at(0) << parts.at(1);
            return col + QStringLiteral(" BETWEEN ? AND ?");
        }
        bool ok = false;
        const double n = v.toDouble(&ok);
        if (!ok)
            return {};
        const char *sql = op == QLatin1String("IS") ? " = ?" : op == QLatin1String("IS_NOT") ? " != ?"
            : op == QLatin1String("GT") ? " > ?" : op == QLatin1String("LT") ? " < ?" : nullptr;
        if (!sql)
            return {};
        args << n;
        return col + QLatin1String(sql);
    }
    if (type == QLatin1String("bool")) {
        if (op != QLatin1String("TRUE") && op != QLatin1String("FALSE"))
            return {};
        const bool truth = op == QLatin1String("TRUE");
        if (col == QLatin1String("__downloaded"))
            return QStringLiteral("s.id %1 (SELECT songId FROM downloads WHERE state = 2)").arg(truth ? QStringLiteral("IN") : QStringLiteral("NOT IN"));
        return col + (truth ? QStringLiteral(" = 1") : QStringLiteral(" = 0"));
    }
    // days
    if (op == QLatin1String("NEVER"))
        return col + QStringLiteral(" = 0");
    if (op == QLatin1String("IN_LAST") || op == QLatin1String("NOT_IN_LAST")) {
        bool ok = false;
        const qint64 days = v.toLongLong(&ok);
        if (!ok)
            return {};
        args << now - days * 86400000LL;
        return col + (op == QLatin1String("IN_LAST") ? QStringLiteral(" >= ?") : QStringLiteral(" < ?"));
    }
    return {};
}
}

QString Smart::fieldType(const QString &field)
{
    const Field *f = find(field);
    return f ? QLatin1String(f->type) : QString();
}

QStringList Smart::fields()
{
    QStringList out;
    for (const Field &f : kFields)
        out << QLatin1String(f.name);
    return out;
}

QStringList Smart::opsFor(const QString &type)
{
    if (type == QLatin1String("text"))
        return {QStringLiteral("CONTAINS"), QStringLiteral("NOT_CONTAINS"), QStringLiteral("IS"), QStringLiteral("IS_NOT"), QStringLiteral("STARTS_WITH")};
    if (type == QLatin1String("number"))
        return {QStringLiteral("IS"), QStringLiteral("IS_NOT"), QStringLiteral("GT"), QStringLiteral("LT"), QStringLiteral("BETWEEN")};
    if (type == QLatin1String("bool"))
        return {QStringLiteral("TRUE"), QStringLiteral("FALSE")};
    if (type == QLatin1String("days"))
        return {QStringLiteral("IN_LAST"), QStringLiteral("NOT_IN_LAST"), QStringLiteral("NEVER")};
    return {};
}

QStringList Smart::sorts()
{
    return {QStringLiteral("RANDOM"), QStringLiteral("TITLE"), QStringLiteral("ARTIST"), QStringLiteral("ALBUM"),
            QStringLiteral("ADDED"), QStringLiteral("YEAR"), QStringLiteral("PLAYS"), QStringLiteral("LAST_PLAYED"),
            QStringLiteral("RATING"), QStringLiteral("DURATION")};
}

Smart::Query Smart::compile(const QJsonObject &spec, qint64 nowMs, bool stable)
{
    Query q;
    QStringList clauses;
    for (const auto &r : spec.value(QLatin1String("rules")).toArray()) {
        const QString c = clause(r.toObject(), q.args, nowMs);
        if (!c.isEmpty())
            clauses << QLatin1Char('(') + c + QLatin1Char(')');
    }
    const bool all = spec.value(QLatin1String("matchAll")).toBool(true);
    if (!clauses.isEmpty())
        q.where = QStringLiteral(" AND (") + clauses.join(all ? QStringLiteral(" AND ") : QStringLiteral(" OR ")) + QLatin1Char(')');
    QString sort = spec.value(QLatin1String("sort")).toString(QStringLiteral("RANDOM"));
    if (sort == QLatin1String("RANDOM") && stable)
        sort = QStringLiteral("PLAYS");
    q.order = sort == QLatin1String("RANDOM") ? QStringLiteral("RANDOM()")
                                              : sortSql().value(sort, sortSql().value(QStringLiteral("TITLE")));
    if (stable || sort != QLatin1String("RANDOM"))
        q.order += QStringLiteral(", s.id");
    q.limit = qMax(0, spec.value(QLatin1String("limit")).toInt(100));
    return q;
}

QStringList Smart::evaluateIds(QSqlDatabase &db, const QString &specJson, bool stable)
{
    const Query c = compile(QJsonDocument::fromJson(specJson.toUtf8()).object(), QDateTime::currentMSecsSinceEpoch(), stable);
    QString sql = QStringLiteral("SELECT s.id FROM songs s WHERE s.isPrimary = 1") + c.where + QStringLiteral(" ORDER BY ") + c.order;
    if (c.limit > 0)
        sql += QStringLiteral(" LIMIT %1").arg(c.limit);
    QSqlQuery q = Database::exec(db, sql, c.args);
    QStringList out;
    while (q.next())
        out << q.value(0).toString();
    return out;
}

qint64 Smart::save(QSqlDatabase &db, qint64 id, const QString &name, const QString &specJson)
{
    if (id > 0) {
        Database::exec(db, QStringLiteral("UPDATE smart_playlists SET name = ?, specJson = ? WHERE id = ?"), {name, specJson, id});
        return id;
    }
    QSqlQuery q = Database::exec(db, QStringLiteral("INSERT INTO smart_playlists (name, specJson, createdAt) VALUES (?,?,?)"),
                                 {name, specJson, QDateTime::currentMSecsSinceEpoch()});
    return q.lastInsertId().toLongLong();
}

void Smart::remove(QSqlDatabase &db, qint64 id)
{
    Database::exec(db, QStringLiteral("DELETE FROM smart_playlists WHERE id = ?"), {id});
    Database::exec(db, QStringLiteral("DELETE FROM offline_pins WHERE kind = 'smart' AND targetId = ?"), {QString::number(id)});
}

bool Smart::load(QSqlDatabase &db, qint64 id, QString *name, QString *specJson)
{
    QSqlQuery q = Database::exec(db, QStringLiteral("SELECT name, specJson FROM smart_playlists WHERE id = ?"), {id});
    if (!q.next())
        return false;
    if (name)
        *name = q.value(0).toString();
    if (specJson)
        *specJson = q.value(1).toString();
    return true;
}
