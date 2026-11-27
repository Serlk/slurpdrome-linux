#include "mixes.h"
#include "core/gid.h"
#include "database.h"
#include "player/player.h"
#include "settings.h"
#include "store.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QPointer>
#include <QThreadPool>
#include <algorithm>
#include <climits>
#include <cmath>
#include <functional>
#include <random>

namespace {
constexpr qint64 kDay = 86400000LL;
constexpr double kHalfLifeDays = 21.0;

struct Track {
    QString id, artistId, albumId, artist, genre, genreName, coverArt;
    int year = 0, rating = 0;
    bool starred = false;
    qint64 playCount = 0, lastPlayed = 0;
    const QString &artistKey() const { return artistId.isEmpty() ? artist : artistId; }
};

struct Profile {
    QList<Track> songs;
    QHash<QString, const Track *> byId;
    QHash<QString, double> songScore, artist, genre;
    QSet<QString> played, recent;
    QHash<QString, qint64> lastHeard;
    std::mt19937_64 rng;

    double score(const QString &id) const { return songScore.value(id, 0.0); }
    double affinity(const Track &t) const { return artist.value(t.artistId, 0.0) * 0.6 + genre.value(t.genre, 0.0) * 0.4; }
};

// Squash to roughly [-1, 1] so artist and genre weights compare regardless of history size.
void squash(QHash<QString, double> &m)
{
    double scale = 0;
    for (double v : std::as_const(m))
        scale = qMax(scale, std::abs(v));
    if (scale <= 0)
        return;
    for (double &v : m)
        v /= scale;
}

Profile buildProfile(QSqlDatabase &db, const MixEngine::Options &opts, const QSet<QString> &exclude = {})
{
    Profile p;
    std::random_device rd;
    p.rng.seed(opts.seed ? opts.seed : (quint64(rd()) << 32) ^ rd());
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QList<Track> all;
    {
        QSqlQuery q = Database::exec(db, QStringLiteral(
            "SELECT id, COALESCE(groupArtistId, artistId), COALESCE(groupAlbumId, albumId), artist, genre, coverArt, "
            "year, starred, rating, playCount, lastPlayed FROM songs WHERE isPrimary = 1"));
        while (q.next()) {
            Track t;
            t.id = q.value(0).toString();
            t.artistId = q.value(1).toString();
            t.albumId = q.value(2).toString();
            t.artist = q.value(3).toString();
            t.genreName = q.value(4).toString();
            t.genre = t.genreName.toLower();
            t.coverArt = q.value(5).toString();
            t.year = q.value(6).toInt();
            t.starred = q.value(7).toBool();
            t.rating = q.value(8).toInt();
            t.playCount = q.value(9).toLongLong();
            t.lastPlayed = q.value(10).toLongLong();
            all.append(t);
        }
    }
    QHash<QString, const Track *> allById;
    for (const Track &t : std::as_const(all))
        allById.insert(t.id, &t);

    // every listening session is an implicit rating, fading with age
    {
        QSqlQuery q = Database::exec(db, QStringLiteral("SELECT songId, startedAt, listenedMs, durationMs, skipped, completed "
                                                        "FROM play_events WHERE startedAt >= ?"), {now - 180 * kDay});
        while (q.next()) {
            const QString id = q.value(0).toString();
            const qint64 at = q.value(1).toLongLong();
            const double listened = q.value(2).toDouble(), duration = q.value(3).toDouble();
            const bool skipped = q.value(4).toBool(), completed = q.value(5).toBool();
            const double frac = duration > 0 ? listened / duration : 0.0;
            const double signal = completed || frac >= 0.8 ? 1.0
                : skipped && (listened < 30000 || frac < 0.25) ? -0.8
                : frac >= 0.5 ? 0.6 : 0.3;
            p.songScore[id] += signal * std::pow(0.5, double(now - at) / kDay / kHalfLifeDays);
            p.lastHeard[id] = qMax(p.lastHeard.value(id, 0), at);
            p.played.insert(id);
        }
    }
    // explicit signals and the server-side history (plays from other clients, before we existed)
    for (const Track &t : std::as_const(all)) {
        double explicitScore = 0;
        if (t.starred)
            explicitScore += 2.0;
        if (t.rating > 0)
            explicitScore += (t.rating - 3) * 0.8;
        if (t.playCount > 0)
            explicitScore += std::log1p(double(t.playCount)) * 0.35;
        if (explicitScore != 0)
            p.songScore[t.id] += explicitScore;
        if (t.lastPlayed > 0)
            p.lastHeard[t.id] = qMax(p.lastHeard.value(t.id, 0), t.lastPlayed);
        if (t.playCount > 0 || t.lastPlayed > 0)
            p.played.insert(t.id);
    }
    for (auto it = p.songScore.constBegin(); it != p.songScore.constEnd(); ++it) {
        const Track *t = allById.value(it.key());
        if (!t)
            continue;
        if (!t->artistId.isEmpty())
            p.artist[t->artistId] += it.value();
        if (!t->genre.isEmpty())
            p.genre[t->genre] += it.value();
    }
    {
        QSqlQuery q = Database::exec(db, QStringLiteral("SELECT id FROM artists WHERE starred = 1"));
        while (q.next())
            if (p.artist.contains(q.value(0).toString()))
                p.artist[q.value(0).toString()] += 3.0;
    }
    squash(p.artist);
    squash(p.genre);

    const qint64 recentCut = now - qint64(opts.excludeRecentHours) * 3600000LL;
    for (auto it = p.lastHeard.constBegin(); it != p.lastHeard.constEnd(); ++it)
        if (it.value() >= recentCut)
            p.recent.insert(it.key());

    for (const Track &t : std::as_const(all))
        if (!exclude.contains(t.id))
            p.songs.append(t);
    for (const Track &t : std::as_const(p.songs))
        p.byId.insert(t.id, &t);
    return p;
}

using Pool = QList<const Track *>;

// Weighted sampling without replacement (Efraimidis–Spirakis): key = ln(u) / w.
Pool sample(Profile &p, const Pool &pool, int n, const std::function<double(const Track &)> &weight)
{
    if (n <= 0 || pool.isEmpty())
        return {};
    std::uniform_real_distribution<double> uniform(1e-12, 1.0);
    QList<QPair<double, const Track *>> keyed;
    keyed.reserve(pool.size());
    for (const Track *t : pool) {
        const double w = weight(*t);
        if (w > 0)
            keyed.append({std::log(uniform(p.rng)) / w, t});
    }
    const int take = qMin<int>(n, int(keyed.size()));
    std::partial_sort(keyed.begin(), keyed.begin() + take, keyed.end(),
                      [](const auto &a, const auto &b) { return a.first > b.first; });
    Pool out;
    for (int i = 0; i < take; ++i)
        out.append(keyed.at(i).second);
    return out;
}

Pool filter(const Profile &p, const std::function<bool(const Track &)> &keep)
{
    Pool out;
    for (const Track &t : p.songs)
        if (keep(t))
            out.append(&t);
    return out;
}

// Re-orders so that the same artist never appears within `gap` slots, when possible.
QStringList diversify(const Pool &songs, int gap = 3)
{
    Pool pending = songs;
    Pool out;
    while (!pending.isEmpty()) {
        int pick = 0;
        for (int i = 0; i < pending.size(); ++i) {
            bool clash = false;
            for (int k = int(out.size()) - 1; k >= 0 && k >= int(out.size()) - gap; --k)
                clash = clash || out.at(k)->artistKey() == pending.at(i)->artistKey();
            if (!clash) {
                pick = i;
                break;
            }
        }
        out.append(pending.takeAt(pick));
    }
    QStringList ids;
    for (const Track *t : std::as_const(out))
        ids << t->id;
    return ids;
}

// ---- the servers' collaborative signal; every call is short and failure just means "no data" ----

QStringList similarSongs(const SourceStore &sources, const QString &seedId, int count, bool artist, const QElapsedTimer &clock,
                         int budgetMs)
{
    Credentials creds;
    if (clock.elapsed() >= budgetMs || !sources.credentialsFor(seedId, &creds))
        return {};
    QStringList out;
    try {
        SubsonicClient api(creds);
        api.setTimeout(int(qBound(qint64(500), qint64(budgetMs) - clock.elapsed(), qint64(3000))));
        const QString sid = Gid::source(seedId);
        for (const ApiSong &s : api.getSimilarSongs(Gid::serverRaw(seedId), count, artist))
            out << Gid::of(sid, s.id);
    } catch (const SubsonicError &) {
    }
    return out;
}

QSet<QString> similarArtists(const SourceStore &sources, const QString &artistId, const QElapsedTimer &clock, int budgetMs)
{
    Credentials creds;
    if (clock.elapsed() >= budgetMs || !sources.credentialsFor(artistId, &creds))
        return {};
    QSet<QString> out;
    try {
        SubsonicClient api(creds);
        api.setTimeout(int(qBound(qint64(500), qint64(budgetMs) - clock.elapsed(), qint64(3000))));
        const QString sid = Gid::source(artistId);
        for (const QString &id : api.getSimilarArtistIds(Gid::raw(artistId)))
            out.insert(Gid::of(sid, id));
    } catch (const SubsonicError &) {
    }
    return out;
}

QList<QString> topKeys(const QHash<QString, double> &m, int n)
{
    QList<QPair<double, QString>> list;
    for (auto it = m.constBegin(); it != m.constEnd(); ++it)
        if (it.value() > 0)
            list.append({it.value(), it.key()});
    std::sort(list.begin(), list.end(), [](const auto &a, const auto &b) { return a.first > b.first || (a.first == b.first && a.second < b.second); });
    QList<QString> out;
    for (int i = 0; i < list.size() && i < n; ++i)
        out << list.at(i).second;
    return out;
}

// Server similarity for the listener's top artists. Empty when offline.
QHash<QString, double> collaborativeBoost(const Profile &p, const SourceStore &sources, const MixEngine::Options &opts)
{
    QHash<QString, double> boost;
    if (!opts.online)
        return boost;
    QElapsedTimer clock;
    clock.start();
    const QList<QString> top = topKeys(p.artist, 4);
    for (int rank = 0; rank < top.size(); ++rank) {
        const QStringList list = similarSongs(sources, top.at(rank), 40, true, clock, 6000);
        for (int pos = 0; pos < list.size(); ++pos)
            if (p.byId.contains(list.at(pos)))
                boost[list.at(pos)] += 0.6 / (1 + rank) * (1.0 - pos / 60.0);
    }
    return boost;
}

QStringList personal(Profile &p, int size, double discoveryShare, const QHash<QString, double> &collab)
{
    const int nDiscovery = int(size * discoveryShare);
    const Pool familiar = sample(p, filter(p, [&](const Track &t) {
        return p.played.contains(t.id) && !p.recent.contains(t.id) && p.score(t.id) > 0;
    }), size - nDiscovery, [&](const Track &t) { return p.score(t.id) + qMax(0.0, p.affinity(t)); });
    const Pool fresh = sample(p, filter(p, [&](const Track &t) { return !p.played.contains(t.id); }),
                              nDiscovery + qMax<int>(0, size - nDiscovery - int(familiar.size())),
                              [&](const Track &t) { return 0.05 + qMax(0.0, p.affinity(t)) * 2 + collab.value(t.id, 0.0) * 2; });
    // interleave, so that discoveries are spread out and not bunched at the end
    Pool merged;
    const int every = fresh.isEmpty() ? INT_MAX : qMax<int>(1, int(familiar.size() + fresh.size()) / qMax<int>(1, int(fresh.size())));
    int f = 0, d = 0;
    for (int i = 0; f < familiar.size() || d < fresh.size(); ++i) {
        if ((every != INT_MAX && i % every == every - 1 && d < fresh.size()) || f >= familiar.size())
            merged.append(fresh.at(d++));
        else
            merged.append(familiar.at(f++));
    }
    return diversify(merged);
}

QStringList instantMixIds(Profile &p, const SourceStore &sources, const MixEngine::Options &opts, const MixEngine::Seed &seed,
                          int size, const QSet<QString> &avoidArtists, const QSet<QString> &exclude)
{
    using MixEngine::Seed;
    Pool seedSongs;
    for (const Track &t : std::as_const(p.songs)) {
        const bool match = seed.kind == Seed::Song ? t.id == seed.id
            : seed.kind == Seed::Album ? t.albumId == seed.id
            : seed.kind == Seed::Artist ? t.artistId == seed.id
            : t.genre == seed.id.toLower();
        if (match)
            seedSongs.append(&t);
    }
    QSet<QString> seedArtists;
    QHash<QString, int> seedGenres;
    double yearSum = 0;
    int years = 0, genreTotal = 0;
    for (const Track *t : std::as_const(seedSongs)) {
        if (!t->artistId.isEmpty())
            seedArtists.insert(t->artistId);
        if (!t->genre.isEmpty()) {
            ++seedGenres[t->genre];
            ++genreTotal;
        }
        if (t->year > 0) {
            yearSum += t->year;
            ++years;
        }
    }
    genreTotal = qMax(1, genreTotal);
    const bool hasYear = years > 0;
    const double seedYear = hasYear ? yearSum / years : 0;

    // collaborative neighbours from the server (a song, album or artist id is accepted)
    QStringList serverSimilar;
    QSet<QString> similarArtistIds;
    if (opts.online && seed.kind != Seed::Genre) {
        QElapsedTimer clock;
        clock.start();
        serverSimilar = similarSongs(sources, seed.id, size, seed.kind == Seed::Artist, clock, 6000);
        if (seedArtists.size() >= 1 && seedArtists.size() <= 3)
            for (const QString &a : std::as_const(seedArtists))
                similarArtistIds.unite(similarArtists(sources, a, clock, 9000));
    }
    QHash<QString, int> serverRank;
    for (int i = 0; i < serverSimilar.size(); ++i)
        if (!serverRank.contains(serverSimilar.at(i)))
            serverRank.insert(serverSimilar.at(i), i);

    const Pool pool = filter(p, [&](const Track &t) { return !exclude.contains(t.id) && !avoidArtists.contains(t.artistId); });
    const Pool scored = sample(p, pool, size, [&](const Track &t) {
        double w = 0;
        const auto rank = serverRank.constFind(t.id);
        if (rank != serverRank.constEnd())
            w += 3.0 * (1.0 - double(*rank) / double(serverSimilar.size() + 1));
        if (seedArtists.contains(t.artistId))
            w += seed.kind == Seed::Artist ? 1.5 : 0.8;
        if (similarArtistIds.contains(t.artistId))
            w += 1.4;
        if (!t.genre.isEmpty() && seedGenres.contains(t.genre))
            w += 1.2 * seedGenres.value(t.genre) / genreTotal;
        if (hasYear && t.year > 0)
            w += 0.4 * std::exp(-std::abs(t.year - seedYear) / 6.0);
        if (w <= 0)
            return 0.0;
        // personal taste tilts the radio but never dominates the seed's character
        w += qMax(-0.5, p.score(t.id) * 0.25) + qMax(0.0, p.affinity(t)) * 0.4;
        if (p.recent.contains(t.id))
            w *= 0.4;
        return w;
    });
    const Track *head = seed.kind == Seed::Song ? p.byId.value(seed.id) : nullptr;
    Pool rest;
    for (const Track *t : scored)
        if (t != head)
            rest.append(t);
    QStringList out = diversify(rest);
    if (head)
        out.prepend(head->id);
    return out;
}

MixEngine::Mix makeMix(const Profile &p, const QString &key, const QString &name, const QStringList &ids)
{
    MixEngine::Mix m;
    m.key = key;
    m.name = name;
    m.songIds = ids;
    for (const QString &id : ids) {
        const Track *t = p.byId.value(id);
        if (t && !t->coverArt.isEmpty() && !m.coverArts.contains(t->coverArt))
            m.coverArts << t->coverArt;
        if (m.coverArts.size() >= 4)
            break;
    }
    return m;
}

QStringList shuffledIds(Profile &p, int n)
{
    Pool all = filter(p, [](const Track &) { return true; });
    std::shuffle(all.begin(), all.end(), p.rng);
    QStringList out;
    for (int i = 0; i < all.size() && i < n; ++i)
        out << all.at(i)->id;
    return out;
}
}

