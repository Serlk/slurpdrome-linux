#pragma once
#include <QJsonObject>
#include <QSqlDatabase>
#include <QString>
#include <QVariantList>

// Smart playlists: a list of rules over the library, compiled to SQL every time it is shown.
// The stored form is the same JSON as in the Android app:
//   {"matchAll":true,"rules":[{"field":"GENRE","op":"CONTAINS","value":"rock"}],"sort":"RANDOM","limit":100}
namespace Smart {
// field → value type: text | number | bool | days. Empty for an unknown field.
QString fieldType(const QString &field);
QStringList fields();
QStringList opsFor(const QString &type);
QStringList sorts();   // RANDOM first

struct Query {
    QString where;   // starts with " AND (…)" or is empty; to be appended after "WHERE s.isPrimary = 1"
    QString order;   // an ORDER BY body
    int limit = 0;
    QVariantList args;
};
// Pure rule → SQL compiler: values are always bound, never concatenated. Rules that cannot be
// understood (an empty number, an unknown field) are left out. Columns are prefixed with "s.".
// stable: a random order is replaced by a fixed one (for "keep offline", which must not churn).
Query compile(const QJsonObject &spec, qint64 nowMs, bool stable = false);

QStringList evaluateIds(QSqlDatabase &db, const QString &specJson, bool stable = false);

qint64 save(QSqlDatabase &db, qint64 id, const QString &name, const QString &specJson);   // id 0 = new
void remove(QSqlDatabase &db, qint64 id);
bool load(QSqlDatabase &db, qint64 id, QString *name, QString *specJson);
}
