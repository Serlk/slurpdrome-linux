#include "lyrics.h"
#include "core/gid.h"
#include "database.h"
#include "player/player.h"
#include "store.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QRegularExpression>
#include <QThreadPool>
#include <algorithm>

namespace {
QString encode(const QList<Lyrics::Line> &lines)
{
    QJsonArray arr;
    for (const Lyrics::Line &l : lines)
        arr.append(QJsonObject{{QStringLiteral("t"), double(l.t)}, {QStringLiteral("v"), l.v}});
    return QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact));
}

QList<Lyrics::Line> decode(const QString &json)
{
    QList<Lyrics::Line> out;
    for (const auto &v : QJsonDocument::fromJson(json.toUtf8()).array()) {
        const QJsonObject o = v.toObject();
        out.append({qint64(o.value(QLatin1String("t")).toDouble(-1)), o.value(QLatin1String("v")).toString()});
    }
    return out;
}

// Blocking: the server's answer for one song (empty = it has none). Throws when unreachable.
QList<Lyrics::Line> fetch(const SourceStore &sources, const Song &song, bool *synced)
{
    *synced = false;
    Credentials creds;
    if (!sources.credentialsFor(song.id, &creds)) {
        // a local file: any server may still know the song by artist and title
        bool found = false;
        for (const Source &s : sources.enabled())
            if (s.server) {
                creds = s.credentials();
                found = true;
                break;
            }
        if (!found)
            return {};
    }
    SubsonicClient api(creds);
    api.setTimeout(12000);
    QList<Lyrics::Line> out;
    if (!Gid::isLocal(song.id) && !Gid::isVirtual(song.id)) {
        try {
            for (const SubsonicClient::LyricLine &l : api.getLyricsBySongId(Gid::raw(song.id), synced))
                out.append({l.startMs, l.text});
        } catch (const SubsonicError &e) {
            if (e.transient())
                throw;   // an old server simply does not know the call: fall through to plain lyrics
        }
    }
    if (!out.isEmpty())
        return out;
    const QString plain = api.getLyricsText(song.artist, song.title);
    if (plain.trimmed().isEmpty())
        return {};
    out = Lyrics::parseLrc(plain);
    if (!out.isEmpty()) {
        *synced = true;
        return out;
    }
    for (const QString &line : plain.split(QLatin1Char('\n')))
        out.append({-1, line.trimmed()});
    return out;
}
}

QList<Lyrics::Line> Lyrics::parseLrc(const QString &text)
{
    static const QRegularExpression tag(QStringLiteral("\\[(\\d{1,2}):(\\d{2})(?:[.:](\\d{1,3}))?\\]"));
    QList<Line> out;
    for (const QString &raw : text.split(QLatin1Char('\n'))) {
        QRegularExpressionMatchIterator it = tag.globalMatch(raw);
        QList<qint64> stamps;
        qsizetype end = 0;
        while (it.hasNext()) {
            const QRegularExpressionMatch m = it.next();
            const QString frac = m.captured(3);
            const int ms = frac.isEmpty() ? 0 : frac.size() == 1 ? frac.toInt() * 100 : frac.size() == 2 ? frac.toInt() * 10 : frac.left(3).toInt();
            stamps << m.captured(1).toLongLong() * 60000 + m.captured(2).toLongLong() * 1000 + ms;
            end = m.capturedEnd();
        }
        const QString content = raw.mid(end).trimmed();
        for (qint64 t : std::as_const(stamps))
            out.append({t, content});
    }
    if (out.size() < 2)
        return {};
    std::stable_sort(out.begin(), out.end(), [](const Line &a, const Line &b) { return a.t < b.t; });
    return out;
}

int Lyrics::lineAt(const QList<qint64> &starts, qint64 positionMs)
{
    return int(std::upper_bound(starts.cbegin(), starts.cend(), positionMs) - starts.cbegin()) - 1;
}

Lyrics::Lyrics(SourceStore *sources, Player *player, QObject *parent) : QObject(parent), m_sources(sources), m_player(player)
{
    connect(player, &Player::currentChanged, this, &Lyrics::load);
    connect(player, &Player::positionChanged, this, &Lyrics::follow);
}

void Lyrics::setWanted(bool wanted)
{
    if (m_wanted == wanted)
        return;
    m_wanted = wanted;
    Q_EMIT wantedChanged();
    if (wanted) {
        m_songId.clear();
        load();
    }
}

void Lyrics::follow()
{
    const int line = m_synced ? lineAt(m_starts, m_player->position()) : -1;
    if (line == m_current)
        return;
    m_current = line;
    Q_EMIT currentChanged();
}

void Lyrics::load()
{
    const Song song = m_player->currentSong();
    if (!m_wanted || song.id == m_songId)
        return;
    m_songId = song.id;
    m_lines.clear();
    m_starts.clear();
    m_synced = false;
    m_current = -1;
    m_loading = song.valid();
    Q_EMIT changed();
    Q_EMIT currentChanged();
    if (!song.valid())
        return;
    QPointer<Lyrics> self(this);
    SourceStore *sources = m_sources;
    QThreadPool::globalInstance()->start([self, sources, song] {
        QSqlDatabase db = Database::get();
        QList<Line> lines;
        bool synced = false, cached = false;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        {
            QSqlQuery q = Database::exec(db, QStringLiteral("SELECT synced, linesJson, fetchedAt FROM lyrics WHERE songId = ?"), {song.id});
            if (q.next()) {
                lines = decode(q.value(1).toString());
                synced = q.value(0).toBool();
                // "the server has none" is believed for three days, then asked again
                cached = !lines.isEmpty() || now - q.value(2).toLongLong() < 3 * 86400000LL;
            }
        }
        if (!cached) {
            try {
                lines = fetch(*sources, song, &synced);
                Database::exec(db, QStringLiteral("INSERT OR REPLACE INTO lyrics (songId, synced, linesJson, fetchedAt) VALUES (?,?,?,?)"),
                               {song.id, synced, encode(lines), now});
            } catch (const SubsonicError &) {
                // unreachable: show what was cached (possibly nothing) and try again next time
            }
        }
        QMetaObject::invokeMethod(qApp, [self, song, lines, synced] {
            if (!self || self->m_songId != song.id)
                return;   // another track meanwhile
            for (const Line &l : lines) {
                self->m_lines.append(QVariantMap{{QStringLiteral("t"), l.t}, {QStringLiteral("v"), l.v}});
                self->m_starts.append(l.t);
            }
            self->m_synced = synced;
            self->m_loading = false;
            Q_EMIT self->changed();
            self->follow();
        }, Qt::QueuedConnection);
    });
}