// ---------------- MixEngine ----------------

QList<MixEngine::Mix> MixEngine::build(QSqlDatabase &db, const SourceStore &sources, const Options &opts)
{
    Profile p = buildProfile(db, opts);
    QList<Mix> out;
    if (p.songs.isEmpty())
        return out;
    const int size = opts.size;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const QHash<QString, double> collab = collaborativeBoost(p, sources, opts);

    out << makeMix(p, QStringLiteral("my"), {}, personal(p, size, opts.discovery, collab));

    out << makeMix(p, QStringLiteral("discovery"), {},
                   diversify(sample(p, filter(p, [&](const Track &t) { return !p.played.contains(t.id); }), size,
                                    [&](const Track &t) { return 0.15 + qMax(0.0, p.affinity(t)) + collab.value(t.id, 0.0); })));

    const Pool forgotten = sample(p, filter(p, [&](const Track &t) {
        return p.score(t.id) > 0.8 && p.lastHeard.value(t.id, 0) < now - 45 * kDay;
    }), size, [&](const Track &t) { return p.score(t.id); });
    if (forgotten.size() >= 10)
        out << makeMix(p, QStringLiteral("forgotten"), {}, diversify(forgotten));

    for (const QString &g : topKeys(p.genre, 3)) {
        const Pool pool = filter(p, [&](const Track &t) { return t.genre == g && !p.recent.contains(t.id); });
        const Pool picked = sample(p, pool, size, [&](const Track &t) {
            return 0.2 + qMax(0.0, p.score(t.id)) * 0.5 + qMax(0.0, p.artist.value(t.artistId, 0.0));
        });
        if (picked.size() >= 10)
            out << makeMix(p, QStringLiteral("genre:") + g, pool.constFirst()->genreName, diversify(picked));
    }

    for (const QString &artistId : topKeys(p.artist, 2)) {
        QString name;
        for (const Track &t : std::as_const(p.songs))
            if (t.artistId == artistId) {
                name = t.artist;
                break;
            }
        if (name.isEmpty())
            continue;
        const QStringList ids = instantMixIds(p, sources, opts, {Seed::Artist, artistId}, size, {}, {});
        if (ids.size() >= 10)
            out << makeMix(p, QStringLiteral("artist:") + artistId, name, ids);
    }

    out << makeMix(p, QStringLiteral("random"), {}, shuffledIds(p, size * 2));
    out.removeIf([](const Mix &m) { return m.songIds.isEmpty(); });
    return out;
}

