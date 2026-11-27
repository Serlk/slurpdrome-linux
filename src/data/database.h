#pragma once
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QString>
#include <QVariant>

// One SQLite file (WAL), one connection per thread. Call init() once from the main thread;
// after that Database::get() hands the calling thread its own connection.
namespace Database {
bool init(const QString &path, QString *error = nullptr);
QSqlDatabase get();
QString path();

// Prepared statement with positional values; logs and returns an inactive query on failure.
QSqlQuery exec(QSqlDatabase &db, const QString &sql, const QVariantList &args = {});

class Transaction
{
public:
    explicit Transaction(QSqlDatabase &db) : m_db(db) { m_db.transaction(); }
    ~Transaction() { if (!m_done) m_db.rollback(); }
    bool commit() { m_done = true; return m_db.commit(); }
private:
    QSqlDatabase &m_db;
    bool m_done = false;
};

inline constexpr int SchemaVersion = 4;
}
