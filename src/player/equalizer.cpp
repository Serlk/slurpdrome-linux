#include "equalizer.h"
#include "decoder.h"
#include "engine.h"
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSaveFile>
#include <QUrl>
#include <cmath>

namespace {
const QString kRaw = QStringLiteral("https://raw.githubusercontent.com/jaakkopasanen/AutoEq/master");

QVariantMap toMap(const EqProfile &p, const QString &shown)
{
    QVariantMap m = p.toJson().toVariantMap();
    m.insert(QStringLiteral("label"), shown);
    return m;
}
}

Equalizer::Equalizer(Engine *engine, const QString &file, const QString &cacheDir, QObject *parent)
    : QObject(parent), m_engine(engine), m_file(file), m_cacheDir(cacheDir), m_base(kRaw)
{
    QFile f(file);
    if (f.open(QIODevice::ReadOnly)) {
        const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
        m_enabled = o.value(QLatin1String("enabled")).toBool();
        m_autoSwitch = o.value(QLatin1String("autoSwitch")).toBool(true);
        m_profileId = o.value(QLatin1String("profileId")).toString(QStringLiteral("flat"));
        const QJsonObject bound = o.value(QLatin1String("deviceProfiles")).toObject();
        for (auto it = bound.begin(); it != bound.end(); ++it)
            m_deviceProfiles.insert(it.key(), it.value().toString());
        const QJsonArray arr = o.value(QLatin1String("profiles")).toArray();
        for (const QJsonValue &v : arr) {
            const EqProfile p = EqProfile::fromJson(v.toObject());
            if (!p.id.isEmpty())
                m_custom.append(p);
        }
    }
    apply();
}

void Equalizer::save() const
{
    QJsonObject bound;
    for (auto it = m_deviceProfiles.begin(); it != m_deviceProfiles.end(); ++it)
        bound.insert(it.key(), it.value());
    QJsonArray arr;
    for (const EqProfile &p : m_custom)
        arr.append(p.toJson());
    const QJsonObject o{{QStringLiteral("enabled"), m_enabled}, {QStringLiteral("autoSwitch"), m_autoSwitch},
                        {QStringLiteral("profileId"), m_profileId}, {QStringLiteral("deviceProfiles"), bound},
                        {QStringLiteral("profiles"), arr}};
    QDir().mkpath(QFileInfo(m_file).absolutePath());
    QSaveFile f(m_file);
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(o).toJson(QJsonDocument::Compact));
        f.commit();
    }
}

QList<EqProfile> Equalizer::all() const { return EqProfile::builtins() + m_custom; }

EqProfile Equalizer::activeProfile() const
{
    const QString bound = m_autoSwitch ? m_deviceProfiles.value(m_deviceKey) : QString();
    const QList<EqProfile> list = all();
    for (const QString &id : {bound, m_profileId})
        for (const EqProfile &p : list)
            if (!id.isEmpty() && p.id == id)
                return p;
    return list.first();
}

QString Equalizer::displayName(const EqProfile &p) const
{
    if (p.origin != QLatin1String("builtin"))
        return p.name;
    if (p.id == QLatin1String("flat")) return tr("Flat");
    if (p.id == QLatin1String("bass")) return tr("Bass boost");
    if (p.id == QLatin1String("treble")) return tr("Treble boost");
    if (p.id == QLatin1String("vocal")) return tr("Vocal");
    if (p.id == QLatin1String("loudness")) return tr("Loudness");
    if (p.id == QLatin1String("rock")) return tr("Rock");
    if (p.id == QLatin1String("electronic")) return tr("Electronic");
    if (p.id == QLatin1String("podcast")) return tr("Speech");
    return p.name;
}

QVariantList Equalizer::profiles() const
{
    QVariantList out;
    const QList<EqProfile> list = all();
    for (const EqProfile &p : list)
        out.append(toMap(p, displayName(p)));
    return out;
}

QVariantMap Equalizer::active() const
{
    const EqProfile p = activeProfile();
    return toMap(p, displayName(p));
}

void Equalizer::apply()
{
    if (!m_previewing)
        m_engine->setEq(EqConfig::compile(activeProfile(), m_enabled, Decoder::Rate));
}

void Equalizer::setEnabled(bool on)
{
    if (m_enabled == on)
        return;
    m_enabled = on;
    save();
    apply();
    Q_EMIT changed();
}