QStringList MixEngine::extend(QSqlDatabase &db, const SourceStore &sources, const Options &opts, const QString &key,
                              const QSet<QString> &exclude, int size)
{
    Profile p = buildProfile(db, opts, exclude);
    if (p.songs.isEmpty())
        return {};
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (key == QLatin1String("my"))
        return personal(p, size, opts.discovery, collaborativeBoost(p, sources, opts));
    if (key == QLatin1String("discovery"))
        return diversify(sample(p, filter(p, [&](const Track &t) { return !p.played.contains(t.id); }), size,
                                [&](const Track &t) { return 0.15 + qMax(0.0, p.affinity(t)); }));
    if (key == QLatin1String("forgotten"))
        return diversify(sample(p, filter(p, [&](const Track &t) {
            return p.score(t.id) > 0.8 && p.lastHeard.value(t.id, 0) < now - 45 * kDay;
        }), size, [&](const Track &t) { return p.score(t.id); }));
    if (key.startsWith(QLatin1String("genre:"))) {
        const QString g = key.mid(6);
        return diversify(sample(p, filter(p, [&](const Track &t) { return t.genre == g; }), size, [&](const Track &t) {
            return 0.2 + qMax(0.0, p.score(t.id)) * 0.5 + qMax(0.0, p.artist.value(t.artistId, 0.0));
        }));
    }
    if (key.startsWith(QLatin1String("artist:")))
        return instantMixIds(p, sources, opts, {Seed::Artist, key.mid(7)}, size, {}, exclude);
    return shuffledIds(p, size);
}

