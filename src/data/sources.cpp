#include "sources.h"
#include "core/gid.h"
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

SourceStore::SourceStore(const QString &file, QObject *parent) : QObject(parent), m_file(file) { load(); }

void SourceStore::load()
{
    QFile f(m_file);
    if (!f.open(QIODevice::ReadOnly))
        return;
    const QJsonArray arr = QJsonDocument::fromJson(f.readAll()).array();
    QMutexLocker lock(&m_mutex);
    m_sources.clear();
    for (const auto &v : arr) {
        const QJsonObject o = v.toObject();
        Source s;
        s.id = o.value(QLatin1String("id")).toString();
        if (s.id.isEmpty())
            continue;
        s.server = o.value(QLatin1String("kind")).toString() != QLatin1String("LOCAL");
        s.name = o.value(QLatin1String("name")).toString();
        s.baseUrl = o.value(QLatin1String("baseUrl")).toString();
        s.username = o.value(QLatin1String("username")).toString();
        s.token = o.value(QLatin1String("token")).toString();
        s.salt = o.value(QLatin1String("salt")).toString();
        s.enabled = o.value(QLatin1String("enabled")).toBool(true);
        for (const auto &d : o.value(QLatin1String("folders")).toArray())
            s.folders.append(d.toString());
        m_sources.append(s);
    }
}

void SourceStore::save() const
{
    QJsonArray arr;
    for (const Source &s : all()) {
        QJsonObject o;
        o[QLatin1String("id")] = s.id;
        o[QLatin1String("kind")] = s.server ? QStringLiteral("SERVER") : QStringLiteral("LOCAL");
        o[QLatin1String("name")] = s.name;
        o[QLatin1String("baseUrl")] = s.baseUrl;
        o[QLatin1String("username")] = s.username;
        o[QLatin1String("token")] = s.token;
        o[QLatin1String("salt")] = s.salt;
        o[QLatin1String("enabled")] = s.enabled;
        o[QLatin1String("folders")] = QJsonArray::fromStringList(s.folders);
        arr.append(o);
    }
    QDir().mkpath(QFileInfo(m_file).absolutePath());
    QSaveFile f(m_file);
    if (!f.open(QIODevice::WriteOnly))
        return;
    f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    f.write(QJsonDocument(arr).toJson());
    f.commit();
}

QList<Source> SourceStore::all() const
{
    QMutexLocker lock(&m_mutex);
    return m_sources;
}

QList<Source> SourceStore::enabled() const
{
    QList<Source> out;
    for (const Source &s : all())
        if (s.enabled)
            out.append(s);
    return out;
}

bool SourceStore::find(const QString &id, Source *out) const
{
    QMutexLocker lock(&m_mutex);
    for (const Source &s : m_sources) {
        if (s.id == id) {
            if (out)
                *out = s;
            return true;
        }
    }
    return false;
}

bool SourceStore::credentialsFor(const QString &globalId, Credentials *out) const
{
    Source s;
    if (!find(Gid::source(globalId), &s) || !s.server)
        return false;
    *out = s.credentials();
    return true;
}

QVariantList SourceStore::list() const
{
    QVariantList out;
    for (const Source &s : all()) {
        out.append(QVariantMap{{QStringLiteral("id"), s.id},
                               {QStringLiteral("server"), s.server},
                               {QStringLiteral("name"), s.name},
                               {QStringLiteral("baseUrl"), s.baseUrl},
                               {QStringLiteral("username"), s.username},
                               {QStringLiteral("enabled"), s.enabled}});
    }
    return out;
}

int SourceStore::count() const
{
    QMutexLocker lock(&m_mutex);
    return int(m_sources.size());
}

void SourceStore::upsert(const Source &s)
{
    {
        QMutexLocker lock(&m_mutex);
        bool found = false;
        for (Source &old : m_sources) {
            if (old.id == s.id) {
                old = s;
                found = true;
            }
        }
        if (!found)
            m_sources.append(s);
    }
    save();
    Q_EMIT changed();
}

QString SourceStore::nextServerId() const
{
    QMutexLocker lock(&m_mutex);
    for (int n = 1;; ++n) {
        const QString id = QStringLiteral("s%1").arg(n);
        bool used = false;
        for (const Source &s : m_sources)
            used = used || s.id == id;
        if (!used)
            return id;
    }
}

void SourceStore::remove(const QString &id)
{
    {
        QMutexLocker lock(&m_mutex);
        m_sources.removeIf([&](const Source &s) { return s.id == id; });
    }
    save();
    Q_EMIT removed(id);
    Q_EMIT changed();
}

void SourceStore::setEnabled(const QString &id, bool enabled)
{
    {
        QMutexLocker lock(&m_mutex);
        for (Source &s : m_sources)
            if (s.id == id)
                s.enabled = enabled;
    }
    save();
    Q_EMIT changed();
}