void Equalizer::setAutoSwitch(bool on)
{
    if (m_autoSwitch == on)
        return;
    m_autoSwitch = on;
    save();
    apply();
    Q_EMIT changed();
}

void Equalizer::select(const QString &id)
{
    m_profileId = id;
    if (m_deviceProfiles.contains(m_deviceKey))
        m_deviceProfiles.insert(m_deviceKey, id);
    m_enabled = true;
    m_previewing = false;
    save();
    apply();
    Q_EMIT changed();
}

void Equalizer::bindDevice(bool bound)
{
    if (m_deviceKey.isEmpty())
        return;
    const QString id = activeProfile().id;
    if (bound) {
        m_deviceProfiles.insert(m_deviceKey, id);
        m_autoSwitch = true;
    } else {
        m_deviceProfiles.remove(m_deviceKey);
        m_profileId = id;   // what is heard does not change by lifting the binding
    }
    save();
    apply();
    Q_EMIT changed();
}

void Equalizer::preview(const QVariantMap &profile)
{
    m_previewing = true;
    m_engine->setEq(EqConfig::compile(EqProfile::fromJson(QJsonObject::fromVariantMap(profile)), m_enabled,
                                      Decoder::Rate));
}

void Equalizer::endPreview()
{
    m_previewing = false;
    apply();
}

QString Equalizer::commit(const QVariantMap &profile)
{
    EqProfile p = EqProfile::fromJson(QJsonObject::fromVariantMap(profile));
    if (p.origin != QLatin1String("manual")) {
        const EqProfile original = p;
        p.id = QStringLiteral("custom:%1").arg(QDateTime::currentMSecsSinceEpoch());
        p.name = tr("%1 (mine)").arg(displayName(original));
        p.origin = QStringLiteral("manual");
        m_profileId = p.id;
        m_deviceProfiles.remove(m_deviceKey);
    }
    m_custom.removeIf([&](const EqProfile &c) { return c.id == p.id; });
    m_custom.append(p);
    m_previewing = false;
    save();
    apply();
    Q_EMIT changed();
    return p.id;
}

void Equalizer::remove(const QString &id)
{
    if (m_custom.removeIf([&](const EqProfile &c) { return c.id == id; }) == 0)
        return;
    if (m_profileId == id)
        m_profileId = QStringLiteral("flat");
    m_deviceProfiles.removeIf([&](const auto &it) { return it.value() == id; });
    m_previewing = false;
    save();
    apply();
    Q_EMIT changed();
}

QVariantList Equalizer::response(const QVariantMap &profile, int points) const
{
    const EqProfile p = EqProfile::fromJson(QJsonObject::fromVariantMap(profile));
    QVariantList out;
    out.reserve(points);
    for (int i = 0; i < points; ++i)
        out.append(p.responseDb(20.0 * std::pow(1000.0, double(i) / qMax(1, points - 1))));
    return out;
}

void Equalizer::setDevice(const QString &key, const QString &label, bool external)
{
    if (key == m_deviceKey)
        return;
    const bool lost = m_deviceExternal && !m_deviceKey.isEmpty();
    m_deviceKey = key;
    m_deviceLabel = label;
    m_deviceExternal = external;
    apply();
    Q_EMIT changed();
    if (lost)
        Q_EMIT deviceLost();
}

// ---------------- AutoEq ----------------

QList<Equalizer::Entry> Equalizer::parseIndex(const QString &markdown)
{
    static const QRegularExpression line(QStringLiteral(R"(^- \[(.+?)\]\(\./(.+?)\) by (.+)$)"));
    QList<Entry> out;
    const QStringList lines = markdown.split(QLatin1Char('\n'));
    for (const QString &l : lines)
        if (const auto m = line.match(l.trimmed()); m.hasMatch())
            out.append({m.captured(1), m.captured(2), m.captured(3)});
    return out;
}

void Equalizer::setCatalog(const QString &markdown)
{
    m_catalog = parseIndex(markdown);
    m_catalogState = m_catalog.isEmpty() ? QStringLiteral("error") : QStringLiteral("ready");
    m_catalogError = m_catalog.isEmpty() ? tr("The catalogue is empty") : QString();
    Q_EMIT catalogChanged();
}