QStringList MixEngine::instantMix(QSqlDatabase &db, const SourceStore &sources, const Options &opts, const Seed &seed, int size,
                                  const QSet<QString> &avoidArtists, const QSet<QString> &exclude)
{
    Profile p = buildProfile(db, opts);
    return instantMixIds(p, sources, opts, seed, size, avoidArtists, exclude);
}

QStringList MixEngine::continueRadio(QSqlDatabase &db, const SourceStore &sources, const Options &opts,
                                     const QList<QPair<QString, bool>> &history, const QSet<QString> &queued, int size)
{
    if (history.isEmpty())
        return {};
    QString seedId = history.constLast().first;
    QStringList skipped;
    for (const auto &h : history) {
        if (h.second)
            skipped << h.first;
        else
            seedId = h.first;   // the last one that was listened to
    }
    // an artist skipped twice in this session is not what the listener wants now
    QHash<QString, int> skippedArtists;
    if (!skipped.isEmpty()) {
        QStringList marks;
        QVariantList args;
        for (const QString &id : std::as_const(skipped)) {
            marks << QStringLiteral("?");
            args << id;
        }
        QSqlQuery q = Database::exec(db, QStringLiteral("SELECT COALESCE(groupArtistId, artistId) FROM songs WHERE id IN (%1)")
                                             .arg(marks.join(QLatin1Char(','))), args);
        while (q.next())
            if (!q.value(0).toString().isEmpty())
                ++skippedArtists[q.value(0).toString()];
    }
    QSet<QString> avoid;
    for (auto it = skippedArtists.constBegin(); it != skippedArtists.constEnd(); ++it)
        if (it.value() >= 2)
            avoid.insert(it.key());
    QStringList ids = instantMix(db, sources, opts, {Seed::Song, seedId}, size + 1, avoid, queued);
    if (!ids.isEmpty() && ids.constFirst() == seedId)
        ids.removeFirst();
    return ids;
}

// ---------------- Mixes (QML) ----------------

Mixes::Mixes(SourceStore *sources, Settings *settings, Player *player, QObject *parent)
    : QObject(parent), m_sources(sources), m_settings(settings), m_player(player)
{
    connect(player, &Player::continuationNeeded, this, &Mixes::onContinuationNeeded);
}

Mixes::~Mixes() = default;

MixEngine::Options Mixes::options() const
{
    MixEngine::Options o;
    o.discovery = m_settings->mixDiscovery() / 100.0;
    o.excludeRecentHours = m_settings->mixExcludeRecentHours();
    o.size = m_settings->mixSize();
    o.online = !m_settings->offlineMode();
    return o;
}

QString Mixes::title(const MixEngine::Mix &m) const
{
    if (m.key == QLatin1String("my")) return tr("My Mix");
    if (m.key == QLatin1String("discovery")) return tr("Discovery");
    if (m.key == QLatin1String("forgotten")) return tr("Forgotten hits");
    if (m.key.startsWith(QLatin1String("genre:"))) return tr("%1 Mix").arg(m.name);
    if (m.key.startsWith(QLatin1String("artist:"))) return tr("%1 Radio").arg(m.name);
    return tr("Random Mix");
}

QString Mixes::subtitle(const MixEngine::Mix &m) const
{
    if (m.key == QLatin1String("my")) return tr("Favourites mixed with something new");
    if (m.key == QLatin1String("discovery")) return tr("Stuff you haven't heard yet");
    if (m.key == QLatin1String("forgotten")) return tr("Not played in a while");
    if (m.key.startsWith(QLatin1String("genre:"))) return tr("A genre you listen to the most");
    if (m.key.startsWith(QLatin1String("artist:"))) return tr("%1 and similar artists").arg(m.name);
    return tr("Your whole library, shuffled");
}