// ~8800 headphone corrections from github.com/jaakkopasanen/AutoEq; the index is kept a week.
void Equalizer::loadCatalog()
{
    if (m_catalogState == QLatin1String("loading") || m_catalogState == QLatin1String("ready"))
        return;
    const QString cached = m_cacheDir + QStringLiteral("/autoeq-index.md");
    const QFileInfo info(cached);
    QFile f(cached);
    const bool fresh = info.exists() && info.lastModified().daysTo(QDateTime::currentDateTime()) < 7;
    if (fresh && f.open(QIODevice::ReadOnly)) {
        setCatalog(QString::fromUtf8(f.readAll()));
        if (m_catalogState == QLatin1String("ready"))
            return;
    }
    m_catalogState = QStringLiteral("loading");
    m_catalogError.clear();
    Q_EMIT catalogChanged();
    if (!m_net)
        m_net = new QNetworkAccessManager(this);
    QNetworkRequest req(QUrl(m_base + QStringLiteral("/results/INDEX.md")));
    req.setTransferTimeout(30000);
    QNetworkReply *reply = m_net->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, cached] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            // an old copy is better than nothing
            QFile old(cached);
            if (old.open(QIODevice::ReadOnly)) {
                setCatalog(QString::fromUtf8(old.readAll()));
                return;
            }
            m_catalogState = QStringLiteral("error");
            m_catalogError = reply->errorString();
            Q_EMIT catalogChanged();
            return;
        }
        const QByteArray body = reply->readAll();
        QDir().mkpath(m_cacheDir);
        QSaveFile out(cached);
        if (out.open(QIODevice::WriteOnly)) {
            out.write(body);
            out.commit();
        }
        setCatalog(QString::fromUtf8(body));
    });
}

QVariantList Equalizer::search(const QString &query) const
{
    QVariantList out;
    const QString q = query.trimmed();
    if (q.size() < 2)
        return out;
    for (const Entry &e : m_catalog) {
        if (!e.name.contains(q, Qt::CaseInsensitive))
            continue;
        out.append(QVariantMap{{QStringLiteral("name"), e.name}, {QStringLiteral("path"), e.path},
                               {QStringLiteral("source"), e.source}});
        if (out.size() >= 60)
            break;
    }
    return out;
}

void Equalizer::importAutoEq(const QString &path)
{
    if (!m_importing.isEmpty())
        return;
    Entry entry;
    for (const Entry &e : m_catalog)
        if (e.path == path)
            entry = e;
    if (entry.path.isEmpty())
        return;
    // the file is named after its folder: "<folder>/<folder> ParametricEQ.txt"
    const QString folder = QUrl::fromPercentEncoding(path.section(QLatin1Char('/'), -1).toUtf8());
    const QString file = QString::fromLatin1(QUrl::toPercentEncoding(folder + QStringLiteral(" ParametricEQ.txt")));
    const QUrl url = QUrl::fromEncoded((m_base + QStringLiteral("/results/") + path + QLatin1Char('/') + file).toUtf8());
    m_importing = path;
    m_catalogError.clear();
    Q_EMIT catalogChanged();
    if (!m_net)
        m_net = new QNetworkAccessManager(this);
    QNetworkRequest req(url);
    req.setTransferTimeout(30000);
    QNetworkReply *reply = m_net->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, entry] {
        reply->deleteLater();
        m_importing.clear();
        EqProfile p;
        if (reply->error() == QNetworkReply::NoError) {
            const QString source = entry.source.section(QStringLiteral(" on "), 0, 0);
            p = EqProfile::parseAutoEq(QStringLiteral("autoeq:%1").arg(qHash(entry.path), 0, 16),
                                       QStringLiteral("%1 · %2").arg(entry.name, source),
                                       QString::fromUtf8(reply->readAll()));
            if (p.id.isEmpty())
                m_catalogError = tr("The profile was not recognised");
        } else {
            m_catalogError = reply->errorString();
        }
        Q_EMIT catalogChanged();
        if (p.id.isEmpty())
            return;
        // imported for the headphones in use right now: bound to them straight away
        m_custom.removeIf([&](const EqProfile &c) { return c.id == p.id; });
        m_custom.append(p);
        m_profileId = p.id;
        if (!m_deviceKey.isEmpty())
            m_deviceProfiles.insert(m_deviceKey, p.id);
        m_enabled = true;
        m_previewing = false;
        save();
        apply();
        Q_EMIT changed();
        Q_EMIT imported(p.name);
    });
}