void Mixes::refresh(bool force)
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (m_loading || (!force && m_builtAt > 0 && now - m_builtAt < 30 * 60000))
        return;
    m_loading = true;
    Q_EMIT changed();
    const MixEngine::Options opts = options();
    SourceStore *sources = m_sources;
    QPointer<Mixes> self(this);
    QThreadPool::globalInstance()->start([self, sources, opts] {
        QSqlDatabase db = Database::get();
        const QList<MixEngine::Mix> mixes = MixEngine::build(db, *sources, opts);
        QMetaObject::invokeMethod(qApp, [self, mixes] {
            if (!self)
                return;
            self->m_list.clear();
            self->m_ids.clear();
            for (const MixEngine::Mix &m : mixes) {
                self->m_ids.insert(m.key, m.songIds);
                self->m_list.append(QVariantMap{{QStringLiteral("key"), m.key},
                                                {QStringLiteral("type"), QStringLiteral("mix")},
                                                {QStringLiteral("title"), self->title(m)},
                                                {QStringLiteral("subtitle"), self->subtitle(m)},
                                                {QStringLiteral("coverArt"), m.coverArts.value(0)},
                                                {QStringLiteral("coverArts"), m.coverArts},
                                                {QStringLiteral("count"), int(m.songIds.size())}});
            }
            self->m_loading = false;
            self->m_builtAt = QDateTime::currentMSecsSinceEpoch();
            Q_EMIT self->changed();
        }, Qt::QueuedConnection);
    });
}

void Mixes::play(const QString &key, bool shuffled, int startIndex)
{
    const QStringList ids = m_ids.value(key);
    if (!ids.isEmpty())
        m_player->playSongs(ids, shuffled ? 0 : startIndex, shuffled, QStringLiteral("mix:") + key);
}

QVariantMap Mixes::mix(const QString &key) const
{
    for (const QVariant &v : m_list)
        if (v.toMap().value(QStringLiteral("key")).toString() == key)
            return v.toMap();
    return {};
}

QStringList Mixes::songIds(const QString &key) const { return m_ids.value(key); }

void Mixes::playInstant(const QString &kind, const QString &id)
{
    MixEngine::Seed seed;
    seed.id = id;
    seed.kind = kind == QLatin1String("album") ? MixEngine::Seed::Album
        : kind == QLatin1String("artist") ? MixEngine::Seed::Artist
        : kind == QLatin1String("genre") ? MixEngine::Seed::Genre : MixEngine::Seed::Song;
    const MixEngine::Options opts = options();
    SourceStore *sources = m_sources;
    QPointer<Mixes> self(this);
    QThreadPool::globalInstance()->start([self, sources, opts, seed] {
        QSqlDatabase db = Database::get();
        const QStringList ids = MixEngine::instantMix(db, *sources, opts, seed);
        QMetaObject::invokeMethod(qApp, [self, ids] {
            if (!self)
                return;
            if (!ids.isEmpty())
                self->m_player->playSongs(ids, 0, false, QStringLiteral("radio"));
            Q_EMIT self->instantReady(int(ids.size()));
        }, Qt::QueuedConnection);
    });
}

void Mixes::onContinuationNeeded(const QString &mode, const QString &key)
{
    const MixEngine::Options opts = options();
    SourceStore *sources = m_sources;
    QPointer<Player> player(m_player);
    const QList<QPair<QString, bool>> history = m_player->sessionHistory();
    QSet<QString> exclude;
    for (const QString &id : m_player->queueIds())
        exclude.insert(id);
    for (const auto &h : history)
        exclude.insert(h.first);
    QThreadPool::globalInstance()->start([player, sources, opts, mode, key, history, exclude] {
        QSqlDatabase db = Database::get();
        QStringList ids;
        if (mode == QLatin1String("mix"))
            ids = MixEngine::extend(db, *sources, opts, key, exclude);
        if (ids.isEmpty())
            ids = MixEngine::continueRadio(db, *sources, opts, history, exclude);
        ids.removeIf([&](const QString &id) { return exclude.contains(id); });
        QMetaObject::invokeMethod(qApp, [player, ids] {
            if (player)
                player->appendContinuation(ids);
        }, Qt::QueuedConnection);
    });
}
